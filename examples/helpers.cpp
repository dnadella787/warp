//
// Created by Dhanush Nadella on 4/25/26.
//
#pragma once
#include "warp/warp.hpp"

namespace example {

struct log_interceptor {
	log_interceptor() = default;

	static void intercept(warp::request &request) {
		auto maybe_name = request.query_param("name");
		if (!maybe_name)
			return warp::log::info("Name path param not available for this request");

		warp::log::info("Name path param passed: {}", maybe_name.value());
	}
};

struct response_log_interceptor {
	response_log_interceptor() = default;

	static void intercept(warp::response &response) {
		warp::log::info("Returning response body to end client: {}", response.body());
	}
};

class authz_interceptor {
public:
	authz_interceptor() = delete;
	authz_interceptor(std::string_view allowed_name) : allowed_name_(allowed_name) {
	}

	std::optional<warp::response> intercept(warp::request &request) const {
		auto maybe_name = request.query_param("name");
		if (!maybe_name) {
			warp::log::info("Name path param not available for this request, rejecting with 404");
			return warp::response::not_found();
		}

		if (maybe_name.value() != allowed_name_) {
			warp::log::error("Name {} not authorized for API requests, rejecting with 404", maybe_name.value());
			return warp::response::not_found();
		}

		return std::nullopt;
	}

private:
	std::string_view allowed_name_;
};

} // namespace example
