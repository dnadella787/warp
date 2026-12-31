cmake_minimum_required(VERSION 3.31)
project(warp_consumer LANGUAGES CXX)

find_package(warp CONFIG REQUIRED)

add_executable(consumer main.cpp)
set_target_properties(consumer PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(consumer PRIVATE warp::warp_http)

add_executable(users users.cpp)
target_link_libraries(users PRIVATE warp::warp_json)
