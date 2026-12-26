cmake_minimum_required(VERSION 3.22.1)
project("nyalip3d_core")

add_library(nyalip3d_core SHARED native_bridge.cpp)

target_link_libraries(nyalip3d_core
    log
)
