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

start_users_server() {
    "$1" &
    server=$!
    trap 'kill "$server"' EXIT
    local status
    if ! status=$(curl -s --max-time 5 --retry 5 --retry-connrefused --retry-delay 1 \
        -o /dev/null -w '%{http_code}' "http://127.0.0.1:8080/$2") || [[ $status != 204 ]]; then
        echo "Expected 204 from the users health endpoint, got $status" >&2
        exit 1
    fi
}

stop_users_server() {
    kill "$server"
    wait "$server" || [[ $? == 143 ]] # SIGTERM releases the port for the next server.
    trap - EXIT
}

check_create_user() {
    local created
    created=$(curl -sS --max-time 5 -w ' %{http_code}' -H 'x-trace-id: abc' \
        --json '{"name":"Ada"}' "http://127.0.0.1:8080/users/123$1")
    if [[ $created != "$2 201" ]]; then
        echo "Unexpected create_user response from the installed server: $created" >&2
        exit 1
    fi
}

"$build/examples/users_validation_example"
"$build/examples/orders_example"
start_users_server "$build/examples/users_resource_example" 'health?name=Bob'
stop_users_server

# An incremental run must not import headers or fixtures removed since the last install.
cmake -E rm -rf "$build/stage" "$build/consumer-src"
cmake --install "$build" --prefix "$build/stage"
if grep -RE 'spdlog|pqxx|/build/|/warp/include|_deps/' "$build/stage/lib/cmake/warp" "$build/stage/include/warp" ||
    find "$build/stage" -iname '*spdlog*' -o -iname '*pqxx*' | grep .; then
    echo "Installed package leaks private dependencies or build paths" >&2
    exit 1
fi

# Work on a copy so the incremental build can change an embedded input.
cmake -E copy_directory examples/consumer "$build/consumer-src"
cmake -E make_directory "$build/codegen"
cmake -E copy examples/{helpers.cpp,db_config.hpp} "$build/"
cmake -E copy examples/codegen/{embedded_users.hpp,embedded_users.cpp,embedded_server.cpp,users_resource_example.cpp,users_api.yaml} "$build/codegen/"
cmake -E copy examples/codegen/{orders_example.cpp,orders_api.yaml} "$build/codegen/"
cmake -S "$build/consumer-src" -B "$build/consumer" -DCMAKE_PREFIX_PATH="$build/stage"
cmake --build "$build/consumer" --verbose
if [[ $1 == ON ]]; then
    "$build/consumer/postgres"
fi
"$build/consumer/users"
original=$("$build/consumer/consumer")
printf 'name: updated\nendpoints:\n  - path: /hello' > "$build/consumer-src/message.yaml"
cmake --build "$build/consumer"
updated=$("$build/consumer/consumer")
if [[ $original == "$updated" || $updated != '{"message":"updated"}' ]]; then
    echo "Installed consumer did not pick up the changed embedded file" >&2
    exit 1
fi
# Rebuild only the generated server so the embedded binary still serves /health.
sed -i 's|path: /health$|path: /ready|' "$build/codegen/users_api.yaml"
cmake --build "$build/consumer" --target generated_server
cmake -E rm "$build/codegen/users_api.yaml" "$build/codegen/orders_api.yaml"
orders=$("$build/consumer/orders")
if [[ $orders != '{"state":"shipped","priority":"next-day","history":["in-progress"]}' ]]; then
    echo "Unexpected generated order from the installed consumer: $orders" >&2
    exit 1
fi
"$build/consumer/embedded_users"
summary='{"id":42,"active":true}'
verbose='{"id":42,"active":true,"user":{"name":"Ada"}}'
start_users_server "$build/consumer/embedded_server" health
check_create_user '' "$summary"
check_create_user '?verbose=true' "$verbose"
stop_users_server
start_users_server "$build/consumer/generated_server" 'ready?name=Bob'
check_create_user '?name=Bob' "$summary"
check_create_user '?name=Bob&verbose=true' "$verbose"
