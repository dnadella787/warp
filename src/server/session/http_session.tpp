#include "http_session.hpp"
#include "policy/request_header.hpp"

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/http.hpp>

namespace warp::server {

template <warp_session_transport Transport>
http_session<Transport>::http_session(boost::asio::ip::tcp::socket &&socket, Transport transport,
                                      std::shared_ptr<const route_runtime_t> routes,
                                      const interceptor_chain<request> &req_chain,
                                      const interceptor_chain<response> &resp_chain, log::logger logger)
    : transport_(std::move(transport)), stream_(transport_.make_stream(std::move(socket))), routes_(std::move(routes)),
      req_interceptor_chain_(req_chain), resp_interceptor_chain_(resp_chain), logger_(std::move(logger)),
      read_signal_(stream_.get_executor()), write_signal_(stream_.get_executor()) {
}

template <warp_session_transport Transport>
void http_session<Transport>::start() {
	Transport::start(*this);
}

template <warp_session_transport Transport>
void http_session<Transport>::start_io() {
	boost::asio::co_spawn(
	    stream_.get_executor(),
	    [self = this->shared_from_this()]() -> boost::asio::awaitable<void> { co_await self->read_loop(); },
	    boost::asio::detached);
	boost::asio::co_spawn(
	    stream_.get_executor(),
	    [self = this->shared_from_this()]() -> boost::asio::awaitable<void> { co_await self->write_loop(); },
	    boost::asio::detached);
}

template <warp_session_transport Transport>
void http_session<Transport>::fail_transport_start(std::string_view stage, boost::beast::error_code ec) {
	logger_.error("error in http_session during {}: {}", stage, ec.message());
	abort_transport();
}

template <warp_session_transport Transport>
boost::asio::awaitable<void> http_session<Transport>::read_loop() {
	for (;;) {
		while (!shutdown_started_ && !stop_reading_ && outstanding_requests_ >= pipeline_limit_)
			co_await wait_for_read_ready(std::chrono::steady_clock::time_point::max());

		if (shutdown_started_ || stop_reading_) {
			if (stop_reading_ && outstanding_requests_ == 0)
				graceful_shutdown();
			co_return;
		}

		// The read coroutine owns the parser across both reads and any interim write.
		beast::http::request_parser<beast::http::string_body> parser;
		parser.body_limit(10000);
		read_deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(30);
		beast::get_lowest_layer(stream_).expires_at(read_deadline_);

		beast::error_code ec;
		co_await beast::http::async_read_header(stream_, buffer_, parser,
		                                        boost::asio::redirect_error(boost::asio::use_awaitable, ec));

		auto action = header_action::finish_read;
		if (!ec && !shutdown_started_ && !stop_reading_)
			action = inspect_header(parser, buffer_, ec);
		if (action == header_action::send_continue) {
			pending_responses_.emplace(next_request_sequence_, continue_response());
			notify_write_loop();
			// Earlier final writes also wake the reader. Wait for our own interim write.
			while (!shutdown_started_ && !stop_reading_ && pending_responses_.contains(next_request_sequence_))
				co_await wait_for_read_ready(read_deadline_);
			if (!shutdown_started_ && !stop_reading_)
				action = header_action::read_body;
		}
		if (action == header_action::read_body) {
			beast::get_lowest_layer(stream_).expires_at(read_deadline_);
			co_await beast::http::async_read(stream_, buffer_, parser,
			                                 boost::asio::redirect_error(boost::asio::use_awaitable, ec));
		}

		// An earlier handler may have committed a close while this read was in flight.
		if (shutdown_started_ || stop_reading_)
			co_return;

		if (ec || action == header_action::expectation_failed) {
			stop_reading_ = true;
			const auto version = parser.get().version();
			if (ec == beast::http::error::end_of_stream || ec == beast::http::error::partial_message ||
			    Transport::should_treat_read_error_as_eof(ec)) {
				if (outstanding_requests_ == 0)
					graceful_shutdown();
			} else if (auto error = action == header_action::expectation_failed
			                            ? request_error_response(beast::http::status::expectation_failed, version)
			                            : request_error_response(ec, version)) {
				// Reserve a write slot without creating an application request context.
				pending_responses_.emplace(next_request_sequence_++, std::move(*error));
				++outstanding_requests_;
				notify_write_loop();
			} else {
				logger_.error("error in http_session during read_loop: {}", ec.message());
				abort_transport();
			}
			co_return;
		}

		http::request req {parser.release()};
		const auto sequence = next_request_sequence_++;
		request_ctxs_.emplace(
		    sequence,
		    request_context {.sequence = sequence, .version = req.version(), .client_keep_alive = req.keep_alive()});
		++outstanding_requests_;

		close_policy_.on_request_accepted(sequence, req.keep_alive());
		if (!close_policy_.accepting_requests())
			stop_reading_ = true;

		if (const auto match = routes_->find(req)) {
			routes_->dispatch(match->id, *this, sequence, std::move(req));
		} else {
			if (req.target_error().has_value())
				complete_request(sequence, http::response::bad_request(req.target_error().value().message));
			else
				complete_request(sequence, http::response::not_found());
		}
	}
}

template <warp_session_transport Transport>
boost::asio::awaitable<void> http_session<Transport>::write_loop() {
	for (;;) {
		std::map<std::size_t, pending_write>::iterator it;
		while (!shutdown_started_) {
			it = pending_responses_.find(next_write_sequence_);
			if (it != pending_responses_.end())
				break;
			if (stop_reading_ && outstanding_requests_ == 0) {
				graceful_shutdown();
				co_return;
			}
			co_await wait_for_write_ready();
		}

		if (shutdown_started_)
			co_return;

		if (it->second.interim)
			beast::get_lowest_layer(stream_).expires_at(read_deadline_);
		else
			beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(30));
		beast::error_code ec;
		co_await beast::http::async_write(stream_, it->second.response,
		                                  boost::asio::redirect_error(boost::asio::use_awaitable, ec));
		if (ec) {
			logger_.error("error in http_session during write_loop: {}", ec.message());
			abort_transport();
			co_return;
		}

		const bool interim = it->second.interim;
		const bool close_after_write = it->second.close_after_write;
		pending_responses_.erase(it);
		if (interim) {
			notify_read_loop();
			continue;
		}
		finish_request(next_write_sequence_++);
		if (close_after_write) {
			graceful_shutdown();
			co_return;
		}

		if (stop_reading_ && outstanding_requests_ == 0) {
			graceful_shutdown();
			co_return;
		}

		notify_read_loop();
	}
}

template <warp_session_transport Transport>
boost::asio::awaitable<void>
http_session<Transport>::wait_for_read_ready(std::chrono::steady_clock::time_point deadline) {
	read_signal_.expires_at(deadline);
	beast::error_code ec;
	co_await read_signal_.async_wait(boost::asio::redirect_error(boost::asio::use_awaitable, ec));
	// A normal wakeup cancels the timer. Expiry while waiting for 100 ends the read.
	if (ec != boost::asio::error::operation_aborted)
		abort_transport();
}

template <warp_session_transport Transport>
void http_session<Transport>::notify_read_loop() {
	read_signal_.cancel();
}

template <warp_session_transport Transport>
boost::asio::awaitable<void> http_session<Transport>::wait_for_write_ready() {
	write_signal_.expires_at(boost::asio::steady_timer::time_point::max());
	beast::error_code ec;
	co_await write_signal_.async_wait(boost::asio::redirect_error(boost::asio::use_awaitable, ec));
}

template <warp_session_transport Transport>
void http_session<Transport>::notify_write_loop() {
	write_signal_.cancel();
}

template <warp_session_transport Transport>
void http_session<Transport>::dispatch_sync_handler(std::size_t sequence, const http::sync_handler &handler,
                                                    http::request req) {
	response resp;
	try {
		if (auto intercepted = req_interceptor_chain_.run(req); intercepted.has_value()) {
			resp = std::move(*intercepted);
		} else {
			resp = handler(std::move(req));
		}
	} catch (...) {
		resp = response::server_error();
	}

	complete_request(sequence, std::move(resp));
}

template <warp_session_transport Transport>
void http_session<Transport>::dispatch_async_handler(std::size_t sequence, const http::async_handler &handler,
                                                     http::request req) {
	boost::asio::co_spawn(stream_.get_executor(),
	                      run_async_handler(this->shared_from_this(), sequence, handler, std::move(req)),
	                      boost::asio::detached);
}

template <warp_session_transport Transport>
boost::asio::awaitable<void>
http_session<Transport>::run_async_handler(std::shared_ptr<http_session> self, std::size_t sequence,
                                           const http::async_handler &handler, http::request req) {
	response resp;
	try {
		if (auto intercepted = self->req_interceptor_chain_.run(req); intercepted.has_value()) {
			resp = std::move(*intercepted);
		} else {
			resp = co_await handler(std::move(req));
		}
	} catch (...) {
		resp = response::server_error();
	}

	self->complete_request(sequence, std::move(resp));
}

template <warp_session_transport Transport>
void http_session<Transport>::complete_request(std::size_t sequence, http::response response) {
	if (shutdown_started_)
		return;

	auto ctx_it = request_ctxs_.find(sequence);
	if (ctx_it == request_ctxs_.end())
		return logger_.error("error in http_session during on_handler_complete{{req_ctx.find}}: {}",
		                     "context could not be found in session map on completion");

	if (!close_policy_.should_drop_response(ctx_it->second)) {
		try {
			resp_interceptor_chain_.run(response);
		} catch (...) {
			response = http::response::server_error();
		}
	}

	const auto [drop_response, close_after_write] = close_policy_.on_response_ready(ctx_it->second, response);
	if (!close_policy_.accepting_requests())
		stop_reading_ = true;

	if (drop_response) {
		finish_request(sequence);
		if (outstanding_requests_ == 0 && stop_reading_)
			graceful_shutdown();
		return;
	}

	response.prepare_payload();
	pending_responses_.emplace(sequence,
	                           pending_write {.response = std::move(response), .close_after_write = close_after_write});
	notify_write_loop();
}

template <warp_session_transport Transport>
void http_session<Transport>::graceful_shutdown() {
	if (shutdown_started_)
		return;
	shutdown_started_ = true;
	read_signal_.cancel();
	write_signal_.cancel();
	Transport::graceful_shutdown(*this);
}

template <warp_session_transport Transport>
void http_session<Transport>::abort_transport() {
	if (shutdown_started_)
		return;
	shutdown_started_ = true;
	read_signal_.cancel();
	write_signal_.cancel();
	Transport::abort(stream_);
}

template <warp_session_transport Transport>
void http_session<Transport>::finish_request(std::size_t sequence) {
	request_ctxs_.erase(sequence);
	--outstanding_requests_;
}

} // namespace warp::server
