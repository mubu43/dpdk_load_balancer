/**
 * @file connection_table.hpp
 * @brief Connection tracking table for flow-to-server mapping
 */

#ifndef CONNECTION_TABLE_HPP
#define CONNECTION_TABLE_HPP

#include "common.hpp"

namespace lb {

/**
 * @brief Connection table for tracking flows to backend server mappings
 * 
 * Uses DPDK's hash table for high-performance lookups in the data plane.
 * Supports connection timeout and cleanup.
 */
class ConnectionTable {
public:
    /**
     * @brief Constructor
     * @param max_entries Maximum number of connections to track
     * @param timeout_cycles Connection timeout in CPU cycles
     */
    ConnectionTable(uint32_t max_entries = MAX_CONNECTIONS,
                    uint64_t timeout_sec = CONNECTION_TIMEOUT_SEC);
    
    /**
     * @brief Destructor
     */
    ~ConnectionTable();
    
    /**
     * @brief Initialize the connection table
     * @return true on success, false on failure
     */
    bool init();
    
    /**
     * @brief Lookup a connection by flow key
     * @param flow The 5-tuple flow key
     * @param entry Output parameter for the connection entry
     * @return true if found, false if not found
     */
    bool lookup(const FlowKey& flow, ConnectionEntry& entry);
    
    /**
     * @brief Insert a new connection
     * @param flow The 5-tuple flow key
     * @param backend_id The backend server ID assigned to this flow
     * @return true on success, false on failure
     */
    bool insert(const FlowKey& flow, uint32_t backend_id);
    
    /**
     * @brief Update connection timestamp and counters
     * @param flow The 5-tuple flow key
     * @param bytes Number of bytes in the packet
     * @return true if updated, false if not found
     */
    bool update(const FlowKey& flow, uint32_t bytes);
    
    /**
     * @brief Remove a connection
     * @param flow The 5-tuple flow key
     * @return true if removed, false if not found
     */
    bool remove(const FlowKey& flow);
    
    /**
     * @brief Clean up expired connections
     * @param callback Function to call for each expired connection
     * @return Number of connections cleaned up
     */
    uint32_t cleanup_expired(std::function<void(const ConnectionEntry&)> callback = nullptr);
    
    /**
     * @brief Get the number of active connections
     * @return Number of active connections
     */
    uint32_t get_connection_count() const;
    
    /**
     * @brief Get all active connections
     * @param entries Vector to populate with active connections
     */
    void get_all_connections(std::vector<ConnectionEntry>& entries) const;
    
    /**
     * @brief Clear all connections
     */
    void clear();
    
private:
    uint32_t max_entries_;
    uint64_t timeout_cycles_;
    struct rte_hash* hash_table_;
    ConnectionEntry* entries_;
    std::atomic<uint32_t> connection_count_;
    mutable std::mutex mutex_;
    
    // Generate unique name for hash table
    static std::string generate_hash_name();
    static std::atomic<uint32_t> instance_counter_;
};

} // namespace lb

#endif // CONNECTION_TABLE_HPP
