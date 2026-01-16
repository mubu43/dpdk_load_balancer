# DPDK Load Balancer

A high-performance Layer 4 (L4) load balancer built with DPDK (Data Plane Development Kit) in C++. This load balancer provides wire-speed packet processing capabilities by leveraging DPDK's kernel bypass technology.

## Table of Contents

- [Features](#features)
- [Architecture](#architecture)
- [Components](#components)
- [Prerequisites](#prerequisites)
- [Building](#building)
- [Configuration](#configuration)
- [Running](#running)
- [Load Balancing Algorithms](#load-balancing-algorithms)
- [Health Checking](#health-checking)
- [Connection Tracking](#connection-tracking)
- [Performance Tuning](#performance-tuning)
- [Troubleshooting](#troubleshooting)
- [API Reference](#api-reference)

## Features

- **High Performance**: Uses DPDK for kernel bypass, achieving millions of packets per second
- **L4 Load Balancing**: Operates at the transport layer (TCP/UDP)
- **Multiple Algorithms**: Round-robin, 5-tuple hash, weighted round-robin, least connections
- **Connection Tracking**: Maintains flow-to-server mapping for session persistence
- **Health Checking**: Automatic TCP health checks for backend servers
- **Configuration File**: Easy-to-use configuration file format
- **Statistics**: Real-time statistics display
- **Graceful Shutdown**: Proper cleanup on SIGINT/SIGTERM

## Architecture

```
┌─────────────────────────────────────────────────────────────────────┐
│                        DPDK Load Balancer                            │
├─────────────────────────────────────────────────────────────────────┤
│                                                                      │
│  ┌─────────────┐    ┌──────────────────┐    ┌─────────────────────┐ │
│  │   Client    │───▶│  Virtual IP (VIP)│───▶│   Load Balancer     │ │
│  │  Request    │    │  192.168.1.100   │    │   Core Engine       │ │
│  └─────────────┘    └──────────────────┘    └──────────┬──────────┘ │
│                                                         │            │
│                              ┌──────────────────────────┼───────────┤
│                              │                          │           │
│                              ▼                          ▼           │
│                    ┌──────────────────┐      ┌──────────────────┐   │
│                    │ Connection Table │      │  Load Balancing  │   │
│                    │ (Flow Tracking)  │      │   Algorithm      │   │
│                    └──────────────────┘      └──────────────────┘   │
│                                                         │           │
│  ┌───────────────────────────────────────────────────────┘          │
│  │                                                                   │
│  ▼                                                                   │
│  ┌─────────────────────────────────────────────────────────────────┐│
│  │                      Backend Servers                             ││
│  │  ┌─────────┐    ┌─────────┐    ┌─────────┐    ┌─────────┐      ││
│  │  │Server 1 │    │Server 2 │    │Server 3 │    │Server N │      ││
│  │  │  :80    │    │  :80    │    │  :80    │    │  :80    │      ││
│  │  └────┬────┘    └────┬────┘    └────┬────┘    └────┬────┘      ││
│  │       │              │              │              │            ││
│  │       └──────────────┴──────────────┴──────────────┘            ││
│  │                          │                                       ││
│  │                    Health Checker                                ││
│  │                  (TCP Connect Probes)                            ││
│  └─────────────────────────────────────────────────────────────────┘│
└─────────────────────────────────────────────────────────────────────┘
```

### Data Flow

1. **Packet Reception**: DPDK receives packets directly from the NIC using poll-mode drivers
2. **Packet Parsing**: Extract L2/L3/L4 headers to identify the flow (5-tuple)
3. **Connection Lookup**: Check if the flow has an existing connection
4. **Backend Selection**: For new connections, select a backend using the configured algorithm
5. **Packet Modification**: Update destination MAC/IP/Port for the selected backend
6. **Packet Transmission**: Send the modified packet out through DPDK

### Thread Model

```
┌─────────────────────────────────────────────────────────────────┐
│                         Main Thread                              │
│  ┌───────────────────────────────────────────────────────────┐  │
│  │                   Packet Processing Loop                   │  │
│  │  1. RX Burst (receive packets)                            │  │
│  │  2. Process packets (load balance)                        │  │
│  │  3. TX Burst (send packets)                               │  │
│  └───────────────────────────────────────────────────────────┘  │
├─────────────────────────────────────────────────────────────────┤
│                     Background Threads                           │
│  ┌─────────────────────┐  ┌─────────────────────────────────┐   │
│  │   Health Checker    │  │     Maintenance Thread          │   │
│  │ - TCP connect probes│  │ - Connection timeout cleanup    │   │
│  │ - Update status     │  │ - Statistics aggregation        │   │
│  └─────────────────────┘  └─────────────────────────────────┘   │
│                                                                  │
│  ┌─────────────────────┐                                         │
│  │   Statistics Thread │                                         │
│  │ - Periodic display  │                                         │
│  └─────────────────────┘                                         │
└─────────────────────────────────────────────────────────────────┘
```

## Components

### 1. Load Balancer Core (`load_balancer.hpp/cpp`)

The main load balancing engine that:
- Processes incoming packets
- Manages backend server pool
- Implements load balancing algorithms
- Coordinates other components

### 2. Connection Table (`connection_table.hpp/cpp`)

High-performance flow tracking using DPDK's hash library:
- Stores 5-tuple to backend mappings
- Supports up to 1 million concurrent connections
- Automatic timeout and cleanup
- Thread-safe operations

### 3. Health Checker (`health_check.hpp/cpp`)

Backend health monitoring:
- TCP connect probes
- Configurable check interval and timeout
- Automatic failover when backends become unhealthy
- Recovery detection

### 4. Configuration Loader (`config.hpp/cpp`)

Configuration file parser:
- Simple key-value format
- Support for multiple backends
- Algorithm selection
- Health check settings

## Prerequisites

### System Requirements

- Linux operating system (tested on Ubuntu 20.04+)
- DPDK 21.11 or later
- GCC 7+ or Clang 6+ with C++17 support
- At least 2GB of hugepages memory
- DPDK-compatible NIC (Intel, Mellanox, etc.)

### Installing DPDK

#### Option 1: Package Manager (Ubuntu/Debian)

```bash
sudo apt-get update
sudo apt-get install dpdk dpdk-dev libdpdk-dev
```

#### Option 2: Build from Source

```bash
# Download DPDK
wget https://fast.dpdk.org/rel/dpdk-23.11.tar.xz
tar xf dpdk-23.11.tar.xz
cd dpdk-23.11

# Build and install
meson build
cd build
ninja
sudo ninja install
sudo ldconfig
```

### Setting Up Hugepages

```bash
# Allocate hugepages (2MB pages)
echo 1024 | sudo tee /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages

# Mount hugetlbfs (if not already mounted)
sudo mkdir -p /dev/hugepages
sudo mount -t hugetlbfs nodev /dev/hugepages

# Make persistent across reboots (add to /etc/fstab)
echo "nodev /dev/hugepages hugetlbfs defaults 0 0" | sudo tee -a /etc/fstab
```

### Binding NIC to DPDK

```bash
# Load DPDK driver
sudo modprobe vfio-pci

# Find your NIC's PCI address
dpdk-devbind.py --status

# Unbind from kernel driver and bind to DPDK
sudo dpdk-devbind.py --bind=vfio-pci 0000:03:00.0
```

## Building

### Using Make

```bash
# Build release version
make

# Build debug version
make DEBUG=1

# Clean build files
make clean

# Show build configuration
make show-config
```

### Using CMake

```bash
# Create build directory
mkdir build && cd build

# Configure
cmake ..

# For debug build
cmake -DCMAKE_BUILD_TYPE=Debug ..

# Build
make

# Install (optional)
sudo make install
```

## Configuration

Create a configuration file (e.g., `config/lb.conf`):

```ini
# Virtual IP configuration
vip_address = 192.168.1.100
vip_port = 80
vip_mac = 00:00:00:00:00:01

# DPDK port ID
port_id = 0

# Load balancing algorithm
# Options: round_robin, hash, weighted_round_robin, least_connections
algorithm = round_robin

# Enable health checks
enable_health_checks = true

# Backend servers
# Format: ip:port:mac:weight
backend = 192.168.1.10:80:00:11:22:33:44:01:1
backend = 192.168.1.11:80:00:11:22:33:44:02:1
backend = 192.168.1.12:80:00:11:22:33:44:03:2
```

### Configuration Options

| Option | Description | Default |
|--------|-------------|---------|
| `vip_address` | Virtual IP that clients connect to | Required |
| `vip_port` | Virtual port number | Required |
| `vip_mac` | MAC address for the VIP | Port MAC |
| `port_id` | DPDK port ID | 0 |
| `algorithm` | Load balancing algorithm | round_robin |
| `enable_health_checks` | Enable/disable health checks | true |
| `backend` | Backend server definition | Required |

## Running

### Basic Usage

```bash
# Run with configuration file
sudo ./build/dpdk_loadbalancer -l 0-1 -n 4 -- -c config/lb.conf

# Run with command line options
sudo ./build/dpdk_loadbalancer -l 0-1 -n 4 -- \
    -v 192.168.1.100 \
    -P 80 \
    -a round_robin
```

### Command Line Options

**EAL Options (before --):**
- `-l <cores>`: CPU cores to use (e.g., `-l 0-3`)
- `-n <channels>`: Memory channels (usually 4)
- `-a <PCI>`: Whitelist a PCI device

**Application Options (after --):**
- `-c, --config FILE`: Configuration file path
- `-p, --port PORT`: DPDK port ID
- `-a, --algorithm ALG`: Load balancing algorithm
- `-v, --vip IP`: Virtual IP address
- `-P, --vip-port PORT`: Virtual port
- `-d, --disable-health`: Disable health checks
- `-s, --stats-interval SEC`: Statistics display interval
- `-h, --help`: Show help message

### Example Output

```
DPDK Load Balancer starting...
Number of available ports: 1
Port 0 initialized, MAC: 00:1b:21:xx:xx:xx
VIP address: 192.168.1.100
VIP port: 80
Algorithm: Round Robin
Connection table initialized: max_entries=1000000, timeout=300 sec
Health checker started (interval=5000ms, timeout=2000ms)
Added backend 0: 192.168.1.10:80 (weight=1)
Added backend 1: 192.168.1.11:80 (weight=1)
Load balancer started with 2 backends
Entering main loop on lcore 0

========== Load Balancer Statistics ==========
RX Packets:              1523456
TX Packets:              1523400
RX Bytes:                2134567890
TX Bytes:                2134489000
Dropped Packets:         56
Active Connections:      4532
New Connections:         8934
Closed Connections:      4402
Health Checks Sent:      24
Health Checks Failed:    0

---------- Backend Servers ----------
ID   Address             Status    Active Conn    Total Conn     Total Bytes
0    192.168.1.10:80     HEALTHY   2345           4500           1067234567
1    192.168.1.11:80     HEALTHY   2187           4434           1067254323
==============================================
```

## Load Balancing Algorithms

### 1. Round Robin (`round_robin`)

Distributes connections evenly across all healthy backends in order.

```
Connection 1 → Backend 0
Connection 2 → Backend 1
Connection 3 → Backend 2
Connection 4 → Backend 0
...
```

**Best for:** Backends with similar capacity

### 2. 5-Tuple Hash (`hash`)

Uses a hash of the source IP, destination IP, source port, destination port, and protocol to select a backend.

```
Hash(src_ip, dst_ip, src_port, dst_port, protocol) % num_backends
```

**Best for:** Stateless applications where session persistence isn't needed

### 3. Weighted Round Robin (`weighted_round_robin`)

Like round robin, but backends with higher weights receive more connections.

```
Backend 0 (weight=1) → 25% of connections
Backend 1 (weight=2) → 50% of connections
Backend 2 (weight=1) → 25% of connections
```

**Best for:** Backends with different capacities

### 4. Least Connections (`least_connections`)

Directs new connections to the backend with the fewest active connections.

**Best for:** Long-lived connections with varying durations

## Health Checking

The health checker monitors backend servers using TCP connect probes:

1. **Probe Interval**: Every 5 seconds (configurable)
2. **Timeout**: 2 seconds per probe (configurable)
3. **Failure Threshold**: 3 consecutive failures marks backend unhealthy
4. **Recovery**: Backend marked healthy after successful probe

### Health Check States

```
HEALTHY → 3 failures → UNHEALTHY → 1 success → HEALTHY
```

When a backend becomes unhealthy:
- Existing connections are maintained (until timeout)
- New connections are not sent to the unhealthy backend
- Statistics continue to be tracked

## Connection Tracking

The connection table maintains a mapping from 5-tuple flows to backend servers:

### Flow Key (5-Tuple)
```cpp
struct FlowKey {
    uint32_t src_ip;      // Source IP address
    uint32_t dst_ip;      // Destination IP address
    uint16_t src_port;    // Source port
    uint16_t dst_port;    // Destination port
    uint8_t  protocol;    // Protocol (TCP=6, UDP=17)
};
```

### Connection Entry
```cpp
struct ConnectionEntry {
    FlowKey  flow;         // The 5-tuple
    uint32_t backend_id;   // Assigned backend
    uint64_t last_seen;    // Last packet timestamp
    uint64_t packet_count; // Packets in this flow
    uint64_t byte_count;   // Bytes in this flow
    bool     active;       // Connection is active
};
```

### Timeout Behavior

- Default timeout: 5 minutes
- Connections are cleaned up by the maintenance thread
- When a connection times out, the backend's active connection count is decremented

## Performance Tuning

### CPU Affinity

Bind the load balancer to specific CPU cores:

```bash
# Use cores 0 and 1
sudo ./build/dpdk_loadbalancer -l 0,1 -n 4 -- -c config/lb.conf

# Use cores 0-3
sudo ./build/dpdk_loadbalancer -l 0-3 -n 4 -- -c config/lb.conf
```

### Hugepages

Increase hugepage allocation for higher throughput:

```bash
# 4GB of hugepages
echo 2048 | sudo tee /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages
```

### NIC Tuning

```bash
# Increase ring buffer sizes
ethtool -G eth0 rx 4096 tx 4096

# Enable hardware offloading before binding to DPDK
ethtool -K eth0 rx on tx on gso on gro on
```

### Build Optimizations

```bash
# Build with aggressive optimizations
CXXFLAGS="-O3 -march=native -flto" make

# Profile-guided optimization (if supported)
make CXXFLAGS="-fprofile-generate"
# Run with representative workload
make CXXFLAGS="-fprofile-use"
```

## Troubleshooting

### Common Issues

#### 1. "No Ethernet ports available"

**Cause:** NIC not bound to DPDK driver

**Solution:**
```bash
sudo modprobe vfio-pci
sudo dpdk-devbind.py --bind=vfio-pci <PCI_ADDRESS>
```

#### 2. "Cannot create mbuf pool"

**Cause:** Insufficient hugepages

**Solution:**
```bash
echo 1024 | sudo tee /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages
```

#### 3. "Failed to initialize connection table"

**Cause:** Memory allocation failure

**Solution:** Allocate more hugepages or reduce `MAX_CONNECTIONS`

#### 4. All backends showing UNHEALTHY

**Cause:** Backends not reachable or not listening

**Solution:**
- Check backend server status: `nc -zv <backend_ip> <port>`
- Verify network connectivity
- Check firewall rules

### Debug Mode

Run with debug logging:

```bash
sudo ./build/dpdk_loadbalancer -l 0-1 -n 4 \
    --log-level=lib.eal:debug \
    --log-level=pmd:debug \
    -- -c config/lb.conf
```

Build with debug symbols:

```bash
make DEBUG=1
```

## API Reference

### LoadBalancer Class

```cpp
class LoadBalancer {
public:
    // Initialize the load balancer
    bool init();
    
    // Add/remove backend servers
    bool add_backend(std::shared_ptr<BackendServer> server);
    bool remove_backend(uint32_t backend_id);
    
    // Start/stop the load balancer
    void start();
    void stop();
    
    // Process packets (called from main loop)
    uint16_t process_packets(struct rte_mbuf** pkts, uint16_t nb_pkts);
    
    // Get statistics
    const LBStats& get_stats() const;
};
```

### Configuration Structures

```cpp
struct LBConfig {
    uint32_t vip_addr;              // Virtual IP
    uint16_t vip_port;              // Virtual port
    struct rte_ether_addr vip_mac;  // VIP MAC address
    LBAlgorithm algorithm;          // LB algorithm
    uint16_t port_id;               // DPDK port
    bool enable_health_checks;      // Health checking
};

struct BackendServer {
    uint32_t id;                    // Server ID
    uint32_t ip_addr;               // IP address
    uint16_t port;                  // Port number
    struct rte_ether_addr mac_addr; // MAC address
    uint32_t weight;                // Weight for WRR
    std::atomic<bool> healthy;      // Health status
    std::atomic<uint32_t> active_connections;
    std::atomic<uint64_t> total_connections;
    std::atomic<uint64_t> total_bytes;
};
```

## License

This project is licensed under the BSD-3-Clause License.

## Contributing

Contributions are welcome! Please submit pull requests or open issues for:
- Bug fixes
- New features
- Documentation improvements
- Performance optimizations

## Acknowledgments

- [DPDK Project](https://www.dpdk.org/) for the high-performance packet processing framework
- The open-source community for inspiration and best practices
