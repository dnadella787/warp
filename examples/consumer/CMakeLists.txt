cmake_minimum_required(VERSION 3.31)
project(warp_consumer LANGUAGES CXX)

find_package(warp CONFIG REQUIRED)

if (TARGET warp::warp_db_postgres)
    add_executable(postgres postgres.cpp)
    target_link_libraries(postgres PRIVATE warp::warp_db_postgres)
endif()

add_executable(consumer main.cpp)
set_target_properties(consumer PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(consumer PRIVATE warp::warp_http)

add_executable(users users.cpp)
target_link_libraries(users PRIVATE warp::warp_json)

add_executable(embedded_users embedded_main.cpp ../codegen/embedded_users.cpp)
target_include_directories(embedded_users PRIVATE ../codegen)
target_link_libraries(embedded_users PRIVATE warp::warp_json)

add_executable(embedded_server ../codegen/embedded_server.cpp ../codegen/embedded_users.cpp)
target_link_libraries(embedded_server PRIVATE warp::warp_http)

add_executable(generated_server ../codegen/users_resource_example.cpp)
warp_generate_stubs(
    TARGET generated_server
    SPEC ../codegen/users_api.yaml
    OUTPUT_DIR generated
    MODEL_HEADER users_types.hpp
    RESOURCE_HEADER users_resources.hpp)
target_link_libraries(generated_server PRIVATE warp::warp_http)

add_executable(orders ../codegen/orders_example.cpp)
warp_generate_stubs(
    TARGET orders
    SPEC ../codegen/orders_api.yaml
    OUTPUT_DIR generated
    MODEL_HEADER orders_types.hpp
    RESOURCE_HEADER orders_resources.hpp)
target_link_libraries(orders PRIVATE warp::warp_json)
