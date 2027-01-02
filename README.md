## Warp HTTP Framework

Warp is a C++26 HTTP framework built on Boost.Beast, Asio, and Boost.JSON.

Warp is licensed under the [MIT License](LICENSE).

The current tree includes:

- an HTTP server builder with sync and coroutine route handlers
- one coroutine event loop for HTTP and TLS
- request parsing helpers for path, query, header, and JSON body access
- query-aware routing shared across runtime, typed, and generated endpoints
- an optional PostgreSQL integration layer
- a YAML-to-C++ code generator for typed request/response models and resource stubs
- unit, smoke, integration, and benchmark targets

### Build

Use Docker Compose v2 for the Linux C++26 build used in CI. Run these commands from the checkout.

```bash
docker compose up -d --build dev
docker compose exec dev bash scripts/linux_baseline.sh OFF
```

This builds Warp without PostgreSQL, runs the tests and users examples, and stages an install.
For PostgreSQL, incremental builds, debugging and verification results, see the
[Linux development guide](docs/linux.md).

### Linux toolchain

Requirements:

- CMake `3.31+`
- GCC and libstdc++ `16.2` with C++26 reflection and `#embed`
- Boost `1.90+` with JSON, Asio, Beast and Charconv headers, or
  [enable the verified Boost download](docs/linux.md#boost-and-installed-dependencies)
- OpenSSL development files and the `openssl` CLI for test certificates
- PostgreSQL client libraries only when `warp_BUILD_DB=ON`

Warp checks compiler support at configure time. Installed CMake targets supply the C++26
and reflection requirements. See the [standalone consumer](examples/consumer/CMakeLists.txt).
The following commands assume a writable Linux checkout with the supported toolchain.
Inside Compose use the [Linux build paths](docs/linux.md#edit-build-and-debug).

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -Dwarp_BUILD_TESTS=ON \
  -Dwarp_BUILD_EXAMPLES=ON \
  -Dwarp_BUILD_DB=ON
cmake --build build -j4
```

Useful CMake options:

- `warp_BUILD_TESTS=ON|OFF` builds the GoogleTest targets
- `warp_BUILD_EXAMPLES=ON|OFF` builds the example programs
- `warp_BUILD_BENCHMARKS=ON|OFF` builds the Google Benchmark target
- `warp_BUILD_DB=ON|OFF` enables the PostgreSQL module and DB-backed examples/tests
- `warp_FETCH_BOOST=ON|OFF` fetches Boost with `FetchContent` when a suitable local install is unavailable
- `WARP_BENCHMARK_SYNC_DB=ON|OFF` enables the synchronous DB benchmark variant

### Testing

Configure a test build:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -Dwarp_BUILD_DB=ON \
  -Dwarp_BUILD_TESTS=ON \
  -Dwarp_BUILD_EXAMPLES=OFF \
  -Dwarp_BUILD_BENCHMARKS=OFF
```

Build and run the full suite:

```bash
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Main test executables:

```bash
./build/tests/warp_http_unit_tests
./build/tests/warp_http_smoke_tests
./build/tests/warp_http_integration_tests
```

Notes:

- unit and smoke tests use GoogleTest
- smoke tests avoid binding sockets
- integration tests start a real Warp server on `127.0.0.1`
- DB integration tests are only built when `warp_BUILD_DB=ON`
- DB integration tests skip automatically when `WARP_DB_USER`, `WARP_DB_PASSWORD`, or `WARP_DB_NAME` are unset

### Typed HTTP endpoints

For structured requests, use `warp::http::endpoint<Route, Input, Output>`. Define the contracts in C++ or
generate them from YAML. Either way, register a callable with `route<Endpoint>(handler)` or a service method
with `route<Endpoint>(service, member)`.

```cpp
#include <warp/server/server_builder.hpp>

namespace http = warp::http;

struct delete_user_request {
    std::int64_t user_id;
};

struct delete_user_response {
    static constexpr unsigned status_code = 204;
};

using delete_user = http::endpoint<
    http::route_spec<warp::method::delete_, "/users/{user_id}">,
    http::request_fields<delete_user_request,
        http::path_field_binding<&delete_user_request::user_id, "user_id">>,
    http::empty_response_contract<delete_user_response>>;

struct users {
    delete_user_response remove(delete_user_request req);
};

auto make_server(std::shared_ptr<users> service) {
    return warp::server::server_builder()
        .port(8080)
        .route<delete_user>(service, &users::remove)
        .get<"/health">([](const warp::request &) { return warp::response::no_content(); })
        .build();
}
```

Warp parses the integer before calling `remove`. Invalid input returns 400. Success returns an empty 204.
Use `.build()` for every server. Synchronous handlers run inline on the connection strand.
The same registration supports coroutine handlers returning `warp::awaitable<delete_user_response>`.
Use `http::handler_result<delete_user_response>` when a handler can also return a raw HTTP error.

Compare the [handwritten items API](examples/typed_items.hpp) with its
[YAML equivalent](examples/codegen/items_api.yaml). The [endpoint guide](docs/codegen.md#one-service-two-contract-definitions)
shows how to use the same service with either definition.

### Handwritten JSON models

Define a model once and validate it independently of JSON conversion or HTTP.

```cpp
#include <warp/json.hpp>
#include <boost/json/parse.hpp>

struct [[= warp::model{}]] user {
    [[= warp::wire_name{"display-name"}, = warp::min_length{3}]] std::string name;
    [[= warp::minimum{18}]] std::optional<int> age;
};

auto input = boost::json::value_to<user>(boost::json::parse(R"({"display-name":"Al"})"));
auto error = warp::validate(input);  // "display-name", "length must be >= 3"
```

Link `warp::warp_json` for the [standalone users example](examples/consumer/users.cpp).
See [model annotations](docs/codegen.md#handwritten-models) for validation without Boost.JSON.

### Code Generation

The [embedded users server](examples/codegen/embedded_server.cpp) uses C++26 reflection
to register every operation in [users_api.yaml](examples/codegen/users_api.yaml)
with `builder.register_resource<api>(std::make_shared<users_resource>())`.
See [embedded resources](docs/codegen.md#register-an-embedded-resource) for
handler signatures and selecting a resource by name.

Use `warp_generate_stubs(TARGET users_server SPEC users_api.yaml OUTPUT_DIR generated)`
after declaring your application target. CMake generates annotated models and
one abstract interface per resource. Override its methods and call
`builder.register_resource(std::make_shared<users_service>())`. Methods run
inline unless the endpoint sets `async: true`, which generates an awaitable
return type. The [migration guide](docs/codegen.md#migrate-to-a-generated-server-interface)
covers existing adapters, direct registration and blocking work. The CLI also
supports generating headers ahead of time.

Related docs and examples:

- [Code generation guide](docs/codegen.md)
- [Example YAML spec](examples/codegen/users_api.yaml)
- [Generated-resource example](examples/codegen/users_resource_example.cpp)

Build the CLI:

```bash
cmake --build build --target warp_codegen_cli -j4
```

Generate headers:

```bash
./build/warp_codegen \
  --spec examples/codegen/users_api.yaml \
  --output-dir generated
```

### PostgreSQL Client

- `warp::db::postgres::connection_pool` wraps libpqxx and runs SQL work on a dedicated background thread pool
- construct the pool with an executor, then `co_await pool.query(...)` inside a route handler
- Warp spawns coroutine route handlers internally, so you do not need to call `boost::asio::co_spawn` yourself
- `query(...)` returns `boost::asio::awaitable<result>` and resumes on the awaiting coroutine's executor
- connection and SQL errors throw at `co_await`. Catch them there as in the
  [standalone PostgreSQL example](examples/consumer/postgres.cpp)
- an awaitable retains the pool implementation even if the pool object is
  moved or destroyed. Calling `query` on a moved-from pool throws immediately.

Example:

```cpp
.get<"/db/{id}">(
     [db_pool](warp::request req) -> warp::awaitable<warp::response> {
         auto id = req.path_param("id").value_or("");
         if (!is_integer(id)) {
             co_return warp::response::bad_request("id must be an integer");
         }

         try {
             auto result = co_await db_pool->query(
                 std::string("select ") + std::string(id) +
                 "::int as requested_id, current_database() as database_name");
             co_return warp::response::ok(
                 warp::body_builder()
                     .set("requested_id",
                          result.rows() > 0 ? std::string(result.value(0, 0)) : std::string(id))
                     .set("database_name",
                          result.rows() > 0 ? std::string(result.value(0, 1)) : std::string {})
                     .build());
         } catch (const std::exception &ex) {
             warp::log::error("Database query failed: {}", ex.what());
             co_return warp::response::server_error("Database query failed");
         }
     })
```

Obtain a `warp::db::postgres::result` from the pool. The constructor taking a
native libpqxx result is no longer public. Copies share the query data. Keep
one owning result alive while using views from `value()` or `column_name()`.

### Logging

Warp exposes a small `warp::log` wrapper over `spdlog`. In normal use you configure sinks through `warp::log::sink`, create a `warp::log::logger`, and optionally install it in two places:

- `logger.set_as_default()` for application-level `warp::log::info(...)` style logging
- `warp::server::server_builder::logger(...)` for Warp server internals such as listener/session/server error paths

Formatted calls such as `warp::log::info("port {:d}", port)` use compile-time
`std::format_string` checks. Define `std::formatter` for custom types. Migrate
fmt-only formatters and named arguments to standard formatters and positional
arguments. Pass runtime text as a single message or as an argument to `"{}"`.
Disabled levels skip formatting, though C++ still evaluates the arguments.
Formatter exceptions propagate to the caller. Sink patterns still use spdlog
syntax. Rebuild consumers after upgrading.

```cpp
#include <warp/warp.hpp>
#include <warp/server/server_builder.hpp>

int main() {
    auto app_logger = warp::log::logger::stderr_color("my-app");
    app_logger.set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");
    app_logger.set_level(warp::log::level::info);
    app_logger.set_as_default();

    auto server = warp::server::server_builder()
        .logger(app_logger)
        .get<"/health">([](const warp::request &) -> warp::response {
            return warp::response::ok("ok");
        })
        .build();

    warp::log::info("application startup");
}
```

`warp::server::server_builder::logger(...)` captures the logger object that server internals will use when `build()` runs. If you omit `.logger(...)`, `build()` captures the then-current `warp::log::default_logger()` instead. Later `warp::log::set_default_logger(...)` or `logger.set_as_default()` calls affect future default-log lookups and future server builds, but they do not retarget servers that were already built.

For a multi-sink logger that writes to both stdout and a file, see `examples/custom_logger_server.cpp` and run:

```bash
./build/examples/warp_custom_logger_server
```

That example uses:

```cpp
auto combined_logger = warp::log::logger("warp.custom_logger_server",
                                         {warp::log::sink::stdout_color(),
                                          warp::log::sink::basic_file("warp-custom-server.log", true)});
combined_logger.flush_on(warp::log::level::info);
combined_logger.set_as_default();

auto server = warp::server::server_builder()
    .logger(combined_logger)
    // routes...
    .build();
```

`warp::log::sink::basic_file("warp-custom-server.log", true)` truncates the file on startup so each run starts from a clean log. The file sink is otherwise buffered; the example enables `flush_on(info)` so `tail -f warp-custom-server.log` shows new requests before shutdown instead of only after buffered output is flushed later.

### Run The Example Server

`warp_example_server` is only built when `warp_BUILD_DB=ON`, because it includes the `/db/{id}` route. The `/hello` and `/ping` routes still work even if DB environment variables are not set.

For a local Dockerized PostgreSQL instance that also seeds the `exchanges` table used by the example route and DB benchmarks, see [docs/postgres-local.md](docs/postgres-local.md).

```bash
export WARP_DB_HOST=127.0.0.1
export WARP_DB_PORT=5432
export WARP_DB_USER=...
export WARP_DB_PASSWORD=...
export WARP_DB_NAME=...

./build/examples/warp_example_server
```

### Run The Custom Logger Example

`warp_custom_logger_server` is a dedicated logging example. It configures a logger with both stdout and file sinks, truncates `warp-custom-server.log` on startup, enables `flush_on(info)` so the file updates while the server is running, installs that logger as the default app logger, and passes it into `server_builder::logger(...)` so the server internals capture the same logger at build time.

```bash
./build/examples/warp_custom_logger_server
cat warp-custom-server.log
```

### Run Example Requests

```bash
./build/examples/warp_example_request /hello/Bob
./build/examples/warp_example_request '/hello?name=Bob' | jq
./build/examples/warp_example_request /ping | jq
./build/examples/warp_example_request /db/NYSE | jq
```

`warp_example_request` sends a raw HTTP target as `argv[1]`, not just a bare name.

Expected JSON for the query-string example:

```json
{
  "name": "Bob"
}
```

### Benchmarking

Compare synchronous, immediately completing and suspended handlers over HTTP and TLS with Google Benchmark.

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -Dwarp_BUILD_DB=ON \
  -Dwarp_BUILD_BENCHMARKS=ON \
  -Dwarp_BUILD_TESTS=OFF \
  -Dwarp_BUILD_EXAMPLES=OFF
cmake --build build --target warp_http_event_loop_benchmark -j4
./build/benchmarks/warp_http_event_loop_benchmark \
  --warp-benchmark-concurrency=500 \
  --warp-benchmark-client-threads=8 \
  --warp-benchmark-warmup=15s \
  --warp-benchmark-duration=60s \
  --benchmark_repetitions=3 \
  --benchmark_report_aggregates_only=true \
  --benchmark_counters_tabular=true
```

If you want the synchronous DB benchmark variant as well, configure with `-DWARP_BENCHMARK_SYNC_DB=ON`.

See [docs/benchmarking.md](docs/benchmarking.md) for benchmark setup, DB prerequisites, and interpretation notes.

### Additional Documentation

- [Threading model](docs/threading-model.md)
- [Registry and query routing](docs/registry.md)
- [Coroutines](docs/coroutines.md)
- [Benchmarking](docs/benchmarking.md)

### Roadmap

Start with the [C++26 and embedded YAML roadmap](docs/cpp26-roadmap.md) for Linux container builds, reflection and compile-time model creation. Then resume the [ordered implementation roadmap](docs/roadmap.md) for the remaining HTTP, SDK and protocol work.

Additional backlog

- AuthN/Z
- throttling based on available socket FDs on system
- metrics
- (m)TLS support
- fuzz targets for parser hardening
