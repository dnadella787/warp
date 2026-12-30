#pragma once

#include <memory>

namespace warp::server {

class server_builder;

namespace detail {
struct server_test_access;
}

class server {
	class server_impl;

public:
	server();
	~server();
	server(server &&) noexcept;
	server &operator=(server &&) noexcept;

	void run(bool blocking = true);
	void stop();

	// A controller can outlive the server without keeping its implementation alive.
	class controller {
	public:
		void stop();

	private:
		friend class server;
		explicit controller(const std::shared_ptr<server_impl> &impl);
		std::weak_ptr<server_impl> impl_;
	};

	[[nodiscard]] controller get_controller() const;

private:
	friend class server_builder;
	friend struct detail::server_test_access;
	explicit server(std::shared_ptr<server_impl> impl);

	// we use std::shared_ptr instead of std::unique_ptr so controller can get a std::weak_ptr to impl
	std::shared_ptr<server_impl> impl_;
};

} // namespace warp::server
