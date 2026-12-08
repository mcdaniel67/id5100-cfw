#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "$0")/../.." && pwd)
image="$repo_dir/work/images/F_app.bin"
project_dir=${1:-"$repo_dir/work/ghidra/controller"}
project_name=id5100-controller
expected=976440304d6bb84128b34387ad5c9b98fc0ac8f47ce9f9dc10405e9e7d5208df

test -f "$image"
actual=$(sha256sum "$image" | awk '{print $1}')
if [[ "$actual" != "$expected" ]]; then
    echo "F_app.bin hash mismatch: $actual" >&2
    exit 1
fi

if [[ -e "$project_dir/$project_name.gpr" ||
      -e "$project_dir/$project_name.rep" ]]; then
    echo "Project already exists: $project_dir/$project_name" >&2
    exit 1
fi

mkdir -p "$project_dir"
exec /opt/ghidra/support/analyzeHeadless \
    "$project_dir" "$project_name" \
    -import "$image" \
    -loader BinaryLoader \
    -loader-baseAddr 0x08000000 \
    -processor ARM:LE:32:Cortex \
    -cspec default
