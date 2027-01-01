#include "http_listener.h"

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/strand.hpp>
#include <boost/asio/use_awaitable.hpp>

#include "server/session/http_session.hpp"

namespace warp::server {

template <warp_session_transport Transport>
http_listener<Transport>::http_listener(boost::asio::io_context &ioc, transport_provider<Transport> transport_provider,
                                        std::vector<detail::route_definition> routes,
                                        const interceptor_chain<http::request> &req_interceptor_chain,
                                        const interceptor_chain<http::response> &resp_interceptor_chain,
                                        const std::string &address, const unsigned short port, log::logger logger)
    : ioc_(ioc), acceptor_(boost::asio::make_strand(ioc)), transport_provider_(std::move(transport_provider)),
      routes_(std::make_shared<const route_runtime_t>(std::move(routes))),
      req_interceptor_chain_(req_interceptor_chain), resp_interceptor_chain_(resp_interceptor_chain),
      logger_(std::move(logger)) {
	auto const addr = boost::asio::ip::make_address(address);
	auto const endpoint = boost::asio::ip::tcp::endpoint {addr, port};
	beast::error_code ec;

	acceptor_.open(endpoint.protocol(), ec);
	if (ec) {
		logger_.error("error in http_listener during open: {}", ec.message());
		throw std::runtime_error(ec.message());
	}

	acceptor_.set_option(boost::asio::socket_base::reuse_address(true), ec);
	if (ec) {
		logger_.error("error in http_listener during set_option{{reuse_address=true}}: {}", ec.message());
		throw std::runtime_error(ec.message());
	}

	acceptor_.bind(endpoint, ec);
	if (ec) {
		logger_.error("error in http_listener during bind: {}", ec.message());
		throw std::runtime_error(ec.message());
	}

	acceptor_.listen(boost::asio::socket_base::max_listen_connections, ec);
	if (ec) {
		logger_.error("error in http_listener during listen: {}", ec.message());
		throw std::runtime_error(ec.message());
	}
}

template <warp_session_transport Transport>
void http_listener<Transport>::run() {
	boost::asio::co_spawn(
	    acceptor_.get_executor(),
	    [self = this->shared_from_this()]() -> boost::asio::awaitable<void> { co_await self->accept_loop(); },
	    boost::asio::detached);
}

template <warp_session_transport Transport>
boost::asio::awaitable<void> http_listener<Transport>::accept_loop() {
	for (;;) {
		boost::beast::error_code ec;
		auto socket = co_await acceptor_.async_accept(boost::asio::make_strand(ioc_),
		                                              boost::asio::redirect_error(boost::asio::use_awaitable, ec));
		if (ec) {
			if (ec == boost::asio::error::operation_aborted)
				co_return;
			logger_.error("error in http_listener during accept_loop: {}", ec.message());
			continue;
		}

		std::make_shared<http_session<Transport>>(std::move(socket), transport_provider_.make_transport(), routes_,
		                                          req_interceptor_chain_, resp_interceptor_chain_, logger_)
		    ->start();
	}
}

template class http_listener<plain_session_transport>;
template class http_listener<tls_session_transport>;
} // namespace warp::server
