# Linux development

Install Docker with Compose v2 and run commands from the repository root. The
[development image](../docker/dev/Dockerfile) uses the official GCC 16.2
multi-platform digest. Docker selects Linux ARM64 on Apple Silicon and AMD64
on x86-64 hosts. Leave `DOCKER_DEFAULT_PLATFORM` unset to build natively.
No host compiler is needed.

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

## C++20 baseline

Measured on Apple Silicon with Docker Desktop (Linux 6.10.14 LinuxKit,
ARM64, 12 CPUs, 7.65 GiB RAM) using the commands above and three Ninja jobs.
The image used GCC 16.2.0, Boost 1.90.0, CMake 3.31.6, Ninja 1.12.1,
Git 2.47.3, ccache 4.11.2, GDB 16.3, OpenSSL 3.5.10 and libpq 17.12.
The fixture ran PostgreSQL 16.13. FetchContent used GoogleTest v1.17.0,
spdlog v1.17.0 and, with DB enabled, libpqxx 8.0.1. The optional benchmarks
fetch Google Benchmark v1.9.5. Only macOS fetches `fast_float`.

Starting with a clean checkout and empty Linux volumes, run the baseline
script with `ON` then `OFF`, restart `dev`, and repeat both commands.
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
the smoke tests. The smoke target now links it privately. GCC also warns
about deprecated atomic operations on shared pointers in the TLS context
provider and ignored attributes on the TLS test's `std::fclose` deleter.
CMake reports policy warnings for CMP0127 and CMP0167.
