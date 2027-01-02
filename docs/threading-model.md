# Warp Threading Model

## Server Execution

Warp's HTTP server owns one `boost::asio::io_context` inside `server::server_impl`.

- `worker_threads(count)` controls how many background threads call `io_context::run()`
- the effective pool size is `max(1, count)`
- `server::run(true)` also runs the `io_context` on the caller thread
- `server::run(false)` leaves the work to the spawned worker threads only

All HTTP listeners, sessions, and route handlers execute on that shared `io_context` unless work is explicitly moved to another executor.

## Accept Loop

`server_builder::build()` creates the server implementation. The server owns it through a
shared pointer. A controller holds a weak pointer so it can safely request a stop after
the server has moved or do nothing after the implementation is gone.

The implementation builds a transport-specific [route runtime](../src/server/router/route_runtime.hpp)
with an immutable registry and prebound handler table. The [listener](../src/server/listener/http_listener.cpp)
and sessions share ownership of that runtime. The listener owns one TCP acceptor and starts
`accept_loop()` with `boost::asio::co_spawn`.

- the acceptor is created on `boost::asio::make_strand(io_context)`
- accepts are therefore serialized through the acceptor strand
- each accepted socket is rebound to its own strand with `boost::asio::make_strand(ioc_)`

That per-connection strand guarantees serialized access to a given session's socket state even when many threads are servicing the shared `io_context`.

## Session Execution

Each accepted socket gets one [HTTP session](../src/server/session/http_session.tpp).
Plain TCP starts I/O immediately. TLS starts I/O after a successful handshake.
Both use `start_io()` to spawn two coroutines on the socket strand.

- `read_loop()` parses requests and pauses at eight outstanding requests. Synchronous
  handlers run inline. Asynchronous handlers run via `co_spawn` and can suspend independently.
- `write_loop()` waits for the next sequence number and writes responses in request order.
  A completed final write releases a pipeline slot. Timers wake each loop when it can proceed.
- A close decision stops new reads. Warp writes through the closing response and discards
  later responses. TLS shutdown allows five seconds for the peer's `close_notify`.

### Header-first reads and 100 Continue

The session reads the headers first. The same Beast parser, connection buffer, 10,000-byte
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

The session stops reading on a framing error. If the connection is still writable, the
[request error policy](../src/server/session/policy/request_error.hpp) supplies an empty final response.
Malformed request lines, fields, framing and chunks receive 400. Exceeding the 10,000-byte body
limit receives 413, and exceeding Beast's header limit receives 431.

The response waits behind earlier requests in the normal write queue. An earlier close takes
precedence. Otherwise Warp closes after writing the error and ignores any trailing bytes.
Parsing failures bypass routing, typed binding, handlers and interceptors. A complete request
that fails application validation can still use keep-alive.

Peer EOF, including EOF partway through a request, allows earlier responses to drain without
adding an HTTP error. Cancellation, timeouts and transport failures never generate an HTTP response.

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
Each connection holds one shared reference to the immutable route table. A suspended handler retains
the session, so services survive cleanup of pending coroutine frames during shutdown. Dispatch borrows
the table without per-request reference counting. Applications coordinate shutdown of their own pools.

After routing and request interceptors, the input contract parses the request and runs any validator once.
A failure skips the user handler. On success, the binder moves the typed request into the call. The return
type selects execution at compile time.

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

- `sync_query` runs the database work on the calling thread and throws there
- `query` runs the same work on the pool's threads. Asio delivers the result
  or the original exception to the awaiting coroutine on its associated
  executor. The configured completion executor is the fallback.

Closing the pool wakes callers waiting for a connection. They receive a
pool-closed exception. Queries that already acquired a connection can finish.
Failed connections release their capacity so later queries can reconnect.

The result is that a route which reaches `co_await db_pool->query(...)` does not keep an HTTP worker blocked while the database round trip is in progress.

## Practical Consequences

- slow CPU-bound work still occupies an HTTP executor thread until it completes
- coroutine handlers improve utilization when they suspend on I/O
- different client connections can make progress concurrently on different worker threads
- the strand serializes execution on a connection while suspended handlers retain their request state

See [benchmarking.md](benchmarking.md) for handler and transport measurements.
