# Warp Coroutines

## Purpose

Warp supports coroutine-based route handlers so user code can stay sequential while I/O remains non-blocking.

A route can return either:

- `warp::response`
- `warp::awaitable<warp::response>`

The builder selects a synchronous or asynchronous executor when you register a route.
Use `.build()` for both. Warp starts coroutine handlers for you.

```cpp
auto server = warp::server::server_builder()
    .get<"/health">([](const warp::request &) {
        return warp::response::ok();
    })
    .get<"/users">([](warp::request req) -> warp::awaitable<warp::response> {
        co_return co_await fetch_users(req);
    })
    .build();
```

Here `fetch_users` is an application function that returns `warp::awaitable<warp::response>`.
See the [example server](../examples/server.cpp) for a runnable PostgreSQL route.

## Internal flow

The [listener](../src/server/listener/http_listener.cpp) accepts each connection on a fresh strand.
After transport setup, the [session](../src/server/session/http_session.tpp) starts independent
read and write coroutines. The read loop parses a complete request, looks up its route and
dispatches the prebound executor.

A synchronous handler runs inline without a handler coroutine frame. An asynchronous handler
owns its request and can suspend while the read loop dispatches later requests. Both paths
run interceptors and queue completed responses for the write loop in request order.
The [threading model](threading-model.md) describes deadlines, pipelining and shutdown.

## What `co_await` Changes

`co_await` does not make CPU work faster by itself.

What it does do:

- lets a route suspend while waiting for I/O
- frees the HTTP worker thread to do other work
- avoids blocking the session executor on database or other asynchronous operations
- keeps route logic readable and sequential

The main gain is better thread utilization and throughput under I/O-heavy load.

## Database Example

`warp::db::postgres::connection_pool::query(...)` is a good fit for coroutine routes.

When a route does:

```cpp
auto result = co_await db_pool->query(sql);
```

the behavior is:

- the HTTP route coroutine suspends
- the blocking libpqxx work runs on the PostgreSQL pool threads
- when the query finishes, the coroutine resumes on the expected completion executor
- the route continues and eventually `co_return`s its response

That means the HTTP worker is not blocked by the database round trip.

## Performance Guidance

Coroutines help most when users apply them to I/O-bound work.

Good uses:

- database queries
- outbound HTTP or RPC calls
- multi-step request flows with several async waits

Poor uses:

- long CPU-heavy loops
- large blocking file reads
- expensive transformations with no suspension points
- libraries that block the calling thread and never yield to Asio

Practical rules:

1. Prefer async APIs inside coroutine routes.
2. Keep work before the first `co_await` small.
3. Move truly blocking work onto another executor or thread pool.
4. Expect ordered writes per connection even when handlers complete out of order.

## Connection-Level Behavior

Warp allows up to eight outstanding requests per TCP connection.

That means:

- one connection may have several route handlers running concurrently
- handlers may complete out of order
- responses are still written strictly in request order
- if the request path eventually closes the connection, Warp stops reading new requests and drains what is already accepted

See [benchmarking.md](benchmarking.md) for measurements of inline, immediately completing and suspended handlers.
