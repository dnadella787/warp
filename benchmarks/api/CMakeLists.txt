cmake_minimum_required(VERSION 3.31)
project(api_parity LANGUAGES CXX)
find_package(warp CONFIG REQUIRED)

add_executable(dispatch dispatch.cpp)
target_include_directories(dispatch PRIVATE ../../examples/codegen)
target_link_libraries(dispatch PRIVATE warp::warp_http)
