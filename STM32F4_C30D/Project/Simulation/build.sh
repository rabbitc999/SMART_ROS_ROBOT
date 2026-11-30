#!/usr/bin/env bash
# PC ģ�⹹���ű���ֻ������Ӳ���޹ص� cmd_io.c �� sim_main.c
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
gcc -std=c99 -Wall -Wextra -I"$ROOT/Middleware/Command" \
    "$ROOT/Middleware/Command/cmd_io.c" "$HERE/sim_main.c" \
    -o "$HERE/sim.exe"
echo "built: $HERE/sim.exe"

# ---- Felis language engine host build ----
FL="$ROOT/Middleware/Felis"
gcc -std=c99 -DSHX_SKIP_DEMO_MAIN -Wall\
    -I"$FL" -I"$FL/generated" -I"$ROOT/Middleware/Command"\
    "$FL/felis_ast.c" "$FL/felis_expr.c" "$FL/felis_value.c" "$FL/felis_engine.c" "$HERE/felis_sim.c"\
    "$FL/generated/parser.c" "$FL/generated/parser_token.c" "$FL/generated/parser_table.c"\
    "$ROOT/Middleware/Command/cmd_io.c" "$ROOT/Middleware/Allocator/pool.c"\
    -lm -o "$HERE/felis_sim.exe"
echo "built: $HERE/felis_sim.exe"
