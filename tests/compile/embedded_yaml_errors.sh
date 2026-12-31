#!/usr/bin/env bash
set -euo pipefail

compiler=$1
include=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
cat > check.cpp <<'CPP'
#include <warp/codegen/embedded_yaml.hpp>
inline constexpr unsigned char yaml[] = {
#embed "input.yaml" suffix(,)
    0};
constexpr auto count = [] consteval {
    return warp::codegen::parse_embedded_yaml({yaml, sizeof(yaml) - 1}).resources.size();
}();
CPP

reject() {
    if "$compiler" -std=c++26 -freflection -I"$include" -fsyntax-only check.cpp 2>errors; then
        echo "Expected compilation to fail for $1" >&2
        exit 1
    fi
    if ! grep -Fq "$1" errors; then
        cat errors >&2
        exit 1
    fi
}

reject "input.yaml: No such file or directory"
: > input.yaml
reject "line 1, column 1: [spec.parse] empty YAML document"
printf 'resources:\n\t- name: bad' > input.yaml
reject "line 2, column 1: [spec.parse] tabs are not supported"
printf 'endpoints:\n  - path: /\n    typo: 1' > input.yaml
reject "line 3, column 5: [spec.unknown_key] endpoint contains unknown key 'typo'"
printf 'endpoints:\n  - path: /\n    request: bogus' > input.yaml
reject "line 3, column 13: [spec.parse] schema type must be one of"
printf 'endpoints:\n  -' > input.yaml
reject "line 2, column 3: [spec.parse] expected nested block after list item"
for ((i=0; i<65; ++i)); do printf '%*sx:\n' "$i" ''; done > input.yaml
reject "line 65, column 65: [spec.parse] YAML nesting exceeds 64 blocks"
truncate -s 262145 input.yaml
reject "line 1, column 1: [spec.parse] embedded YAML exceeds 256 KiB"
