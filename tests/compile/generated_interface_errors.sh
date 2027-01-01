#!/usr/bin/env bash
set -euo pipefail
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/bad.cpp" <<'CPP'
#include "interfaces.hpp"
struct missing final : interfaces::admin_resource {};
missing instance;

struct wrong final : interfaces::jobs_resource {
    interfaces::jobs_submit_response submit(interfaces::jobs_submit_request) override;
};
CPP
if "$@" -std=c++26 -freflection -fsyntax-only "$work/bad.cpp" 2>"$work/errors"; then
    echo "Expected missing and mismatched overrides to fail" >&2
    exit 1
fi
if ! grep -q 'abstract type' "$work/errors" || ! grep -q 'invalid covariant return type\|conflicting return type' "$work/errors"; then
    cat "$work/errors" >&2
    exit 1
fi
