# Warp implementation roadmap

**Start with the [C++26 and YAML server generation roadmap](cpp26-roadmap.md)** ([tracker #54](https://github.com/dnadella787/warp/issues/54)). Its final step retains build-time generation of typed models and abstract server interfaces. It blocks [#39](https://github.com/dnadella787/warp/issues/39), the first unfinished step below. Steps 01, 02 and 11 are already complete.

After R10, follow steps **01–16 in order**, skipping completed work unless the project owner changes priorities. Check the [original GitHub issues](https://github.com/dnadella787/warp/issues?q=is%3Aissue%20in%3Atitle%20Roadmap%20sort%3Acreated-asc) for current status, acceptance criteria and verification.

| Step | Phase | GitHub issue |
| --- | --- | --- |
| 01 | HTTP correctness | [#37 — Return HTTP errors for malformed requests before closing the connection](https://github.com/dnadella787/warp/issues/37) |
| 02 | HTTP correctness | [#38 — Read HTTP/1.1 headers first and support Expect: 100-continue](https://github.com/dnadella787/warp/issues/38) |
| 03 | Foundation | [#39 — Make implementation dependencies private and audit the installed package](https://github.com/dnadella787/warp/issues/39) |
| 04 | Foundation | [#40 — Propagate PostgreSQL query failures to the awaiting coroutine](https://github.com/dnadella787/warp/issues/40) |
| 05 | Foundation | [#41 — Support base paths for servers, resources and YAML endpoints](https://github.com/dnadella787/warp/issues/41) |
| 06 | Foundation | [#42 — Carry request context through filters, handlers and logging](https://github.com/dnadella787/warp/issues/42) |
| 07 | Production operations | [#43 — Serve administrative routes on a separate listener](https://github.com/dnadella787/warp/issues/43) |
| 08 | Production operations | [#44 — Add liveness, readiness and dependency health checks](https://github.com/dnadella787/warp/issues/44) |
| 09 | Validation and middleware | [#45 — Validate reflected JSON request fields against regex patterns](https://github.com/dnadella787/warp/issues/45) |
| 10 | Validation and middleware | [#46 — Match request and response interceptors by path and regex](https://github.com/dnadella787/warp/issues/46) |
| 11 | Architecture | [#47 — Consolidate HTTP sessions into a single coroutine event loop](https://github.com/dnadella787/warp/issues/47) |
| 12 | Architecture | [#48 — Remove Boost.Beast types from Warp’s public HTTP interface](https://github.com/dnadella787/warp/issues/48) |
| 13 | SDK | [#49 — Implement an HTTP/1.1 client for typed endpoints](https://github.com/dnadella787/warp/issues/49) |
| 14 | SDK | [#50 — Expose a typed client SDK from embedded YAML contracts](https://github.com/dnadella787/warp/issues/50) |
| 15 | Protocol expansion | [#51 — Support WebSocket upgrades over HTTP/1.1 with Boost.Beast](https://github.com/dnadella787/warp/issues/51) |
| 16 | Protocol expansion | [#52 — Extend Boost.Beast for native HTTP/2 support without nghttp2](https://github.com/dnadella787/warp/issues/52) |

## Design decisions

- **Session model (11)**. Step 11 was taken ahead of steps 03–10. Warp uses one coroutine session for HTTP and TLS. Synchronous handlers run inline and asynchronous handlers can suspend independently. See the [evaluation](benchmarking.md).
- **Protocol boundary (12, 15, 16)**. Keep Boost.Beast behind Warp’s public HTTP API. Use it for HTTP/1.1 and WebSocket upgrades, then extend it with native HTTP/2 framing, HPACK and stream management. Do not introduce nghttp2 directly, transitively or through a wrapper.
