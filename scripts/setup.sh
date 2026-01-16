#!/bin/bash
# DPDK Load Balancer Setup Script
# This script helps set up the environment for running the DPDK load balancer

set -e

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

echo -e "${GREEN}========================================${NC}"
echo -e "${GREEN}  DPDK Load Balancer Setup Script${NC}"
echo -e "${GREEN}========================================${NC}"
echo ""

# Check if running as root
check_root() {
    if [[ $EUID -ne 0 ]]; then
        echo -e "${RED}This script must be run as root${NC}"
        exit 1
    fi
}

# Setup hugepages
setup_hugepages() {
    echo -e "${YELLOW}Setting up hugepages...${NC}"
    
    HUGEPAGES_SIZE=${1:-1024}
    
    echo $HUGEPAGES_SIZE > /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages
    
    if ! mount | grep -q hugetlbfs; then
        mkdir -p /dev/hugepages
        mount -t hugetlbfs nodev /dev/hugepages
    fi
    
    echo -e "${GREEN}Hugepages configured: $(cat /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages) x 2MB${NC}"
}

# Load DPDK drivers
load_drivers() {
    echo -e "${YELLOW}Loading DPDK drivers...${NC}"
    
    modprobe vfio-pci 2>/dev/null || true
    modprobe uio_pci_generic 2>/dev/null || true
    
    if lsmod | grep -q vfio_pci; then
        echo -e "${GREEN}vfio-pci driver loaded${NC}"
    elif lsmod | grep -q uio_pci_generic; then
        echo -e "${GREEN}uio_pci_generic driver loaded${NC}"
    else
        echo -e "${RED}Warning: No DPDK-compatible driver loaded${NC}"
    fi
}

# Show available NICs
show_nics() {
    echo -e "${YELLOW}Available network interfaces:${NC}"
    dpdk-devbind.py --status 2>/dev/null || {
        echo -e "${RED}dpdk-devbind.py not found. Make sure DPDK is installed.${NC}"
        echo "Falling back to lspci..."
        lspci | grep -i ethernet
    }
}

# Bind NIC to DPDK
bind_nic() {
    local pci_addr=$1
    local driver=${2:-vfio-pci}
    
    if [[ -z "$pci_addr" ]]; then
        echo -e "${RED}Usage: $0 bind <PCI_ADDRESS> [driver]${NC}"
        echo "Example: $0 bind 0000:03:00.0 vfio-pci"
        exit 1
    fi
    
    echo -e "${YELLOW}Binding $pci_addr to $driver...${NC}"
    dpdk-devbind.py --bind=$driver $pci_addr
    echo -e "${GREEN}Done${NC}"
}

# Unbind NIC from DPDK
unbind_nic() {
    local pci_addr=$1
    local driver=${2:-}
    
    if [[ -z "$pci_addr" ]]; then
        echo -e "${RED}Usage: $0 unbind <PCI_ADDRESS> [kernel_driver]${NC}"
        echo "Example: $0 unbind 0000:03:00.0 ixgbe"
        exit 1
    fi
    
    echo -e "${YELLOW}Unbinding $pci_addr...${NC}"
    if [[ -n "$driver" ]]; then
        dpdk-devbind.py --bind=$driver $pci_addr
    else
        dpdk-devbind.py --unbind $pci_addr
    fi
    echo -e "${GREEN}Done${NC}"
}

# Check DPDK installation
check_dpdk() {
    echo -e "${YELLOW}Checking DPDK installation...${NC}"
    
    if pkg-config --exists libdpdk; then
        DPDK_VERSION=$(pkg-config --modversion libdpdk)
        echo -e "${GREEN}DPDK version: $DPDK_VERSION${NC}"
    else
        echo -e "${RED}DPDK not found. Please install DPDK first.${NC}"
        exit 1
    fi
}

# Build the application
build_app() {
    echo -e "${YELLOW}Building the application...${NC}"
    
    if [[ -f "Makefile" ]]; then
        make clean
        make
        echo -e "${GREEN}Build complete${NC}"
    else
        echo -e "${RED}Makefile not found. Are you in the project directory?${NC}"
        exit 1
    fi
}

# Run the application
run_app() {
    local cores=${1:-"0-1"}
    local config=${2:-"config/lb.conf"}
    
    if [[ ! -f "build/dpdk_loadbalancer" ]]; then
        echo -e "${RED}Application not built. Run '$0 build' first.${NC}"
        exit 1
    fi
    
    echo -e "${YELLOW}Running DPDK Load Balancer...${NC}"
    echo "  Cores: $cores"
    echo "  Config: $config"
    
    ./build/dpdk_loadbalancer -l $cores -n 4 -- -c $config
}

# Show status
show_status() {
    echo -e "${YELLOW}System Status:${NC}"
    echo ""
    
    echo "Hugepages:"
    echo "  Total: $(cat /sys/kernel/mm/hugepages/hugepages-2048kB/nr_hugepages) x 2MB"
    echo "  Free:  $(cat /sys/kernel/mm/hugepages/hugepages-2048kB/free_hugepages) x 2MB"
    echo ""
    
    echo "Loaded DPDK drivers:"
    lsmod | grep -E "vfio|uio" || echo "  None"
    echo ""
    
    echo "Network devices:"
    show_nics
}

# Print usage
print_usage() {
    echo "Usage: $0 <command> [options]"
    echo ""
    echo "Commands:"
    echo "  setup [hugepages]  - Set up hugepages and load drivers"
    echo "  hugepages [num]    - Configure hugepages (default: 1024)"
    echo "  drivers            - Load DPDK drivers"
    echo "  nics               - Show available NICs"
    echo "  bind <pci> [drv]   - Bind NIC to DPDK driver"
    echo "  unbind <pci> [drv] - Unbind NIC from DPDK"
    echo "  check              - Check DPDK installation"
    echo "  build              - Build the application"
    echo "  run [cores] [cfg]  - Run the application"
    echo "  status             - Show system status"
    echo "  help               - Show this help"
    echo ""
    echo "Examples:"
    echo "  $0 setup 2048"
    echo "  $0 bind 0000:03:00.0 vfio-pci"
    echo "  $0 run 0-3 config/lb.conf"
}

# Main
case "${1:-help}" in
    setup)
        check_root
        load_drivers
        setup_hugepages "${2:-1024}"
        show_status
        ;;
    hugepages)
        check_root
        setup_hugepages "${2:-1024}"
        ;;
    drivers)
        check_root
        load_drivers
        ;;
    nics)
        show_nics
        ;;
    bind)
        check_root
        bind_nic "$2" "$3"
        ;;
    unbind)
        check_root
        unbind_nic "$2" "$3"
        ;;
    check)
        check_dpdk
        ;;
    build)
        check_dpdk
        build_app
        ;;
    run)
        check_root
        run_app "$2" "$3"
        ;;
    status)
        show_status
        ;;
    help|--help|-h)
        print_usage
        ;;
    *)
        echo -e "${RED}Unknown command: $1${NC}"
        print_usage
        exit 1
        ;;
esac
