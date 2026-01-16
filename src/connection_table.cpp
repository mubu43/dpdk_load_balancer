/**
 * @file connection_table.cpp
 * @brief Connection tracking table implementation
 */

#include "connection_table.hpp"

namespace lb {

std::atomic<uint32_t> ConnectionTable::instance_counter_(0);

ConnectionTable::ConnectionTable(uint32_t max_entries, uint64_t timeout_sec)
    : max_entries_(max_entries),
      timeout_cycles_(timeout_sec * rte_get_timer_hz()),
      hash_table_(nullptr),
      entries_(nullptr),
      connection_count_(0) {
}

ConnectionTable::~ConnectionTable() {
    if (entries_) {
        rte_free(entries_);
        entries_ = nullptr;
    }
    if (hash_table_) {
        rte_hash_free(hash_table_);
        hash_table_ = nullptr;
    }
}

bool ConnectionTable::init() {
    // Allocate connection entries
    entries_ = static_cast<ConnectionEntry*>(
        rte_zmalloc("conn_entries", 
                    max_entries_ * sizeof(ConnectionEntry),
                    RTE_CACHE_LINE_SIZE));
    
    if (!entries_) {
        LB_LOG_ERR("Failed to allocate connection entries");
        return false;
    }
    
    // Create hash table parameters
    struct rte_hash_parameters hash_params = {};
    std::string name = generate_hash_name();
    hash_params.name = name.c_str();
    hash_params.entries = max_entries_;
    hash_params.key_len = sizeof(FlowKey);
    hash_params.hash_func = rte_jhash;
    hash_params.hash_func_init_val = 0;
    hash_params.socket_id = rte_socket_id();
    hash_params.extra_flag = RTE_HASH_EXTRA_FLAGS_RW_CONCURRENCY;
    
    hash_table_ = rte_hash_create(&hash_params);
    if (!hash_table_) {
        LB_LOG_ERR("Failed to create hash table: %s", rte_strerror(rte_errno));
        rte_free(entries_);
        entries_ = nullptr;
        return false;
    }
    
    LB_LOG_INFO("Connection table initialized: max_entries=%u, timeout=%lu sec",
                max_entries_, timeout_cycles_ / rte_get_timer_hz());
    return true;
}

bool ConnectionTable::lookup(const FlowKey& flow, ConnectionEntry& entry) {
    if (!hash_table_) {
        return false;
    }
    
    int32_t ret = rte_hash_lookup(hash_table_, &flow);
    if (ret < 0) {
        return false;
    }
    
    entry = entries_[ret];
    return entry.active;
}

bool ConnectionTable::insert(const FlowKey& flow, uint32_t backend_id) {
    if (!hash_table_) {
        return false;
    }
    
    int32_t ret = rte_hash_add_key(hash_table_, &flow);
    if (ret < 0) {
        LB_LOG_ERR("Failed to insert connection: %s", rte_strerror(-ret));
        return false;
    }
    
    entries_[ret].flow = flow;
    entries_[ret].backend_id = backend_id;
    entries_[ret].last_seen = rte_rdtsc();
    entries_[ret].packet_count = 1;
    entries_[ret].byte_count = 0;
    entries_[ret].active = true;
    
    connection_count_++;
    return true;
}

bool ConnectionTable::update(const FlowKey& flow, uint32_t bytes) {
    if (!hash_table_) {
        return false;
    }
    
    int32_t ret = rte_hash_lookup(hash_table_, &flow);
    if (ret < 0) {
        return false;
    }
    
    entries_[ret].last_seen = rte_rdtsc();
    entries_[ret].packet_count++;
    entries_[ret].byte_count += bytes;
    return true;
}

bool ConnectionTable::remove(const FlowKey& flow) {
    if (!hash_table_) {
        return false;
    }
    
    int32_t ret = rte_hash_del_key(hash_table_, &flow);
    if (ret < 0) {
        return false;
    }
    
    entries_[ret].active = false;
    if (connection_count_ > 0) {
        connection_count_--;
    }
    return true;
}

uint32_t ConnectionTable::cleanup_expired(std::function<void(const ConnectionEntry&)> callback) {
    if (!hash_table_ || !entries_) {
        return 0;
    }
    
    uint64_t now = rte_rdtsc();
    uint32_t cleaned = 0;
    
    const void* key;
    void* data;
    uint32_t iter = 0;
    
    while (rte_hash_iterate(hash_table_, &key, &data, &iter) >= 0) {
        int32_t idx = rte_hash_lookup(hash_table_, key);
        if (idx >= 0 && entries_[idx].active) {
            if (now - entries_[idx].last_seen > timeout_cycles_) {
                if (callback) {
                    callback(entries_[idx]);
                }
                
                const FlowKey* flow_key = static_cast<const FlowKey*>(key);
                remove(*flow_key);
                cleaned++;
            }
        }
    }
    
    return cleaned;
}

uint32_t ConnectionTable::get_connection_count() const {
    return connection_count_.load();
}

void ConnectionTable::get_all_connections(std::vector<ConnectionEntry>& entries) const {
    if (!hash_table_ || !entries_) {
        return;
    }
    
    std::lock_guard<std::mutex> lock(mutex_);
    
    const void* key;
    void* data;
    uint32_t iter = 0;
    
    while (rte_hash_iterate(hash_table_, &key, &data, &iter) >= 0) {
        int32_t idx = rte_hash_lookup(hash_table_, key);
        if (idx >= 0 && entries_[idx].active) {
            entries.push_back(entries_[idx]);
        }
    }
}

void ConnectionTable::clear() {
    if (!hash_table_) {
        return;
    }
    
    rte_hash_reset(hash_table_);
    
    if (entries_) {
        memset(entries_, 0, max_entries_ * sizeof(ConnectionEntry));
    }
    
    connection_count_ = 0;
}

std::string ConnectionTable::generate_hash_name() {
    char name[RTE_HASH_NAMESIZE];
    snprintf(name, sizeof(name), "conn_hash_%u", instance_counter_++);
    return std::string(name);
}

} // namespace lb
