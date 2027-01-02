#!/usr/bin/env bash
set -euo pipefail

compiler=$1
shift
includes=("$@")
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
    if "$compiler" -std=c++26 -freflection "${includes[@]}" -fsyntax-only check.cpp 2>errors; then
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
printf 'endpoints:\n  - path: /\n    response:\n      type: double\n      min: nan' > input.yaml
reject "line 5, column 11: [spec.parse] validation rule 'min' must be a finite numeric scalar"
printf 'endpoints:\n  -' > input.yaml
reject "line 2, column 3: [spec.parse] expected nested block after list item"
for ((i=0; i<65; ++i)); do printf '%*sx:\n' "$i" ''; done > input.yaml
reject "line 65, column 65: [spec.parse] YAML nesting exceeds 64 blocks"
truncate -s 262145 input.yaml
reject "line 1, column 1: [spec.parse] embedded YAML exceeds 256 KiB"

cat > check.cpp <<'CPP'
#include <warp/codegen/contract.hpp>
inline constexpr unsigned char yaml[] = {
#embed "input.yaml"
};
constexpr auto contract = warp::codegen::normalize_embedded_yaml(yaml);
CPP

cat > input.yaml <<'YAML'
endpoints:
  - path: /bad
    response:
      type: object
      fields:
        - name: score
          type: int64
          min: 9
          max: 1
YAML
reject "line 9, column 15: [model.invalid_validation_range] field 'score' has min greater than max"
sed -i '8,$d' input.yaml
printf '        - name: score\n          type: int64\n' >> input.yaml
reject "line 8, column 9: [model.duplicate_field] duplicate wire name 'score'"
sed -i '8s/score/score-/' input.yaml
reject "line 8, column 9: [model.symbol_collision] schema 'default_get_bad_response_body' contains a colliding symbol 'score'"

printf 'endpoints:\n  - path: /{id}\n' > input.yaml
reject "line 2, column 10: [model.missing_path_parameter] route path parameter 'id'"
printf 'endpoints:\n  - path: /\n    request: string' > input.yaml
reject "line 3, column 13: [model.request_body_forbidden] request body is not allowed for GET"
printf 'endpoints:\n  - path: /\n    response:\n      status: 204\n      body: string' > input.yaml
reject "line 4, column 14: [model.status_body_forbidden] response status 204"
cat > input.yaml <<'YAML'
schemas:
  State:
    type: enum
    values:
      - open
      - closed
endpoints:
  - path: /state
    response:
      $ref: State
YAML
reject "line 2, column 3: [model.embedded_enum] enum schemas require build-time generation"
cat > input.yaml <<'YAML'
endpoints:
  - name: one
    path: /a/{id}
    request:
      parameters:
        - name: id
          in: path
          type: string
  - name: two
    path: /a/{key}
YAML
reject "line 10, column 10: [model.duplicate_route] duplicate route shape '/a/{}'"
sed -i '9,$d' input.yaml
printf '          required: false\n' >> input.yaml
reject "line 6, column 9: [model.optional_path_parameter] path parameters cannot be optional"
sed -i '9c\          min: 1' input.yaml
reject "line 9, column 15: [model.invalid_validation_rule] parameter 'id' cannot use numeric rule 'min'"
cat > input.yaml <<'YAML'
endpoints:
  - name: one
    path: /a
    request:
      parameters:
        - name: id
          in: query
          type: string
  - name: two
    path: /a
    request:
      parameters:
        - name: id
          in: query
          type: string
YAML
reject "line 9, column 3: [model.ambiguous_query_route] query-aware routes 'one' and 'two'"

cat > input.yaml <<'YAML'
resources:
  - name: first
    endpoints:
      - name: health
        path: /first
  - name: second
    endpoints:
      - name: health
        path: /second
YAML
echo 'constexpr auto &ambiguous = contract.operation("health");' >> check.cpp
reject "line 8, column 14: [model.ambiguous_operation] operation 'health'"
