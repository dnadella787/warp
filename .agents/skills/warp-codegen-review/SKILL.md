---
name: warp-codegen-review
description: Use when reviewing or editing Warp's YAML-to-C++ codegen pipeline and you need a concrete reading order, invariants, and quality checks for parser, model, and emitter changes.
---

# Warp Codegen Review

Use this skill for changes under `src/codegen/`, `include/warp/codegen/`, generated route binding behavior, or codegen-related tests/docs.

The repo owner is using this project to learn C++ and build production-grade infrastructure. Review codegen with the same standard: generated output should be understandable, efficient, and grounded in solid engineering tradeoffs.

## Reading Order

Read files in this order unless you already know the subsystem:

1. `docs/codegen.md`
2. `src/codegen/codegen_cli.cpp`
3. `include/warp/codegen/generator.hpp`
4. `src/codegen/generator.cpp`
5. `include/warp/codegen/spec_parser.hpp`
6. `src/codegen/spec_parser.cpp`
7. `include/warp/codegen/model.hpp`
8. `src/codegen/model.cpp`
9. `src/codegen/data_class_emitter.cpp`
10. `src/codegen/resource_stub_emitter.cpp`
11. `include/warp/codegen/http_adapter.hpp`

## Mental Model

Keep the pipeline straight:

- parser builds `spec_ast`
- model builder normalizes into `api_model`
- emitters turn `api_model` into headers
- runtime adapter headers define how emitted types plug into Warp runtime behavior

When debugging a bug, identify which stage owns it before editing:

- parsing/diagnostics bug: `spec_parser`
- naming/schema/request/route semantics bug: `model`
- bad generated C++ shape: emitters
- generated/runtime integration bug: `http_adapter` or route registration

## Invariants

- parser diagnostics should carry precise spans
- normalized model names should be deterministic and collision-safe
- codegen route semantics should stay aligned with runtime route semantics
- emitted code should be valid, unsurprising C++20 and avoid fragile member-pointer tricks where a direct accessor works
- if generated sync handlers can stay sync, avoid routing them through avoidable async overhead
- generated code should not bloat the surface area or binary more than necessary for the capability provided
- prefer emission strategies that keep the generated output teachable to a human reader

## Example Anchors

Use these to ground your review:

- input spec: `examples/codegen/users_api.yaml`
- generated outputs: `examples/codegen/generated_api_types.hpp`, `examples/codegen/generated_api_resources.hpp`
- consumer: `examples/codegen/users_resource_example.cpp`

## Validation

Minimum useful checks for codegen work:

```bash
./build/tests/warp_http_unit_tests --gtest_filter='*SpecParser*:*Model*:*DataClassEmitter*:*ApiStubGenerator*:*ResourceEmitter*'
./build/tests/warp_http_integration_tests --gtest_filter='*Generated*'
```

If route generation semantics change, also check compile-only coverage and query-routing integration behavior.

When reporting findings or changes, call out:

- what stage of the pipeline owns the behavior
- whether the issue is about correctness, compile-time cost, binary size, runtime cost, or maintainability
- what a simpler or more idiomatic C++20 formulation would look like if relevant
