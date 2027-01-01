#pragma once

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/executor_work_guard.hpp>

#include "interceptors/interceptor_chain.h"
#include "job/job_manager.h"
#include "listener/base_listener.hpp"
#include "warp/ssl/ssl_config.hpp"
#include "warp/logging/logger.hpp"
#include "warp/server/detail/route_definition.hpp"
#include "warp/server/server.hpp"

namespace warp::server {

class server::server_impl {
public:
	server_impl(const std::string &address, std::uint16_t port, std::size_t workers,
	            std::vector<detail::route_definition> route_definitions, warp::ssl::ssl_config ssl_config,
	            std::vector<job::background_job> jobs,
	            std::vector<detail::interceptor_definition<detail::type_erased_req_interceptor>> req_interceptors,
	            std::vector<detail::interceptor_definition<detail::type_erased_resp_interceptor>> resp_interceptors,
	            log::logger logger);

	void run(bool blocking);
	void stop();

private:
	friend struct detail::server_test_access;

	enum class lifecycle_state {
		stopped,
		starting,
		running,
		stopping,
	};

	void start_runner_threads();
	std::vector<std::thread> stop_io_ctx();
	static void join_runner_threads(std::vector<std::thread> threads, std::thread::id current_thread_id);

	[[nodiscard]] std::shared_ptr<base_listener> make_listener(warp::ssl::ssl_config ssl_config,
	                                                           std::vector<detail::route_definition> routes);

	std::size_t pool_size_;
	boost::asio::io_context io_ctx_;
	std::string address_;
	std::uint16_t port_;
	job_manager jobs_;
	interceptor_chain<http::request> req_interceptor_chain_;
	interceptor_chain<http::response> resp_interceptor_chain_;
	log::logger logger_;
	std::shared_ptr<base_listener> listener_;
	std::optional<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> guard_;
	std::vector<std::thread> threads_;
	std::mutex lifecycle_mutex_;
	std::condition_variable lifecycle_cv_;
	lifecycle_state state_ {lifecycle_state::stopped};
	std::optional<std::thread::id> stopping_thread_id_;
};

} // namespace warp::server
