//
// Created by Dhanush Nadella on 4/4/26.
//

#include "warp/server/server_builder.hpp"

#include <algorithm>

#include "server_impl.hpp"

namespace warp::server {

server_builder &server_builder::address(std::string address) {
	address_ = std::move(address);
	return *this;
}

server_builder &server_builder::port(std::uint16_t port) {
	port_ = port;
	return *this;
}

server_builder &server_builder::worker_threads(std::size_t count) {
	workers_ = std::max<std::size_t>(1, count);
	return *this;
}

server_builder &server_builder::logger(log::logger logger) {
	logger_ = std::move(logger);
	return *this;
}

server_builder &server_builder::ssl_config(warp::ssl::ssl_config config) {
	ssl_config_ = std::move(config);
	return *this;
}

server_builder &server_builder::add_job(job::background_job job) {
	jobs_.push_back(std::move(job));
	return *this;
}

server server_builder::build() const {
	return server {std::make_shared<server::server_impl>(address_, port_, workers_, routes_, ssl_config_, jobs_,
	                                                     req_interceptors_, resp_interceptors_,
	                                                     logger_.value_or(log::default_logger()))};
}

} // namespace warp::server
