# SPDX-License-Identifier: BSD-3-Clause
# Copyright(c) 2024 DPDK Load Balancer Project

cmake_minimum_required(VERSION 3.10)
project(dpdk_loadbalancer LANGUAGES CXX)

# C++17 required
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Compiler flags
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -march=native")
set(CMAKE_CXX_FLAGS_DEBUG "-g -O0 -DDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-O3")

# Find DPDK using pkg-config
find_package(PkgConfig REQUIRED)
pkg_check_modules(DPDK REQUIRED libdpdk)

# Add DPDK experimental API flag
add_definitions(-DALLOW_EXPERIMENTAL_API)

# Include directories
include_directories(
    ${CMAKE_SOURCE_DIR}/include
    ${DPDK_INCLUDE_DIRS}
)

# Source files
set(SOURCES
    src/main.cpp
    src/load_balancer.cpp
    src/connection_table.cpp
    src/health_check.cpp
    src/config.cpp
)

# Header files (for IDE integration)
set(HEADERS
    include/common.hpp
    include/load_balancer.hpp
    include/connection_table.hpp
    include/health_check.hpp
    include/config.hpp
)

# Create executable
add_executable(${PROJECT_NAME} ${SOURCES} ${HEADERS})

# Link libraries
target_link_libraries(${PROJECT_NAME}
    ${DPDK_LIBRARIES}
    pthread
)

# Link directories
target_link_directories(${PROJECT_NAME} PUBLIC
    ${DPDK_LIBRARY_DIRS}
)

# Compile options from DPDK
target_compile_options(${PROJECT_NAME} PUBLIC
    ${DPDK_CFLAGS_OTHER}
)

# Installation
install(TARGETS ${PROJECT_NAME} DESTINATION bin)
install(FILES config/lb.conf DESTINATION etc/dpdk_loadbalancer)

# Custom target to run the application
add_custom_target(run
    COMMAND sudo ${CMAKE_BINARY_DIR}/${PROJECT_NAME} -l 0-1 -n 4 -- -c ${CMAKE_SOURCE_DIR}/config/lb.conf
    DEPENDS ${PROJECT_NAME}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Running DPDK Load Balancer"
)

# Print configuration summary
message(STATUS "")
message(STATUS "DPDK Load Balancer Configuration:")
message(STATUS "  Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "  DPDK Include: ${DPDK_INCLUDE_DIRS}")
message(STATUS "  DPDK Libraries: ${DPDK_LIBRARIES}")
message(STATUS "")
