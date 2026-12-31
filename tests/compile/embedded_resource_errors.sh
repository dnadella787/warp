#!/usr/bin/env bash
set -euo pipefail

errors=$(mktemp)
trap 'rm -f "$errors"' EXIT
if "$@" -std=c++26 -freflection -fsyntax-only "$(dirname "$0")/embedded_resource_errors.cpp" 2>"$errors"; then
    echo "Expected invalid registrations to fail compilation" >&2
    exit 1
fi

expect() {
    if ! grep -Fq "$1" "$errors"; then
        cat "$errors" >&2
        exit 1
    fi
}

for reason in missing ambiguous incompatible; do
    expect "$reason"' handler for "users", "health", expected api::response<"users", "health"> health(api::request<"users", "health">)'
done
expect 'incompatible handler for "admin", "health"'
expect 'multiple resources, use register_resource<Api, "name">'
expect "unknown resource 'missing'"
