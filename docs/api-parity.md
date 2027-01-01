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
adds a lower bound to the first request. Only the handler edit reuses the
caller object. The driver runs every resulting binary and checks the sum.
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
| 10 | 1 | Default | 0.669 | 1.334 | 1.375 |
| 10 | 2 | Default | 1.288 | 2.717 | 1.402 |
| 100 | 1 | Default | 0.920 | Failed | — |
| 100 | 2 | Default | 1.617 | Failed | — |
| 1,000 | 1 | Default | 1.111 | Failed | — |
| 1,000 | 2 | Default | 2.017 | Failed | — |
| 100 | 1 | Raised | 0.692 | 6.740 | 6.881 |
| 100 | 2 | Raised | 1.381 | 13.676 | 6.906 |
| 1,000 | 1 | Raised | 1.073 | Failed | — |
| 1,000 | 2 | Raised | 2.046 | Failed | — |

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
It starts after route matching with a prepared POST request. Each call binds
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
| Generated | Sync valid | 760.4 | 12 | 19108 | 760.5 | 1314941 |
| Embedded | Sync valid | 772.9 | 12 | 19104 | 773.0 | 1293745 |
| Generated | Sync invalid | 1025.6 | 23 | 19108 | 1025.6 | 975065 |
| Embedded | Sync invalid | 1090.4 | 23 | 19100 | 1090.4 | 917088 |
| Generated | Async valid | 1099.8 | 20 | 19108 | 1099.8 | 909232 |
| Embedded | Async valid | 1097.1 | 20 | 19108 | 1097.1 | 911529 |
| Generated | Async invalid | 1260.9 | 30 | 19108 | 1260.9 | 793079 |
| Embedded | Async invalid | 1313.1 | 30 | 19100 | 1313.0 | 761599 |

Successful CPU medians differed by less than 2%. Invalid embedded responses
cost about 6% more CPU inline and 4% more in the async path. Three short runs
are insufficient to establish small differences reliably. All allocation
counts matched. The [allocation check](../tests/validation_allocations.cpp)
also measured 4,000 allocations for 1,000 bindings with or without reflected
validation, and zero for validating 1,000 users in each model representation.
The [counted-field test](../tests/unit/endpoint_test.cpp) checks a single
validation visit and short-circuiting. Both benchmark cases use the same
[bind implementation](../include/warp/http/endpoint.hpp). The inline branch
returns a response directly, checked by static assertion, with no coroutine.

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
