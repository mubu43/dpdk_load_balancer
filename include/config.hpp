/**
 * @file config.hpp
 * @brief Configuration loader for the DPDK Load Balancer
 */

#ifndef CONFIG_HPP
#define CONFIG_HPP

#include "common.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>

namespace lb {

/**
 * @brief Configuration loader class
 * 
 * Loads load balancer configuration from a JSON-like config file
 */
class ConfigLoader {
public:
    ConfigLoader() = default;
    ~ConfigLoader() = default;
    
    /**
     * @brief Load configuration from file
     * @param filename Path to the configuration file
     * @param config Reference to LBConfig to populate
     * @param backends Vector to populate with backend servers
     * @return true on success, false on failure
     */
    bool load(const std::string& filename, LBConfig& config, 
              std::vector<std::shared_ptr<BackendServer>>& backends);
    
    /**
     * @brief Create a default configuration file
     * @param filename Path to create the config file
     * @return true on success, false on failure
     */
    static bool create_default_config(const std::string& filename);
    
private:
    /**
     * @brief Trim whitespace from string
     */
    static std::string trim(const std::string& str);
    
    /**
     * @brief Parse a key-value pair from a line
     */
    static bool parse_line(const std::string& line, std::string& key, std::string& value);
    
    /**
     * @brief Parse backend server from config line
     */
    bool parse_backend(const std::string& value, 
                       std::vector<std::shared_ptr<BackendServer>>& backends);
    
    /**
     * @brief Parse load balancing algorithm
     */
    static LBAlgorithm parse_algorithm(const std::string& value);
};

} // namespace lb

#endif // CONFIG_HPP
