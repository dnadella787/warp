# C++26 and YAML server generation roadmap

Complete **R01–R10** before resuming the [implementation roadmap](roadmap.md). Start with the first unfinished sub-issue in [tracker #54](https://github.com/dnadella787/warp/issues/54). GitHub records status, dependencies, acceptance criteria and verification for each step.

## Developer outcome

The build generates annotated request, response and body types plus one abstract
C++ interface per YAML resource. Application developers implement the virtual
methods and register the implementation once. The server needs no YAML at runtime.

For example, set `async: true` on the `create_user` endpoint in
[users_api.yaml](../examples/codegen/users_api.yaml) and leave it off `health`.
The target generated interface in `generated_api` is shown below. Route
annotations are omitted here for clarity.

```cpp
struct users_resource {
    virtual ~users_resource() = default;
    virtual warp::awaitable<users_create_user_response>
    create_user(users_create_user_request request) = 0;
    virtual users_health_response health(users_health_request request) = 0;
};
```

The application includes the generated header and supplies the implementation.

```cpp
namespace api = generated_api;

struct users_service final : api::users_resource {
    warp::awaitable<api::users_create_user_response>
    create_user(api::users_create_user_request request) override {
        auto id = co_await repository.save(std::move(request.body));
        co_return api::users_create_user_response{.body = {.id = id, .active = true}};
    }

    api::users_health_response health(api::users_health_request) override {
        return {};
    }

    user_repository repository;
};

int main() {
    auto server = warp::server::server_builder()
                      .register_resource(std::make_shared<users_service>())
                      .build();
    server.run();
}
```

### Endpoint execution

| YAML endpoint setting | Generated return type | Execution |
| --- | --- | --- |
| Omitted or `async: false` | `T` | Inline on the HTTP worker |
| `async: true` | `warp::awaitable<T>` | May suspend while awaiting an operation |

`T` is the generated response type, including for empty responses. Each endpoint
chooses independently. Awaiting an operation does not move blocking work off
the HTTP worker automatically. Applications own any pool used to offload it.

## Ordered issues

| Step | GitHub issue |
| --- | --- |
| R01 | [#55 — Establish a reproducible Linux container build and C++20 baseline](https://github.com/dnadella787/warp/issues/55) |
| R02 | [#56 — Upgrade Warp and installed consumers to C++26 with reflection](https://github.com/dnadella787/warp/issues/56) |
| R03 | [#57 — Derive JSON conversion and independent validation from annotated models](https://github.com/dnadella787/warp/issues/57) |
| R04 | [#58 — Embed YAML and parse Warp’s supported syntax at compile time](https://github.com/dnadella787/warp/issues/58) |
| R05 | [#59 — Normalize embedded API schemas and check routes at compile time](https://github.com/dnadella787/warp/issues/59) |
| R06 | [#60 — Create typed request and response models with `std::meta::define_aggregate`](https://github.com/dnadella787/warp/issues/60) |
| R07 | [#61 — Bind handwritten and embedded endpoints with automatic validation](https://github.com/dnadella787/warp/issues/61) |
| R08 | [#62 — Resolve service handlers and register resources through reflection](https://github.com/dnadella787/warp/issues/62) |
| R09 | [#63 — Verify API parity, diagnostics and compilation costs at scale](https://github.com/dnadella787/warp/issues/63) |
| R10 | [#64 — Generate abstract server interfaces and integrate reflected binding](https://github.com/dnadella787/warp/issues/64) |

## Remaining work

R01–R08 are complete. The revised R10 scope below supersedes the original
proposal to retire the generator in issue #64. Retain build-time generation.

### R09 — Establish the baseline

Compare the existing generated and embedded paths for diagnostics, clean and
incremental build cost, request latency, CPU time, allocations and memory.
Record differences and use the results to evaluate R10.

### R10 — Generate the application contract

1. Parse the optional endpoint boolean `async` and retain it during normalization.
   Reject invalid values with the YAML location. Test omitted, false and true
   values together, including operations with empty responses.
2. Generate small, readable model declarations and abstract resource interfaces.
   Emit typed pure virtual methods, a virtual destructor and the annotations
   needed for routing, wire names, parameter sources and validation. Diagnose
   naming collisions and verify missing or mismatched overrides fail to compile.
3. Reuse reflected JSON conversion, validation, HTTP binding and dispatch.
   Resolve routes from the generated interface and retain the registered owner
   across suspension. Virtual dispatch is acceptable. Keep synchronous handlers
   inline and avoid emitting per-endpoint validator and serializer implementations.
4. Integrate generation with the application CMake target. Regenerate on YAML
   changes and expose the generated include directory automatically. Exercise
   the installed package, a mixed sync/async resource, multiple resources and
   a real listener after removing the input YAML.
5. Update the examples and migration guide. Compare the result with R09 before
   retiring any redundant adapters. Preserve the generator and document
   compatibility for existing embedded and handwritten applications.

### Follow-up — reusable schemas and enums

Extend the YAML schema model and build-time generator to support named reusable
schemas and enum values. Define models once under a shared schema section and
reference them from multiple request and response bodies (for example with
`$ref`), preserving one generated C++ type per schema identity. Support enums
as named or inline schemas, generate typed C++ enum values, and convert their
declared wire values to and from JSON with validation for unknown values. Cover
nested reusable objects, references across endpoints, and useful diagnostics for
unknown or recursive references. Keep this as follow-up work after R10 unless
the tracker establishes an earlier dependency.

## Migration decisions

- **Build environment.** Establish Linux builds on the current C++20 baseline first. Then require C++26, probe the reflection features Warp uses and propagate the requirements to installed consumers. Keep Linux build artifacts separate from host builds.
- **Embedded model identity.** Parse and normalize the supported YAML subset during constant evaluation. Use `std::meta::define_aggregate` to complete types keyed by schema identity. Provide qualified lookup for duplicate operation names across resources and preserve wire names and source locations.
- **Shared behavior.** Handwritten annotated models and embedded models use the same JSON conversion, independent `warp::validate` operation and HTTP contracts. HTTP binding checks parameters before the body and skips the handler on failure. Standalone deserialization checks structure only.

After [R10](https://github.com/dnadella787/warp/issues/64), resume with [step 03, the package audit](https://github.com/dnadella787/warp/issues/39). Preserve the completed HTTP and session work and the protocol decisions in the [original roadmap](roadmap.md#design-decisions).
