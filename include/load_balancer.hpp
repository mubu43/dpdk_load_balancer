/**
 * @file load_balancer.hpp
 * @brief Main load balancer class
 */

#ifndef LOAD_BALANCER_HPP
#define LOAD_BALANCER_HPP

#include "common.hpp"
#include "connection_table.hpp"
#include "health_check.hpp"
#include "config.hpp"

namespace lb {

/**
 * @brief Main Load Balancer class
 * 
 * Implements L4 load balancing with support for multiple algorithms:
 * - Round Robin
 * - 5-tuple Hash
 * - Weighted Round Robin
 * - Least Connections
 * 
 * Features connection tracking for session persistence and
 * health checking for backend servers.
 */
class LoadBalancer {
public:
    /**
     * @brief Constructor
     * @param config Load balancer configuration
     */
    explicit LoadBalancer(const LBConfig& config);
    
    /**
     * @brief Destructor
     */
    ~LoadBalancer();
    
    /**
     * @brief Initialize the load balancer
     * @return true on success, false on failure
     */
    bool init();
    
    /**
     * @brief Add a backend server
     * @param server The backend server to add
     * @return true on success, false on failure
     */
    bool add_backend(std::shared_ptr<BackendServer> server);
    
    /**
     * @brief Remove a backend server
     * @param backend_id The ID of the backend to remove
     * @return true if removed, false if not found
     */
    bool remove_backend(uint32_t backend_id);
    
    /**
     * @brief Get all backend servers
     * @return Vector of backend servers
     */
    const std::vector<std::shared_ptr<BackendServer>>& get_backends() const;
    
    /**
     * @brief Start the load balancer
     */
    void start();
    
    /**
     * @brief Stop the load balancer
     */
    void stop();
    
    /**
     * @brief Check if the load balancer is running
     * @return true if running, false otherwise
     */
    bool is_running() const;
    
    /**
     * @brief Get load balancer statistics
     * @return Reference to statistics
     */
    const LBStats& get_stats() const;
    
    /**
     * @brief Reset statistics
     */
    void reset_stats();
    
    /**
     * @brief Get the connection table
     * @return Reference to connection table
     */
    ConnectionTable& get_connection_table();
    
    /**
     * @brief Get the health checker
     * @return Pointer to health checker (may be null if disabled)
     */
    HealthChecker* get_health_checker();
    
    /**
     * @brief Set the load balancing algorithm
     * @param algorithm The algorithm to use
     */
    void set_algorithm(LBAlgorithm algorithm);
    
    /**
     * @brief Get the current algorithm
     * @return Current load balancing algorithm
     */
    LBAlgorithm get_algorithm() const;
    
    /**
     * @brief Main packet processing function (called from data plane)
     * @param pkts Array of packets to process
     * @param nb_pkts Number of packets
     * @return Number of packets forwarded
     */
    uint16_t process_packets(struct rte_mbuf** pkts, uint16_t nb_pkts);
    
private:
    LBConfig config_;
    std::vector<std::shared_ptr<BackendServer>> backends_;
    std::unique_ptr<ConnectionTable> conn_table_;
    std::unique_ptr<HealthChecker> health_checker_;
    LBStats stats_;
    std::atomic<bool> running_;
    struct rte_mempool* mbuf_pool_;
    
    // Round-robin state
    std::atomic<uint32_t> rr_counter_;
    
    // Mutex for backend list modifications
    mutable std::mutex backends_mutex_;
    
    /**
     * @brief Select a backend server for a new connection
     * @param flow The flow key for the connection
     * @return Pointer to selected backend, or nullptr if none available
     */
    BackendServer* select_backend(const FlowKey& flow);
    
    /**
     * @brief Select backend using round-robin
     * @return Pointer to selected backend
     */
    BackendServer* select_round_robin();
    
    /**
     * @brief Select backend using 5-tuple hash
     * @param flow The flow key
     * @return Pointer to selected backend
     */
    BackendServer* select_hash(const FlowKey& flow);
    
    /**
     * @brief Select backend using weighted round-robin
     * @return Pointer to selected backend
     */
    BackendServer* select_weighted_round_robin();
    
    /**
     * @brief Select backend using least connections
     * @return Pointer to selected backend
     */
    BackendServer* select_least_connections();
    
    /**
     * @brief Get list of healthy backends
     * @return Vector of healthy backend indices
     */
    std::vector<size_t> get_healthy_backends() const;
    
    /**
     * @brief Process a single packet
     * @param pkt The packet to process
     * @return true if packet was forwarded, false if dropped
     */
    bool process_packet(struct rte_mbuf* pkt);
    
    /**
     * @brief Extract 5-tuple from packet
     * @param pkt The packet
     * @param flow Output flow key
     * @return true if extraction succeeded, false otherwise
     */
    bool extract_flow_key(struct rte_mbuf* pkt, FlowKey& flow);
    
    /**
     * @brief Modify packet headers for forwarding to backend
     * @param pkt The packet
     * @param backend The target backend server
     */
    void modify_packet_to_backend(struct rte_mbuf* pkt, BackendServer* backend);
    
    /**
     * @brief Periodic maintenance tasks
     */
    void maintenance_loop();
    
    std::thread maintenance_thread_;
};

} // namespace lb

#endif // LOAD_BALANCER_HPP
