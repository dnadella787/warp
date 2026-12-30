# Warp Agent Guide

This file is local-only on purpose. It is meant to help future agents onboard quickly without encoding machine-specific paths or secrets.

## Ordered implementation roadmap

Read [docs/cpp26-roadmap.md](docs/cpp26-roadmap.md) and [docs/roadmap.md](docs/roadmap.md) before starting roadmap work. Check the linked GitHub issues for current status. Complete R01–R10 in order before resuming steps 01–16 unless the user explicitly changes priorities. When asked to pick up the next item, start with the lowest unfinished step in the prerequisite roadmap, then the lowest unfinished main step.

Step 12 keeps Boost.Beast internal. Step 16 extends Beast for HTTP/2. Do not add nghttp2 directly, transitively or through a wrapper.

## GitHub Issues

- For issue work, use the commit subject `Issue#<number>: <summary>`, for example `Issue#38: Read HTTP/1.1 headers first and support Expect: 100-continue`.
- Close each GitHub issue as completed once its acceptance criteria are met and verification passes.

## Project Intent

Performance and ease of use are equally critical. Aim for the expressive APIs of Java frameworks such as Micronaut and Spring while keeping CPU and memory consumption low. Generated request handlers are a model for this approach. Let users declare an endpoint once and generate the repetitive binding and validation code at build time.

The project is serving two goals at once:

- build something that could plausibly grow into production-grade infrastructure
- use that work to become a stronger C++ engineer

Agents should optimize for both. That means:

- prefer designs that are correct, explicit, and performant enough to defend in a real code review
- explain non-obvious choices, especially around ownership, lifetimes, templates, concurrency, coroutines, and performance tradeoffs
- avoid “just make it work” patches when they would teach the wrong lesson or bake in unnecessary cost
- favor small, rigorous improvements over clever but opaque abstractions

## Public APIs and Examples

- Keep public interfaces small. Make common tasks require little setup and keep optional features opt-in.
- Keep implementation dependencies out of public headers, signatures and exported build targets wherever possible. Check what a minimal consumer must include, install and link.
- Treat runnable examples as part of the public API. Add or update an example in `examples/` when introducing or changing a user-facing feature. Build it and exercise the affected behavior.
- Read the example from an application developer’s perspective. If it needs repetitive glue code or knowledge of Warp internals, revisit the interface.

## Repo Shape

- `src/server/`: runtime HTTP server, routing, listeners, sessions
- `src/codegen/`: YAML parser, normalized API model, header emitters, CLI
- `include/warp/`: public headers and codegen/runtime integration surface
- `tests/`: unit, smoke, integration, compile-only validation
- `examples/`: runtime example server/client plus generated-code example
- `docs/`: architecture notes, codegen docs, registry/threading docs

## C++ Bar

Target C++20 through the Linux baseline in R01. R02 upgrades Warp and its consumers to C++26. Prefer modern C++ that reduces ownership ambiguity and runtime cost:

- prefer `std::string_view`, `std::span`, and references for read-only hot-path inputs
- avoid hidden allocations in request-routing, parsing, and serialization paths
- prefer moving expensive work to construction/configuration time instead of per-request time
- keep exception boundaries narrow and state transitions explicit
- use coroutines when the code already models async I/O; do not force coroutine wrappers around simple sync code unless the surrounding abstraction requires it
- keep modules focused and extract small, reusable functions when they remove duplication or clarify ownership
- prefer concrete functions unless templates improve type safety, enable reuse across types or eliminate meaningful runtime work
- express nontrivial template constraints with C++20 concepts and keep type-independent work outside templates to limit compile time and binary size

When proposing or implementing changes, prefer patterns that help the repo owner learn durable C++ engineering habits:

- make invariants visible in types and state transitions
- prefer standard library facilities over bespoke machinery unless the bespoke path clearly wins on correctness or cost
- choose APIs that make ownership and mutation obvious
- if there is a meaningful tradeoff, state it plainly instead of hiding it behind “best practice” language

## Performance Bias

Treat `src/server/`, `include/warp/server/` and `include/warp/http/` as latency-sensitive. For changes that could materially affect resource use, compare CPU time per request, allocations and peak memory under equivalent workloads alongside latency and throughput.

Before changing hot-path code, check for:

- repeated string materialization
- repeated path/query splitting or decoding
- unnecessary `shared_ptr` traffic
- extra coroutine frames or needless type erasure
- oversized per-connection buffers and memory retained across requests
- per-request heap work that could be replaced with views, stack state, or precompiled metadata

If you improve readability at the cost of repeated allocation or extra synchronization, justify it explicitly.

## Codegen Map

Read codegen in this order:

1. `docs/codegen.md`
2. `src/codegen/codegen_cli.cpp`
3. `include/warp/codegen/generator.hpp` and `src/codegen/generator.cpp`
4. `include/warp/codegen/spec_parser.hpp` and `src/codegen/spec_parser.cpp`
5. `include/warp/codegen/model.hpp` and `src/codegen/model.cpp`
6. `src/codegen/data_class_emitter.cpp`
7. `src/codegen/resource_stub_emitter.cpp`
8. `include/warp/codegen/http_adapter.hpp`

For behavior changes, pair the code with:

- `examples/codegen/users_api.yaml`
- `examples/codegen/generated_api_types.hpp`
- `examples/codegen/generated_api_resources.hpp`
- `tests/unit/codegen/*`
- `tests/integration/generated_*`

## Generated Artifacts

Treat generated headers in `examples/codegen/` as outputs/examples, not as the canonical implementation. Prefer changing the parser/model/emitter/tests instead of hand-editing generated headers unless the user explicitly wants the example output refreshed.

## Validation

Prefer targeted validation over full rebuilds.

Useful commands:

```bash
cmake --build build -j4
ctest --test-dir build --output-on-failure
./build/tests/warp_http_unit_tests
./build/tests/warp_http_smoke_tests
./build/tests/warp_http_integration_tests
./build/tests/warp_http_db_integration_tests
```

For codegen work, start with:

```bash
./build/tests/warp_http_unit_tests --gtest_filter='*SpecParser*:*Model*:*Emitter*:*Generator*'
./build/tests/warp_http_integration_tests --gtest_filter='*Generated*'
```

For DB-backed local work:

```bash
./scripts/init_local_postgres.sh up
eval "$(./scripts/init_local_postgres.sh env)"
```

## Before Committing

Review the staged diff before every commit. For C++ changes, run both checks below.

1. Run `clang-format --dry-run --Werror` on changed C++ sources and headers using the repository’s `.clang-format`. Format affected code and recheck it.
2. Run `clang-tidy -p build` on affected translation units using `build/compile_commands.json`. For header changes, include a translation unit that exercises the changed code.
3. Fix diagnostics introduced by the change, rerun affected checks and review the staged diff again. Report any check that could not run and why.

## Editing Rules

- do not revert unrelated user changes in a dirty worktree
- prefer `rg` for discovery
- prefer `apply_patch` for manual edits
- keep docs links relative
- if you change runtime semantics, update docs and tests in the same pass
- if you change codegen semantics, update docs, unit tests, and at least one integration or compile-only test when possible
- when the code is subtle, leave future readers a short explanation of the reasoning, not just the mechanism
- when changing low-level behavior, explain the performance and footprint implications in the final response
