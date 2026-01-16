/**
 * @file health_check.hpp
 * @brief Health checking for backend servers
 */

#ifndef HEALTH_CHECK_HPP
#define HEALTH_CHECK_HPP

#include "common.hpp"

namespace lb {

/**
 * @brief Health check type
 */
enum class HealthCheckType {
    TCP_CONNECT,    // TCP connection check
    HTTP_GET,       // HTTP GET request (future)
    ICMP_PING       // ICMP ping (future)
};

/**
 * @brief Health check configuration
 */
struct HealthCheckConfig {
    HealthCheckType type;
    uint32_t interval_ms;
    uint32_t timeout_ms;
    uint8_t unhealthy_threshold;
    uint8_t healthy_threshold;
    
    HealthCheckConfig() 
        : type(HealthCheckType::TCP_CONNECT),
          interval_ms(HEALTH_CHECK_INTERVAL_MS),
          timeout_ms(HEALTH_CHECK_TIMEOUT_MS),
          unhealthy_threshold(MAX_HEALTH_CHECK_FAILURES),
          healthy_threshold(2) {}
};

/**
 * @brief Health checker for backend servers
 * 
 * Periodically checks the health of backend servers using TCP connect probes.
 * Marks servers as healthy/unhealthy based on check results.
 */
class HealthChecker {
public:
    /**
     * @brief Constructor
     * @param backends Reference to the vector of backend servers
     * @param stats Reference to load balancer statistics
     * @param config Health check configuration
     */
    HealthChecker(std::vector<std::shared_ptr<BackendServer>>& backends,
                  LBStats& stats,
                  const HealthCheckConfig& config = HealthCheckConfig());
    
    /**
     * @brief Destructor
     */
    ~HealthChecker();
    
    /**
     * @brief Start the health checker thread
     */
    void start();
    
    /**
     * @brief Stop the health checker thread
     */
    void stop();
    
    /**
     * @brief Check if a specific backend is healthy
     * @param backend_id The backend server ID
     * @return true if healthy, false if unhealthy
     */
    bool is_healthy(uint32_t backend_id) const;
    
    /**
     * @brief Get the number of healthy backends
     * @return Number of healthy backend servers
     */
    uint32_t get_healthy_count() const;
    
    /**
     * @brief Force a health check on all backends
     */
    void check_all_now();
    
    /**
     * @brief Update health check configuration
     * @param config New health check configuration
     */
    void update_config(const HealthCheckConfig& config);
    
private:
    std::vector<std::shared_ptr<BackendServer>>& backends_;
    LBStats& stats_;
    HealthCheckConfig config_;
    std::atomic<bool> running_;
    std::thread check_thread_;
    
    /**
     * @brief Main health check loop
     */
    void health_check_loop();
    
    /**
     * @brief Perform TCP connect check on a backend
     * @param backend The backend server to check
     * @return true if check succeeded, false otherwise
     */
    bool tcp_connect_check(BackendServer& backend);
    
    /**
     * @brief Update backend health status based on check result
     * @param backend The backend server
     * @param check_succeeded Whether the check succeeded
     */
    void update_health_status(BackendServer& backend, bool check_succeeded);
};

} // namespace lb

#endif // HEALTH_CHECK_HPP
