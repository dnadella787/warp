//
// Created by Dhanush Nadella on 4/29/26.
//

#pragma once
#include <concepts>

#include "warp/warp.hpp"
#include "warp/http/request.hpp"
#include "warp/http/response.hpp"

namespace warp::server {

class server_builder;
/**
 * @brief Trait to identify synchronous route handlers.
 * The read loop invokes these handlers inline. They may borrow the request
 * for the duration of the call or accept it by value.
 */
template <typename H>
inline constexpr bool is_movable_sync_route_handler = requires(std::decay_t<H> &fn, request req) {
	{ std::invoke(fn, std::move(req)) } -> std::convertible_to<response>;
};

template <typename H>
inline constexpr bool is_lvalue_sync_route_handler = requires(std::decay_t<H> &fn, request &req) {
	{ std::invoke(fn, req) } -> std::convertible_to<response>;
};

template <typename H>
inline constexpr bool is_sync_route_handler = is_movable_sync_route_handler<H> || is_lvalue_sync_route_handler<H>;

/**
 * @brief Trait to identify asynchronous route handlers. It requires that the
 * decayed handler function can be invoked using a warp::request to return
 * warp::awaitable<response>
 *
 * The session owns the request across suspension so the read loop can continue.
 */
template <typename H>
inline constexpr bool is_async_route_handler = requires(std::decay_t<H> &fn, request req) {
	{ std::invoke(fn, std::move(req)) } -> std::same_as<awaitable<response>>;
};

/**
 * @brief compile time requirement for request handlers
 */
template <typename H>
concept route_handler = is_async_route_handler<H> || is_sync_route_handler<H>;

/**
 * resource class is registerable with the server if the resource class has a
 * way to register itself with the builder. The class must be an L value.
 */
template <typename T>
concept resource_registrable = std::is_lvalue_reference_v<T> &&
                               requires(T resource, server_builder &builder) { resource.register_routes(builder); };

} // namespace warp::server
