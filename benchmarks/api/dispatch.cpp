#include "embedded_users.hpp"
#include "generated_api_resources.hpp"
#include <warp/http/embedded.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <memory>
#include <new>
#include <stdexcept>
#include <string_view>
#include <sys/resource.h>

namespace {
std::size_t allocations = 0;
}

void *operator new(std::size_t size) {
	if (auto *ptr = std::malloc(size == 0 ? 1 : size)) {
		++allocations;
		return ptr;
	}
	throw std::bad_alloc {};
}

void operator delete(void *ptr) noexcept {
	std::free(ptr);
}

void operator delete(void *ptr, std::size_t) noexcept {
	std::free(ptr);
}

namespace {
constexpr int requests = 100000;

struct users final : generated_api::users_resource {
	int calls = 0;

	warp::awaitable<generated_api::users_create_user_response>
	create_user(generated_api::users_create_user_request value) override {
		co_await boost::asio::post(boost::asio::use_awaitable);
		++calls;
		co_return generated_api::users_create_user_response {.body = {.id = 42, .active = value.body.name == "Alice"}};
	}

	generated_api::users_health_response health(generated_api::users_health_request) override {
		return {};
	}
};

template <typename Endpoint, bool Virtual = false>
void run(bool suspend, bool invalid) {
	using input = typename Endpoint::request_type;
	using output = typename Endpoint::response_type;
	warp::request req(warp::method::post, "/users/alice?filter=all", 11);
	req.set_path_params({{"user_id", "alice"}});
	req.set("Content-Type", "application/json");
	req.set("x-trace-id", "abc");
	req.body() = invalid ? R"({"name":"Al"})" : R"({"name":"Alice"})";

	auto service = std::make_shared<users>();
	auto &calls = service->calls;
	auto create = [&](const input &value) -> output {
		++calls;
		return {.body = {.id = 42, .active = value.body.name == "Alice"}};
	};
	auto check = [&](const warp::response &response) {
		if (invalid ? response.result_int() != 400 || !response.body().contains("constraint_violation")
		            : response.result_int() != 201 || response.body() != R"({"id":42,"active":true})")
			throw std::runtime_error("Unexpected response");
	};
	auto sync = Endpoint::bind(create);
	static_assert(std::same_as<decltype(sync(req)), warp::response>);
	auto async = [&] {
		if constexpr (Virtual) {
			using resource = generated_api::users_resource;
			return Endpoint::bind(std::bind_front(&resource::create_user, std::shared_ptr<resource>(service)));
		} else {
			return Endpoint::bind([&](const input &value) -> warp::awaitable<output> {
				co_await boost::asio::post(boost::asio::use_awaitable);
				co_return create(value);
			});
		}
	}();
	boost::asio::io_context context;
	auto batch = [&](int count) {
		if (!suspend) {
			for (int i = 0; i < count; ++i)
				check(sync(req));
		} else {
			context.restart();
			boost::asio::co_spawn(
			    context,
			    [&]() -> warp::awaitable<void> {
				    for (int i = 0; i < count; ++i)
					    check(co_await async(req));
			    },
			    [](std::exception_ptr error) {
				    if (error)
					    std::rethrow_exception(error);
			    });
			context.run();
		}
		if (calls != (invalid ? 0 : count))
			throw std::runtime_error("Unexpected handler call count");
		calls = 0;
	};

	batch(1000);
	const auto before = allocations;
	const auto cpu = std::clock();
	const auto start = std::chrono::steady_clock::now();
	batch(requests);
	const std::chrono::duration<double> wall = std::chrono::steady_clock::now() - start;
	const auto cpu_seconds = double(std::clock() - cpu) / CLOCKS_PER_SEC;
	rusage usage {};
	if (getrusage(RUSAGE_SELF, &usage) != 0)
		throw std::runtime_error("getrusage failed");
	std::printf("%.1f %.5f %ld %.1f %.0f\n", cpu_seconds * 1e9 / requests, double(allocations - before) / requests,
	            usage.ru_maxrss, wall.count() * 1e9 / requests, requests / wall.count());
}
} // namespace

int main(int argc, char **argv) try {
	using namespace std::literals;
	if (argc != 4 ||
	    (argv[1] != "generated"sv && argv[1] != "embedded"sv && !(argv[1] == "interface"sv && argv[2] == "async"sv)) ||
	    (argv[2] != "sync"sv && argv[2] != "async"sv) || (argv[3] != "valid"sv && argv[3] != "invalid"sv))
		throw std::invalid_argument(
		    "dispatch generated|embedded sync|async valid|invalid or dispatch interface async valid|invalid");
	if (argv[1] == "interface"sv) {
		run<generated_api::users_create_user_endpoint_spec, true>(true, argv[3] == "invalid"sv);
		return 0;
	}
	using embedded = warp::http::embedded_endpoint<embedded_users::api, "create_user">;
	auto benchmark = argv[1] == "generated"sv ? run<generated_api::users_create_user_endpoint_spec> : run<embedded>;
	benchmark(argv[2] == "async"sv, argv[3] == "invalid"sv);
} catch (const std::exception &error) {
	std::fprintf(stderr, "%s\n", error.what());
	return EXIT_FAILURE;
}
