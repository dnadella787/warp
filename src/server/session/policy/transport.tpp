#pragma once

#include <chrono>

#include <boost/asio/dispatch.hpp>

namespace warp::server {

[[nodiscard]] inline bool ignore_tls_shutdown_error(const beast::error_code &ec) {
	return ec == boost::asio::error::eof || ec == boost::asio::error::operation_aborted ||
	       ec == boost::asio::error::not_connected || ec == ssl::error::stream_truncated;
}

template <typename Session>
void plain_session_transport::start(Session &session) {
	session.start_io();
}

template <typename Session>
void plain_session_transport::graceful_shutdown(Session &session) {
	abort(session.stream_);
}

inline bool plain_session_transport::should_treat_read_error_as_eof(const beast::error_code &) {
	return false;
}

template <typename Session>
void tls_session_transport::start(Session &session) {
	boost::asio::dispatch(session.stream_.get_executor(), [self = session.shared_from_this()]() {
		beast::get_lowest_layer(self->stream_).expires_after(std::chrono::seconds(30));
		self->stream_.async_handshake(ssl::stream_base::server, [self](beast::error_code ec) {
			if (ec) {
				self->fail_transport_start("TLS handshake", ec);
				return;
			}

			self->start_io();
		});
	});
}

template <typename Session>
void tls_session_transport::graceful_shutdown(Session &session) {
	// 5 sec timeout for peer close_notify.
	auto self = session.shared_from_this();
	beast::get_lowest_layer(self->stream_).expires_after(std::chrono::seconds(5));
	self->stream_.async_shutdown([self](beast::error_code ec) {
		if (ec && !ignore_tls_shutdown_error(ec)) {
			self->logger_.trace("error in session during shutdown: {}", ec.message());
		}
	});
}

inline bool tls_session_transport::should_treat_read_error_as_eof(const beast::error_code &ec) {
	return ec == ssl::error::stream_truncated;
}

} // namespace warp::server
