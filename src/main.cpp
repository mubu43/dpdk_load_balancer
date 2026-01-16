/**
 * @file main.cpp
 * @brief Main entry point for the DPDK Load Balancer
 * 
 * This application implements a high-performance L4 load balancer using DPDK.
 * It supports multiple load balancing algorithms and health checking.
 */

#include "load_balancer.hpp"
#include "config.hpp"
#include <signal.h>
#include <getopt.h>
#include <iostream>
#include <iomanip>

using namespace lb;

// Global variables
static volatile bool force_quit = false;
static LoadBalancer* g_lb = nullptr;

/**
 * @brief Signal handler for graceful shutdown
 */
static void signal_handler(int signum) {
    if (signum == SIGINT || signum == SIGTERM) {
        LB_LOG_INFO("Signal %d received, preparing to exit...", signum);
        force_quit = true;
    }
}

/**
 * @brief Print usage information
 */
static void print_usage(const char* program_name) {
    std::cout << "Usage: " << program_name << " [EAL options] -- [LB options]\n\n";
    std::cout << "Load Balancer options:\n";
    std::cout << "  -c, --config FILE     Configuration file path\n";
    std::cout << "  -p, --port PORT       DPDK port ID (default: 0)\n";
    std::cout << "  -a, --algorithm ALG   Load balancing algorithm:\n";
    std::cout << "                        rr (round-robin), hash (5-tuple hash),\n";
    std::cout << "                        wrr (weighted round-robin), lc (least connections)\n";
    std::cout << "  -v, --vip IP          Virtual IP address\n";
    std::cout << "  -P, --vip-port PORT   Virtual port\n";
    std::cout << "  -d, --disable-health  Disable health checks\n";
    std::cout << "  -s, --stats-interval  Statistics display interval in seconds (default: 5)\n";
    std::cout << "  -h, --help            Show this help message\n\n";
    std::cout << "Example:\n";
    std::cout << "  " << program_name << " -l 0-1 -n 4 -- -c config/lb.conf\n";
}

/**
 * @brief Parse command line arguments
 */
static int parse_args(int argc, char** argv, LBConfig& config, int& stats_interval) {
    static struct option long_options[] = {
        {"config", required_argument, nullptr, 'c'},
        {"port", required_argument, nullptr, 'p'},
        {"algorithm", required_argument, nullptr, 'a'},
        {"vip", required_argument, nullptr, 'v'},
        {"vip-port", required_argument, nullptr, 'P'},
        {"disable-health", no_argument, nullptr, 'd'},
        {"stats-interval", required_argument, nullptr, 's'},
        {"help", no_argument, nullptr, 'h'},
        {nullptr, 0, nullptr, 0}
    };
    
    int opt;
    while ((opt = getopt_long(argc, argv, "c:p:a:v:P:ds:h", long_options, nullptr)) != -1) {
        switch (opt) {
            case 'c':
                config.config_file = optarg;
                break;
            case 'p':
                config.port_id = static_cast<uint16_t>(atoi(optarg));
                break;
            case 'a':
                if (strcmp(optarg, "rr") == 0 || strcmp(optarg, "round_robin") == 0) {
                    config.algorithm = LBAlgorithm::ROUND_ROBIN;
                } else if (strcmp(optarg, "hash") == 0 || strcmp(optarg, "5tuple") == 0) {
                    config.algorithm = LBAlgorithm::FIVE_TUPLE_HASH;
                } else if (strcmp(optarg, "wrr") == 0 || strcmp(optarg, "weighted") == 0) {
                    config.algorithm = LBAlgorithm::WEIGHTED_ROUND_ROBIN;
                } else if (strcmp(optarg, "lc") == 0 || strcmp(optarg, "least") == 0) {
                    config.algorithm = LBAlgorithm::LEAST_CONNECTIONS;
                }
                break;
            case 'v':
                config.vip_addr = string_to_ip(optarg);
                break;
            case 'P':
                config.vip_port = htons(static_cast<uint16_t>(atoi(optarg)));
                break;
            case 'd':
                config.enable_health_checks = false;
                break;
            case 's':
                stats_interval = atoi(optarg);
                break;
            case 'h':
                return -1;
            default:
                return -1;
        }
    }
    
    return 0;
}

/**
 * @brief Initialize DPDK port
 */
static int port_init(uint16_t port, struct rte_mempool* mbuf_pool) {
    struct rte_eth_conf port_conf = {};
    port_conf.rxmode.mq_mode = RTE_ETH_MQ_RX_NONE;
    port_conf.txmode.mq_mode = RTE_ETH_MQ_TX_NONE;
    
    struct rte_eth_dev_info dev_info;
    int ret = rte_eth_dev_info_get(port, &dev_info);
    if (ret != 0) {
        LB_LOG_ERR("Error getting device info for port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    // Configure the Ethernet device
    ret = rte_eth_dev_configure(port, 1, 1, &port_conf);
    if (ret != 0) {
        LB_LOG_ERR("Error configuring port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    // Adjust number of descriptors
    uint16_t nb_rxd = RX_RING_SIZE;
    uint16_t nb_txd = TX_RING_SIZE;
    ret = rte_eth_dev_adjust_nb_rx_tx_desc(port, &nb_rxd, &nb_txd);
    if (ret != 0) {
        LB_LOG_ERR("Error adjusting descriptors for port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    // Setup RX queue
    ret = rte_eth_rx_queue_setup(port, 0, nb_rxd, rte_eth_dev_socket_id(port), nullptr, mbuf_pool);
    if (ret < 0) {
        LB_LOG_ERR("Error setting up RX queue for port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    // Setup TX queue
    ret = rte_eth_tx_queue_setup(port, 0, nb_txd, rte_eth_dev_socket_id(port), nullptr);
    if (ret < 0) {
        LB_LOG_ERR("Error setting up TX queue for port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    // Start the Ethernet port
    ret = rte_eth_dev_start(port);
    if (ret < 0) {
        LB_LOG_ERR("Error starting port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    // Enable promiscuous mode
    ret = rte_eth_promiscuous_enable(port);
    if (ret != 0) {
        LB_LOG_ERR("Error enabling promiscuous mode for port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    // Get the MAC address
    struct rte_ether_addr addr;
    ret = rte_eth_macaddr_get(port, &addr);
    if (ret != 0) {
        LB_LOG_ERR("Error getting MAC address for port %u: %s", port, rte_strerror(-ret));
        return ret;
    }
    
    LB_LOG_INFO("Port %u initialized, MAC: %s", port, mac_to_string(addr).c_str());
    return 0;
}

/**
 * @brief Print statistics
 */
static void print_stats(const LoadBalancer& lb) {
    const LBStats& stats = lb.get_stats();
    
    std::cout << "\n========== Load Balancer Statistics ==========\n";
    std::cout << std::left;
    std::cout << std::setw(25) << "RX Packets:" << stats.rx_packets.load() << "\n";
    std::cout << std::setw(25) << "TX Packets:" << stats.tx_packets.load() << "\n";
    std::cout << std::setw(25) << "RX Bytes:" << stats.rx_bytes.load() << "\n";
    std::cout << std::setw(25) << "TX Bytes:" << stats.tx_bytes.load() << "\n";
    std::cout << std::setw(25) << "Dropped Packets:" << stats.dropped_packets.load() << "\n";
    std::cout << std::setw(25) << "Active Connections:" << lb.get_connection_table().get_connection_count() << "\n";
    std::cout << std::setw(25) << "New Connections:" << stats.new_connections.load() << "\n";
    std::cout << std::setw(25) << "Closed Connections:" << stats.closed_connections.load() << "\n";
    std::cout << std::setw(25) << "Health Checks Sent:" << stats.health_checks_sent.load() << "\n";
    std::cout << std::setw(25) << "Health Checks Failed:" << stats.health_checks_failed.load() << "\n";
    
    std::cout << "\n---------- Backend Servers ----------\n";
    std::cout << std::setw(5) << "ID" 
              << std::setw(20) << "Address" 
              << std::setw(10) << "Status"
              << std::setw(15) << "Active Conn"
              << std::setw(15) << "Total Conn"
              << std::setw(15) << "Total Bytes" << "\n";
    
    for (const auto& backend : lb.get_backends()) {
        std::cout << std::setw(5) << backend->id
                  << std::setw(20) << (ip_to_string(backend->ip_addr) + ":" + 
                                       std::to_string(ntohs(backend->port)))
                  << std::setw(10) << (backend->healthy.load() ? "HEALTHY" : "UNHEALTHY")
                  << std::setw(15) << backend->active_connections.load()
                  << std::setw(15) << backend->total_connections.load()
                  << std::setw(15) << backend->total_bytes.load() << "\n";
    }
    std::cout << "==============================================\n";
}

/**
 * @brief Main packet processing loop
 */
static void main_loop(LoadBalancer& lb, uint16_t port_id) {
    struct rte_mbuf* pkts_burst[MAX_PKT_BURST];
    
    LB_LOG_INFO("Entering main loop on lcore %u", rte_lcore_id());
    
    while (!force_quit) {
        // Receive packets
        uint16_t nb_rx = rte_eth_rx_burst(port_id, 0, pkts_burst, MAX_PKT_BURST);
        
        if (nb_rx == 0) {
            continue;
        }
        
        // Process packets
        uint16_t nb_tx = lb.process_packets(pkts_burst, nb_rx);
        
        // Transmit processed packets
        if (nb_tx > 0) {
            uint16_t sent = rte_eth_tx_burst(port_id, 0, pkts_burst, nb_tx);
            lb.get_stats().tx_packets += sent;
            
            // Free unsent packets
            for (uint16_t i = sent; i < nb_tx; i++) {
                rte_pktmbuf_free(pkts_burst[i]);
            }
        }
    }
}

/**
 * @brief Statistics display thread
 */
static void stats_thread(LoadBalancer& lb, int interval) {
    while (!force_quit) {
        std::this_thread::sleep_for(std::chrono::seconds(interval));
        if (!force_quit) {
            print_stats(lb);
        }
    }
}

int main(int argc, char* argv[]) {
    // Initialize EAL
    int ret = rte_eal_init(argc, argv);
    if (ret < 0) {
        rte_exit(EXIT_FAILURE, "Error with EAL initialization\n");
    }
    argc -= ret;
    argv += ret;
    
    // Set up signal handlers
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    // Parse application arguments
    LBConfig config;
    int stats_interval = 5;
    if (parse_args(argc, argv, config, stats_interval) < 0) {
        print_usage(argv[0]);
        rte_eal_cleanup();
        return 0;
    }
    
    // Check port availability
    uint16_t nb_ports = rte_eth_dev_count_avail();
    if (nb_ports == 0) {
        rte_exit(EXIT_FAILURE, "No Ethernet ports available\n");
    }
    
    if (config.port_id >= nb_ports) {
        rte_exit(EXIT_FAILURE, "Invalid port ID %u (available: 0-%u)\n", 
                 config.port_id, nb_ports - 1);
    }
    
    LB_LOG_INFO("DPDK Load Balancer starting...");
    LB_LOG_INFO("Number of available ports: %u", nb_ports);
    
    // Create mbuf pool
    struct rte_mempool* mbuf_pool = rte_pktmbuf_pool_create("MBUF_POOL",
        NUM_MBUFS, MBUF_CACHE_SIZE, 0, RTE_MBUF_DEFAULT_BUF_SIZE, rte_socket_id());
    
    if (mbuf_pool == nullptr) {
        rte_exit(EXIT_FAILURE, "Cannot create mbuf pool: %s\n", rte_strerror(rte_errno));
    }
    
    // Initialize port
    ret = port_init(config.port_id, mbuf_pool);
    if (ret != 0) {
        rte_exit(EXIT_FAILURE, "Cannot initialize port %u\n", config.port_id);
    }
    
    // Get port MAC address and use as VIP MAC if not configured
    if (rte_is_zero_ether_addr(&config.vip_mac)) {
        rte_eth_macaddr_get(config.port_id, &config.vip_mac);
    }
    
    // Load configuration
    std::vector<std::shared_ptr<BackendServer>> backends;
    
    if (!config.config_file.empty()) {
        ConfigLoader loader;
        if (!loader.load(config.config_file, config, backends)) {
            rte_exit(EXIT_FAILURE, "Failed to load configuration from %s\n", 
                     config.config_file.c_str());
        }
    } else {
        // Create default configuration
        LB_LOG_INFO("No config file specified, using defaults");
        if (config.vip_addr == 0) {
            config.vip_addr = string_to_ip("192.168.1.100");
        }
        if (config.vip_port == 0) {
            config.vip_port = htons(80);
        }
        
        // Add some default backends for testing
        auto backend1 = std::make_shared<BackendServer>();
        backend1->id = 0;
        backend1->ip_addr = string_to_ip("192.168.1.10");
        backend1->port = htons(80);
        backend1->weight = 1;
        backends.push_back(backend1);
        
        auto backend2 = std::make_shared<BackendServer>();
        backend2->id = 1;
        backend2->ip_addr = string_to_ip("192.168.1.11");
        backend2->port = htons(80);
        backend2->weight = 1;
        backends.push_back(backend2);
    }
    
    // Create and initialize load balancer
    LoadBalancer lb(config);
    g_lb = &lb;
    
    if (!lb.init()) {
        rte_exit(EXIT_FAILURE, "Failed to initialize load balancer\n");
    }
    
    // Add backends
    for (auto& backend : backends) {
        lb.add_backend(backend);
    }
    
    // Start load balancer
    lb.start();
    
    // Start statistics thread
    std::thread stats_thd(stats_thread, std::ref(lb), stats_interval);
    
    // Enter main processing loop
    main_loop(lb, config.port_id);
    
    // Cleanup
    LB_LOG_INFO("Shutting down...");
    
    lb.stop();
    
    if (stats_thd.joinable()) {
        stats_thd.join();
    }
    
    // Stop port
    ret = rte_eth_dev_stop(config.port_id);
    if (ret != 0) {
        LB_LOG_ERR("Error stopping port %u: %s", config.port_id, rte_strerror(-ret));
    }
    
    ret = rte_eth_dev_close(config.port_id);
    if (ret != 0) {
        LB_LOG_ERR("Error closing port %u: %s", config.port_id, rte_strerror(-ret));
    }
    
    rte_eal_cleanup();
    
    LB_LOG_INFO("Load balancer shutdown complete");
    return 0;
}
