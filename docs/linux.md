# Linux development

Install Docker with Compose v2 and run commands from the repository root. The
[development image](../docker/dev/Dockerfile) uses the official GCC 16.2
multi-platform digest. Docker selects Linux ARM64 on Apple Silicon and AMD64
on x86-64 hosts. Leave `DOCKER_DEFAULT_PLATFORM` unset to build natively.
No host compiler is needed.

## Supported toolchain

Warp and installed consumers require CMake 3.31 or newer. The pinned image
provides GCC 16.2.0 and its matching libstdc++. Warp builds with
`-std=c++26 -freflection`. Both source configuration and `find_package`
compile the [feature probe](../cmake/warp_probe.cpp). It embeds a file,
completes an aggregate with an annotated member, enumerates members with
`template for`, splices a member access and checks the annotation value.
If configuration fails, check the compiler diagnostic and use the development
image. Switch compilers in a fresh build directory.

Use [CMake generation](codegen.md#compile-time-generation-with-cmake) to create
annotated types and abstract interfaces, or [embed YAML](codegen.md#register-an-embedded-resource)
in C++ for compile-time parsing.

## Build and verify

```bash
docker compose up -d --build dev
docker compose exec dev bash scripts/linux_baseline.sh OFF
```

For the DB build, start the [PostgreSQL fixture](postgres-local.md) on the host.

```bash
./scripts/init_local_postgres.sh up
docker compose exec dev bash scripts/linux_baseline.sh ON
```

The dev container reaches the fixture through `host.docker.internal` on the
published port. Compose maps that name to the Docker host gateway on Linux.
Loopback inside `dev` is reserved for the container's own servers. Compose
supplies the fixture defaults at runtime. For overrides, export `WARP_DB_PORT`,
`WARP_DB_USER`, `WARP_DB_PASSWORD` and `WARP_DB_NAME` before starting both
services. Recreate `dev` with `docker compose up -d dev` after changing them.

[CI](../.github/workflows/linux.yml) uses the same [script](../scripts/linux_baseline.sh).
It times configure and build, builds all three compile-only targets as part
of Ninja's default target, runs CTest (including loopback and generated TLS
fixtures), rejects skips, runs the validation example, checks for HTTP 204
from the users resource and installs into `stage/` under each build tree.
It then builds a separate consumer, changes only its embedded `message.yaml`
and checks that rebuilding changes the resource name in the executable's output.

## Boost and installed dependencies

Warp looks for Boost 1.90 or newer through its CMake config package. It uses
the Asio, Beast and JSON component targets and the Charconv headers used by
the constexpr YAML parser. Boost.Build (`b2`) installations like the dev image
provide header-only dependencies through `Boost::headers`. Set `Boost_DIR` to
the directory containing `BoostConfig.cmake` for a nonstandard installation.

For an offline library build, install Boost, OpenSSL and spdlog development
packages first. Disable tests, benchmarks and PostgreSQL or supply local
sources for their dependencies. For example, inside `dev` after an initial
baseline, use the cached spdlog source tree.

```bash
cmake -S . -B /build/offline -Dwarp_FETCH_BOOST=OFF -Dwarp_BUILD_DB=OFF \
  -Dwarp_BUILD_TESTS=OFF -Dwarp_BUILD_EXAMPLES=OFF \
  -DFETCHCONTENT_SOURCE_DIR_SPDLOG=/build/no-db/_deps/spdlog-src
cmake --build /build/offline
cmake --install /build/offline --prefix /build/offline/stage
```

Without a suitable Boost installation, enable fetching. Warp verifies the
Boost 1.90.0 CMake release archive against its pinned SHA-256 digest, builds
the requested modules and their transitive dependencies, and installs them
beside Warp. A compatible installed Boost always takes precedence and stays
external. The installed Warp package never downloads dependencies.

```bash
cmake -S . -B /build/fetched -Dwarp_FETCH_BOOST=ON -Dwarp_BUILD_DB=OFF
cmake --build /build/fetched
cmake --install /build/fetched --prefix /build/fetched/stage
cmake -S examples/consumer -B /build/app -DCMAKE_PREFIX_PATH=/build/fetched/stage
cmake --build /build/app
```

Keep the Boost package available to `find_package(warp CONFIG REQUIRED)`.
HTTP exposes Beast messages, Asio awaitables and Boost.JSON. PostgreSQL
exposes Asio executors and awaitables. Its [standalone consumer](../examples/consumer/postgres.cpp)
links only `warp::warp_db_postgres` and runs against the local fixture.
DB-disabled installations omit that target and its headers. The baseline
checks both installs for private libraries, headers and build paths.

Warp keeps spdlog and libpqxx private. Consumers need neither development
package. At runtime the HTTP library needs OpenSSL and any dynamically
linked Boost libraries. The PostgreSQL library needs libpq. Keep the C++
runtime and shared dependencies on the system loader path. Embedded
applications need neither YAML nor the generator at runtime.

## Installed consumer

After the DB-disabled baseline, build the [example](../examples/consumer)
from the checkout against the staged package.

```bash
docker compose exec dev cmake -S examples/consumer -B /build/example -DCMAKE_PREFIX_PATH=/build/no-db/stage
docker compose exec dev cmake --build /build/example --verbose
docker compose exec dev /build/example/consumer
docker compose exec dev /build/example/users
docker compose exec dev /build/example/embedded_users
docker compose exec dev /build/example/embedded_server
```

Use `find_package(warp CONFIG REQUIRED)` and link `warp::warp_http`.
The HTTP, codegen core and PostgreSQL targets propagate C++26 and
`-freflection` to C++ sources. The example disables GNU extensions so
its compile command uses `-std=c++26`. Consumers that enable extensions
get `-std=gnu++26`. Neither mode requires setting compiler flags by hand.
The second executable, `users`, links only to `warp::warp_json` for
[annotated models](codegen.md#handwritten-models) without the server.
The `embedded_users` example uses the same target and passes a request
between two translation units. The baseline removes the staged YAML before
running it to check that the executable needs no spec at runtime. It then
starts the installed `embedded_server` consumer on loopback and checks both
handlers. The installed `generated_server` target uses the package's CLI.
The baseline changes only its YAML route to `/ready`, rebuilds that target and
exercises both methods with `?name=Bob` after removing the YAML. From an
unchanged checkout the generated server serves `/health?name=Bob`. To try the
embedded server from another shell, use

```bash
docker compose exec dev curl -i http://127.0.0.1:8080/health
docker compose exec dev curl -i -H 'x-trace-id: abc' --json '{"name":"Ada"}' http://127.0.0.1:8080/users/123
```

Expect an empty 204 and a 201 with `{"id":42,"active":true}`.

## Edit, build and debug

Edit files on the host. The checkout is mounted read-only at `/warp`.
Linux volumes hold `/build/db`, `/build/no-db` and the shared compiler cache
at `/ccache`. The first configure needs GitHub access for FetchContent.
Sources and dependency builds persist under each tree's `_deps/`.

```bash
docker compose exec dev bash
# Inside dev, use /build/db and ON for the PostgreSQL build.
cmake -S . -B /build/no-db -Dwarp_BUILD_DB=OFF
cmake --build /build/no-db
ctest --test-dir /build/no-db -N
ctest --test-dir /build/no-db --output-on-failure
gdb --args /build/no-db/tests/warp_http_unit_tests --gtest_filter='*Registry*'
ccache -s
exit
```

Compose defaults to Ninja, Debug and three concurrent jobs. Set
`CMAKE_BUILD_PARALLEL_LEVEL` before starting `dev` to adjust for available RAM.
For editor integration attach to the running container, open `/warp` and point
your language server at `/build/no-db/compile_commands.json` or
`/build/db/compile_commands.json`. The paths refer to the Linux filesystem.

```bash
docker compose restart dev
docker compose exec dev cmake --build /build/no-db
docker compose down
```

Restart and `down` preserve both volumes. Use `docker compose down -v` only
to discard the Linux build trees and compiler cache. Stop the separate database
with `./scripts/init_local_postgres.sh down`.

## C++26 verification

On Linux ARM64 with GCC and libstdc++ 16.2.0 and CMake 3.31.6, both builds
passed before and after restarting the containers. No tests were skipped.
Times cover the Ninja build only, with three jobs per build. Some builds ran
concurrently, so these measurements serve as a cache check.

| PostgreSQL | First build | Build after restart and configure | Tests passed per run |
| --- | ---: | ---: | ---: |
| ON | 109.126 s | 0.676 s | 181/181 |
| OFF | 91.828 s | 0.016 s | 177/177 |

All 65 Warp compile commands in the DB build used `-std=c++26 -freflection`.
None of the 37 dependency commands used those flags. The staged consumer
inherited both flags and rebuilt after changing `message.txt`. AppleClang 17
failed the source probe and Clang 19 failed the installed probe at configure
time. Both identified the unsupported `-freflection` option.

## Historical C++20 baseline

These measurements are from the R01 checkout at `7a0b3bb`.

Measured on Apple Silicon with Docker Desktop (Linux 6.10.14 LinuxKit,
ARM64, 12 CPUs, 7.65 GiB RAM) using the commands above and three Ninja jobs.
The image used GCC 16.2.0, Boost 1.90.0, CMake 3.31.6, Ninja 1.12.1,
Git 2.47.3, ccache 4.11.2, GDB 16.3, OpenSSL 3.5.10 and libpq 17.12.
The fixture ran PostgreSQL 16.13. FetchContent used GoogleTest v1.17.0,
spdlog v1.17.0 and, with DB enabled, libpqxx 8.0.1. The optional benchmarks
fetch Google Benchmark v1.9.5.

Starting with a clean checkout and empty Linux volumes, we ran the baseline
script with `ON` then `OFF`, restarted `dev`, and repeated both commands.
Each configuration started with its own empty build directory and shared
the compiler cache. Times are wall seconds, excluding the image build.

| DB | Configure | Build | Configure after restart | Build after restart | Tests passed per run |
| --- | ---: | ---: | ---: | ---: | ---: |
| ON | 7.675 | 90.487 | 2.461 | 0.672 | 181/181 |
| OFF | 3.890 | 74.790 | 0.111 | 0.010 | 177/177 |

Both runs passed with zero skips, including all five TLS integration cases
and, with DB enabled, the PostgreSQL route. All three compile-only targets,
both users examples and both staged installs succeeded. GDB stopped at
`main` in the users validation example.

The cache counters survived restart. Reconfiguring with DB enabled scheduled
35 build steps including libpqxx and relinking, with 29 additional ccache hits.
A subsequent `time cmake --build /build/db` had no work and took 0.017 seconds.
The DB-disabled tree had no work immediately after reconfiguration.

The first Linux build exposed a missing direct link to OpenSSL Crypto in
the smoke tests. The smoke target now links it privately. GCC also warned
about deprecated atomic operations on shared pointers in the TLS context
provider and ignored attributes on the TLS test's `std::fclose` deleter.
CMake reported policy warnings for CMP0127 and CMP0167.
