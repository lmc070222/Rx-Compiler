#!/bin/sh
# Parser/AST self-test.
#
# What is checked:
#   - tests/official/parser/reject/*.rx  : malformed syntax must exit 1
#   - tests/official/semantic/*/acc-*.rx : valid Rx programs must exit 0
#
# Not checked here:
#   - parser/accept: upstream rust-analyzer excerpts, not full crates
#   - semantic rej-*: rejected for semantic reasons (name resolution, types,
#     mutability, ...) -- the semantic checker milestone, not the parser.
set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
RXC="$ROOT/compiler/rxc"

pass=0
fail=0
failed_cases=""

run_one() {
    file="$1"
    expect="$2"
    "$RXC" --stage parse "$file" >/dev/null 2>&1
    code=$?
    if [ "$code" -eq "$expect" ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        failed_cases="$failed_cases
  $file (expected exit $expect, got $code)"
    fi
}

for file in "$ROOT/tests/official/parser/reject/"*.rx; do
    [ -e "$file" ] || continue
    run_one "$file" 1
done

for file in "$ROOT"/tests/official/semantic/*/acc-*.rx; do
    [ -e "$file" ] || continue
    run_one "$file" 0
done

echo "self-test: $pass passed, $fail failed"
if [ "$fail" -ne 0 ]; then
    echo "failures:$failed_cases"
    exit 1
fi
