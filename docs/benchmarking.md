# Benchmarking

The Google Benchmark executable drives a Warp server over loopback TCP. Use the
`/ping` cases to compare handler costs over HTTP and TLS. All three return the
same JSON. The sync handler returns inline, the immediate coroutine uses
`co_return`, and the suspended coroutine awaits `asio::post` to force a scheduling
turn without a timer or external service.

## Session evaluation for [#47](https://github.com/dnadella787/warp/issues/47)

The baseline used both session implementations in one Release build on a 12-core
Apple Silicon Mac running macOS 15.5, with Clang 22.1.2, C++20, `-O3 -DNDEBUG`,
Boost 1.90 and OpenSSL 3.6.2. Both paths shared the same 9,798,016-byte
`libwarp_http.dylib` and 2,032,352-byte benchmark executable. File sizes include
symbols. These are shared build costs, so there is no separate per-mode file size.

Four server workers and eight client threads ran in the same process. Each client
kept one request in flight on a persistent connection. Each case ran in a fresh
process with three repetitions, each with 500 ms of warmup and 2 s of measurement.
To reproduce the baseline, use commit `95f1e73` and run the following in Bash.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -Dwarp_BUILD_DB=ON \
  -Dwarp_BUILD_BENCHMARKS=ON -Dwarp_BUILD_TESTS=ON -Dwarp_BUILD_EXAMPLES=ON
cmake --build build -j4
exe=./build/benchmarks/warp_http_event_loop_benchmark
wc -c build/libwarp_http.dylib "$exe"
for n in 8 128; do
  for tls in off on; do
    for h in sync immediate suspended; do
      for prefix in BM_CallbackEventLoop_ BM_CoroutineEventLoop_; do
        "$exe" --warp-benchmark-concurrency="$n" --warp-benchmark-client-threads=8 \
          --warp-benchmark-warmup=500ms --warp-benchmark-duration=2s --benchmark_repetitions=3 \
          --benchmark_filter="${prefix}RoundTrip/handler:$h/concurrency:$n/tls:$tls/"
      done
    done
  done
done
```

Values are medians of three runs, with min–max throughput and the largest
sampled resident set across runs. Latencies are end to end. CPU, allocations
and memory include the client, server and latency samples. The benchmark counts
ordinary C++ `operator new` calls in the measurement window using a relaxed
atomic counter. It misses direct C allocations, aligned allocations and reuse
of cached coroutine frames. The counter adds some contention to both paths.
Short runs on a shared machine make small differences hard to interpret.

| Clients | Wire | Handler | Session | kreq/s (range) | p50 µs | p99 µs | CPU µs/req | new/req | Peak MiB |
|---:|---|---|---|---:|---:|---:|---:|---:|---:|
| 8 | HTTP | sync | Callback | 146.7 (119.9–147.6) | 51 | 107 | 37.3 | 13.00 | 28.5 |
| 8 | HTTP | sync | Coroutine | 142.2 (140.0–143.1) | 53 | 106 | 36.3 | 13.00 | 29.2 |
| 8 | HTTP | immediate | Callback | 139.6 (138.8–140.1) | 54 | 106 | 37.4 | 13.00 | 28.9 |
| 8 | HTTP | immediate | Coroutine | 127.3 (99.7–129.1) | 58 | 136 | 38.6 | 13.00 | 27.4 |
| 8 | HTTP | suspended | Callback | 114.8 (100.4–137.3) | 61 | 182 | 42.4 | 13.00 | 27.5 |
| 8 | HTTP | suspended | Coroutine | 115.5 (106.8–120.7) | 64 | 148 | 40.8 | 13.00 | 27.5 |
| 8 | TLS | sync | Callback | 95.2 (95.2–135.4) | 75 | 183 | 52.0 | 13.00 | 34.4 |
| 8 | TLS | sync | Coroutine | 121.7 (96.6–130.2) | 60 | 157 | 42.4 | 13.00 | 33.0 |
| 8 | TLS | immediate | Callback | 114.6 (107.8–126.1) | 66 | 146 | 45.4 | 13.00 | 31.6 |
| 8 | TLS | immediate | Coroutine | 123.6 (123.3–124.1) | 62 | 116 | 41.5 | 13.00 | 33.5 |
| 8 | TLS | suspended | Callback | 129.6 (129.5–129.8) | 58 | 114 | 41.3 | 13.00 | 32.5 |
| 8 | TLS | suspended | Coroutine | 120.1 (120.0–121.7) | 63 | 119 | 41.6 | 13.00 | 32.7 |
| 128 | HTTP | sync | Callback | 193.4 (190.3–194.3) | 652 | 886 | 36.6 | 13.00 | 38.7 |
| 128 | HTTP | sync | Coroutine | 180.4 (152.7–181.3) | 706 | 888 | 36.3 | 13.00 | 37.3 |
| 128 | HTTP | immediate | Callback | 166.9 (164.1–172.2) | 763 | 923 | 34.8 | 13.00 | 36.9 |
| 128 | HTTP | immediate | Coroutine | 163.1 (161.6–169.7) | 782 | 1020 | 36.1 | 13.00 | 38.9 |
| 128 | HTTP | suspended | Callback | 171.4 (163.4–172.0) | 743 | 908 | 35.1 | 13.00 | 37.2 |
| 128 | HTTP | suspended | Coroutine | 159.7 (158.8–168.7) | 798 | 1020 | 35.3 | 13.00 | 37.4 |
| 128 | TLS | sync | Callback | 180.1 (177.3–180.6) | 699 | 973 | 39.5 | 13.00 | 81.3 |
| 128 | TLS | sync | Coroutine | 168.9 (160.8–169.3) | 753 | 951 | 38.3 | 13.00 | 79.3 |
| 128 | TLS | immediate | Callback | 163.1 (160.0–164.9) | 778 | 996 | 38.4 | 13.00 | 74.1 |
| 128 | TLS | immediate | Coroutine | 156.5 (146.2–161.3) | 813 | 1073 | 39.6 | 13.00 | 77.0 |
| 128 | TLS | suspended | Callback | 156.2 (155.2–157.3) | 811 | 1005 | 38.7 | 13.00 | 80.2 |
| 128 | TLS | suspended | Coroutine | 158.6 (151.4–159.2) | 801 | 1047 | 39.0 | 13.00 | 79.0 |

All 72 repetitions held target concurrency with zero measured failures.
Both paths passed the HTTP and PostgreSQL suites, including header-first parsing,
100 Continue, malformed requests, ordered pipelining, TLS and worker-initiated stop.
Source review confirmed both paths apply a 30-second request deadline across
header, interim response and body, and a 10,000-byte body limit.

**Decision.** Keep the coroutine session and both handler APIs. With 128
plain HTTP clients, callback sessions served about 193k synchronous requests
per second versus 180k for coroutine sessions. Results at eight clients varied
more. A posted continuation measures scheduling overhead alone. Database I/O
can dominate that cost and needs its own workload. Maintaining a single parser,
pipeline and shutdown path is worth the measured tradeoff for Warp.

With the same build settings, consolidation reduced `libwarp_http.dylib` to
5,338,992 bytes and the benchmark executable to 1,957,744 bytes. The table
compares the two original implementations. It does not measure the migrated build.

## Generated handler comparison

This local Release comparison used the [users API](../examples/codegen/users_api.yaml) before the typed
endpoint change (`6e7a85f`) and after it. Both builds used Clang 22.1.2, C++20 and `-O3 -DNDEBUG` on
macOS arm64.

| Measurement | Original binder | Shared binder |
|---|---:|---:|
| Time per call | 767.5 ns | 584.3 ns |
| Calls per second | 1.30 million | 1.71 million |
| Counted `operator new` calls per request | 18 | 9 |
| Users example executable | 516,552 bytes | 521,944 bytes |
| Executable after `strip -x` | 357,072 bytes | 356,832 bytes |
| Machine code in `__text` | 250,592 bytes | 248,084 bytes |

A temporary harness called the synchronous `bind_generated_endpoint` result with a prepared lvalue
request for `POST /users/alice?verbose=true&filter=all`, the trace header and a JSON body with both
name fields. Each call included binding, validation, a mixed-result handler returning typed success,
JSON serialization and response destruction. It excluded routing and network I/O. The table reports
the median of five alternating runs per build, each using the median of 11 batches of 50,000 calls.
The allocation counter covered ordinary C++ `operator new` calls.

Borrowing the raw request eliminates the synchronous copy of its headers, body and parameter maps.
Longer template symbols accounted for the increase in unstripped file size. The stripped file and
machine code both shrank.

## Benchmark Target

The current executable registers one case per handler, concurrency and transport.
For example, use `--benchmark_filter='BM_RoundTrip/handler:suspended/.*tls:on'`
to select suspended handlers over TLS. For the same load as the historical
comparison above, use `for prefix in BM_; do` in the inner loop.


Enable benchmarks at configure time:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -Dwarp_BUILD_DB=ON \
  -Dwarp_BUILD_BENCHMARKS=ON \
  -Dwarp_BUILD_TESTS=OFF \
  -Dwarp_BUILD_EXAMPLES=OFF
```

Build the benchmark:

```bash
cmake --build build --target warp_http_event_loop_benchmark -j4
```

If you are on Apple Silicon and your shell is running under Rosetta, use `arch -arm64` for configure, build, and run steps so the benchmark links against the native Homebrew libraries.

## Running The Load Test

Example:
`warp-benchmark-concurrency` is technically just the number of client side sessions spawned but each client side session creates a corresponding server side session too. You will end up creating 2 * `warp-benchmark-concurrency` sessions and using the same number of socket file descriptors. Check your system limits accordingly or the listener crash on occasion trying to create new sockets for incoming requests.

```bash
./build/benchmarks/warp_http_event_loop_benchmark \
  --warp-benchmark-concurrency=500 \
  --warp-benchmark-client-threads=8 \
  --warp-benchmark-warmup=15s \
  --warp-benchmark-duration=60s \
  --benchmark_repetitions=3 \
  --benchmark_report_aggregates_only=true \
  --benchmark_counters_tabular=true
```

Useful options:

- `--warp-benchmark-concurrency=...`
  - Single value: `1024`
  - List: `1k,5k,10k`
  - Range: `1k-5k:1k`
- `--warp-benchmark-client-threads=8`
  - Number of async load-generator shards. Keep this low enough to avoid client-side scheduling overhead.
- `--warp-benchmark-warmup=15s`
  - Warm-up interval before measurements start.
- `--warp-benchmark-duration=60s`
  - Measured interval for each repetition.
- `--warp-benchmark-connect-timeout=5s`
  - Connection establishment timeout.
- `--warp-benchmark-request-timeout=5s`
  - Per-request read/write timeout.

The shorter `--warp-bench-*` aliases are also accepted.

The same settings can also be supplied through environment variables:

- `WARP_BENCH_CONCURRENCY`
- `WARP_BENCH_CLIENT_THREADS`
- `WARP_BENCH_WARMUP`
- `WARP_BENCH_DURATION`
- `WARP_BENCH_CONNECT_TIMEOUT`
- `WARP_BENCH_REQUEST_TIMEOUT`

If you configure with `warp_BUILD_DB=OFF`, the benchmark target still builds, but only the `/ping` scenarios are compiled into the binary.

## PostgreSQL Benchmark Setup

The optional `GET /db/exchanges/nyse` benchmark queries the seeded NYSE row. Enable `WARP_BENCHMARK_SYNC_DB` to also measure blocking calls. These can stall HTTP workers long enough to delay client connections. The DB benchmark uses the same environment variables as the example server and integration tests:

```bash
export WARP_DB_HOST=127.0.0.1
export WARP_DB_PORT=5432
export WARP_DB_USER=...
export WARP_DB_PASSWORD=...
export WARP_DB_NAME=...
```

Only `WARP_DB_USER`, `WARP_DB_PASSWORD`, and `WARP_DB_NAME` are required. If they are not set, the DB benchmark entries are skipped.

For a local Dockerized PostgreSQL instance plus seeded `exchanges` data, use [postgres-local.md](postgres-local.md) or run:

```bash
./scripts/init_local_postgres.sh
```

## Methodology

The load generator maintains constant concurrency against an in-process server on `127.0.0.1`.

Each virtual client:

1. Opens a keep-alive TCP connection to the benchmark server.
2. Keeps at most one request in flight on that connection.
3. Immediately sends the next request after the previous response completes.
4. Continues until the measured duration ends.

The load generator is asynchronous and sharded across a configurable number of client threads so the benchmark can sustain thousands of concurrent clients without the benchmark client becoming a single-threaded bottleneck.

Each benchmark registration runs one warm-up phase plus one measured phase. Use Google Benchmark repetitions to collect multiple comparable runs with the same load shape.

## Metrics

Each run reports the following metrics.

- `throughput_req_per_s`
  - Completed requests per second across the measured interval.
- `successful_requests`
  - Successful measured requests.
- `failed_requests`
  - Measured failures across connection, write, read, and HTTP status errors.
- `error_rate_pct`
  - `failed_requests / (successful_requests + failed_requests) * 100`.
- `latency_p50_us`, `latency_p90_us`, `latency_p99_us`, `latency_max_us`
  - End-to-end request latency for measured responses.
- `connect_errors`, `write_errors`, `read_errors`, `response_status_errors`
  - Failure breakdown.
- `connected_min`, `connected_max`, `steady_concurrency_pct`
  - Whether the benchmark actually held the requested concurrency during the measured window.
- `proc_cpu_us_per_req`, `proc_cpu_pct`, `proc_new_calls_per_req`, `rss_peak_mib`
  - Benchmark-process resource usage, including both the client load generator and the in-process Warp server.

Latency percentiles are computed from the exact measured latencies for each run. That maximizes accuracy, at the cost of keeping one latency sample per completed measured request in memory until the run finishes.

This sample is only a sanity check. Re-run on an otherwise idle machine with longer durations and multiple repetitions before treating the numbers as representative.

## Design Notes

- Constant concurrency was chosen over constant request rate because it preserves the original round-trip comparison while removing the single-client serialization bottleneck.
- Each connection keeps one in-flight request instead of using deep HTTP pipelining. That avoids benchmarking a single socket's pipeline behavior instead of the server's ability to serve many concurrent clients.
- The benchmark registers a separate case per configured concurrency level, so `--benchmark_filter` can target specific scenarios and load levels after runtime argument parsing.
- `steady_concurrency_pct` should stay close to `100`. If it drops materially, the server or the client load generator could not sustain the requested concurrency for the full measured interval.

## Notes

- The benchmark uses real localhost sockets, so it must run in an environment where binding local ports is allowed.
- Very high concurrency values can exceed the process file-descriptor limit. If connection setup fails before the run starts, raise `ulimit -n`.
- The DB-backed benchmark also requires a reachable PostgreSQL instance with an `exchanges` table and a row for `exchange_code = 'NYSE'` if you want a successful `200 OK` response.
- Google Benchmark on this macOS setup could not determine CPU frequency metadata correctly and also failed to set thread affinity. Those warnings do not affect the measured wall-clock results.
- Re-run the benchmark on an otherwise idle machine if you want cleaner absolute numbers.
