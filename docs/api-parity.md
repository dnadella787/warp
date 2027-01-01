# Embedded API comparison

[Issue #63](https://github.com/dnadella787/warp/issues/63) compares the two workflows
at `ce58f16`. Keep the generator available. A small embedded API works with the
documented flags, but an existing larger spec can fail to compile after migration.
The results below measure model consumers and request dispatch separately.

## Build cost

The [driver](../benchmarks/api/scale.py) writes one resource with 10, 100 or
1,000 distinct POST routes. Each takes and returns an int64 JSON body. This keeps
even the largest document (7,004 nonblank lines) inside Warp's 8,192-line and
256 KiB embedded limits. Every operation gets a typed handler and a caller.
One translation unit contains both, or two include the same declarations and
split callers from handlers. This isolates the cost of producing and using the
models. It excludes server registration, networking and service discovery.

Run in the [Linux environment](linux.md). These runs used Docker Desktop on
Apple Silicon, LinuxKit 6.10.14 ARM64, 12 CPUs, 7.65 GiB RAM, Python 3.13.5,
GCC/libstdc++ 16.2.0, Boost 1.90, CMake 3.31.6 and Ninja 1.12.1. Both workflows
use the same DB-off install and one job, directly invoking GCC with
`-O2 -std=c++26 -freflection -fmax-errors=1`, without ccache. The generator is
the installed Debug executable. Each command finishes the matrix and exits
nonzero if any case fails. See stderr for the compiler diagnostics.

```bash
docker compose exec -T dev bash scripts/linux_baseline.sh OFF
docker compose exec -T dev python3 benchmarks/api/scale.py
docker compose exec -T dev bash -c 'ulimit -v 4194304
python3 benchmarks/api/scale.py --ops-limit 134217728 100 1000'
```

Each row is a single observation. After a clean build in an empty directory,
each step edits one input, recompiles affected sources and relinks. The first
handler adds one, the shared offset changes from one to two, then the YAML
changes the first request body from int64 to bool. Only the handler edit reuses
the caller object. The driver checks the sum after every build. The first handler
includes the body size in its result so a stale model fails the YAML check.
These explicitly scheduled rebuilds measure compiler work. The baseline
separately tests Ninja dependency tracking.

Wall seconds include the CLI on clean and YAML builds, compilation and linking.
Generation seconds are also listed separately. Compiler CPU sums user and system
seconds for compilation only. Peak RSS is the maximum child high-water mark
from Linux `wait4` in KiB. Size is the unstripped executable in bytes. Failed
builds stop at the first failing translation unit and have no incremental data.

- [Default GCC budget](../benchmarks/api/default.csv) of 33,554,432 constexpr operations
- [Raised budget](../benchmarks/api/raised.csv) of 134,217,728 operations with a 4 GiB per-process address space limit

| Operations | Units | GCC budget | Generated clean s | Embedded clean s | Embedded handler edit s |
| ---: | ---: | --- | ---: | ---: | ---: |
| 10 | 1 | Default | 0.718 | 1.415 | 1.432 |
| 10 | 2 | Default | 1.353 | 2.738 | 1.427 |
| 100 | 1 | Default | 0.699 | Failed | — |
| 100 | 2 | Default | 1.427 | Failed | — |
| 1,000 | 1 | Default | 1.089 | Failed | — |
| 1,000 | 2 | Default | 2.138 | Failed | — |
| 100 | 1 | Raised | 0.732 | 6.909 | 6.833 |
| 100 | 2 | Raised | 1.398 | 13.506 | 6.763 |
| 1,000 | 1 | Raised | 1.073 | Failed | — |
| 1,000 | 2 | Raised | 2.111 | Failed | — |

All six failures exhausted GCC’s constexpr operation budget. At 1,000
operations even the raised budget failed after 16 s and 2.72 GiB peak RSS.
At 100 operations the raised budget costs about 1.25 GiB peak RSS per
compiler process versus 311 MiB for generation and compilation. Including the
API in another translation unit repeats constant evaluation. Keep the API
header local to the service, split independent resources into smaller documents
and limit concurrent compilations. Splitting documents moves cross-document
route checks to registration. Apply `-fconstexpr-ops-limit=134217728` only to
affected consumers after checking memory. Counts are observations for these
schemas. More fields, constraints or nesting change the cost.

## Request dispatch

The [dispatch benchmark](../benchmarks/api/dispatch.cpp) uses both endpoint
contracts from [users_api.yaml](../examples/codegen/users_api.yaml) in one
Release executable (`-O3 -DNDEBUG`, linked to the same Debug Warp library).
CMake runs the installed generator on the same spec embedded by the compiler.
The benchmark starts after route matching with a prepared POST request. Each call binds
path, query, header and JSON, validates and produces a response. Valid input
uses Alice and must return 201 with the expected JSON. Al must return 400 with
`constraint_violation` and skip the handler. The asynchronous contract owns a
copy of the request. Its successful handler reads the bound body after
`asio::post`. Invalid input returns before the handler can suspend.

Run the following in Bash inside `dev` after the baseline.

```bash
cmake -S benchmarks/api -B /build/parity -DCMAKE_PREFIX_PATH=/build/no-db/stage \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build /build/parity
set -e
for trial in 1 2 3; do
  for mode in sync async; do
    for input in valid invalid; do
      for api in generated embedded; do
        printf '%s ' "$api $mode $input"
        /build/parity/dispatch "$api" "$mode" "$input"
      done
    done
  done
done
/build/no-db/tests/warp_validation_allocations
```

Medians of three fresh processes per case, each with 1,000 warmups and
100,000 sequential requests on one thread. CPU uses process time. Mean latency
is batch wall time per request including response checks. Throughput uses the
same interval. RSS includes process startup and warmup. Allocation counts
cover calls to replacement scalar `operator new`, excluding direct malloc
and over-aligned allocation. These measurements exclude socket and TLS costs.

| Contract | Path | CPU ns/req | Alloc/req | Peak KiB | Mean ns/req | Req/s |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Generated | Sync valid | 780.4 | 12 | 18940 | 780.4 | 1281387 |
| Embedded | Sync valid | 783.8 | 12 | 18944 | 783.8 | 1275908 |
| Generated | Sync invalid | 1019.8 | 23 | 18940 | 1019.8 | 980620 |
| Embedded | Sync invalid | 1094.8 | 23 | 18944 | 1094.8 | 913450 |
| Generated | Async valid | 1081.4 | 20 | 18936 | 1081.4 | 924696 |
| Embedded | Async valid | 1137.2 | 20 | 18944 | 1137.3 | 879294 |
| Generated | Async invalid | 1220.4 | 30 | 18936 | 1220.4 | 819398 |
| Embedded | Async invalid | 1279.1 | 30 | 18924 | 1279.3 | 781705 |

Successful embedded CPU medians were within 1% inline and about 5% higher
across suspension. Invalid embedded responses cost about 7% more CPU inline
and 5% more on the async path. Three short runs
are insufficient to establish small differences reliably. All allocation
counts matched. The [allocation check](../tests/validation_allocations.cpp)
also measured 4,000 allocations for 1,000 bindings with or without reflected
validation, and zero for validating 1,000 users in each model representation.
The [counted-field test](../tests/unit/endpoint_test.cpp) checks a single
validation visit and short-circuiting. Both benchmark cases use the same
[bind implementation](../include/warp/http/endpoint.hpp). The inline branch
returns a response directly, checked by static assertion, with no coroutine.

### Scalar validation discrepancy

The original generator ignores a bound on a top-level scalar request body.
Reproduce with one POST operation named `get0` on `/items0` in the `items`
resource. Give its `request` the keys `type: int64` and `min: 0`. Removing the
minimum leaves both CLI outputs byte-identical. With `Content-Type: application/json`
and body `-1`, `items_get0_request_contract::parse(req).has_value()` is true,
while the embedded endpoint's request contract rejects the input. The users
benchmark exercises a constrained object field and does not cover this
difference. R10 needs a regression test for scalar bodies when switching the
generator to reflected binding.

## Diagnostics and development tools

- Insert `typo: 1` under `health` at line 47, column 9 of a copy of the users
  spec. Both `warp_codegen --spec users_api.yaml --output-dir .` and GCC
  compiling `embedded_users.cpp` report that position and `spec.unknown_key`.
  GCC wraps the diagnostic in the constant evaluation trace at `api.hpp`.
- Replace the service's health method with `void health(int)` and instantiate
  `users_health_request_endpoint<Service>::register_route(builder, service)`
  or `builder.register_resource<api>(service)`. Use GCC with
  `-std=c++26 -freflection -fsyntax-only` and the installed include directory.
  The generated selector reports no matching overload. Embedded registration
  identifies `users`, `health`, line 46 column 14 and the expected signature.
  The baseline also runs the [negative registration cases](../tests/compile/embedded_resource_errors.sh).
- With Homebrew clangd 22.1.2 on macOS ARM64, use `-std=c++26` and include
  directories for Warp, Boost 1.90 and `examples/codegen`. In separate files
  include `generated_api_types.hpp` or `embedded_users.hpp`. Give a function
  parameter `r` the type `generated_api::users_create_user_request` or
  `embedded_users::api::request<"create_user">`. Request completion after
  `r.body.` and go to definition on `name`. Only the generated header offered
  `name` and `nickname` and navigated to line 14. Use GCC for reflection
  diagnostics and the YAML for member names.
- GDB 16.3 resolved both source breakpoints and completed both fields.
  In the Debug `users_validation_example`, break at `users_validation_example.cpp:10`,
  run, then use `ptype parsed` and `complete print parsed.`. In the embedded
  example use `embedded_users.cpp:6`, `ptype request.body` and
  `complete print request.body.`. The embedded type displays aggregate indices.

## Installed consumer

The baseline tests a clean install with CMake and exercises the server after
removing the copied spec. To isolate the model consumer from the installed CLI
and generated headers, run inside `dev` from the checkout root.

```bash
dir=$(mktemp -d)
cp -r /build/no-db/stage/include "$dir/"
cp examples/codegen/{embedded_users.cpp,embedded_users.hpp,users_api.yaml} \
   examples/consumer/embedded_main.cpp "$dir/"
cd "$dir"
g++ -std=c++26 -freflection -g -Iinclude -I. embedded_main.cpp embedded_users.cpp -lboost_json -o app
mv users_api.yaml api.saved
./app
nm -C app | grep -E 'parse_embedded_yaml|parse_yaml_document|normalize_embedded_yaml'
```

The app printed `{"id":42,"active":true}` and grep found no parser symbols
(exit 1). Embedded normalization is `consteval`. This direct consumer uses
only the installed headers and Boost.JSON. The complete CMake package still
exports the generator for applications that choose build-time generation.

For R10 retain CMake generation of annotated models and abstract interfaces.
Compare direct implementation registration against these results, especially
inline dispatch, ownership across suspension, editor support and build cost.
Keep the embedded workflow available for existing consumers.

## R10 generated interfaces

The R09 measurements above describe the original generator at `d4d8288`.
[Issue #64](https://github.com/dnadella787/warp/issues/64) retains generation
and adds annotated declarations and virtual methods. The
[interface listener test](../tests/integration/generated_interface_integration_test.cpp)
now verifies a 400 for the negative scalar input and a valid response across
suspension. The existing adapter aliases remain available.

After installing R10, rerun the default scale command above. The generated
models passed all four builds for every size and layout. Embedded builds
again exceeded the default GCC budget at 100 and 1,000 operations.

| Operations | R09 single TU s | R10 single TU s | R09 two TUs s | R10 two TUs s |
| ---: | ---: | ---: | ---: | ---: |
| 10 | 0.718 | 0.787 | 1.353 | 1.489 |
| 100 | 0.699 | 0.788 | 1.427 | 1.520 |
| 1,000 | 1.089 | 1.224 | 2.138 | 2.304 |

These clean model builds took 7–13% longer in this run. At 1,000 endpoints
the generated single-TU executable stayed at 145,696 bytes and peak RSS
went from 363,884 to 363,240 KiB. These builds do not instantiate interface
registration for 1,000 endpoints.

For the paired dispatch comparison, keep the R09 executable built above in
`/build/parity`. Use the same Release CMake command for R10 with
`/build/parity10` as the build directory. Run both against the same DB-off
Warp shared library. These are medians of seven repetitions in the order below.

```bash
set -e
for trial in {1..7}; do
  for mode in sync async; do
    for input in valid invalid; do
      /build/parity/dispatch generated "$mode" "$input"
      /build/parity10/dispatch generated "$mode" "$input"
      if [[ $mode == async ]]; then
        /build/parity10/dispatch interface async "$input"
      fi
    done
  done
done
```

| Path | R09 CPU ns | R10 CPU ns | R10 virtual CPU ns | Alloc/req | R09 req/s | R10 req/s | R10 virtual req/s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Sync valid | 812.8 | 822.1 | — | 12 | 1230336 | 1216383 | — |
| Sync invalid | 1081.5 | 1126.2 | — | 23 | 924601 | 887864 | — |
| Async valid | 1165.5 | 1199.8 | 1223.7 | 20 | 857913 | 833470 | 817168 |
| Async invalid | 1294.4 | 1323.7 | 1317.9 | 30 | 772498 | 755488 | 758782 |

Median mean latency was within 0.1 ns of CPU per request. Peak RSS medians
were 19,136 KiB for R09 and 19,140 KiB for R10. Allocation counts matched
across versions. The virtual column binds the interface member and shared
owner as the builder does. Only the async variant is available for this YAML
operation. The virtual handler takes its input by value while the direct
coroutine borrows it. The roughly 5% increase over R09 on successful
suspended requests includes that difference and reflected validation.
Invalid input skips the virtual call.

### Shutdown ownership check

The correction gives each session a shared reference to the listener's
immutable route table. This keeps the registered service alive while Asio
destroys a suspended handler. The [regression test](../tests/integration/generated_interface_integration_test.cpp)
observes the service from a coroutine-local cleanup guard. The table has
one shared allocation per listener. GDB measured plain session size increasing
from 520 to 528 bytes and TLS from 888 to 896 bytes on Linux ARM64. Dispatch
does not copy the reference per request.

To isolate this change, we ran the same Debug users server with the DB-on
library before and after switching from a server-owned to a shared route
table. Each of five alternating pairs used fresh processes, redirected
server stdout, and sent 3,000 sequential `GET /health?name=Bob` requests
over one persistent loopback connection. All returned 204. Median server
CPU (Linux `wait4`, including startup) went from 70.9 to 71.0 µs/request,
peak RSS stayed at 22,212 KiB, mean round trip went from 100.3 to 100.4 µs
and throughput went from 9,975 to 9,959 requests/s. This check covers
connection reuse. It does not measure high connection churn.
