/**
 * @file common.hpp
 * @brief Common definitions and includes for the DPDK Load Balancer
 */

#ifndef COMMON_HPP
#define COMMON_HPP

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <functional>

// DPDK includes
#include <rte_eal.h>
#include <rte_ethdev.h>
#include <rte_mbuf.h>
#include <rte_mempool.h>
#include <rte_ring.h>
#include <rte_lcore.h>
#include <rte_ether.h>
#include <rte_ip.h>
#include <rte_tcp.h>
#include <rte_udp.h>
#include <rte_hash.h>
#include <rte_jhash.h>
#include <rte_cycles.h>
#include <rte_malloc.h>
#include <rte_log.h>

namespace lb {

// Constants
constexpr uint16_t MAX_PKT_BURST = 32;
constexpr uint16_t RX_RING_SIZE = 1024;
constexpr uint16_t TX_RING_SIZE = 1024;
constexpr uint32_t NUM_MBUFS = 8191;
constexpr uint16_t MBUF_CACHE_SIZE = 250;
constexpr uint32_t MAX_CONNECTIONS = 1000000;
constexpr uint32_t CONNECTION_TIMEOUT_SEC = 300;  // 5 minutes
constexpr uint32_t HEALTH_CHECK_INTERVAL_MS = 5000;  // 5 seconds
constexpr uint32_t HEALTH_CHECK_TIMEOUT_MS = 2000;   // 2 seconds
constexpr uint8_t MAX_HEALTH_CHECK_FAILURES = 3;

// Log type for our application
#define RTE_LOGTYPE_LB RTE_LOGTYPE_USER1

// Logging macros
#define LB_LOG_INFO(fmt, ...) RTE_LOG(INFO, LB, fmt "\n", ##__VA_ARGS__)
#define LB_LOG_ERR(fmt, ...) RTE_LOG(ERR, LB, fmt "\n", ##__VA_ARGS__)
#define LB_LOG_DEBUG(fmt, ...) RTE_LOG(DEBUG, LB, fmt "\n", ##__VA_ARGS__)

/**
 * @brief Load balancing algorithms
 */
enum class LBAlgorithm {
    ROUND_ROBIN,
    FIVE_TUPLE_HASH,
    WEIGHTED_ROUND_ROBIN,
    LEAST_CONNECTIONS
};

/**
 * @brief Backend server configuration
 */
struct BackendServer {
    uint32_t id;
    uint32_t ip_addr;           // Network byte order
    uint16_t port;              // Network byte order
    struct rte_ether_addr mac_addr;
    uint32_t weight;            // For weighted algorithms
    std::atomic<bool> healthy;
    std::atomic<uint32_t> active_connections;
    std::atomic<uint64_t> total_connections;
    std::atomic<uint64_t> total_bytes;
    uint8_t consecutive_failures;
    
    BackendServer() : id(0), ip_addr(0), port(0), weight(1), 
                      healthy(true), active_connections(0), 
                      total_connections(0), total_bytes(0),
                      consecutive_failures(0) {
        memset(&mac_addr, 0, sizeof(mac_addr));
    }
};

/**
 * @brief 5-tuple flow key for connection tracking
 */
struct FlowKey {
    uint32_t src_ip;
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port;
    uint8_t protocol;
    
    bool operator==(const FlowKey& other) const {
        return src_ip == other.src_ip &&
               dst_ip == other.dst_ip &&
               src_port == other.src_port &&
               dst_port == other.dst_port &&
               protocol == other.protocol;
    }
} __attribute__((packed));

/**
 * @brief Connection entry in the connection table
 */
struct ConnectionEntry {
    FlowKey flow;
    uint32_t backend_id;
    uint64_t last_seen;         // Timestamp in cycles
    uint64_t packet_count;
    uint64_t byte_count;
    bool active;
    
    ConnectionEntry() : backend_id(0), last_seen(0), 
                       packet_count(0), byte_count(0), active(false) {}
};

/**
 * @brief Load balancer statistics
 */
struct LBStats {
    std::atomic<uint64_t> rx_packets;
    std::atomic<uint64_t> tx_packets;
    std::atomic<uint64_t> rx_bytes;
    std::atomic<uint64_t> tx_bytes;
    std::atomic<uint64_t> dropped_packets;
    std::atomic<uint64_t> new_connections;
    std::atomic<uint64_t> closed_connections;
    std::atomic<uint64_t> health_checks_sent;
    std::atomic<uint64_t> health_checks_failed;
    
    LBStats() : rx_packets(0), tx_packets(0), rx_bytes(0), tx_bytes(0),
                dropped_packets(0), new_connections(0), closed_connections(0),
                health_checks_sent(0), health_checks_failed(0) {}
    
    void reset() {
        rx_packets = 0;
        tx_packets = 0;
        rx_bytes = 0;
        tx_bytes = 0;
        dropped_packets = 0;
        new_connections = 0;
        closed_connections = 0;
        health_checks_sent = 0;
        health_checks_failed = 0;
    }
};

/**
 * @brief Load balancer configuration
 */
struct LBConfig {
    uint32_t vip_addr;          // Virtual IP (network byte order)
    uint16_t vip_port;          // Virtual port (network byte order)
    struct rte_ether_addr vip_mac;
    LBAlgorithm algorithm;
    uint16_t port_id;
    uint16_t rx_queue_id;
    uint16_t tx_queue_id;
    bool enable_health_checks;
    std::string config_file;
    
    LBConfig() : vip_addr(0), vip_port(0), algorithm(LBAlgorithm::ROUND_ROBIN),
                 port_id(0), rx_queue_id(0), tx_queue_id(0),
                 enable_health_checks(true) {
        memset(&vip_mac, 0, sizeof(vip_mac));
    }
};

/**
 * @brief Hash function for FlowKey
 */
struct FlowKeyHash {
    size_t operator()(const FlowKey& key) const {
        return rte_jhash(&key, sizeof(FlowKey), 0);
    }
};

/**
 * @brief Convert IP address to string
 */
inline std::string ip_to_string(uint32_t ip) {
    char buf[INET_ADDRSTRLEN];
    uint8_t* bytes = reinterpret_cast<uint8_t*>(&ip);
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u", 
             bytes[0], bytes[1], bytes[2], bytes[3]);
    return std::string(buf);
}

/**
 * @brief Convert string to IP address
 */
inline uint32_t string_to_ip(const std::string& ip_str) {
    uint32_t ip = 0;
    uint8_t* bytes = reinterpret_cast<uint8_t*>(&ip);
    int parts[4];
    if (sscanf(ip_str.c_str(), "%d.%d.%d.%d", 
               &parts[0], &parts[1], &parts[2], &parts[3]) == 4) {
        bytes[0] = parts[0];
        bytes[1] = parts[1];
        bytes[2] = parts[2];
        bytes[3] = parts[3];
    }
    return ip;
}

/**
 * @brief Convert MAC address to string
 */
inline std::string mac_to_string(const struct rte_ether_addr& mac) {
    char buf[RTE_ETHER_ADDR_FMT_SIZE];
    rte_ether_format_addr(buf, sizeof(buf), &mac);
    return std::string(buf);
}

/**
 * @brief Parse MAC address from string
 */
inline int string_to_mac(const std::string& mac_str, struct rte_ether_addr& mac) {
    return rte_ether_unformat_addr(mac_str.c_str(), &mac);
}

} // namespace lb

#endif // COMMON_HPP
