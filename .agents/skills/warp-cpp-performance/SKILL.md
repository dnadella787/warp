---
name: warp-cpp-performance
description: Use when working on Warp's C++ runtime, routing, listeners, sessions, or other latency-sensitive infrastructure and you need repo-specific guidance for writing high-quality, modern, high-performance C++20 code.
---

# Warp C++ Performance

Use this skill for changes in `src/http/`, `include/warp/http/`, `src/db/`, or shared infrastructure that can affect latency, allocation behavior, shutdown safety, or concurrency.

This repo is also a learning vehicle for becoming a stronger C++ engineer. Do not optimize only for “passing tests.” Optimize for code that is production-defensible and educational in the right direction.

## Priorities

In order:

1. preserve correctness under concurrency and shutdown
2. avoid extra allocations and unnecessary ownership
3. keep public APIs clear and idiomatic C++20
4. preserve the existing architecture unless there is a measurable reason to change it
5. leave behind code and explanations that teach good systems-engineering habits

## Preferred Patterns

- prefer `std::string_view` or borrowed references in hot paths
- precompute and cache route metadata at registration/build time
- use explicit state machines for lifecycle/shutdown code
- keep lock scopes minimal; never hold a mutex across blocking calls like `join()`, long I/O, or condition waits that are not paired with the same lock discipline
- favor deterministic ownership over incidental `shared_ptr` growth
- use `std::optional`, `std::variant`, `enum class`, and constrained templates where they sharpen invariants
- prefer low-footprint data flow and narrow interfaces over heavyweight helper layers

## Avoid By Default

- copying request/path/query strings unless the copy is required for ownership
- broad `catch (...)` without restoring invariants
- extra coroutine wrapping when the caller can stay sync
- hidden heap allocations in per-request helpers
- introducing synchronization where immutable setup-time state would suffice
- replacing efficient code with “cleaner” abstractions that materialize strings, vectors, or maps repeatedly
- changes that make the code harder to reason about unless the performance win is clear and important

## Review Checklist

For every runtime change, check:

- does this add heap work on the request path?
- does this extend a mutex scope?
- can a callback/handler re-enter this code during shutdown?
- does this create a self-join, wait cycle, or notify-under-lock bug?
- are string decoding/splitting/parsing steps repeated unnecessarily?
- if a route/session/listener path changed, is there a regression test covering the edge case?

When answering the user, include the engineering lesson if it is useful:

- why a specific ownership model is safer
- why a lock boundary matters
- why a view-based API is cheaper than a copying API
- what modern C++ feature is helping and what cost it avoids

## Validation

Prefer the smallest useful test slice:

```bash
./build/tests/warp_http_unit_tests --gtest_filter='*Request*:*Registry*'
./build/tests/warp_http_smoke_tests
./build/tests/warp_http_integration_tests --gtest_filter='*Http*'
```

If you touch shutdown, session ordering, or socket behavior, run the relevant integration tests, not just unit tests.
