# SPDX-License-Identifier: BSD-3-Clause
# Copyright(c) 2024 DPDK Load Balancer Project

# DPDK Load Balancer Makefile

# Binary name
APP = dpdk_loadbalancer

# Source files
SRCS-y := src/main.cpp src/load_balancer.cpp src/connection_table.cpp \
          src/health_check.cpp src/config.cpp

# Build directory
BUILD_DIR = build

# Include directories
INCLUDES = -I./include

# Use pkg-config to get DPDK flags
PKGCONF ?= pkg-config

# Check if DPDK is installed
ifneq ($(shell $(PKGCONF) --exists libdpdk && echo 0),0)
$(error "DPDK not found. Please install DPDK or set PKG_CONFIG_PATH")
endif

# Get DPDK compilation and linking flags
DPDK_CFLAGS := $(shell $(PKGCONF) --cflags libdpdk)
DPDK_LDFLAGS := $(shell $(PKGCONF) --libs libdpdk)

# Compiler settings
CXX = g++
CXXFLAGS = -std=c++17 -O3 -Wall -Wextra -march=native
CXXFLAGS += $(DPDK_CFLAGS) $(INCLUDES)
CXXFLAGS += -DALLOW_EXPERIMENTAL_API

# Debug build flags
ifeq ($(DEBUG),1)
CXXFLAGS += -g -O0 -DDEBUG
endif

# Linker flags
LDFLAGS = $(DPDK_LDFLAGS)
LDFLAGS += -lpthread

# Object files
OBJS = $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(SRCS-y))

# Default target
all: $(BUILD_DIR)/$(APP)

# Create build directories
$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)/src

# Compile source files
$(BUILD_DIR)/%.o: %.cpp | $(BUILD_DIR)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Link the application
$(BUILD_DIR)/$(APP): $(OBJS)
	$(CXX) $(OBJS) -o $@ $(LDFLAGS)
	@echo "Build complete: $@"

# Clean build files
clean:
	rm -rf $(BUILD_DIR)

# Install (optional)
install: $(BUILD_DIR)/$(APP)
	install -m 755 $(BUILD_DIR)/$(APP) /usr/local/bin/

# Uninstall
uninstall:
	rm -f /usr/local/bin/$(APP)

# Run with default options (requires hugepages and root)
run: $(BUILD_DIR)/$(APP)
	sudo $(BUILD_DIR)/$(APP) -l 0-1 -n 4 -- -c config/lb.conf

# Run with debug output
run-debug: $(BUILD_DIR)/$(APP)
	sudo $(BUILD_DIR)/$(APP) -l 0-1 -n 4 --log-level=lib.eal:debug -- -c config/lb.conf

# Show DPDK configuration
show-config:
	@echo "DPDK CFLAGS: $(DPDK_CFLAGS)"
	@echo "DPDK LDFLAGS: $(DPDK_LDFLAGS)"
	@echo "CXX: $(CXX)"
	@echo "CXXFLAGS: $(CXXFLAGS)"

# Help target
help:
	@echo "DPDK Load Balancer Build System"
	@echo ""
	@echo "Targets:"
	@echo "  all          - Build the application (default)"
	@echo "  clean        - Remove build files"
	@echo "  install      - Install to /usr/local/bin"
	@echo "  uninstall    - Remove from /usr/local/bin"
	@echo "  run          - Run with default options"
	@echo "  run-debug    - Run with debug output"
	@echo "  show-config  - Show build configuration"
	@echo "  help         - Show this help message"
	@echo ""
	@echo "Variables:"
	@echo "  DEBUG=1      - Enable debug build"
	@echo ""
	@echo "Example:"
	@echo "  make DEBUG=1     - Build with debug symbols"
	@echo "  make run         - Build and run the application"

.PHONY: all clean install uninstall run run-debug show-config help
