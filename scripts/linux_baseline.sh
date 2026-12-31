#!/usr/bin/env bash
set -euo pipefail

case "${1:-}" in
    ON) build=/build/db ;;
    OFF) build=/build/no-db ;;
    *) echo "Usage: bash scripts/linux_baseline.sh ON|OFF" >&2; exit 2 ;;
esac

time cmake -S . -B "$build" -Dwarp_BUILD_DB="$1" -Dwarp_BUILD_TESTS=ON -Dwarp_BUILD_EXAMPLES=ON
time cmake --build "$build"
ctest --test-dir "$build" --no-tests=error --output-on-failure --output-junit "$build/results.xml"
# GoogleTest skips unreachable fixtures. A passing baseline must exercise them.
if ! grep -q 'skipped="0"' "$build/results.xml"; then
    echo "Expected zero skipped tests. Check loopback and the PostgreSQL fixture." >&2
    exit 1
fi

"$build/examples/users_validation_example"
"$build/examples/users_resource_example" &
server=$!
trap 'kill "$server"' EXIT
if ! status=$(curl -s --max-time 5 --retry 5 --retry-connrefused --retry-delay 1 \
    -o /dev/null -w '%{http_code}' 'http://127.0.0.1:8080/health?name=Bob') || [[ $status != 204 ]]; then
    echo "Expected 204 from the users health endpoint, got $status" >&2
    exit 1
fi

cmake --install "$build" --prefix "$build/stage"
