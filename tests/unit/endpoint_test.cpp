#include "warp/http/endpoint.hpp"

#include <gtest/gtest.h>

#include <memory>

#include "warp/codegen/http_adapter.hpp"
#include "warp/server/server_builder.hpp"

namespace {

namespace http = warp::http;
using boost::beast::http::status;

struct payload {
	std::unique_ptr<int> value;
};

struct input {
	using request_type = payload;
	static inline int parses = 0;

	static http::parse_result<payload> parse(const warp::request &) {
		++parses;
		return http::parse_result<payload>::success({std::make_unique<int>(42)});
	}
};

struct validator {
	using request_type = payload;
	static inline int validations = 0;

	static std::optional<http::binding_error> validate(const payload &req) {
		++validations;
		return http::validate_min_value("body", "value", *req.value, 1);
	}
};

struct result {
	static constexpr unsigned status_code = 204;
};
using endpoint =
    http::endpoint<http::route_spec<warp::method::post, "/items">, http::validated_request_contract<input, validator>,
                   http::empty_response_contract<result>>;

struct service {
	result create(payload) const noexcept {
		return {};
	}

	warp::codegen::endpoint_response<int> legacy(payload req) {
		return {status::created, *req.value};
	}
};

TEST(EndpointTest, ParsesAndValidatesMoveOnlyRequestOnce) {
	input::parses = validator::validations = 0;
	auto handler = endpoint::bind([](payload req) {
		EXPECT_EQ(*req.value, 42);
		return result {};
	});
	const warp::request req(warp::method::post, "/items", 10);
	const auto resp = handler(req);
	EXPECT_EQ(resp.result(), status::no_content);
	EXPECT_EQ(resp.version(), 10u);
	EXPECT_FALSE(resp.keep_alive());
	EXPECT_EQ(input::parses, 1);
	EXPECT_EQ(validator::validations, 1);
}

TEST(EndpointTest, NormalizesRawErrorsAndPreservesBody) {
	auto handler = endpoint::bind(
	    [](payload) -> http::handler_result<result> { return warp::response::not_found("missing item"); });
	warp::request req(warp::method::post, "/items", 10);
	req.keep_alive(true);
	const auto resp = handler(req);
	EXPECT_EQ(resp.result(), status::not_found);
	EXPECT_EQ(resp.body(), warp::response::not_found("missing item").body());
	EXPECT_EQ(resp.version(), 10u);
	EXPECT_TRUE(resp.keep_alive());
}

TEST(EndpointTest, MissingFieldsOnUnconstrainedRoutesAreBindingErrors) {
	struct fields {
		int id;
	};
	using query = http::request_fields<fields, http::query_field_binding<&fields::id, "id">>;
	using path = http::request_fields<fields, http::path_field_binding<&fields::id, "id">>;
	const warp::request req(warp::method::get, "/items", 11);
	EXPECT_EQ(query::parse(req).error().code, "missing_query_parameter");
	EXPECT_EQ(path::parse(req).error().code, "missing_path_parameter");
}

TEST(EndpointTest, RejectsNullServiceBeforeRegistration) {
	warp::server::server_builder builder;
	EXPECT_THROW(builder.route<endpoint>(std::shared_ptr<service> {}, &service::create), std::invalid_argument);
}

TEST(EndpointTest, RejectsNullMemberBeforeRegistration) {
	warp::server::server_builder builder;
	decltype(&service::create) member = nullptr;
	EXPECT_THROW(builder.route<endpoint>(std::make_shared<service>(), member), std::invalid_argument);
}

TEST(EndpointTest, LegacyBindingSerializesDynamicStatusAndBody) {
	auto handler = warp::codegen::bind_endpoint<input, warp::codegen::endpoint_response<int>>(
	    std::make_shared<service>(), &service::legacy);
	const auto resp = handler(warp::request(warp::method::post, "/items", 11));
	EXPECT_EQ(resp.result(), status::created);
	EXPECT_EQ(resp.body(), "42");
}

} // namespace
