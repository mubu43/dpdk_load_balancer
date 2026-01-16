/**
 * @file load_balancer.cpp
 * @brief Main load balancer implementation
 */

#include "load_balancer.hpp"

namespace lb {

LoadBalancer::LoadBalancer(const LBConfig& config)
    : config_(config),
      running_(false),
      mbuf_pool_(nullptr),
      rr_counter_(0) {
}

LoadBalancer::~LoadBalancer() {
    stop();
}

bool LoadBalancer::init() {
    // Initialize connection table
    conn_table_ = std::make_unique<ConnectionTable>();
    if (!conn_table_->init()) {
        LB_LOG_ERR("Failed to initialize connection table");
        return false;
    }
    
    // Initialize health checker if enabled
    if (config_.enable_health_checks) {
        health_checker_ = std::make_unique<HealthChecker>(backends_, stats_);
    }
    
    LB_LOG_INFO("Load balancer initialized");
    LB_LOG_INFO("  VIP: %s:%d", ip_to_string(config_.vip_addr).c_str(), 
                ntohs(config_.vip_port));
    LB_LOG_INFO("  Algorithm: %s", 
                config_.algorithm == LBAlgorithm::ROUND_ROBIN ? "Round Robin" :
                config_.algorithm == LBAlgorithm::FIVE_TUPLE_HASH ? "5-Tuple Hash" :
                config_.algorithm == LBAlgorithm::WEIGHTED_ROUND_ROBIN ? "Weighted Round Robin" :
                "Least Connections");
    
    return true;
}

bool LoadBalancer::add_backend(std::shared_ptr<BackendServer> server) {
    std::lock_guard<std::mutex> lock(backends_mutex_);
    
    // Check for duplicate
    for (const auto& backend : backends_) {
        if (backend->ip_addr == server->ip_addr && backend->port == server->port) {
            LB_LOG_ERR("Backend %s:%d already exists",
                      ip_to_string(server->ip_addr).c_str(),
                      ntohs(server->port));
            return false;
        }
    }
    
    backends_.push_back(server);
    LB_LOG_INFO("Added backend %u: %s:%d (weight=%u)",
               server->id, ip_to_string(server->ip_addr).c_str(),
               ntohs(server->port), server->weight);
    return true;
}

bool LoadBalancer::remove_backend(uint32_t backend_id) {
    std::lock_guard<std::mutex> lock(backends_mutex_);
    
    for (auto it = backends_.begin(); it != backends_.end(); ++it) {
        if ((*it)->id == backend_id) {
            LB_LOG_INFO("Removed backend %u: %s:%d",
                       backend_id, ip_to_string((*it)->ip_addr).c_str(),
                       ntohs((*it)->port));
            backends_.erase(it);
            return true;
        }
    }
    return false;
}

const std::vector<std::shared_ptr<BackendServer>>& LoadBalancer::get_backends() const {
    return backends_;
}

void LoadBalancer::start() {
    if (running_) {
        return;
    }
    
    running_ = true;
    
    // Start health checker
    if (health_checker_) {
        health_checker_->start();
    }
    
    // Start maintenance thread
    maintenance_thread_ = std::thread(&LoadBalancer::maintenance_loop, this);
    
    LB_LOG_INFO("Load balancer started with %zu backends", backends_.size());
}

void LoadBalancer::stop() {
    if (!running_) {
        return;
    }
    
    running_ = false;
    
    // Stop health checker
    if (health_checker_) {
        health_checker_->stop();
    }
    
    // Stop maintenance thread
    if (maintenance_thread_.joinable()) {
        maintenance_thread_.join();
    }
    
    LB_LOG_INFO("Load balancer stopped");
}

bool LoadBalancer::is_running() const {
    return running_;
}

const LBStats& LoadBalancer::get_stats() const {
    return stats_;
}

void LoadBalancer::reset_stats() {
    stats_.reset();
}

ConnectionTable& LoadBalancer::get_connection_table() {
    return *conn_table_;
}

HealthChecker* LoadBalancer::get_health_checker() {
    return health_checker_.get();
}

void LoadBalancer::set_algorithm(LBAlgorithm algorithm) {
    config_.algorithm = algorithm;
    LB_LOG_INFO("Algorithm changed to: %s",
               algorithm == LBAlgorithm::ROUND_ROBIN ? "Round Robin" :
               algorithm == LBAlgorithm::FIVE_TUPLE_HASH ? "5-Tuple Hash" :
               algorithm == LBAlgorithm::WEIGHTED_ROUND_ROBIN ? "Weighted Round Robin" :
               "Least Connections");
}

LBAlgorithm LoadBalancer::get_algorithm() const {
    return config_.algorithm;
}

uint16_t LoadBalancer::process_packets(struct rte_mbuf** pkts, uint16_t nb_pkts) {
    uint16_t nb_tx = 0;
    
    for (uint16_t i = 0; i < nb_pkts; i++) {
        if (process_packet(pkts[i])) {
            // Swap processed packet to front of array for TX
            if (i != nb_tx) {
                struct rte_mbuf* tmp = pkts[nb_tx];
                pkts[nb_tx] = pkts[i];
                pkts[i] = tmp;
            }
            nb_tx++;
        } else {
            // Free dropped packet
            rte_pktmbuf_free(pkts[i]);
            stats_.dropped_packets++;
        }
    }
    
    return nb_tx;
}

bool LoadBalancer::process_packet(struct rte_mbuf* pkt) {
    // Extract Ethernet header
    struct rte_ether_hdr* eth_hdr = rte_pktmbuf_mtod(pkt, struct rte_ether_hdr*);
    
    // Only process IPv4 packets
    if (eth_hdr->ether_type != rte_cpu_to_be_16(RTE_ETHER_TYPE_IPV4)) {
        return false;
    }
    
    // Extract IP header
    struct rte_ipv4_hdr* ip_hdr = reinterpret_cast<struct rte_ipv4_hdr*>(
        reinterpret_cast<uint8_t*>(eth_hdr) + sizeof(struct rte_ether_hdr));
    
    // Only process TCP and UDP
    if (ip_hdr->next_proto_id != IPPROTO_TCP && 
        ip_hdr->next_proto_id != IPPROTO_UDP) {
        return false;
    }
    
    // Check if packet is destined for our VIP
    if (ip_hdr->dst_addr != config_.vip_addr) {
        return false;
    }
    
    // Extract flow key
    FlowKey flow;
    if (!extract_flow_key(pkt, flow)) {
        return false;
    }
    
    // Check if we have an existing connection
    ConnectionEntry entry;
    BackendServer* backend = nullptr;
    
    if (conn_table_->lookup(flow, entry)) {
        // Existing connection - find the backend
        for (auto& b : backends_) {
            if (b->id == entry.backend_id && b->healthy) {
                backend = b.get();
                break;
            }
        }
        
        // If backend is no longer available, select a new one
        if (!backend) {
            conn_table_->remove(flow);
            backend = select_backend(flow);
            if (backend) {
                conn_table_->insert(flow, backend->id);
                stats_.new_connections++;
                backend->active_connections++;
                backend->total_connections++;
            }
        } else {
            // Update connection timestamp
            conn_table_->update(flow, pkt->pkt_len);
        }
    } else {
        // New connection - select a backend
        backend = select_backend(flow);
        if (backend) {
            conn_table_->insert(flow, backend->id);
            stats_.new_connections++;
            backend->active_connections++;
            backend->total_connections++;
        }
    }
    
    if (!backend) {
        LB_LOG_DEBUG("No healthy backend available");
        return false;
    }
    
    // Modify packet for forwarding
    modify_packet_to_backend(pkt, backend);
    
    // Update statistics
    stats_.rx_packets++;
    stats_.rx_bytes += pkt->pkt_len;
    backend->total_bytes += pkt->pkt_len;
    
    return true;
}

bool LoadBalancer::extract_flow_key(struct rte_mbuf* pkt, FlowKey& flow) {
    struct rte_ether_hdr* eth_hdr = rte_pktmbuf_mtod(pkt, struct rte_ether_hdr*);
    struct rte_ipv4_hdr* ip_hdr = reinterpret_cast<struct rte_ipv4_hdr*>(
        reinterpret_cast<uint8_t*>(eth_hdr) + sizeof(struct rte_ether_hdr));
    
    flow.src_ip = ip_hdr->src_addr;
    flow.dst_ip = ip_hdr->dst_addr;
    flow.protocol = ip_hdr->next_proto_id;
    
    size_t ip_hdr_len = (ip_hdr->version_ihl & 0x0f) * 4;
    
    if (ip_hdr->next_proto_id == IPPROTO_TCP) {
        struct rte_tcp_hdr* tcp_hdr = reinterpret_cast<struct rte_tcp_hdr*>(
            reinterpret_cast<uint8_t*>(ip_hdr) + ip_hdr_len);
        flow.src_port = tcp_hdr->src_port;
        flow.dst_port = tcp_hdr->dst_port;
    } else if (ip_hdr->next_proto_id == IPPROTO_UDP) {
        struct rte_udp_hdr* udp_hdr = reinterpret_cast<struct rte_udp_hdr*>(
            reinterpret_cast<uint8_t*>(ip_hdr) + ip_hdr_len);
        flow.src_port = udp_hdr->src_port;
        flow.dst_port = udp_hdr->dst_port;
    } else {
        return false;
    }
    
    return true;
}

void LoadBalancer::modify_packet_to_backend(struct rte_mbuf* pkt, BackendServer* backend) {
    struct rte_ether_hdr* eth_hdr = rte_pktmbuf_mtod(pkt, struct rte_ether_hdr*);
    struct rte_ipv4_hdr* ip_hdr = reinterpret_cast<struct rte_ipv4_hdr*>(
        reinterpret_cast<uint8_t*>(eth_hdr) + sizeof(struct rte_ether_hdr));
    
    // Update Ethernet header
    rte_ether_addr_copy(&backend->mac_addr, &eth_hdr->dst_addr);
    rte_ether_addr_copy(&config_.vip_mac, &eth_hdr->src_addr);
    
    // Update IP destination (for DSR, you might not change this)
    ip_hdr->dst_addr = backend->ip_addr;
    
    // Recalculate IP checksum
    ip_hdr->hdr_checksum = 0;
    ip_hdr->hdr_checksum = rte_ipv4_cksum(ip_hdr);
    
    // For full NAT mode, we would also update L4 headers here
    // For now, we do simple destination NAT
    size_t ip_hdr_len = (ip_hdr->version_ihl & 0x0f) * 4;
    
    if (ip_hdr->next_proto_id == IPPROTO_TCP) {
        struct rte_tcp_hdr* tcp_hdr = reinterpret_cast<struct rte_tcp_hdr*>(
            reinterpret_cast<uint8_t*>(ip_hdr) + ip_hdr_len);
        tcp_hdr->dst_port = backend->port;
        tcp_hdr->cksum = 0;
        tcp_hdr->cksum = rte_ipv4_udptcp_cksum(ip_hdr, tcp_hdr);
    } else if (ip_hdr->next_proto_id == IPPROTO_UDP) {
        struct rte_udp_hdr* udp_hdr = reinterpret_cast<struct rte_udp_hdr*>(
            reinterpret_cast<uint8_t*>(ip_hdr) + ip_hdr_len);
        udp_hdr->dst_port = backend->port;
        udp_hdr->dgram_cksum = 0;
        udp_hdr->dgram_cksum = rte_ipv4_udptcp_cksum(ip_hdr, udp_hdr);
    }
}

BackendServer* LoadBalancer::select_backend(const FlowKey& flow) {
    switch (config_.algorithm) {
        case LBAlgorithm::ROUND_ROBIN:
            return select_round_robin();
        case LBAlgorithm::FIVE_TUPLE_HASH:
            return select_hash(flow);
        case LBAlgorithm::WEIGHTED_ROUND_ROBIN:
            return select_weighted_round_robin();
        case LBAlgorithm::LEAST_CONNECTIONS:
            return select_least_connections();
        default:
            return select_round_robin();
    }
}

std::vector<size_t> LoadBalancer::get_healthy_backends() const {
    std::vector<size_t> healthy;
    for (size_t i = 0; i < backends_.size(); i++) {
        if (backends_[i]->healthy) {
            healthy.push_back(i);
        }
    }
    return healthy;
}

BackendServer* LoadBalancer::select_round_robin() {
    auto healthy = get_healthy_backends();
    if (healthy.empty()) {
        return nullptr;
    }
    
    uint32_t idx = rr_counter_++ % healthy.size();
    return backends_[healthy[idx]].get();
}

BackendServer* LoadBalancer::select_hash(const FlowKey& flow) {
    auto healthy = get_healthy_backends();
    if (healthy.empty()) {
        return nullptr;
    }
    
    // Hash the 5-tuple
    uint32_t hash = rte_jhash(&flow, sizeof(FlowKey), 0);
    uint32_t idx = hash % healthy.size();
    return backends_[healthy[idx]].get();
}

BackendServer* LoadBalancer::select_weighted_round_robin() {
    auto healthy = get_healthy_backends();
    if (healthy.empty()) {
        return nullptr;
    }
    
    // Calculate total weight
    uint32_t total_weight = 0;
    for (size_t idx : healthy) {
        total_weight += backends_[idx]->weight;
    }
    
    if (total_weight == 0) {
        return select_round_robin();
    }
    
    // Select based on weight
    uint32_t counter = rr_counter_++ % total_weight;
    uint32_t cumulative = 0;
    
    for (size_t idx : healthy) {
        cumulative += backends_[idx]->weight;
        if (counter < cumulative) {
            return backends_[idx].get();
        }
    }
    
    // Fallback
    return backends_[healthy[0]].get();
}

BackendServer* LoadBalancer::select_least_connections() {
    auto healthy = get_healthy_backends();
    if (healthy.empty()) {
        return nullptr;
    }
    
    size_t min_idx = healthy[0];
    uint32_t min_conns = backends_[min_idx]->active_connections;
    
    for (size_t idx : healthy) {
        uint32_t conns = backends_[idx]->active_connections;
        if (conns < min_conns) {
            min_conns = conns;
            min_idx = idx;
        }
    }
    
    return backends_[min_idx].get();
}

void LoadBalancer::maintenance_loop() {
    while (running_) {
        // Clean up expired connections
        uint32_t cleaned = conn_table_->cleanup_expired(
            [this](const ConnectionEntry& entry) {
                // Decrement active connections for the backend
                for (auto& backend : backends_) {
                    if (backend->id == entry.backend_id) {
                        if (backend->active_connections > 0) {
                            backend->active_connections--;
                        }
                        break;
                    }
                }
                stats_.closed_connections++;
            });
        
        if (cleaned > 0) {
            LB_LOG_DEBUG("Cleaned up %u expired connections", cleaned);
        }
        
        // Sleep for a while
        std::this_thread::sleep_for(std::chrono::seconds(10));
    }
}

} // namespace lb
