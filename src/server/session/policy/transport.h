#pragma once

#include <concepts>
#include <memory>
#include <utility>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/beast/core.hpp>

namespace warp::server {

namespace ssl = boost::asio::ssl;
namespace beast = boost::beast;
using tcp = boost::asio::ip::tcp;

template <typename Transport>
concept warp_session_transport =
    requires(const Transport &transport, tcp::socket &&socket, typename Transport::stream_type &stream) {
	    typename Transport::stream_type;
	    { transport.make_stream(std::move(socket)) } -> std::same_as<typename Transport::stream_type>;
	    { Transport::abort(stream) } -> std::same_as<void>;
    };

struct plain_session_transport {
	using stream_type = beast::tcp_stream;

	[[nodiscard]] stream_type make_stream(tcp::socket &&socket) const;
	template <typename Session>
	static void start(Session &session);
	template <typename Session>
	static void graceful_shutdown(Session &session);
	[[nodiscard]] static bool should_treat_read_error_as_eof(const beast::error_code &ec);
	static void abort(stream_type &stream);
};

struct tls_session_transport {
	using stream_type = ssl::stream<beast::tcp_stream>;

	explicit tls_session_transport(std::shared_ptr<ssl::context> ctx);

	[[nodiscard]] stream_type make_stream(tcp::socket &&socket) const;
	template <typename Session>
	static void start(Session &session);
	template <typename Session>
	static void graceful_shutdown(Session &session);
	[[nodiscard]] static bool should_treat_read_error_as_eof(const beast::error_code &ec);
	static void abort(stream_type &stream);

private:
	std::shared_ptr<ssl::context> ctx_;
};

} // namespace warp::server

#include "transport.tpp"
