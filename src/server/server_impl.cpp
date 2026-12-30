#include "server_impl.hpp"

#include <utility>

#include "listener/http_listener.h"
#include "session/http_session.hpp"

namespace warp::server {

server::server_impl::server_impl(
    const std::string &address, std::uint16_t port, std::size_t workers,
    std::vector<detail::route_definition> route_definitions, warp::ssl::ssl_config ssl_config,
    std::vector<job::background_job> jobs,
    std::vector<detail::interceptor_definition<detail::type_erased_req_interceptor>> req_interceptors,
    std::vector<detail::interceptor_definition<detail::type_erased_resp_interceptor>> resp_interceptors,
    log::logger logger)
    : pool_size_(workers ? workers : 1), io_ctx_(static_cast<int>(pool_size_)), address_(address), port_(port),
      jobs_(io_ctx_), req_interceptor_chain_(std::move(req_interceptors)),
      resp_interceptor_chain_(std::move(resp_interceptors)), logger_(std::move(logger)),
      route_runtime_(make_route_runtime(std::move(route_definitions), ssl_config.enabled())),
      listener_(make_listener(std::move(ssl_config))) {
	for (auto &job : jobs) {
		jobs_.add_job(std::move(job));
	}
}

auto server::server_impl::make_route_runtime(std::vector<detail::route_definition> route_definitions, bool tls_enabled)
    -> route_runtime_variant_t {
	if (tls_enabled) {
		return route_runtime_variant_t {std::in_place_type<tls_runtime_t>, std::move(route_definitions)};
	}
	return route_runtime_variant_t {std::in_place_type<plain_runtime_t>, std::move(route_definitions)};
}

std::shared_ptr<base_listener> server::server_impl::make_listener(warp::ssl::ssl_config ssl_config) {
	if (ssl_config.enabled()) {
		transport_provider<tls_session_transport> provider(std::move(ssl_config));
		jobs_.add_job(provider.make_refresh_job());
		return std::make_shared<http_listener<tls_session_transport>>(
		    io_ctx_, std::move(provider), std::get<tls_runtime_t>(route_runtime_), req_interceptor_chain_,
		    resp_interceptor_chain_, address_, port_, logger_);
	}
	return std::make_shared<http_listener<plain_session_transport>>(
	    io_ctx_, transport_provider<plain_session_transport> {}, std::get<plain_runtime_t>(route_runtime_),
	    req_interceptor_chain_, resp_interceptor_chain_, address_, port_, logger_);
}

void server::server_impl::run(bool blocking) {
	std::vector<std::thread> threads_to_join;

	{
		std::unique_lock lock(lifecycle_mutex_);
		if (state_ != lifecycle_state::stopped) {
			return;
		}

		state_ = lifecycle_state::starting;
		io_ctx_.restart();
		guard_.emplace(boost::asio::make_work_guard(io_ctx_));

		try {
			start_runner_threads();
			listener_->run();
			jobs_.start_jobs();
			state_ = lifecycle_state::running;
		} catch (...) {
			state_ = lifecycle_state::stopping;
			stopping_thread_id_ = std::this_thread::get_id();
			threads_to_join = stop_io_ctx();
			lock.unlock();
			// Joining while holding the lifecycle mutex could block a worker entering stop().
			join_runner_threads(std::move(threads_to_join), std::this_thread::get_id());
			lock.lock();
			state_ = lifecycle_state::stopped;
			stopping_thread_id_.reset();
			lock.unlock();
			lifecycle_cv_.notify_all();
			throw;
		}
	}

	if (!blocking)
		return;

	try {
		io_ctx_.run();
	} catch (...) {
		logger_.error("error in io_context::run() on main blocking thread for server_impl::run(), stopping server");
		stop();
		throw;
	}
}

void server::server_impl::stop() {
	std::vector<std::thread> threads_to_join;

	{
		std::unique_lock lock(lifecycle_mutex_);
		// server is already stopped by another caller, so just exit
		if (state_ == lifecycle_state::stopped)
			return;

		// server is currently in the process of stopping due to another caller
		if (state_ == lifecycle_state::stopping) {
			if (stopping_thread_id_ == std::this_thread::get_id())
				return;

			lifecycle_cv_.wait(lock, [this]() { return state_ == lifecycle_state::stopped; });
			return;
		}

		state_ = lifecycle_state::stopping;
		stopping_thread_id_ = std::this_thread::get_id();
		threads_to_join = stop_io_ctx();
	}

	join_runner_threads(std::move(threads_to_join), stopping_thread_id_.value());

	{
		std::lock_guard lock(lifecycle_mutex_);
		state_ = lifecycle_state::stopped;
		stopping_thread_id_.reset();
	}
	// release the lock before notifying so that waiting threads don't wake up and just
	// go back to sleep
	lifecycle_cv_.notify_all();
}

void server::server_impl::start_runner_threads() {
	threads_.reserve(pool_size_);
	for (std::size_t i = 0; i < pool_size_; i++) {
		threads_.emplace_back([&ctx = io_ctx_, logger = logger_]() {
			for (;;) {
				try {
					ctx.run();
					break;
				} catch (const std::exception &ex) {
					logger.error("Worker error: {}", ex.what());
				}
			}
		});
	}
}

std::vector<std::thread> server::server_impl::stop_io_ctx() {
	if (guard_) {
		guard_->reset();
		guard_.reset();
	}

	io_ctx_.stop();

	return std::exchange(threads_, {});
}

void server::server_impl::join_runner_threads(std::vector<std::thread> threads, std::thread::id current_thread_id) {
	for (auto &t : threads) {
		if (t.joinable()) {
			// A worker that called stop() must return from its handler before it can exit.
			if (t.get_id() == current_thread_id) {
				t.detach();
				continue;
			}
			t.join();
		}
	}
}

} // namespace warp::server
