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

# An incremental run must not import headers or fixtures removed since the last install.
cmake -E rm -rf "$build/stage" "$build/consumer-src"
cmake --install "$build" --prefix "$build/stage"

# Work on a copy so the incremental build can change an embedded input.
cmake -E copy_directory examples/consumer "$build/consumer-src"
cmake -E make_directory "$build/codegen"
cmake -E copy examples/codegen/{embedded_users.hpp,embedded_users.cpp,users_api.yaml} "$build/codegen/"
cmake -S "$build/consumer-src" -B "$build/consumer" -DCMAKE_PREFIX_PATH="$build/stage"
cmake --build "$build/consumer" --verbose
"$build/consumer/users"
original=$("$build/consumer/consumer")
printf 'name: updated\nendpoints:\n  - path: /hello' > "$build/consumer-src/message.yaml"
cmake --build "$build/consumer"
updated=$("$build/consumer/consumer")
if [[ $original == "$updated" || $updated != '{"message":"updated"}' ]]; then
    echo "Installed consumer did not pick up the changed embedded file" >&2
    exit 1
fi
cmake -E rm "$build/codegen/users_api.yaml"
"$build/consumer/embedded_users"
