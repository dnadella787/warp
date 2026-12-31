# Warp Agent Guide

## Start here

Run commands from the checkout root. Edit on the host and build in the Linux
`dev` service. Docker Compose v2 supplies the pinned GCC/libstdc++ 16.2 image,
CMake 3.31 and Ninja. Warp requires C++26 reflection. Host AppleClang cannot
build it. CMake targets propagate the flags and check support at configure time.

```bash
git status --short --branch
docker compose up -d --build dev
docker compose exec -T dev cmake -S . -B /build/no-db -Dwarp_BUILD_DB=OFF
docker compose exec -T dev cmake --build /build/no-db
docker compose exec -T dev ctest --test-dir /build/no-db --output-on-failure
```

The mount at `/warp` is read-only. Use `/build/no-db` or `/build/db` inside
the container for generated files, binaries and `compile_commands.json`.
Docker volumes retain both builds and `/ccache` across restarts. Use
`docker compose down` to stop the service and keep the caches.
See the [Linux guide](docs/linux.md) for debugging, dependency versions and
installed consumers. See [Validation](#validation) for targeted and CI commands.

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

Target C++26. Prefer modern C++ that reduces ownership ambiguity and runtime cost.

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
4. `src/codegen/spec_parser.hpp` and `src/codegen/spec_parser.cpp`
5. `include/warp/codegen/detail/model.hpp`, `include/warp/codegen/detail/model_builder.hpp` and `include/warp/codegen/contract.hpp`
6. `src/codegen/data_class_emitter.cpp`
7. `src/codegen/resource_stub_emitter.cpp`
8. `include/warp/codegen/http_adapter.hpp`

For handwritten models, start with [the users example](examples/consumer/users.cpp).
`include/warp/model.hpp` discovers annotated fields, `include/warp/validation.hpp`
checks constraints, and `include/warp/json.hpp` enables Boost.JSON conversion.
Generated and handwritten models share the field descriptors. Keep structural
conversion separate from validation.

For behavior changes, pair the code with:

- `examples/codegen/users_api.yaml`
- `examples/codegen/generated_api_types.hpp`
- `examples/codegen/generated_api_resources.hpp`
- `tests/unit/codegen/*`
- `tests/integration/generated_*`

## Generated Artifacts

Treat generated headers in `examples/codegen/` as outputs/examples, not as the canonical implementation. Prefer changing the parser/model/emitter/tests instead of hand-editing generated headers unless the user explicitly wants the example output refreshed.

## Validation

Prefer targeted validation. After configuring the build above, use these
commands for codegen and model changes.

```bash
docker compose exec -T dev cmake --build /build/no-db --target warp_http_unit_tests warp_http_integration_tests warp_validation_allocations
docker compose exec -T dev ctest --test-dir /build/no-db --output-on-failure -R 'SpecParser|Model|Emitter|Generator|JsonObjectContract|Validation|Generated|TypedEndpoint'
```

For the [CI workflow](.github/workflows/linux.yml), the baseline script builds
all targets, rejects skipped tests, runs examples and checks a staged install.
The first command works without PostgreSQL. Start the fixture on the host
before running the DB variant. Compose passes its settings to `dev`.

```bash
docker compose exec -T dev bash scripts/linux_baseline.sh OFF
./scripts/init_local_postgres.sh up
docker compose exec -T dev bash scripts/linux_baseline.sh ON
```

## Before Committing

Review the staged diff before every commit. For C++ changes, run both checks below.

1. Run `clang-format --dry-run --Werror` on changed C++ sources and headers using the repository’s `.clang-format`. Format affected code and recheck it.
2. Run `clang-tidy` on affected translation units with the matching compilation database, e.g. `-p /build/no-db` inside Linux. For header changes, include a translation unit that exercises the changed code. The image does not bundle clang-tidy and some Clang versions lack `<meta>`. Report any coverage gap and verify reflection with the pinned GCC build.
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
