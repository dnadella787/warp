#pragma once

#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <boost/asio/associated_allocator.hpp>
#include <boost/asio/associated_executor.hpp>
#include <boost/asio/async_result.hpp>
#include <boost/asio/bind_allocator.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/thread_pool.hpp>
#include <pqxx/connection>

#include "warp/db/postgres/connection_pool.hpp"

namespace warp::db::postgres {

class connection_pool::impl : public std::enable_shared_from_this<impl> {
public:
	impl(executor_type completion_executor, connection_config cfg, std::size_t max_connections,
	     std::size_t worker_threads);
	~impl();

	void close();
	[[nodiscard]] std::size_t size() const;
	[[nodiscard]] std::size_t capacity() const noexcept;

	template <typename CompletionToken>
	auto query(std::string sql, CompletionToken &&token) {
		return boost::asio::async_initiate<CompletionToken, void(std::exception_ptr, result)>(
		    [self = shared_from_this(), sql = std::move(sql)](auto handler) mutable {
			    auto allocator = boost::asio::get_associated_allocator(handler);
			    auto executor = boost::asio::get_associated_executor(handler, self->completion_executor_);
			    auto workers = self->workers_.get_executor();
			    auto work = [self = std::move(self), sql = std::move(sql), handler = std::move(handler),
			                 executor = std::move(executor), allocator]() mutable {
				    std::exception_ptr error;
				    result rows;
				    try {
					    rows = self->execute_query(std::move(sql));
				    } catch (...) {
					    error = std::current_exception();
				    }
				    // Post the last owner with the handler so a worker never joins itself.
				    auto complete = [self = std::move(self), handler = std::move(handler), error = std::move(error),
				                     rows = std::move(rows)]() mutable {
					    std::move(handler)(std::move(error), std::move(rows));
				    };
				    boost::asio::post(executor, boost::asio::bind_allocator(allocator, std::move(complete)));
			    };
			    boost::asio::post(workers, boost::asio::bind_allocator(allocator, std::move(work)));
		    },
		    token);
	}

	result execute_query(std::string sql);

private:
	std::unique_ptr<pqxx::connection> acquire_slot();
	void release(std::unique_ptr<pqxx::connection> conn);

	executor_type completion_executor_;
	connection_config config_;
	std::size_t capacity_;
	boost::asio::thread_pool workers_;
	mutable std::mutex mutex_;
	std::condition_variable cond_;
	std::vector<std::unique_ptr<pqxx::connection>> idle_;
	std::size_t total_ {0};
	bool closed_ {false};
};

} // namespace warp::db::postgres
