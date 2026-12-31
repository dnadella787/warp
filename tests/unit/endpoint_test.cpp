#include "warp/http/embedded.hpp"

#include <gtest/gtest.h>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/use_future.hpp>

#include <memory>
#include <string_view>

#include "warp/server/server_builder.hpp"

namespace {

namespace http = warp::http;
using boost::beast::http::status;

struct payload {
	std::unique_ptr<int> value;
	std::string_view body;
};

struct input {
	using request_type = payload;
	static inline int parses = 0;

	static http::parse_result<payload> parse(const warp::request &req) {
		++parses;
		return http::parse_result<payload>::success({std::make_unique<int>(42), req.body()});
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

struct result;
using empty_output = http::empty_response_contract<result>;

struct result {
	static constexpr unsigned status_code = 204;
};
using endpoint = http::endpoint<http::route_spec<warp::method::post, "/items">,
                                http::validated_request_contract<input, validator>, empty_output>;

struct reply;
using json_output = http::json_response_contract<reply>;

struct reply {
	static constexpr unsigned status_code = 201;
	int body;
};
static_assert(json_output::status_code == 201);

struct service {
	result create(payload) const noexcept {
		return {};
	}
};

struct counted_body {
	static inline int parses;
	static inline int validations;
	std::unique_ptr<int> number;
};

counted_body tag_invoke(boost::json::value_to_tag<counted_body>, const boost::json::value &json) {
	++counted_body::parses;
	return {std::make_unique<int>(boost::json::value_to<int>(json))};
}

} // namespace

// Count actual field visits, independently of JSON conversion and custom validation.
template <>
struct warp::codegen::json_object_contract<counted_body> {
	struct field {
		using value_type = int;
		const char *wire_name;
		json_field_validation<int> validation;
		const int *get(const counted_body &body) const {
			++counted_body::validations;
			return body.number.get();
		}
	};
	static constexpr auto type_name = "counted_body";
	static constexpr auto fields = std::make_tuple(field {"number", {.min = 1}});
};

namespace {

struct counted_request {
	counted_body body;
	[[ = http::query_param, = warp::minimum {1} ]] int page;
};

struct custom_check {
	using request_type = counted_request;
	static inline int calls;

	static std::optional<http::binding_error> validate(const counted_request &req) {
		++calls;
		return http::validate_max_value("query parameter", "page", req.page, 10);
	}
};

TEST(EndpointTest, ReflectedBindingChecksEachStageOnceAndShortCircuits) {
	using contract = http::validated_request_contract<http::reflected_request<counted_request>, custom_check>;
	using operation = http::endpoint<endpoint::route_type, contract, endpoint::response_contract_type>;
	int calls = 0;
	auto handler = operation::bind([&](counted_request req) {
		EXPECT_EQ(*req.body.number, 42);
		++calls;
		return result {};
	});
	static_assert(std::same_as<std::invoke_result_t<decltype(handler) &, const warp::request &>, warp::response>);
	auto run = [&](std::string page, std::string body, status expected, int parses, int validations, int custom) {
		counted_body::parses = counted_body::validations = custom_check::calls = calls = 0;
		warp::request req(warp::method::post, "/items?page=" + page, 10);
		req.set("Content-Type", "application/json");
		req.body() = std::move(body);
		const auto response = handler(req);
		EXPECT_EQ(response.result(), expected);
		EXPECT_EQ(response.version(), 10u);
		EXPECT_FALSE(response.keep_alive());
		EXPECT_EQ(counted_body::parses, parses);
		EXPECT_EQ(counted_body::validations, validations);
		EXPECT_EQ(custom_check::calls, custom);
		EXPECT_EQ(calls, expected == status::no_content ? 1 : 0);
	};
	run("bad", "42", status::bad_request, 0, 0, 0);
	run("0", "0", status::bad_request, 1, 0, 0);
	run("1", "0", status::bad_request, 1, 1, 0);
	run("11", "42", status::bad_request, 1, 1, 1);
	run("1", "42", status::no_content, 1, 1, 1);
}

constexpr unsigned char scores_yaml[] = {
#embed "../fixtures/codegen/scalar_arrays.yaml"
};

TEST(EndpointTest, ValidatesScalarArrayLeavesButSerializesResponsesIndependently) {
	using submit = http::embedded_endpoint<warp::api<scores_yaml>, "submit">;
	auto handler = submit::bind([](submit::request_type) {
		submit::response_type response {.body = 1.0};
		EXPECT_TRUE(warp::validate(response));
		return response;
	});
	warp::request req(warp::method::post, "/scores", 11);
	req.set("Content-Type", "application/json");
	req.body() = R"({"row-values":[[0]],"tags":[]})";
	const auto invalid = handler(req);
	ASSERT_EQ(invalid.result(), status::bad_request);
	EXPECT_NE(invalid.body().find("row-values[0][0]"), std::string::npos);
	req.body() = R"({"tags":["abc"]})";
	const auto valid = handler(req);
	EXPECT_EQ(valid.result(), status::ok);
	EXPECT_DOUBLE_EQ(boost::json::parse(valid.body()).as_double(), 1.0);
}

union overlapping_fields {
	[[= http::query_param]] int count;
	[[= http::query_param]] int offset;
};

template <typename T>
concept reflected_input = requires { typename http::reflected_request<T>; };
static_assert(!reflected_input<overlapping_fields>);

struct unconstrained {
	[[= http::header_param]] std::optional<std::string> token;
};
static_assert(
    std::same_as<http::reflected_request<unconstrained>,
                 http::request_fields<unconstrained, http::header_field_binding<&unconstrained::token, "token">>>);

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

TEST(EndpointTest, KeepsMoveOnlyRequestAliveAcrossSuspension) {
	input::parses = validator::validations = 0;
	auto handler = endpoint::bind([](const payload &req) -> warp::awaitable<http::handler_result<result>> {
		co_await boost::asio::post(boost::asio::use_awaitable);
		EXPECT_EQ(*req.value, 42);
		EXPECT_EQ(req.body, "borrowed from the raw request across suspension");
		co_return result {};
	});
	boost::asio::io_context context;
	auto make_request = [] {
		warp::request request(warp::method::post, "/items", 11);
		request.body() = "borrowed from the raw request across suspension";
		return request;
	};
	auto response = boost::asio::co_spawn(context, handler(make_request()), boost::asio::use_future);
	context.run();
	EXPECT_EQ(response.get().result(), status::no_content);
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

TEST(EndpointTest, RetainsServiceUntilRoutesAreDestroyed) {
	std::weak_ptr<service> observed;
	{
		warp::server::server_builder builder;
		auto owner = std::make_shared<service>();
		observed = owner;
		builder.route<endpoint>(std::move(owner), &service::create);
		EXPECT_FALSE(observed.expired());
	}
	EXPECT_TRUE(observed.expired());
}

} // namespace
