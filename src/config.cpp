/**
 * @file config.cpp
 * @brief Configuration loader implementation
 */

#include "config.hpp"
#include <iostream>

namespace lb {

bool ConfigLoader::load(const std::string& filename, LBConfig& config,
                        std::vector<std::shared_ptr<BackendServer>>& backends) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        LB_LOG_ERR("Failed to open config file: %s", filename.c_str());
        return false;
    }
    
    std::string line;
    int line_num = 0;
    uint32_t backend_id = 0;
    
    while (std::getline(file, line)) {
        line_num++;
        line = trim(line);
        
        // Skip empty lines and comments
        if (line.empty() || line[0] == '#') {
            continue;
        }
        
        std::string key, value;
        if (!parse_line(line, key, value)) {
            LB_LOG_ERR("Invalid config line %d: %s", line_num, line.c_str());
            continue;
        }
        
        if (key == "vip_address") {
            config.vip_addr = string_to_ip(value);
            LB_LOG_INFO("VIP address: %s", value.c_str());
        } else if (key == "vip_port") {
            config.vip_port = htons(static_cast<uint16_t>(std::stoi(value)));
            LB_LOG_INFO("VIP port: %s", value.c_str());
        } else if (key == "vip_mac") {
            if (string_to_mac(value, config.vip_mac) != 0) {
                LB_LOG_ERR("Invalid VIP MAC address: %s", value.c_str());
            }
            LB_LOG_INFO("VIP MAC: %s", value.c_str());
        } else if (key == "algorithm") {
            config.algorithm = parse_algorithm(value);
            LB_LOG_INFO("Algorithm: %s", value.c_str());
        } else if (key == "port_id") {
            config.port_id = static_cast<uint16_t>(std::stoi(value));
            LB_LOG_INFO("Port ID: %s", value.c_str());
        } else if (key == "enable_health_checks") {
            config.enable_health_checks = (value == "true" || value == "1");
            LB_LOG_INFO("Health checks: %s", config.enable_health_checks ? "enabled" : "disabled");
        } else if (key == "backend") {
            if (!parse_backend(value, backends)) {
                LB_LOG_ERR("Failed to parse backend at line %d", line_num);
            } else {
                backends.back()->id = backend_id++;
            }
        }
    }
    
    file.close();
    
    if (backends.empty()) {
        LB_LOG_ERR("No backend servers configured");
        return false;
    }
    
    LB_LOG_INFO("Loaded %zu backend servers", backends.size());
    return true;
}

bool ConfigLoader::create_default_config(const std::string& filename) {
    std::ofstream file(filename);
    if (!file.is_open()) {
        return false;
    }
    
    file << "# DPDK Load Balancer Configuration\n";
    file << "# ---------------------------------\n\n";
    file << "# Virtual IP (VIP) configuration\n";
    file << "vip_address = 192.168.1.100\n";
    file << "vip_port = 80\n";
    file << "vip_mac = 00:00:00:00:00:01\n\n";
    file << "# DPDK port configuration\n";
    file << "port_id = 0\n\n";
    file << "# Load balancing algorithm\n";
    file << "# Options: round_robin, hash, weighted_round_robin, least_connections\n";
    file << "algorithm = round_robin\n\n";
    file << "# Enable health checks for backends\n";
    file << "enable_health_checks = true\n\n";
    file << "# Backend servers\n";
    file << "# Format: backend = ip:port:mac:weight\n";
    file << "backend = 192.168.1.10:80:00:11:22:33:44:01:1\n";
    file << "backend = 192.168.1.11:80:00:11:22:33:44:02:1\n";
    file << "backend = 192.168.1.12:80:00:11:22:33:44:03:1\n";
    
    file.close();
    return true;
}

std::string ConfigLoader::trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    size_t last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, last - first + 1);
}

bool ConfigLoader::parse_line(const std::string& line, std::string& key, std::string& value) {
    size_t pos = line.find('=');
    if (pos == std::string::npos) {
        return false;
    }
    
    key = trim(line.substr(0, pos));
    value = trim(line.substr(pos + 1));
    
    return !key.empty() && !value.empty();
}

bool ConfigLoader::parse_backend(const std::string& value,
                                  std::vector<std::shared_ptr<BackendServer>>& backends) {
    // Format: ip:port:mac:weight
    // Example: 192.168.1.10:80:00:11:22:33:44:55:1
    
    auto server = std::make_shared<BackendServer>();
    
    // Find IP address
    size_t pos = value.find(':');
    if (pos == std::string::npos) {
        return false;
    }
    std::string ip_str = value.substr(0, pos);
    server->ip_addr = string_to_ip(ip_str);
    
    // Find port
    size_t next_pos = value.find(':', pos + 1);
    if (next_pos == std::string::npos) {
        return false;
    }
    std::string port_str = value.substr(pos + 1, next_pos - pos - 1);
    server->port = htons(static_cast<uint16_t>(std::stoi(port_str)));
    
    // Find MAC address (6 bytes with 5 colons = 17 chars)
    size_t mac_start = next_pos + 1;
    size_t mac_end = mac_start;
    int colon_count = 0;
    for (size_t i = mac_start; i < value.length() && colon_count < 5; i++) {
        if (value[i] == ':') {
            colon_count++;
        }
        mac_end = i;
    }
    mac_end++;
    
    std::string mac_str = value.substr(mac_start, mac_end - mac_start + 2);
    if (string_to_mac(mac_str, server->mac_addr) != 0) {
        LB_LOG_ERR("Invalid MAC address in backend: %s", mac_str.c_str());
        return false;
    }
    
    // Find weight (optional)
    size_t weight_pos = mac_start + 17;
    if (weight_pos < value.length() && value[weight_pos] == ':') {
        std::string weight_str = value.substr(weight_pos + 1);
        server->weight = static_cast<uint32_t>(std::stoi(weight_str));
    } else {
        server->weight = 1;
    }
    
    server->healthy = true;
    server->active_connections = 0;
    server->total_connections = 0;
    server->total_bytes = 0;
    server->consecutive_failures = 0;
    
    LB_LOG_INFO("Added backend: %s:%d (weight=%u)", 
                ip_to_string(server->ip_addr).c_str(),
                ntohs(server->port), server->weight);
    
    backends.push_back(server);
    return true;
}

LBAlgorithm ConfigLoader::parse_algorithm(const std::string& value) {
    std::string lower = value;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    
    if (lower == "round_robin" || lower == "rr") {
        return LBAlgorithm::ROUND_ROBIN;
    } else if (lower == "hash" || lower == "5tuple" || lower == "five_tuple_hash") {
        return LBAlgorithm::FIVE_TUPLE_HASH;
    } else if (lower == "weighted_round_robin" || lower == "wrr") {
        return LBAlgorithm::WEIGHTED_ROUND_ROBIN;
    } else if (lower == "least_connections" || lower == "lc") {
        return LBAlgorithm::LEAST_CONNECTIONS;
    }
    
    LB_LOG_INFO("Unknown algorithm '%s', defaulting to round_robin", value.c_str());
    return LBAlgorithm::ROUND_ROBIN;
}

} // namespace lb
