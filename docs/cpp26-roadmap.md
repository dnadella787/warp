# C++26 and embedded YAML roadmap

Complete **R01–R10** before resuming the [implementation roadmap](roadmap.md). Start with the first unfinished sub-issue in [tracker #54](https://github.com/dnadella787/warp/issues/54). GitHub records status, dependencies, acceptance criteria and verification for each step.

## Developer outcome

The target is a Linux container workflow in which an application embeds an existing Warp YAML spec, writes typed handlers and registers its resource. The compiler creates the models. Applications need no separate generator invocation or YAML file at runtime.

This example shows the [embedded server](../examples/codegen/embedded_server.cpp) interface for [users_api.yaml](../examples/codegen/users_api.yaml). The [codegen guide](codegen.md#register-an-embedded-resource) covers multi-resource documents and the existing generator.

```cpp
#include <warp/http/embedded.hpp>
#include <warp/server/server_builder.hpp>
#include <memory>

inline constexpr unsigned char users_yaml[] = {
#embed "users_api.yaml"
};
using api = warp::api<users_yaml>;

struct users_resource {
    api::response<"create_user"> create_user(api::request<"create_user"> request) {
        return {.body = {.id = 42, .active = true}};
    }

    api::response<"health"> health(api::request<"health">) { return {}; }
};

int main() {
    auto service = std::make_shared<users_resource>();
    auto server = warp::server::server_builder().register_resource<api>(service).build();
    server.run();
}
```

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
| R10 | [#64 — Complete the embedded YAML migration and retire external generation](https://github.com/dnadella787/warp/issues/64) |

## Migration decisions

- **Build environment.** Establish Linux builds on the current C++20 baseline first. Then require C++26, probe the reflection features Warp uses and propagate the requirements to installed consumers. Keep Linux build artifacts separate from host builds.
- **Model identity.** Parse and normalize the supported YAML subset during constant evaluation. Use `std::meta::define_aggregate` to complete types keyed by schema identity. Provide qualified lookup for duplicate operation names across resources and preserve wire names and source locations.
- **Shared behavior.** Handwritten annotated models and embedded models use the same JSON conversion, independent `warp::validate` operation and HTTP contracts. HTTP binding checks parameters before the body and skips the handler on failure. Standalone deserialization checks structure only.
- **Cutover.** Keep the current generator as a reference through R09. Compare diagnostics, build cost, runtime performance and installed consumers before removing generation steps in R10. Document migration from generated type names and aliases.

After [R10](https://github.com/dnadella787/warp/issues/64), resume with [step 03, the package audit](https://github.com/dnadella787/warp/issues/39). Preserve the completed HTTP and session work and the protocol decisions in the [original roadmap](roadmap.md#design-decisions).
