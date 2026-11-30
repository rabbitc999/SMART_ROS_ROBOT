#!/usr/bin/env bash
# script_bind.c ????????????? Sim/bindstub ????? + test_bind.c ????
# ???bash Project/Simulation/build_bind.sh
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
FL="$ROOT/Middleware/Felis"

gcc -std=c99 -DSHX_SKIP_DEMO_MAIN -O1 -w \
    -I"$HERE/bindstub" -I"$FL" -I"$FL/generated" \
    -I"$ROOT/Middleware/Command" -I"$ROOT/Middleware/Allocator" -I"$ROOT/User" \
    "$FL/felis_ast.c" "$FL/felis_expr.c" "$FL/felis_value.c" "$FL/felis_engine.c" \
    "$FL/generated/parser.c" "$FL/generated/parser_token.c" "$FL/generated/parser_table.c" \
    "$ROOT/Middleware/Command/cmd_io.c" "$ROOT/Middleware/Allocator/pool.c" \
    "$ROOT/User/script_bind.c" "$HERE/test_bind.c" \
    -lm -o "$HERE/test_bind.exe"
echo "built: $HERE/test_bind.exe"
"$HERE/test_bind.exe"