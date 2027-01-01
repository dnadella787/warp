//
// Created by Dhanush Nadella on 4/11/26.
//

#pragma once

#include <memory>
#include <string>
#include <vector>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/ip/tcp.hpp>

#include "base_listener.hpp"
#include "server/interceptors/interceptor_chain.h"
#include "server/router/route_runtime.hpp"
#include "server/session/policy/transport.h"
#include "server/session/policy/transport_provider.h"
#include "warp/logging/logger.hpp"

namespace warp::server {

template <warp_session_transport Transport>
class http_session;

template <warp_session_transport Transport>
class http_listener final : public base_listener, public std::enable_shared_from_this<http_listener<Transport>> {
public:
	using route_runtime_t = route_runtime<http_session<Transport>>;

	http_listener(boost::asio::io_context &ioc, transport_provider<Transport> transport_provider,
	              std::vector<detail::route_definition> routes,
	              const interceptor_chain<http::request> &req_interceptor_chain,
	              const interceptor_chain<http::response> &resp_interceptor_chain, const std::string &address,
	              unsigned short port, log::logger logger);

	void run() override;

private:
	boost::asio::awaitable<void> accept_loop();

	boost::asio::io_context &ioc_;
	boost::asio::ip::tcp::acceptor acceptor_;
	[[no_unique_address]] transport_provider<Transport> transport_provider_;
	std::shared_ptr<const route_runtime_t> routes_;
	const interceptor_chain<http::request> &req_interceptor_chain_;
	const interceptor_chain<http::response> &resp_interceptor_chain_;
	log::logger logger_;
};

} // namespace warp::server
