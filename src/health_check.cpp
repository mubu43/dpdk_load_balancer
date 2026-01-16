/**
 * @file health_check.cpp
 * @brief Health checker implementation
 */

#include "health_check.hpp"
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <cerrno>

namespace lb {

HealthChecker::HealthChecker(std::vector<std::shared_ptr<BackendServer>>& backends,
                             LBStats& stats,
                             const HealthCheckConfig& config)
    : backends_(backends),
      stats_(stats),
      config_(config),
      running_(false) {
}

HealthChecker::~HealthChecker() {
    stop();
}

void HealthChecker::start() {
    if (running_) {
        return;
    }
    
    running_ = true;
    check_thread_ = std::thread(&HealthChecker::health_check_loop, this);
    LB_LOG_INFO("Health checker started (interval=%ums, timeout=%ums)",
                config_.interval_ms, config_.timeout_ms);
}

void HealthChecker::stop() {
    if (!running_) {
        return;
    }
    
    running_ = false;
    if (check_thread_.joinable()) {
        check_thread_.join();
    }
    LB_LOG_INFO("Health checker stopped");
}

bool HealthChecker::is_healthy(uint32_t backend_id) const {
    for (const auto& backend : backends_) {
        if (backend->id == backend_id) {
            return backend->healthy.load();
        }
    }
    return false;
}

uint32_t HealthChecker::get_healthy_count() const {
    uint32_t count = 0;
    for (const auto& backend : backends_) {
        if (backend->healthy.load()) {
            count++;
        }
    }
    return count;
}

void HealthChecker::check_all_now() {
    for (auto& backend : backends_) {
        bool success = tcp_connect_check(*backend);
        update_health_status(*backend, success);
        stats_.health_checks_sent++;
        if (!success) {
            stats_.health_checks_failed++;
        }
    }
}

void HealthChecker::update_config(const HealthCheckConfig& config) {
    config_ = config;
}

void HealthChecker::health_check_loop() {
    while (running_) {
        for (auto& backend : backends_) {
            if (!running_) {
                break;
            }
            
            bool success = false;
            
            switch (config_.type) {
                case HealthCheckType::TCP_CONNECT:
                    success = tcp_connect_check(*backend);
                    break;
                case HealthCheckType::HTTP_GET:
                    // TODO: Implement HTTP health check
                    success = tcp_connect_check(*backend);
                    break;
                case HealthCheckType::ICMP_PING:
                    // TODO: Implement ICMP health check
                    success = tcp_connect_check(*backend);
                    break;
            }
            
            update_health_status(*backend, success);
            stats_.health_checks_sent++;
            if (!success) {
                stats_.health_checks_failed++;
            }
        }
        
        // Sleep for the check interval
        std::this_thread::sleep_for(std::chrono::milliseconds(config_.interval_ms));
    }
}

bool HealthChecker::tcp_connect_check(BackendServer& backend) {
    // Create a non-blocking TCP socket
    int sock = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (sock < 0) {
        LB_LOG_ERR("Failed to create socket for health check: %s", strerror(errno));
        return false;
    }
    
    // Set up the server address
    struct sockaddr_in server_addr = {};
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = backend.port;
    server_addr.sin_addr.s_addr = backend.ip_addr;
    
    // Attempt to connect
    int ret = connect(sock, reinterpret_cast<struct sockaddr*>(&server_addr), 
                      sizeof(server_addr));
    
    bool success = false;
    
    if (ret == 0) {
        // Connection succeeded immediately
        success = true;
    } else if (errno == EINPROGRESS) {
        // Connection in progress, wait with poll
        struct pollfd pfd = {};
        pfd.fd = sock;
        pfd.events = POLLOUT;
        
        ret = poll(&pfd, 1, static_cast<int>(config_.timeout_ms));
        
        if (ret > 0 && (pfd.revents & POLLOUT)) {
            // Check if connection succeeded
            int error = 0;
            socklen_t len = sizeof(error);
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0) {
                success = true;
            }
        }
    }
    
    close(sock);
    return success;
}

void HealthChecker::update_health_status(BackendServer& backend, bool check_succeeded) {
    bool was_healthy = backend.healthy.load();
    
    if (check_succeeded) {
        // Reset failure counter
        backend.consecutive_failures = 0;
        
        if (!was_healthy) {
            // Mark as healthy after enough successful checks
            backend.healthy = true;
            LB_LOG_INFO("Backend %s:%d is now HEALTHY",
                       ip_to_string(backend.ip_addr).c_str(),
                       ntohs(backend.port));
        }
    } else {
        // Increment failure counter
        backend.consecutive_failures++;
        
        LB_LOG_DEBUG("Backend %s:%d health check failed (%u/%u)",
                    ip_to_string(backend.ip_addr).c_str(),
                    ntohs(backend.port),
                    backend.consecutive_failures,
                    config_.unhealthy_threshold);
        
        if (was_healthy && backend.consecutive_failures >= config_.unhealthy_threshold) {
            backend.healthy = false;
            LB_LOG_INFO("Backend %s:%d is now UNHEALTHY",
                       ip_to_string(backend.ip_addr).c_str(),
                       ntohs(backend.port));
        }
    }
}

} // namespace lb
