#include <memory>
#include <utility>
#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>

#include "users_resources.hpp"
#include "warp/server/server_builder.hpp"

#include "../helpers.cpp"

struct users_service final : generated_api::users_resource {
	warp::awaitable<generated_api::users_create_user_response>
	create_user(generated_api::users_create_user_request request) override {
		co_await boost::asio::post(boost::asio::use_awaitable);
		generated_api::users_create_user_response response {.body = {.id = 42, .active = !request.body.name.empty()}};
		if (request.verbose.value_or(false))
			response.body.user = std::move(request.body);
		co_return response;
	}

	generated_api::users_health_response health(generated_api::users_health_request) override {
		return {};
	}
};

int main() {
	auto authz_interceptor = example::authz_interceptor {"Bob"};
	auto log_interceptor = example::response_log_interceptor {};

	auto server = warp::server::server_builder()
	                  .address("127.0.0.1")
	                  .port(8080)
	                  .register_resource(std::make_shared<users_service>())
	                  .interceptor<1>(authz_interceptor)
	                  .interceptor<1>(log_interceptor)
	                  .build();
	server.run();
	return 0;
}
