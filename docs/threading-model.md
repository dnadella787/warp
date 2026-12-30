# Warp Threading Model

## Server Execution

Warp's HTTP server owns one `boost::asio::io_context` inside `server::impl`.

- `worker_threads(count)` controls how many background threads call `io_context::run()`
- the effective pool size is `max(1, count)`
- `server::run(true)` also runs the `io_context` on the caller thread
- `server::run(false)` leaves the work to the spawned worker threads only

All HTTP listeners, sessions, and route handlers execute on that shared `io_context` unless work is explicitly moved to another executor.

## Event Loop Selection

Warp now supports two internal HTTP event-loop implementations:

- `warp::event_loop_mode::callbacks`
- `warp::event_loop_mode::coroutines`

The mode is selected through `warp::server::server_builder::build<...>()`. The default is `callbacks`.

At runtime, `server::impl` constructs either:

- [callback_listener.cpp](../src/server/listener/callback_listener.cpp) plus [callback_http_session.cpp](../src/server/session/callback_http_session.cpp)
- [coroutine_listener.cpp](../src/server/listener/coroutine_listener.cpp) plus [coroutine_http_session.cpp](../src/server/session/coroutine_http_session.cpp)

Before constructing either listener, `server::impl` also materializes a transport-specific [route_runtime.hpp](../src/server/router/route_runtime.hpp) object. That runtime owns the immutable route lookup registry plus the prebound executor table for the chosen session type. Listeners and sessions only borrow a `const` reference to it.

The public route API is the same in both modes.

## Accept Loop

Both listener implementations own one `boost::asio::ip::tcp::acceptor`.

- the acceptor is created on `boost::asio::make_strand(io_context)`
- accepts are therefore serialized through the acceptor strand
- each accepted socket is rebound to its own strand with `boost::asio::make_strand(ioc_)`

That per-connection strand guarantees serialized access to a given session's socket state even when many threads are servicing the shared `io_context`.

### Callback Listener

The callback listener:

- starts from `listener::run()`
- uses `boost::asio::dispatch(...)` onto the acceptor executor
- chains `async_accept(...)` through `do_accept()` and `on_accept(...)`

### Coroutine Listener

The coroutine listener:

- starts from `coroutine_listener::run()`
- launches `accept_loop()` with `boost::asio::co_spawn(...)`
- repeatedly `co_await`s `async_accept(...)`

## Session Execution

Each connection owns exactly one HTTP session object on its own socket strand.

Shared behavior across both session implementations:

- requests are read asynchronously with Beast
- synchronous handlers execute inline on the connection strand and coroutine handlers run via `co_spawn`
- multiple requests may be in flight on the same connection up to the internal pipeline limit
- responses are buffered and written strictly in request order
- once `Connection: close` is observed, Warp stops accepting new requests on that connection and drains what is already accepted

### Header-first reads and 100 Continue

Both sessions read the headers first. The same Beast parser, connection buffer, 10,000-byte
body limit and 30-second read deadline cover the entire request. The parser consumes any
buffered body bytes and leaves the next pipelined request in the buffer.

For HTTP/1.1 requests with `Expect: 100-continue`, Warp sends `100 Continue` only if more
body bytes are needed. The interim response waits behind earlier final responses and
keeps the same sequence number for the final response. Only a complete request reaches
routing and interceptors. HTTP/1.0 requests ignore the `100-continue` expectation.

Warp rejects unsupported expectations with 417 and closes the connection. Invalid framing
or a declared body over the limit takes precedence. A chunked upload can still receive
400 or 413 after the interim response. See [RFC 9110 §10.1.1](https://www.rfc-editor.org/rfc/rfc9110.html#section-10.1.1)
and the [curl example](../examples/codegen/README.md).

### Request parsing failures

Both sessions stop reading on a framing error. If the connection is still writable, the
[request error policy](../src/server/session/policy/request_error.hpp) supplies an empty final response.
Malformed request lines, fields, framing and chunks receive 400. Exceeding the 10,000-byte body
limit receives 413, and exceeding Beast's header limit receives 431.

The response waits behind earlier requests in the normal write queue. An earlier close takes
precedence. Otherwise Warp closes after writing the error and ignores any trailing bytes.
Parsing failures bypass routing, typed binding, handlers and interceptors. A complete request
that fails application validation can still use keep-alive.

Peer EOF, including EOF partway through a request, allows earlier responses to drain without
adding an HTTP error. Cancellation, timeouts and transport failures never generate an HTTP response.

### Callback Session

The callback session uses explicit state flags and completion handlers.

Important details:

- `http_session::maybe_read()` starts a new read only when:
  - shutdown has not started
  - the session is still accepting new requests
  - no read is already in progress
  - the connection has not reached the pipeline limit
- `http_session::on_read(...)` wraps the parsed Beast request as `warp::request`
- the route executor dispatches the matched sync or coroutine handler
- `on_handler_complete(...)` stores the finished response
- `do_write()` and `on_write(...)` flush responses in sequence order

This mode uses callbacks for the accept/session event loop, but route handlers may still be coroutines.

### Coroutine Session

The coroutine session moves the session control flow itself into coroutines.

Important details:

- `start()` launches `read_loop()` and `write_loop()` with `co_spawn(...)`
- `read_loop()` keeps reading requests until shutdown, `Connection: close`, or the pipeline limit blocks further reads
- synchronous handlers run in the read loop and coroutine handlers can suspend independently
- completed responses are inserted into the ordered response map
- `write_loop()` waits for the next sequence-ready response and `co_await`s `async_write(...)`
- `steady_timer` instances are used as wake signals so the read loop can pause at the pipeline limit and the write loop can sleep until a response becomes ready

This keeps the session logic itself sequential without changing user-facing handler code.

## Request and Route Handling

Incoming Beast requests are wrapped as `warp::request`.

The current `warp::request` type:

- inherits from `boost::beast::http::request<boost::beast::http::string_body>`
- parses the request target into:
  - `path()`
  - `query_params()`
  - `query_param(...)`
- stores route-specific path params injected later by the registry
- exposes `json_body()` and `try_json_body()` helpers

The registry matches the HTTP method, path and query constraints, then fills `path_param(...)` values.
The surrounding `route_runtime` dispatches the prebound sync or async executor for that `route_id`.

### Typed dispatch and ownership

At registration, [server_builder](../include/warp/server/server_builder.hpp) adapts handwritten and generated
[endpoints](../include/warp/http/endpoint.hpp) to the existing raw `route<RouteSpec>()` overload. The route
table stores the same `sync_handler` or `async_handler` used by raw HTTP routes. A service registration binds
the shared owner once. Concurrent connections can invoke that same service, so synchronize mutable shared state.

After routing and request interceptors, the input contract parses the request and runs any validator once.
A failure skips the user handler. On success, the binder moves the typed request into the call. The return
type selects execution at compile time, independently of the session mode.

- A synchronous binder borrows the raw request for the duration of the call. It creates no coroutine frame.
- A coroutine binder owns the raw request and keeps the parsed object alive until the awaited handler completes.
  References into either object must stay within that lifetime. When using `Endpoint::bind` directly, keep
  the returned callable alive through completion, as the server does for registered routes.

The output contract serializes typed results. A raw result inside `handler_result<T>` keeps its status,
headers and body. Both paths and binding errors inherit the request version and keep-alive preference.
Exceptions reach the normal session error handler. Response interceptors and the connection close policy
still run before the ordered write.

## Registry Concurrency Assumption

The registry is not internally synchronized.

Current code assumes:

- route runtimes are materialized during setup
- request processing performs reads only
- `add(...)` does not race with `find(...)`

Because of that, concurrent route lookup is fine as long as the route table is not being mutated at the same time.

## Database Integration

`warp::db::postgres::connection_pool` uses a dedicated `boost::asio::thread_pool` for libpqxx work.

- synchronous queries package work onto the database pool and block the caller until that work completes
- asynchronous queries package work onto the database pool and resume the awaiting coroutine on the configured completion executor

The result is that a route which reaches `co_await db_pool->query(...)` does not keep an HTTP worker blocked while the database round trip is in progress.

## Practical Consequences

- slow CPU-bound work still occupies an HTTP executor thread until it completes
- coroutine handlers improve utilization when they suspend on I/O
- different client connections can make progress concurrently on different worker threads
- socket I/O is still serialized per connection because each session runs on its own strand (request handling is not necessarily though)
- callback mode is currently the lower-overhead default for raw event-loop latency
- in either mode, suspended handlers can overlap on a connection and retain their request state until completion

For measured callback-vs-coroutine event-loop overhead, see [benchmarking.md](benchmarking.md).
