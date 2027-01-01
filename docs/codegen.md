# YAML Stub Generation

Warp includes a code generation pipeline that turns a constrained YAML API description into:

- JSON request/response body structs and scoped enums
- typed endpoint request envelopes
- one abstract server interface per resource, with annotated route methods
- `warp::http::endpoint` aliases for individual registration

## Creating types from embedded YAML

Put the byte array and API alias in a shared header beside the YAML file.
The compiler creates ordinary aggregates with named members. The
[caller](../examples/consumer/embedded_main.cpp) and
[handler](../examples/codegen/embedded_users.cpp) compile separately and
share the same [declaration](../examples/codegen/embedded_users.hpp).

```cpp
#include <warp/api.hpp>

inline constexpr unsigned char users_yaml[] = {
#embed "users_api.yaml"
};
using api = warp::api<users_yaml>;

inline api::response<"create_user"> create_user(api::request<"create_user"> request) {
    return {.body = {.id = 42, .active = !request.body.name.empty()}};
}
```

Use one `inline constexpr` array across translation units. Each array and
extent pair identifies a distinct API, even for identical YAML. If you append
a sentinel, use `warp::api<users_yaml, sizeof(users_yaml) - 1>`. For repeated
operation names, qualify the lookup with the resource name, for example
`api::request<"admin", "health">` and `api::request<"users", "health">`.

Initialize with braces, for example `api::response<"create_user"> result{};`.
This zeroes numeric fields and sets booleans to false. Default initialization
with `result;` leaves scalar members uninitialized. Optional members use
`std::optional` and start disengaged. Arrays own their elements in
`std::vector`. Parameters appear in declaration order, followed by `body`
when declared. A response without a body is an empty aggregate.

Use `warp::validate(request)` to check parameters and nested body fields.
Errors use wire names and array indices, such as `body.rows[1][0].item-id`.
Constraints on scalar array elements live on the containing member. Validate
the envelope for primitive or array bodies so those rules are available.
Parameter members carry `warp::codegen::parameter_location` annotations.
Method, route, status and body policies are available via `api::contract`.

For JSON, include `<warp/json.hpp>` and link `warp::warp_json`. Convert the
payload with `boost::json::value_from(result.body)` or
`boost::json::value_to<decltype(result.body)>(json)`. Conversion checks
structure independently of validation. Standalone models need only
`<warp/api.hpp>` and the installed `warp::warp_cxx26` target.

## Reading an embedded spec

With the [Linux C++26 build](linux.md), include this header beside the YAML
file. The [users example](../examples/codegen/embedded_users.hpp) reads the
same spec as the CLI.

```cpp
#pragma once
#include <warp/codegen/contract.hpp>

inline constexpr unsigned char yaml[] = {
#embed "users_api.yaml" suffix(,)
    0};

inline constexpr auto contract = warp::codegen::normalize_embedded_yaml({yaml, sizeof(yaml) - 1});
static_assert(contract.operations.size() == 2);
static_assert(contract.operation("create_user").status == 201);
static_assert(contract.operation("users", "health").status == 204);
```

The extra byte keeps the array valid for an empty file. The explicit extent
excludes it. The parser consumes exactly the supplied bytes, accepts CRLF
and permits a final line without a newline. A missing file fails at
`#embed`. Empty or comment-only input fails at line 1, column 1. GCC reports
the parser's diagnostic in the exception message during constant evaluation.

The contract uses the CLI's normalization rules. An operation is identified
by its resource and operation names within one document. Use the original
names for lookup. A short name must be unique across resources. For example,
the [overloaded fixture](../tests/fixtures/codegen/overloaded_handler_api.yaml)
requires `contract.operation("admin", "health")` or
`contract.operation("users", "health")`. The compiler rejects a missing or
ambiguous lookup. Two documents may use the same names independently.

Operations expose the sanitized handler name, method, path, parameters,
request and response body modes, body types and response status. Follow
`element` through each array layer. An object's `object_name` identifies its
entry in `contract.schemas`. Fields preserve wire names, C++ member names,
required flags and source positions. Numeric and length bounds live on the
scalar type, including array elements. A null bound means no limit.

The compiler checks parameter declarations, body restrictions, validation
ranges, identifier collisions and route ambiguity. A required query parameter
makes a route query-aware. Within a method and path group, other routing keys
omitted by that variant are forbidden. A variant with only optional parameters
can serve as the single fallback. Handwritten exact-value constraints and
embedded routes use the same ambiguity checks. YAML syntax is unchanged.

The [installed consumer](../examples/consumer/main.cpp) reads a resource name
from the contract. Strings, nested types and lists use compiler-owned static
storage. The lower-level `parse_embedded_yaml` in
`<warp/codegen/embedded_yaml.hpp>` returns a temporary owning tree that must be
consumed within constant evaluation. Neither path parses YAML at startup or
per request. For bulk registration, [register an embedded resource](#register-an-embedded-resource).

Embedded input is limited to 256 KiB. Both paths allow up to 8,192 nonblank,
noncomment lines and 64 nested blocks. Compiler evaluation budgets can impose
lower limits. Quoting protects embedded `#` and `:` characters. Backslashes
are preserved, including before escaped double quotes in double-quoted text.

## YAML format

Top-level forms:

- `resources:` for explicit resource grouping
- `name:` + `endpoints:` for a single default resource
- optional `schemas:` mapping for [reusable schemas](#reusable-schemas)
- optional `cpp_namespace:` to control the generated C++ namespace
- optional `namespace:` as an alias for `cpp_namespace:`

Example:

```yaml
cpp_namespace: generated_api
schemas:
  User:
    type: object
    fields:
      - name: name
        type: string
        min_length: 3
      - name: nickname
        type: string
        required: false
        max_length: 5
resources:
  - name: users
    endpoints:
      - name: create_user
        async: true
        method: POST
        path: /users/{user_id}
        request:
          parameters:
            - name: user_id
              in: path
              type: string
              min_length: 3
            - name: verbose
              in: query
              type: bool
              required: false
            - name: filter
              in: query
              type: string
              required: false
              min_length: 2
            - name: x-trace-id
              in: header
              type: string
              min_length: 3
          body:
            $ref: User
        response:
          status: 201
          body:
            type: object
            fields:
              - name: id
                type: int64
              - name: active
                type: bool
              - name: user
                $ref: User
                required: false
      - name: health
        method: GET
        path: /health
        response:
          status: 204
```

Schema rules:

- Primitive types: `string`, `int64`, `double`, `bool`
- Object schemas use `type: object` with `fields:`
- Array schemas use `type: array` with `items:`
- [Generated enums](#generated-enums) use `type: enum` with a block list of string `values`
- Request parameters must be primitive
- Path parameters must be present in both the route path and the request parameter list
- Validation rules are supported on request parameters and request JSON body fields:
  `min`, `max`, `min_length`, `max_length`
- Use finite decimal bounds for embedded YAML. The CLI also accepts legacy
  hexadecimal floating-point bounds. Double bounds retain round-trip precision.
- Invalid rule/type combinations and inverted ranges are rejected during model normalization
- Nullable schemas are reserved for future support and currently rejected during model normalization
- Generated type names and route-adapter aliases use `snake_case`
- Generated C++ member names are sanitized to valid identifiers while preserving the wire name for binding, for example `x-trace-id` becomes `x_trace_id`

### Reusable schemas

Define a schema once under `schemas` and use `$ref` with its exact, case-sensitive
key anywhere a body, field or array item accepts a schema. References are local
to the document and can point forward. In the [users example](../examples/codegen/users_api.yaml),
the request body and the optional response member both use `generated_api::user`.
The handler can move the submitted value directly into the response.

```yaml
schemas:
  Team:
    type: object
    fields:
      - name: members
        type: array
        items:
          $ref: User
  User:
    type: object
    fields:
      - name: id
        type: int64
endpoints:
  - path: /teams
    method: POST
    request:
      body:
        $ref: Team
    response:
      body:
        $ref: Team
  - path: /users
    response:
      type: array
      items:
        $ref: User
```

This generates one `team` and one `user` in the default namespace `generated`.
Each named object has its own C++ type, even when two definitions have identical
fields. A reference to another definition is an alias. Scalars and arrays keep
their ordinary C++ types and constraints. The embedded API shares the same
resolution rules and reuses the corresponding aggregate within one API.

Put constraints on the definition. A field can still specify `name` and
`required` alongside `$ref`. Combining a reference with an inline definition,
giving a mapping entry a second name, or generating colliding C++ names fails
the build. Warp checks unused definitions too. An unknown reference or a cycle
through fields, arrays or aliases reports the offending reference's YAML location.
Each expanded schema path can contain up to 64 nodes, counting references as
well as the definitions they point to. This also bounds chains of flat aliases.
Schema reuse shares the type. Each object field still owns its value. Repeating
large nested objects in several fields can quickly multiply the size of a request.

### Generated enums

Use the [orders API](../examples/codegen/orders_api.yaml) as a starting point.
Declare an enum under `schemas` to share its type. An inline enum gets a type
based on its position, such as `order_priority` for the field below.

```yaml
schemas:
  OrderState:
    type: enum
    values:
      - in-progress
      - shipped
  Order:
    type: object
    fields:
      - name: state
        $ref: OrderState
      - name: priority
        type: enum
        values:
          - normal
          - next-day
      - name: history
        type: array
        items:
          $ref: OrderState
```

The [generated declarations](../examples/codegen/generated/orders_types.hpp)
use the same `order_state` for the current state, every history entry and
the response body of `POST /orders/state`. The C++ identifiers use snake case.
Keywords and enum names that conflict with the toolchain's `linux`, `unix`,
`errno` or `math_errhandling` macros get a trailing underscore.
The JSON strings preserve the original spelling and case.

```cpp
using generated_orders::order_state;
auto state = boost::json::value_to<order_state>(boost::json::value("in-progress"));
assert(state == order_state::in_progress);
assert(boost::json::value_from(state) == "in-progress");
```

List each nonempty string once. Two strings that produce the same C++ identifier,
such as `next-day` and `next_day`, are ambiguous and fail generation. An
unrecognized JSON string or a non-string value fails conversion. HTTP binding
returns 400 with `json_schema_mismatch` before the handler runs. Serialization
also rejects invalid values created by casting an integer to the enum.
The generator marks objects containing enums so arrays of those objects
preserve the enum diagnostic. Errors omit the rejected text when it contains
a null byte or exceeds 64 bytes.
Membership is checked during conversion. Call `warp::validate` separately for
field constraints.

Use `warp_generate_stubs` or `warp_codegen` for documents with enums.
The embedded `warp::api` path creates aggregates and cannot declare the
named enumerators. It diagnoses enum schemas at compile time. Existing embedded
documents, handwritten models and primitive path, query and header parameters
keep their current behavior.

## Ahead-of-time generation with the CLI

Build the CLI:

```bash
cmake -S . -B build
cmake --build build --target warp_codegen_cli -j4
```

After `cmake --install`, the binary is installed as `bin/warp_codegen`.

Generate headers into a source-controlled or shared output directory:

```bash
./build/warp_codegen \
  --spec examples/codegen/users_api.yaml \
  --output-dir generated
```

Optional CLI flags:

- `--namespace <cpp-namespace>` overrides the namespace from the YAML file
- `--model-header <filename>` changes the generated request/response header name
- `--resource-header <filename>` changes the generated resource-base header name

This is the preferred path when you want to generate code once, review it, and check the headers into your own repository.

## Compile-time generation with CMake

The package exposes a `warp_generate_stubs(...)` CMake function. It is available:

- automatically after `add_subdirectory(...)` on the warp source tree
- after `find_package(warp CONFIG REQUIRED)` from an installed package

Use the [Linux C++26 toolchain](linux.md) for both the generator and the application.
Ship the YAML alongside the application sources. The installed package supplies
the CLI and CMake helper. The executable needs neither the CLI nor the YAML at
runtime. For a runnable project see the [installed consumer](../examples/consumer/CMakeLists.txt).

```cmake
find_package(warp CONFIG REQUIRED)
add_executable(users_server server.cpp)
target_link_libraries(users_server PRIVATE warp::warp_http)
warp_generate_stubs(TARGET users_server SPEC users_api.yaml OUTPUT_DIR generated)
```

Declare the application target first. CMake adds the generation dependency
and private include directory, and regenerates on changes to the YAML or CLI.
You can also call the helper from a subdirectory after declaring the target.
Use distinct output paths when generating several documents. When the target
does not yet exist, the helper still creates a standalone custom target for
projects that explicitly manage dependencies and include directories.

`warp_generate_stubs(...)` supports:

- required: `TARGET`, `SPEC`, `OUTPUT_DIR`
- optional: `NAMESPACE`, `MODEL_HEADER`, `RESOURCE_HEADER`
- optional output variables: `OUT_MODEL_HEADER`, `OUT_RESOURCE_HEADER`
- optional extra dependencies: `DEPENDS`

Use this path when the generated headers should live in the build tree and stay in sync with the YAML spec automatically.

## Migrate to a generated server interface

For [users_api.yaml](../examples/codegen/users_api.yaml), the default output
names are `generated_api_types.hpp` and `generated_api_resources.hpp`.
Include the resource header and override every method in `generated_api::users_resource`.
A missing method leaves the implementation abstract. Use `override` to catch an
incorrect request type or return type at the declaration. The generated header
parenthesizes method names to prevent macro expansion. For an operation named
`assert`, use the same spelling `Response (assert)(Request) override` in your service.

```cpp
#include "generated_api_resources.hpp"
#include <boost/asio/post.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <memory>

namespace api = generated_api;

struct users_service final : api::users_resource {
    warp::awaitable<api::users_create_user_response>
    create_user(api::users_create_user_request request) override {
        co_await boost::asio::post(boost::asio::use_awaitable);
        co_return api::users_create_user_response{.body = {.id = 42, .active = !request.body.name.empty()}};
    }

    api::users_health_response health(api::users_health_request) override { return {}; }
};

int main() {
    auto server = warp::server::server_builder()
                      .register_resource(std::make_shared<users_service>())
                      .build();
    server.run();
}
```

Each operation takes its generated request by value. Omit `async` or set
`async: false` for an inline method returning the generated response, including
an empty response for 204. Set `async: true` for `warp::awaitable<Response>`.
The example posts a continuation to demonstrate suspension. Applications own
any pool used for blocking work. A coroutine can still block the HTTP worker.

Warp reflects the interface's endpoint annotations during compilation. At
registration, the builder retains a shared owner and binds the virtual members.
Register one implementation for each resource. A null owner is rejected. The
handler can use its request and service state across suspension. JSON conversion
and validation use the same field annotations as handwritten models. A failed
constraint skips the handler and returns 400, including a direct scalar body
outside its declared range. Standalone JSON conversion checks structure only.

Regenerate both headers together. The generated model names, endpoint aliases,
individual `route<Endpoint>` registration and `users_api_routes<Service>`
adapters remain available. Keep those adapters for existing overloaded or
mixed-result handlers. When adopting the interface, match its exact return
type and replace the adapter registration with the owner as above. Register a
route only once. Handwritten models and `register_resource<api>` with embedded
YAML keep their existing handler rules. The `async` setting selects the generated
virtual signature. Embedded registration still discovers the actual return type.
See the [comparison](api-parity.md) for costs and compiler limits.

## Programmatic generation

The generator library API remains available when you want to embed generation into your own tools:

```cpp
#include "warp/codegen/generator.hpp"

#include <fstream>

int main() {
    auto generated = warp::codegen::api_stub_generator().generate_from_file("users_api.yaml");
    std::ofstream("generated_api_types.hpp") << generated.model_header;
    std::ofstream("generated_api_resources.hpp") << generated.resource_header;
}
```

## One service, two contract definitions

The [C++ items API](../examples/typed_items.hpp) and [items YAML](../examples/codegen/items_api.yaml)
define the same two routes. `POST /items/42?publish=true` takes an `x-trace` header and a JSON string body.
`GET /health` returns an empty 204. The [integration tests](../tests/integration/typed_endpoint_integration_test.cpp)
exercise both definitions on the same HTTP session implementation.

### Define contracts in C++

The [handwritten example](../examples/typed_items.hpp) uses
`<warp/http/reflected.hpp>` to derive a request contract from member annotations.

```cpp
namespace http = warp::http;

struct create_request {
    [[= http::path_param, = warp::minimum{1}]] std::int64_t id;
    [[= http::query_param]] bool publish;
    [[= http::header_param, = warp::wire_name{"x-trace"}]] std::string x_trace;
    std::string body;
};

using items_create_endpoint_spec = http::endpoint<
    http::route_spec<http::method::post, "/items/{id}", http::required_query<"publish">>,
    http::reflected_request<create_request>,
    http::response_contract_traits<create_response>>;
```

- Use a default-constructible aggregate without base classes. Each parameter has one
  location. Its wire name defaults to the member name. Query and header members
  can be optional. A member named `body` without a parameter location consumes
  the entire JSON body. Annotate JSON objects with `[[= warp::model{}]]`.
- Route selection happens before binding. In this example a missing `publish`
  misses the route (404). A matching route with an invalid boolean returns 400.
- Warp binds parameters in declaration order and converts the body once. Structural
  errors, including malformed JSON (400) and unsupported media types (415), take
  precedence over constraints. After binding, Warp validates parameters in order
  and then the body, even when `body` appears first in the struct. A violation
  skips the handler and returns 400 with code `constraint_violation` and a wire
  path such as `items[1].display-name`.
- For additional checks, wrap the input in
  `http::validated_request_contract<http::reflected_request<create_request>, Validator>`.
  Give the validator a `request_type` and a static `validate(const request_type &)`
  returning `std::optional<http::binding_error>`. Explicit `http::request_fields`
  bindings and custom parse contracts retain their existing behavior.
- For a result with a static `status_code` and a `body` member, use `http::json_response_contract<T>`.
  For custom JSON output, specialize `warp::http::response_contract_traits<T>` or pass a contract with
  `response_type`, `status_code`, `has_body = true` and a static `body(response_type &&)` accessor.
  The returned value must support Boost.JSON conversion. For an empty response, give the result a
  static `status_code` and use `http::empty_response_contract<T>`.

### Bind an embedded operation

Include `<warp/http/embedded.hpp>` and `<warp/server/server_builder.hpp>` and
link `warp::warp_http`. To register the free function above, write

```cpp
using create = warp::http::embedded_endpoint<api, "create_user">;
warp::server::server_builder builder;
builder.route<create>(create_user);
```

For repeated operation names use `embedded_endpoint<api, "users", "health">`.
The endpoint uses the YAML method, path, query constraints, response status and
body policy. It applies the same automatic input checks as the handwritten
contract. Response serialization runs independently of validation. Call
`warp::validate(result)` explicitly if you need to check a response.

### Register an embedded resource

The [users server](../examples/codegen/embedded_server.cpp) registers both
operations from [users_api.yaml](../examples/codegen/users_api.yaml) in one call.
Use the same includes and link target as for an individual operation.

```cpp
struct users_resource {
    api::response<"create_user"> create_user(api::request<"create_user"> request) {
        return {.body = {.id = 42, .active = !request.body.name.empty()}};
    }
    api::response<"health"> health(api::request<"health">) { return {}; }
};

warp::server::server_builder builder;
builder.register_resource<api>(std::make_shared<users_resource>());
```

For a document with multiple resources, supply the original YAML resource
name on each call. Only that resource's methods are required. For example,
the [health fixture](../tests/fixtures/codegen/overloaded_handler_api.yaml)
can use separate services or one service with two overloads.

```cpp
struct health_service {
    api::response<"users", "health"> health(api::request<"users", "health">) { return {}; }
    api::response<"admin", "health"> health(const api::request<"admin", "health">&) const & noexcept {
        return {};
    }
};
auto service = std::make_shared<health_service>();
builder.register_resource<api, "users">(service).register_resource<api, "admin">(service);
```

Warp inspects public nonstatic member functions declared directly on the
service. Use the normalized handler name, such as `find_by_tag` for
`find-by-tag`. Exactly one overload must match the following rules.

- For the operation's request type `R`, accept one argument of type `R`,
  `const R&`, `R&&` or `const R&&`. Implicit conversions do not count.
- For its response type `T`, return `T`, `warp::http::handler_result<T>`
  or a `warp::awaitable` of either. Wrap raw errors in the mixed result.
- Members can be `const`, lvalue-qualified (`&`) and `noexcept`. A const
  service needs const members. Warp excludes `consteval`, deleted, volatile,
  rvalue-qualified, variadic, explicit-object and template handlers.
  Service objects must be non-volatile.

Missing, incompatible and ambiguous matches fail compilation with the YAML
location and expected signature. Use an individual `route<Endpoint>` with an
explicit member pointer to select between otherwise matching overloads.
Bulk registration uses the same typed routes in document order. Combine
different APIs and handwritten routes on one builder. Duplicate method, path
and query shapes across registrations fail in `builder.build()`.
Each route retains the shared service, and a null
owner throws `std::invalid_argument` during registration. The usual
[dispatch and lifetime rules](threading-model.md#typed-dispatch-and-ownership) apply.

### Generate the same contracts

```bash
./build/warp_codegen --spec examples/codegen/items_api.yaml --output-dir generated \
  --model-header typed_endpoints_types.hpp --resource-header typed_endpoints_resources.hpp
```

The model header contains request and response types and JSON field metadata. The resource header
contains reflected request contracts, endpoint aliases, resource interfaces and service method selectors. For example,
the SDK emits this public alias inside `generated_items`.

```cpp
using items_create_endpoint_spec = warp::http::endpoint<
    items_create_query_route,
    items_create_request_contract,
    warp::http::json_response_contract<generated_items::items_create_response>>;
```

### Register individual handlers

Link `warp::warp_http` and add `examples` to the include path for the handwritten version. To use generated
types, replace the first include with `#include "typed_endpoints_resources.hpp"`, add `generated` to the
include path and change the namespace alias to `namespace api = generated_items;`.

```cpp
#include "typed_items.hpp"
#include <warp/server/server_builder.hpp>
#include <memory>

namespace api = handwritten_items;
using create_item = api::items_create_endpoint_spec;
using health_endpoint = api::items_health_endpoint_spec;

struct items_service {
    warp::http::handler_result<create_item::response_type>
    create(create_item::request_type req) const {
        if (!req.publish) {
            return warp::response::conflict("unpublished");
        }
        return create_item::response_type{std::move(req.body)};
    }

    health_endpoint::response_type health(health_endpoint::request_type) const noexcept {
        return {};
    }
};

int main() {
    auto service = std::make_shared<items_service>();
    auto server = warp::server::server_builder()
        .route<create_item>(service, &items_service::create)
        .route<health_endpoint>([](health_endpoint::request_type) { return health_endpoint::response_type{}; })
        .build();
    server.run();
}
```

The builder retains the service and rejects a null owner or member pointer during registration. For an overloaded method,
select the signature explicitly, for example
`static_cast<health_endpoint::response_type (items_service::*)(health_endpoint::request_type) const noexcept>(&items_service::health)`.
A free function with the same request and result types works in place of a lambda.

Handlers can return `T`, `warp::http::handler_result<T>`, or a `warp::awaitable` of either type.
The generated `items_create_request_handler_result` alias names the same mixed result type. A raw
`warp::response` inside that result preserves the application's status, headers and body. Warp applies
the request version and keep-alive preference.

For asynchronous storage, a coroutine can replace the first registration. Here `store->insert` is an
awaitable operation on the application's store.

```cpp
builder.route<create_item>([store](create_item::request_type req)
    -> warp::awaitable<create_item::response_type> {
    co_await store->insert(req.id, req.body);
    co_return create_item::response_type{std::move(req.body)};
});
```

### Keep an existing resource adapter

Generated resources select methods by the YAML endpoint names. For the items example, name the
methods `create` and `health`. The generated selector checks the request and return types, const and
reference qualifiers, and `noexcept`. Exactly one overload must match. Use the following registration
in place of the two individual routes.

```cpp
generated_items::items_api_routes routes(service);
builder.register_resource(routes);
```

The existing adapter resolves each member at compile time. The [users example](../examples/codegen/users_resource_example.cpp) shows direct registration through a generated interface.
Both registration forms retain the service for the lifetime of the routes.

## Validate models independently

### Handwritten models

Include `<warp/model.hpp>` for standalone validation. Include `<warp/json.hpp>`
to also enable Boost.JSON conversion. The [users example](../examples/consumer/users.cpp)
links to `warp::warp_json` and needs no server. Run it inside the development
container with `/build/no-db/examples/reflected_users_example` after the
[Linux build](linux.md#build-and-verify).

```cpp
struct [[= warp::model{}]] profile {
    [[= warp::wire_name{"display-name"}, = warp::min_length{3}]] std::string display_name;
};

struct [[= warp::model{}]] user {
    [[= warp::minimum{1}]] int id;
    std::optional<profile> details;
};
```

Mark each participating aggregate with `[[= warp::model{}]]`. Warp discovers
its direct nonstatic data members in declaration order. Use ordinary writable
members and no base classes. The C++ identifier is the default JSON key.
`wire_name` changes both the key and validation path. The compiler rejects
duplicate keys, repeated rules and inverted bounds.

- `min_length` and `max_length` compare the byte count of a `std::string`.
- `minimum` and `maximum` are inclusive numeric limits. Use the field's
  numeric type for the limit to avoid narrowing.
- `std::optional<T>` permits an omitted key. An absent value is skipped
  during validation and serialization. A present key must parse as `T`.
- Nested models and vectors use the same rules, including top-level vectors.

Warp builds the same field descriptors as the YAML generator at compile time.
Explicit Boost.JSON conversions on the model take precedence. Serialization
reads the model by const reference and never applies validation. Parsing checks
structure and types. Call `warp::validate` separately for constraint checks.
It skips unconstrained subtrees and constructs the first error path only on failure.

### Generated models

Include the generated types and `<warp/validation.hpp>` to check a model without starting a server.
Boost.JSON conversion checks the object structure, required fields and types. It accepts a short
name so the application can decide when to evaluate its constraints.

```cpp
using generated_api::user;
auto parsed = boost::json::value_to<user>(boost::json::parse(R"({"name":"Al"})"));
auto error = warp::validate(parsed); // field_path == "name", message == "length must be >= 3"
auto valid = warp::validate(user {.name = "Alice"}); // std::nullopt
```

`warp::validate` accepts a model with field metadata or a vector of such models, including nested
vectors. It skips absent optional fields and returns the first failure in declaration and index order.
Paths use wire names, for example `items[2].profile.display-name` or `[1][0].count`.
The [standalone example](../examples/codegen/users_validation_example.cpp) links against Boost.JSON
and runs with `./build/examples/users_validation_example`.

## Request parsing and response serialization

The registry matches the route first. If a required query constraint is missing and no other route
matches, Warp returns 404. After a match, invalid scalar values, missing required fields, malformed
JSON and validation failures return 400. A missing or unsupported JSON content type returns 415.
After parsing, generated endpoints check parameters before validating the body once. A failed rule
returns 400 with code `constraint_violation`. Binding errors use wire names and skip the handler.
JSON input uses `boost::json::value_to` and
output uses `boost::json::value_from`. The [runtime guide](threading-model.md#typed-dispatch-and-ownership)
covers request lifetime and execution.

## Updating generated headers

Regenerate both headers together when upgrading. See [interface migration](#migrate-to-a-generated-server-interface) for signature changes.
Use the endpoint alias's `request_contract_type` and `response_contract_type` for direct access to its
contracts. When switching a resource to individual routes, remove its bulk registration to avoid
registering the same route twice.

## Adding new endpoints or resources

1. Add a new resource or endpoint entry to the YAML file.
2. Rebuild the embedded API or regenerate headers with `warp_codegen` or `warp_generate_stubs(...)`.
3. Implement the generated request/response handler signatures on your service class.
4. Register individual endpoints or the complete resource with `server_builder`.

## Running tests

```bash
cmake -S . -B build -Dwarp_BUILD_EXAMPLES=OFF -Dwarp_BUILD_BENCHMARKS=OFF
cmake --build build --target warp_http_unit_tests warp_http_integration_tests -j4
./build/tests/warp_http_unit_tests --gtest_filter='ApiModelTest.*:SpecParserTest.*:DataClassEmitterTest.*:ApiStubGeneratorTest.*:ResourceEmitterTest.*'
./build/tests/warp_http_integration_tests --gtest_filter='*Generated*:*TypedEndpoint*'
```

## Example files

- example YAML: [examples/codegen/users_api.yaml](../examples/codegen/users_api.yaml)
- CLI example target source: [codegen_cli.cpp](../src/codegen/codegen_cli.cpp)
- CMake helper module: [WarpCodegen.cmake](../cmake/WarpCodegen.cmake)
- illustrative consumer flow: [examples/codegen/users_resource_example.cpp](../examples/codegen/users_resource_example.cpp)
- runtime integration tests:
  [generated_api_integration_test.cpp](../tests/integration/generated_api_integration_test.cpp),
  [generated_query_routing_integration_test.cpp](../tests/integration/generated_query_routing_integration_test.cpp),
  [generated_singleton_required_query_integration_test.cpp](../tests/integration/generated_singleton_required_query_integration_test.cpp)
