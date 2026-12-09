cmake_minimum_required(VERSION 3.20)
project(homelab_control LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/build/bin")

add_executable(homelab-server src/server.cpp third_party/sqlite3.c)
target_include_directories(homelab-server PRIVATE third_party)
target_link_libraries(homelab-server PRIVATE ws2_32)

add_executable(homelab-manager src/manager.cpp)