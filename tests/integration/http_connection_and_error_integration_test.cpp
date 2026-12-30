#include "support/integration/http_integration_harness.hpp"

#include <gtest/gtest.h>

#include <boost/asio/steady_timer.hpp>
#include <boost/asio/this_coro.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <atomic>
#include <mutex>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

#include "gmock/gmock-matchers.h"
#include "warp/warp.hpp"
#include "warp/server/server_builder.hpp"

namespace warp::tests {

namespace asio = boost::asio;
namespace http = boost::beast::http;
namespace support = integration_support;
using namespace std::chrono_literals;
using ::testing::Property;
using ::testing::Throws;

template <typename ModeTag>
class HttpConnectionAndErrorIntegrationTest : public ::testing::Test {};

using EventLoopModes = ::testing::Types<support::event_loop_mode_tag<event_loop_mode::callbacks>,
                                        support::event_loop_mode_tag<event_loop_mode::coroutines>>;

struct EventLoopModeNames {
	template <typename ModeTag>
	static std::string GetName(int) {
		return support::event_loop_mode_name(ModeTag::value);
	}
};

TYPED_TEST_SUITE(HttpConnectionAndErrorIntegrationTest, EventLoopModes, EventLoopModeNames);

namespace {

struct interceptor_event_log {
	void record(std::string event) {
		std::lock_guard lock(mutex);
		events.push_back(std::move(event));
	}

	[[nodiscard]] std::vector<std::string> snapshot() const {
		std::lock_guard lock(mutex);
		return events;
	}

	void clear() {
		std::lock_guard lock(mutex);
		events.clear();
	}

	mutable std::mutex mutex;
	std::vector<std::string> events;
};

struct path_param_recording_interceptor {
	std::shared_ptr<interceptor_event_log> events;

	void intercept(request &req) const {
		events->record("path=" + std::string(req.path_param("id").value_or("missing")));
	}
};

struct optional_blocking_interceptor {
	std::shared_ptr<interceptor_event_log> events;

	std::optional<response> intercept(request &req) const {
		events->record("block-check");
		if (req.query_param("block").value_or("") == "true") {
			return response::forbidden("blocked");
		}
		return std::nullopt;
	}
};

struct ordered_recording_interceptor {
	std::shared_ptr<interceptor_event_log> events;
	std::string name;

	void intercept(request &) const {
		events->record(name);
	}
};

struct response_recording_interceptor {
	std::shared_ptr<interceptor_event_log> events;
	std::string name;

	void intercept(response &resp) const {
		events->record(name);
		const auto existing = resp[http::field::server];
		if (existing.empty()) {
			resp.set(http::field::server, name);
			return;
		}
		resp.set(http::field::server, std::string(existing) + "," + name);
	}
};

struct throwing_response_interceptor {
	std::shared_ptr<interceptor_event_log> events;
	std::string name;

	void intercept(response &) const {
		events->record(name);
		throw std::runtime_error("response interceptor failed");
	}
};

} // namespace

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ExpectContinueWaitsForBodyAndDispatchesOnce) {
	auto events = std::make_shared<interceptor_event_log>();
	support::server_fixture fixture(server::server_builder()
	                                    .template interceptor<0>(ordered_recording_interceptor {events, "request"})
	                                    .template interceptor<0>(response_recording_interceptor {events, "response"})
	                                    .post<"/upload">([events](const request &req) {
		                                    events->record(req.body());
		                                    return response::ok(req.body(), "text/plain");
	                                    }),
	                                TypeParam {});
	const std::string start = "POST /upload HTTP/1.1\r\nHost: localhost\r\nExpect: 100-Continue, 100-continue\r\n"
	                          "Expect: 100-continue\r\n";
	auto client = support::connect_client(fixture.port);
	const auto upload = [&](std::string_view framing, std::string_view body) {
		events->clear();
		support::send_requests(*client, start + std::string(framing));
		const auto interim = support::read_response(*client);
		ASSERT_EQ(interim.result(), http::status::continue_);
		EXPECT_EQ(interim.version(), 11);
		EXPECT_EQ(interim.find(http::field::content_length), interim.end());
		EXPECT_EQ(interim.find(http::field::transfer_encoding), interim.end());
		EXPECT_TRUE(events->snapshot().empty());
		support::send_requests(*client, body);
		const auto final = support::read_response(*client);
		EXPECT_EQ(final.result(), http::status::ok);
		EXPECT_EQ(final.body(), "abc");
		EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"request", "abc", "response"}));
	};
	upload("Content-Length: 3\r\n\r\n", "abc");
	upload("Content-Length: 3\r\n\r\na", "bc");
	upload("Transfer-Encoding: chunked\r\n\r\n", "1\r\na\r\n2\r\nbc\r\n0\r\n\r\n");
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ExpectContinueOverTlsClosesAfterFinalResponse) {
	support::server_fixture fixture(
	    server::server_builder()
	        .ssl_config(support::make_test_server_ssl_config())
	        .post<"/upload">([](const request &req) { return response::ok(req.body(), "text/plain"); }),
	    TypeParam {});
	auto client = support::connect_tls_client(fixture.port);
	support::send_requests(*client, "POST /upload HTTP/1.1\r\nHost: localhost\r\nExpect: 100-continue\r\n"
	                                "Connection: close\r\nContent-Length: 3\r\n\r\n");
	ASSERT_EQ(support::read_response(*client).result(), http::status::continue_);
	support::send_requests(*client, "abc");
	const auto final = support::read_response(*client);
	EXPECT_EQ(final.body(), "abc");
	EXPECT_FALSE(final.keep_alive());
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ExpectContinueHandlesEagerEmptyAndOrdinaryRequests) {
	support::server_fixture fixture(server::server_builder().post<"/upload">(
	                                    [](const request &req) { return response::ok(req.body(), "text/plain"); }),
	                                TypeParam {});
	const std::string start = "POST /upload HTTP/1.1\r\nHost: localhost\r\n";
	const auto expect = start + "Expect: 100-continue\r\n";
	auto client = support::connect_client(fixture.port);
	support::send_requests(*client,
	                       expect + "Content-Length: 3\r\n\r\nabc" + expect + "Content-Length: 0\r\n\r\n" + start +
	                           "Content-Length: 3\r\n\r\ndef" +
	                           "POST /upload HTTP/1.0\r\nExpect: 100-continue\r\nContent-Length: 3\r\n\r\nghi");
	// TCP may split the first body from its headers. The parser unit test fixes that boundary.
	auto first = support::read_response(*client);
	if (first.result() == http::status::continue_)
		first = support::read_response(*client);
	EXPECT_EQ(first.body(), "abc");
	const auto empty = support::read_response(*client);
	EXPECT_EQ(empty.result(), http::status::ok);
	EXPECT_TRUE(empty.body().empty());
	EXPECT_EQ(support::read_response(*client).body(), "def");
	EXPECT_EQ(support::read_response(*client).body(), "ghi");
	EXPECT_TRUE(support::next_response_is_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ExpectErrorsCloseWithoutDispatch) {
	auto calls = std::make_shared<std::atomic<int>>(0);
	support::server_fixture fixture(server::server_builder().post<"/upload">([calls](const request &) {
		++*calls;
		return response::ok();
	}),
	                                TypeParam {});
	const std::string start = "POST /upload HTTP/1.1\r\nHost: localhost\r\nExpect: 100-continue\r\n";
	const auto check = [&](std::string_view headers, http::status expected, std::string_view body = {}) {
		SCOPED_TRACE(headers);
		auto client = support::connect_client(fixture.port);
		support::send_requests(*client, start + std::string(headers) + "\r\n\r\n");
		if (!body.empty()) {
			ASSERT_EQ(support::read_response(*client).result(), http::status::continue_);
			support::send_requests(*client, body);
		}
		const auto resp = support::read_response(*client);
		EXPECT_EQ(resp.result(), expected);
		EXPECT_FALSE(resp.keep_alive());
		EXPECT_TRUE(resp.body().empty());
		EXPECT_TRUE(support::next_response_is_eof(*client));
	};
	check("Expect: unknown\r\nContent-Length: 1", http::status::expectation_failed);
	check("Expect: 100-continue, other", http::status::expectation_failed);
	check("Expect: 100-continue=invalid", http::status::expectation_failed);
	check("Content-Length: 10001", http::status::payload_too_large);
	check("Transfer-Encoding: gzip", http::status::bad_request);
	check("Transfer-Encoding: chunked", http::status::payload_too_large, "2711\r\n");
	check("Transfer-Encoding: chunked", http::status::bad_request, "xyz\r\n");

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, start + "Content-Length: 3\r\n\r\n");
	ASSERT_EQ(support::read_response(*client).result(), http::status::continue_);
	support::send_requests(*client, "a");
	client->stream.socket().shutdown(support::tcp::socket::shutdown_send);
	EXPECT_TRUE(support::next_response_is_eof(*client));
	EXPECT_EQ(calls->load(), 0);
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ExpectContinueWaitsForEarlierFinalAndRespectsClose) {
	support::server_fixture fixture(
	    server::server_builder()
	        .get<"/slow">([](request req) -> awaitable<response> {
		        auto resp = co_await support::delayed_ok_response(50ms, [] { return "slow"; });
		        resp.keep_alive(!req.query_param("close").has_value());
		        co_return resp;
	        })
	        .template post<"/upload">([](const request &req) { return response::ok(req.body(), "text/plain"); }),
	    TypeParam {});
	for (bool close : {false, true}) {
		auto client = support::connect_client(fixture.port);
		support::send_requests(*client, support::make_get_request(close ? "/slow?close=1" : "/slow") +
		                                    "POST /upload HTTP/1.1\r\nHost: localhost\r\nExpect: 100-continue\r\n"
		                                    "Content-Length: 3\r\n\r\n");
		ASSERT_EQ(support::read_response(*client).body(), "slow");
		if (!close) {
			ASSERT_EQ(support::read_response(*client).result(), http::status::continue_);
			support::send_requests(*client, "abc" + support::make_get_request("/missing", "close"));
			EXPECT_EQ(support::read_response(*client).body(), "abc");
			EXPECT_EQ(support::read_response(*client).result(), http::status::not_found);
		}
		EXPECT_TRUE(support::next_response_is_eof(*client));
	}
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ParserErrorsCloseWithoutDispatchOrInterception) {
	auto events = std::make_shared<interceptor_event_log>();
	support::server_fixture fixture(server::server_builder()
	                                    .template interceptor<0>(response_recording_interceptor {events, "response"})
	                                    .get<"/check">([events](const request &) {
		                                    events->record("handler");
		                                    return response::ok();
	                                    }),
	                                TypeParam {});

	const std::string start = "GET /check HTTP/1.1\r\nHost: localhost\r\n";
	const auto chunked = start + "Transfer-Encoding: chunked\r\n\r\n";
	const auto check = [&](const std::string &wire, http::status expected) {
		SCOPED_TRACE(wire.substr(0, 100));
		auto client = support::connect_client(fixture.port);
		support::send_requests(*client, wire);
		const auto resp = support::read_response(*client);
		EXPECT_EQ(resp.result(), expected);
		EXPECT_EQ(resp[http::field::connection], "close");
		EXPECT_TRUE(resp.body().empty());
		EXPECT_TRUE(support::next_response_is_eof(*client));
	};
	check("G@T /check HTTP/1.1\r\n\r\n", http::status::bad_request);
	check("GET /check HTTP/1.X\r\n\r\n", http::status::bad_request);
	check(start + "Bad Header: value\r\n\r\n" + support::make_get_request("/check"), http::status::bad_request);
	check(start + "Content-Length: 1\r\nContent-Length: 2\r\n\r\n", http::status::bad_request);
	check(start + "Content-Length: 0\r\nTransfer-Encoding: chunked\r\n\r\n", http::status::bad_request);
	check(start + "Transfer-Encoding: chunked, gzip\r\n\r\n", http::status::bad_request);
	check(chunked + "xyz\r\n", http::status::bad_request);
	check(start + "Content-Length: 10001\r\n\r\n", http::status::payload_too_large);
	check(chunked + "2711\r\n", http::status::payload_too_large);
	check(start + "X-Large: " + std::string(8192, 'a') + "\r\n\r\n", http::status::request_header_fields_too_large);
	EXPECT_TRUE(events->snapshot().empty());
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ChunkedBodyAtLimitKeepsPipelineUsable) {
	support::server_fixture fixture(server::server_builder().post<"/upload">([](const request &req) {
		return response::ok(std::to_string(req.body().size()), "text/plain");
	}),
	                                TypeParam {});
	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, "POST /upload HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding: chunked\r\n\r\n"
	                                "2710\r\n" +
	                                    std::string(10000, 'a') + "\r\n0\r\n\r\n" +
	                                    support::make_get_request("/missing", "close"));
	const auto first = support::read_response(*client);
	EXPECT_EQ(first.result(), http::status::ok);
	EXPECT_EQ(first.body(), "10000");
	EXPECT_TRUE(first.keep_alive());
	EXPECT_EQ(support::read_response(*client).result(), http::status::not_found);
	EXPECT_TRUE(support::next_response_is_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ParserErrorWaitsForEarlierResponsesAndRespectsClose) {
	support::server_fixture fixture(server::server_builder().get<"/slow">([](request req) -> awaitable<response> {
		auto resp = co_await support::delayed_ok_response(50ms, [] { return "slow"; });
		resp.keep_alive(!req.query_param("close").has_value());
		co_return resp;
	}),
	                                TypeParam {});

	for (bool close : {false, true}) {
		auto client = support::connect_client(fixture.port);
		support::send_requests(*client, support::make_get_request(close ? "/slow?close=1" : "/slow") +
		                                    support::make_get_request("/missing") +
		                                    "GET /bad HTTP/1.1\r\nInvalid\r\n\r\n" +
		                                    support::make_get_request("/slow"));
		const auto first = support::read_response(*client);
		EXPECT_EQ(first.body(), "slow");
		EXPECT_EQ(first.keep_alive(), !close);
		if (!close) {
			EXPECT_EQ(support::read_response(*client).result(), http::status::not_found);
			const auto last = support::read_response(*client);
			EXPECT_EQ(last.result(), http::status::bad_request);
			EXPECT_FALSE(last.keep_alive());
		}
		EXPECT_TRUE(support::next_response_is_eof(*client));
	}
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, PeerEofDrainsOnlyCompleteRequests) {
	support::server_fixture fixture(server::server_builder().get<"/slow">([](request) -> awaitable<response> {
		co_return co_await support::delayed_ok_response(50ms, [] { return "complete"; });
	}),
	                                TypeParam {});
	for (const auto *tail : {"", "GET /slow HTTP/1.1\r\nHost:", "GET /slow HTTP/1.1\r\nContent-Length: 5\r\n\r\nab"}) {
		auto client = support::connect_client(fixture.port);
		support::send_requests(*client, support::make_get_request("/slow") + tail);
		client->stream.socket().shutdown(asio::ip::tcp::socket::shutdown_send);
		EXPECT_EQ(support::read_response(*client).body(), "complete");
		EXPECT_TRUE(support::next_response_is_eof(*client));
	}
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ConnectionCloseStopsFollowingPipelinedRequests) {
	auto after_processed = std::make_shared<std::atomic<int>>(0);

	support::server_fixture fixture(warp::server::server_builder()
	                                    .get<"/close">([](const request &) -> response {
		                                    return response::ok(body_builder().set("route", "close").build());
	                                    })
	                                    .template get<"/after">([after_processed](const request &) -> response {
		                                    after_processed->fetch_add(1, std::memory_order_acq_rel);
		                                    return response::ok(body_builder().set("route", "after").build());
	                                    }),
	                                TypeParam {});

	auto client = support::connect_client(fixture.port);
	const auto payload = support::make_get_request("/close", "close") + support::make_get_request("/after", "close");
	support::send_requests(*client, payload);

	const auto response = support::read_response(*client);
	const auto body = support::parse_object_body(response);
	EXPECT_EQ(response.result(), http::status::ok);
	EXPECT_EQ(std::string(body.at("route").as_string()), "close");
	EXPECT_TRUE(support::read_until_eof(*client));

	std::this_thread::sleep_for(100ms);
	EXPECT_EQ(after_processed->load(std::memory_order_acquire), 0);
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ThrowingHandlerReturnsErrorAndStillPreservesSubsequentResponseOrder) {
	auto throw_started = std::make_shared<std::atomic<bool>>(false);
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    server::server_builder()
	        .template interceptor<0>(response_recording_interceptor {.events = events, .name = "resp"})
	        .get<"/throw">([throw_started](request) -> awaitable<response> {
		        throw_started->store(true, std::memory_order_release);
		        const auto executor = co_await asio::this_coro::executor;
		        asio::steady_timer timer(executor);
		        timer.expires_after(150ms);
		        co_await timer.async_wait(asio::use_awaitable);
		        throw std::runtime_error("boom");
	        })
	        .template get<"/fast">([throw_started](const request &) -> response {
		        return response::ok(body_builder()
		                                .set("route", "fast")
		                                .set("saw_throw_started", throw_started->load(std::memory_order_acquire))
		                                .build());
	        }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);
	const auto payload = support::make_get_request("/throw") + support::make_get_request("/fast", "close");
	support::send_requests(*client, payload);

	const auto first = support::read_response(*client);
	const auto second = support::read_response(*client);
	const auto second_body = support::parse_object_body(second);

	EXPECT_EQ(first.result(), http::status::internal_server_error);
	EXPECT_EQ(first[http::field::server], "resp");
	EXPECT_EQ(second.result(), http::status::ok);
	EXPECT_EQ(second[http::field::server], "resp");
	EXPECT_EQ(std::string(second_body.at("route").as_string()), "fast");
	EXPECT_TRUE(second_body.at("saw_throw_started").as_bool());
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, InterceptorsRunInPriorityOrderAndCanShortCircuitHandlers) {
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    warp::server::server_builder()
	        .template interceptor<2>(ordered_recording_interceptor {.events = events, .name = "equal-a"})
	        .template interceptor<0>(path_param_recording_interceptor {.events = events})
	        .template interceptor<1>(optional_blocking_interceptor {.events = events})
	        .template interceptor<2>(ordered_recording_interceptor {.events = events, .name = "equal-b"})
	        .template interceptor<1>(response_recording_interceptor {.events = events, .name = "resp-a"})
	        .template interceptor<1>(response_recording_interceptor {.events = events, .name = "resp-b"})
	        .get<"/items/{id}">([events](const request &) -> response {
		        events->record("handler");
		        return response::ok(body_builder().set("route", "handler").build());
	        }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);

	support::send_requests(*client, support::make_get_request("/items/42"));
	const auto allowed = support::read_response(*client);
	EXPECT_EQ(allowed.result(), http::status::ok);
	EXPECT_EQ(std::string(support::parse_object_body(allowed).at("route").as_string()), "handler");
	EXPECT_EQ(allowed[http::field::server], "resp-a,resp-b");
	EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"path=42", "block-check", "equal-a", "equal-b", "handler",
	                                                         "resp-a", "resp-b"}));

	events->clear();

	support::send_requests(*client, support::make_get_request("/items/99?block=true", "close"));
	const auto blocked = support::read_response(*client);
	EXPECT_EQ(blocked.result(), http::status::forbidden);
	EXPECT_EQ(std::string(support::parse_object_body(blocked).at("error").as_string()), "blocked");
	EXPECT_EQ(blocked[http::field::server], "resp-a,resp-b");
	EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"path=99", "block-check", "resp-a", "resp-b"}));
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ResponseInterceptorsRunForAsyncHandlersInPriorityOrder) {
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    warp::server::server_builder()
	        .template interceptor<2>(response_recording_interceptor {.events = events, .name = "equal-a"})
	        .template interceptor<0>(response_recording_interceptor {.events = events, .name = "first"})
	        .template interceptor<2>(response_recording_interceptor {.events = events, .name = "equal-b"})
	        .get<"/async">([events](request) -> awaitable<response> {
		        events->record("handler");
		        co_return response::ok(body_builder().set("route", "async").build());
	        }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/async", "close"));

	const auto resp = support::read_response(*client);
	EXPECT_EQ(resp.result(), http::status::ok);
	EXPECT_EQ(std::string(support::parse_object_body(resp).at("route").as_string()), "async");
	EXPECT_EQ(resp[http::field::server], "first,equal-a,equal-b");
	EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"handler", "first", "equal-a", "equal-b"}));
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, RequestInterceptorTargetRewriteDoesNotRerouteAfterMatching) {
	auto after_processed = std::make_shared<std::atomic<int>>(0);

	struct rewrite_target_interceptor {
		void intercept(request &req) const {
			req.target("/after?via=interceptor");
			req.refresh_target_metadata();
		}
	};

	support::server_fixture fixture(warp::server::server_builder()
	                                    .template interceptor<0>(rewrite_target_interceptor {})
	                                    .template get<"/before">([](const request &req) -> response {
		                                    return response::ok(
		                                        body_builder()
		                                            .set("route", "before")
		                                            .set("seen_path", std::string(req.path()))
		                                            .set("via", std::string(req.query_param("via").value_or("")))
		                                            .build());
	                                    })
	                                    .template get<"/after">([after_processed](const request &) -> response {
		                                    after_processed->fetch_add(1, std::memory_order_acq_rel);
		                                    return response::ok(body_builder().set("route", "after").build());
	                                    }),
	                                TypeParam {});

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/before", "close"));

	const auto resp = support::read_response(*client);
	const auto body = support::parse_object_body(resp);
	EXPECT_EQ(resp.result(), http::status::ok);
	EXPECT_EQ(std::string(body.at("route").as_string()), "before");
	EXPECT_EQ(std::string(body.at("seen_path").as_string()), "/after");
	EXPECT_EQ(std::string(body.at("via").as_string()), "interceptor");
	EXPECT_EQ(after_processed->load(std::memory_order_acquire), 0);
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ResponseInterceptorsRunForThrownSyncHandlers) {
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    warp::server::server_builder()
	        .template interceptor<0>(response_recording_interceptor {.events = events, .name = "resp"})
	        .get<"/throw-sync">([](const request &) -> response { throw std::runtime_error("boom"); }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/throw-sync", "close"));

	const auto resp = support::read_response(*client);
	EXPECT_EQ(resp.result(), http::status::internal_server_error);
	EXPECT_EQ(resp[http::field::server], "resp");
	EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"resp"}));
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ThrowingResponseInterceptorFallsBackToInternalServerError) {
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    warp::server::server_builder()
	        .template interceptor<0>(throwing_response_interceptor {.events = events, .name = "throw"})
	        .get<"/ok">(
	            [](const request &) -> response { return response::ok(body_builder().set("route", "ok").build()); }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/ok", "close"));

	const auto resp = support::read_response(*client);
	EXPECT_EQ(resp.result(), http::status::internal_server_error);
	EXPECT_EQ(std::string(support::parse_object_body(resp).at("error").as_string()), "Internal Server Error");
	EXPECT_TRUE(resp[http::field::server].empty());
	EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"throw"}));
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest,
           ThrowingResponseInterceptorFallsBackToInternalServerErrorForThrownHandlers) {
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    warp::server::server_builder()
	        .template interceptor<0>(throwing_response_interceptor {.events = events, .name = "throw"})
	        .get<"/throw">([](const request &) -> response { throw std::runtime_error("boom"); }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/throw", "close"));

	const auto resp = support::read_response(*client);
	EXPECT_EQ(resp.result(), http::status::internal_server_error);
	EXPECT_EQ(std::string(support::parse_object_body(resp).at("error").as_string()), "Internal Server Error");
	EXPECT_TRUE(resp[http::field::server].empty());
	EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"throw"}));
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, MissingRouteResponseStillKeepsOrderingForLaterValidResponse) {
	auto fast_finished = std::make_shared<std::atomic<bool>>(false);
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    warp::server::server_builder()
	        .template interceptor<0>(response_recording_interceptor {.events = events, .name = "resp"})
	        .get<"/slow">([fast_finished](request) -> awaitable<response> {
		        co_return co_await support::delayed_ok_response(150ms, [fast_finished]() {
			        return body_builder()
			            .set("route", "slow")
			            .set("fast_finished_before_return", fast_finished->load(std::memory_order_acquire))
			            .build();
		        });
	        })
	        .template get<"/fast">([fast_finished](const request &) -> response {
		        fast_finished->store(true, std::memory_order_release);
		        return response::ok(body_builder().set("route", "fast").build());
	        }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);
	const auto payload = support::make_get_request("/slow") + support::make_get_request("/missing") +
	                     support::make_get_request("/fast", "close");
	support::send_requests(*client, payload);

	const auto first = support::read_response(*client);
	const auto second = support::read_response(*client);
	const auto third = support::read_response(*client);
	const auto first_body = support::parse_object_body(first);
	const auto second_body = support::parse_object_body(second);
	const auto third_body = support::parse_object_body(third);

	// The not-found middle request must not reorder around slow or fast responses.
	EXPECT_EQ(first.result(), http::status::ok);
	EXPECT_EQ(first[http::field::server], "resp");
	EXPECT_EQ(std::string(first_body.at("route").as_string()), "slow");
	EXPECT_TRUE(first_body.at("fast_finished_before_return").as_bool());
	EXPECT_EQ(second.result(), http::status::not_found);
	EXPECT_EQ(second[http::field::server], "resp");
	EXPECT_EQ(std::string(second_body.at("error").as_string()), "Not Found");
	EXPECT_EQ(third.result(), http::status::ok);
	EXPECT_EQ(third[http::field::server], "resp");
	EXPECT_EQ(std::string(third_body.at("route").as_string()), "fast");
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest,
           ThrowingResponseInterceptorFallsBackToInternalServerErrorForMissingRoutes) {
	auto events = std::make_shared<interceptor_event_log>();

	support::server_fixture fixture(
	    warp::server::server_builder()
	        .template interceptor<0>(throwing_response_interceptor {.events = events, .name = "throw"})
	        .get<"/present">([](const request &) -> response {
		        return response::ok(body_builder().set("route", "present").build());
	        }),
	    TypeParam {});

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/missing", "close"));

	const auto resp = support::read_response(*client);
	EXPECT_EQ(resp.result(), http::status::internal_server_error);
	EXPECT_EQ(std::string(support::parse_object_body(resp).at("error").as_string()), "Internal Server Error");
	EXPECT_TRUE(resp[http::field::server].empty());
	EXPECT_EQ(events->snapshot(), (std::vector<std::string> {"throw"}));
	EXPECT_TRUE(support::read_until_eof(*client));
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, ConnectionClosedServerSideShouldNotContinue) {
	auto after_processed = std::make_shared<std::atomic<int>>(0);
	support::server_fixture fixture(server::server_builder()
	                                    .get<"/close">([](const request &) -> response {
		                                    auto resp = response::ok(body_builder().set("route", "close").build());
		                                    resp.keep_alive(false);
		                                    return resp;
	                                    })
	                                    .template get<"/after">([after_processed](const request &) -> response {
		                                    after_processed->fetch_add(1, std::memory_order_acq_rel);
		                                    return response::ok(body_builder().set("route", "after").build());
	                                    }));

	auto client = support::connect_client(fixture.port);
	const auto payload = support::make_get_request("/close") + support::make_get_request("/after");
	support::send_requests(*client, payload);

	const auto response = support::read_response(*client);
	EXPECT_FALSE(response.keep_alive());
	const auto body = support::parse_object_body(response);
	EXPECT_EQ(response.result(), http::status::ok);
	EXPECT_EQ(std::string(body.at("route").as_string()), "close");
	EXPECT_TRUE(support::next_response_is_eof(*client));

	std::this_thread::sleep_for(100ms);
	EXPECT_EQ(after_processed->load(std::memory_order_acquire), 0);
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, AsyncCloseRequestBlocksFasterSyncRequestsAfter) {
	auto after_processed = std::make_shared<std::atomic<int>>(0);
	support::server_fixture fixture(warp::server::server_builder()
	                                    .get<"/close">([](const request &) -> awaitable<response> {
		                                    auto response = co_await support::delayed_ok_response(
		                                        100ms, []() { return body_builder().set("route", "close").build(); });
		                                    response.keep_alive(false);
		                                    co_return response;
	                                    })
	                                    .template get<"/after">([after_processed](const request &) -> response {
		                                    after_processed->fetch_add(1, std::memory_order_acq_rel);
		                                    return response::ok(body_builder().set("route", "after").build());
	                                    }),
	                                TypeParam {});

	auto client = support::connect_client(fixture.port);
	const auto payload = support::make_get_request("/close") + support::make_get_request("/after");
	support::send_requests(*client, payload);

	const auto response = support::read_response(*client);
	EXPECT_FALSE(response.keep_alive());
	const auto body = support::parse_object_body(response);
	EXPECT_EQ(response.result(), http::status::ok);
	EXPECT_EQ(std::string(body.at("route").as_string()), "close");
	EXPECT_TRUE(support::next_response_is_eof(*client));

	std::this_thread::sleep_for(150ms);
	EXPECT_EQ(after_processed->load(std::memory_order_acquire), 1);
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest,
           CoroutineServerSideCloseLeavesOutstandingReadThatConsumesLateRequest) {
	auto after_processed = std::make_shared<std::atomic<int>>(0);

	support::server_fixture fixture(warp::server::server_builder()
	                                    .get<"/close">([](const request &) -> awaitable<response> {
		                                    auto response = co_await support::delayed_ok_response(
		                                        100ms, []() { return body_builder().set("route", "close").build(); });
		                                    response.keep_alive(false);
		                                    co_return response;
	                                    })
	                                    .template get<"/after">([after_processed](const request &) -> response {
		                                    after_processed->fetch_add(1, std::memory_order_acq_rel);
		                                    return response::ok(body_builder().set("route", "after").build());
	                                    }),
	                                TypeParam {});

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/close"));

	const auto response = support::read_response(*client);
	EXPECT_FALSE(response.keep_alive());
	EXPECT_EQ(response.result(), http::status::ok);
	EXPECT_EQ(std::string(support::parse_object_body(response).at("route").as_string()), "close");

	EXPECT_TRUE(support::next_response_is_eof(*client));

	// The delayed close response gives read_loop enough time to start the next async_read before stop_reading_ flips.
	// If this late request still reaches the handler after EOF, that proves shutdown left the in-flight read running.
	EXPECT_NO_THROW(support::send_requests(*client, support::make_get_request("/after", "close")));

	const auto deadline = std::chrono::steady_clock::now() + 500ms;
	while (after_processed->load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(10ms);
	}

	EXPECT_EQ(after_processed->load(std::memory_order_acquire), 0);
}

TYPED_TEST(HttpConnectionAndErrorIntegrationTest, StopCalledFromIoWorkerThreadDoesNotDeadlock) {
	auto stop_returned = std::make_shared<std::atomic<bool>>(false);
	auto controller = std::make_shared<std::optional<warp::server::server::controller>>();

	support::server_fixture fixture(
	    warp::server::server_builder().get<"/stop">([controller, stop_returned](const request &) -> response {
		    controller->value().stop();
		    stop_returned->store(true, std::memory_order_release);
		    return response::ok(body_builder().set("route", "stop").build());
	    }),
	    TypeParam {});
	*controller = fixture.server.get_controller();

	auto client = support::connect_client(fixture.port);
	support::send_requests(*client, support::make_get_request("/stop", "close"));

	const auto deadline = std::chrono::steady_clock::now() + 1s;
	while (!stop_returned->load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(10ms);
	}

	EXPECT_TRUE(stop_returned->load(std::memory_order_acquire));
}

// Uncomment once uncaught exception handling is configurable
// TEST_P(HttpConnectionAndErrorIntegrationTest, UncaughtExceptionShouldCauseConnectionClosedServerSide) {
// 	support::server_fixture fixture(
// 		warp::server::server_builder()
// 			.event_loop(event_loop_mode::callbacks)
// 			.get("/close",
// 				 [](const request &) -> response {
// 				 	 throw std::runtime_error("UncaughtExceptionShouldCauseConnectionClosedServerSide");
// 					 return response::ok(body_builder().set("status", "good").build());
// 				 })
// 			.get("/after", [](const request &) -> response {
// 				return response::ok(body_builder().set("route", "after").build());
// 			}));
//
// 	auto client = support::connect_client(fixture.port);
// 	const auto payload = support::make_get_request("/close", "keep-alive") + support::make_get_request("/after",
// "keep-alive"); 	support::send_requests(*client, payload);
//
// 	const auto response = support::read_response(*client);
// 	EXPECT_FALSE(response.keep_alive());
// 	const auto body = support::parse_object_body(response);
// 	EXPECT_EQ(response.result(), http::status::internal_server_error);
//
// 	EXPECT_THAT(
// 		[&]() { body.at("status"); },
// 		Throws<boost::system::system_error>(
// 			Property(&boost::system::system_error::code, boost::json::error::not_found)
// 		)
// 	);
//
// 	EXPECT_THAT(
// 		[c = client.get()]() { support::read_response(*c); },
// 		Throws<boost::system::system_error>(
// 			Property(&boost::system::system_error::code, boost::asio::error::eof)
// 		)
// 	);
// }

} // namespace warp::tests
