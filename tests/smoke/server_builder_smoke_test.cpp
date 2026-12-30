#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "server/server_impl.hpp"

#include "warp/warp.hpp"
#include "warp/server/server.hpp"
#include "warp/server/server_builder.hpp"

namespace warp::server::detail {

struct server_test_access {
	static const warp::log::logger &captured_logger(const warp::server::server &server) {
		return server.impl_->logger_;
	}
};

} // namespace warp::server::detail

namespace {

class default_logger_guard {
public:
	default_logger_guard() : original_(warp::log::default_logger()) {
	}

	~default_logger_guard() {
		warp::log::set_default_logger(original_);
	}

private:
	warp::log::logger original_;
};

struct mutable_resource {
	void register_routes(warp::server::server_builder &builder) {
		builder.get<"/resource/health">([](const warp::request &) -> warp::response {
			return warp::response::ok(warp::body_builder().set("route", "resource-health").build());
		});
	}
};

struct const_resource {
	void register_routes(warp::server::server_builder &builder) const {
		builder.get<"/resource/const">([](const warp::request &) -> warp::response {
			return warp::response::ok(warp::body_builder().set("route", "resource-const").build());
		});
	}
};

TEST(ServerBuilderSmokeTest, BuildsServerWithSyncAndAsyncRoutes) {
	auto server =
	    warp::server::server_builder()
	        .address("127.0.0.1")
	        .port(8081)
	        .worker_threads(2)
	        .get<"/health">([](const warp::request &) -> warp::response {
		        return warp::response::ok(warp::body_builder().set("route", "health").build());
	        })
	        .post<"/jobs">([](warp::request) -> warp::awaitable<warp::response> {
		        co_return warp::response::accepted(warp::body_builder().set("queued", true).build());
	        })
	        .get<"/reports/{report_id}", warp::http::required_query<"summary">>(
	            [](const warp::request &req) -> warp::response {
		            return warp::response::ok(
		                warp::body_builder().set("report_id", req.path_param("report_id").value_or("")).build());
	            })
	        .delete_<"/jobs/{id}">([](const warp::request &req) -> warp::response {
		        return warp::response::ok(
		            warp::body_builder().set("deleted", true).set("id", req.path_param("id").value_or("")).build());
	        })
	        .build();
	server.stop();
}

TEST(ServerBuilderSmokeTest, RegistersMutableAndConstResources) {
	warp::server::server_builder builder;
	mutable_resource resource;
	const const_resource const_resource_instance;

	auto &configured = builder.register_resource(resource).register_resource(const_resource_instance);

	EXPECT_EQ(&configured, &builder);
}

TEST(ServerBuilderSmokeTest, AcceptsExplicitLoggerConfiguration) {
	warp::server::server_builder builder;
	auto custom_logger = warp::log::logger::stderr_color("warp.server_builder.test");

	auto &configured = builder.logger(custom_logger);
	EXPECT_EQ(&configured, &builder);

	auto server =
	    builder.get<"/health">([](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
	        .build();
	EXPECT_EQ(warp::server::detail::server_test_access::captured_logger(server).name(), custom_logger.name());
	server.stop();
}

TEST(ServerBuilderSmokeTest, OmittingLoggerCapturesCurrentDefaultLoggerAtBuildTime) {
	default_logger_guard restore_default;
	auto first_default = warp::log::logger::stderr_color("warp.server_builder.default.first");
	auto second_default = warp::log::logger::stdout_color("warp.server_builder.default.second");

	warp::log::set_default_logger(first_default);
	auto first_server =
	    warp::server::server_builder()
	        .port(0)
	        .get<"/health">([](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
	        .build();

	warp::log::set_default_logger(second_default);
	auto second_server =
	    warp::server::server_builder()
	        .port(0)
	        .get<"/health">([](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
	        .build();

	EXPECT_EQ(warp::server::detail::server_test_access::captured_logger(first_server).name(), first_default.name());
	EXPECT_EQ(warp::server::detail::server_test_access::captured_logger(second_server).name(), second_default.name());

	first_server.stop();
	second_server.stop();
}

TEST(ServerBuilderSmokeTest, LaterDefaultLoggerChangesDoNotRetargetExplicitBuilderLoggers) {
	default_logger_guard restore_default;
	auto initial_default = warp::log::logger::stderr_color("warp.server_builder.default.initial");
	auto replacement_default = warp::log::logger::stdout_color("warp.server_builder.default.replacement");
	auto explicit_logger = warp::log::logger("warp.server_builder.explicit",
	                                         {warp::log::sink::stderr_color(), warp::log::sink::stdout_color()});

	warp::log::set_default_logger(initial_default);
	auto server = warp::server::server_builder()
	                  .port(0)
	                  .logger(explicit_logger)
	                  .get<"/health">([](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
	                  .build();

	warp::log::set_default_logger(replacement_default);

	EXPECT_EQ(warp::server::detail::server_test_access::captured_logger(server).name(), explicit_logger.name());

	server.stop();
}

TEST(ServerBuilderSmokeTest, BuildsServerFromTypedRouteSpecs) {
	auto server = warp::server::server_builder()
	                  .get<"/reports/{report_id}", warp::http::required_query<"summary">>(
	                      [](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
	                  .build();

	server.stop();
}

TEST(ServerBuilderSmokeTest, DuplicateRoutesStillFailWhenServerBuildOwnsRuntimeConstruction) {
	const auto build_server = []() {
		return warp::server::server_builder()
		    .get<"/health">([](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
		    .get<"/health">([](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
		    .build();
	};

	EXPECT_THROW(static_cast<void>(build_server()), std::invalid_argument);
}

TEST(ServerBuilderSmokeTest, ControllerDoesNotKeepRoutesAlive) {
	auto body = std::make_shared<std::string>("ok");
	std::weak_ptr observed = body;
	auto controller =
	    warp::server::server_builder()
	        .port(0)
	        .get<"/health">([body = std::move(body)](const warp::request &) { return warp::response::ok(*body); })
	        .build()
	        .get_controller();
	EXPECT_TRUE(observed.expired());
	EXPECT_NO_THROW(controller.stop());
}

TEST(ServerBuilderSmokeTest, ConcurrentRunAndStopDoNotRaceServerLifecycle) {
	for (int iteration = 0; iteration < 25; ++iteration) {
		auto server =
		    warp::server::server_builder()
		        .address("127.0.0.1")
		        .port(0)
		        .worker_threads(2)
		        .get<"/health">([](const warp::request &) -> warp::response { return warp::response::ok("ok"); })
		        .build();

		std::thread runner([&server]() { server.run(false); });
		std::thread stopper([&server]() { server.stop(); });

		runner.join();
		stopper.join();
		server.stop();
	}
}

} // namespace
