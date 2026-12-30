#include "http_event_loop_benchmark_support.hpp"

#include "warp/server/server_builder.hpp"
#include "warp/warp.hpp"

#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <string>

namespace warp::benchmarks {

namespace {

constexpr std::string_view request_payload = "GET /ping HTTP/1.1\r\n"
                                             "Host: 127.0.0.1\r\n"
                                             "Connection: keep-alive\r\n"
                                             "\r\n";

const char *mode_benchmark_name(event_loop_mode mode) {
	switch (mode) {
	case event_loop_mode::callbacks:
		return "BM_CallbackEventLoop_RoundTrip";
	case event_loop_mode::coroutines:
		return "BM_CoroutineEventLoop_RoundTrip";
	}
	return "BM_UnknownEventLoop_RoundTrip";
}

const char *transport_benchmark_suffix(benchmark_transport transport) {
	switch (transport) {
	case benchmark_transport::plain_http:
		return "/tls:off";
	case benchmark_transport::tls:
		return "/tls:on";
	}
	return "/tls:unknown";
}

template <event_loop_mode Mode, typename Handler>
void register_round_trip_case(std::size_t concurrency, benchmark_transport transport, const char *kind,
                              Handler handler) {
	auto options = load_test_options_for_concurrency(concurrency);
	options.transport = transport;
	const auto name = std::string(mode_benchmark_name(Mode)) + "/handler:" + kind +
	                  "/concurrency:" + std::to_string(concurrency) + transport_benchmark_suffix(transport);
	benchmark::RegisterBenchmark(name,
	                             [options, handler](benchmark::State &state) {
		                             try {
			                             server::server_builder builder;
			                             builder.get<"/ping">(handler);
			                             if (options.transport == benchmark_transport::tls) {
				                             builder.ssl_config(make_benchmark_tls_server_ssl_config());
			                             }
			                             server_fixture server(std::move(builder), event_loop_mode_tag<Mode> {});
			                             state.SetLabel(format_load_test_configuration(options.client_threads));
			                             run_load_test_benchmark(state, server.port, request_payload, options);
		                             } catch (const std::exception &exception) {
			                             state.SkipWithError(exception.what());
		                             }
	                             })
	    ->Iterations(1)
	    ->UseManualTime()
	    ->Unit(benchmark::kMillisecond);
}

template <event_loop_mode Mode>
void register_handlers(std::size_t concurrency, benchmark_transport transport) {
	register_round_trip_case<Mode>(concurrency, transport, "sync",
	                               [](const request &) { return response::ok(R"({"ok":true})"); });
	register_round_trip_case<Mode>(concurrency, transport, "immediate",
	                               [](request) -> awaitable<response> { co_return response::ok(R"({"ok":true})"); });
	register_round_trip_case<Mode>(concurrency, transport, "suspended", [](request) -> awaitable<response> {
		co_await asio::post(asio::use_awaitable);
		co_return response::ok(R"({"ok":true})");
	});
}

} // namespace

void register_round_trip_benchmarks() {
	for (const auto concurrency : benchmark_concurrency_levels()) {
		for (const auto transport : {benchmark_transport::plain_http, benchmark_transport::tls}) {
			register_handlers<event_loop_mode::callbacks>(concurrency, transport);
			register_handlers<event_loop_mode::coroutines>(concurrency, transport);
		}
	}
}

} // namespace warp::benchmarks
