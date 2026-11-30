#!/usr/bin/env bash
# STM32F407VET6 BSP 完整构建脚本（armclang + armasm + armlink）
# 用法：bash Project/CMake/build_check.sh
# 产物：Project/CMake/obj/firmware.elf

set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CLANG="/c/Keil_v5/ARM/ARMCLANG/bin/armclang.exe"
ASM="/c/Keil_v5/ARM/ARMCLANG/bin/armasm.exe"
LINK="/c/Keil_v5/ARM/ARMCLANG/bin/armlink.exe"

INC="\
-I$ROOT/Libraries/CMSIS/Core/Include \
-I$ROOT/Libraries/CMSIS/Device/ST/STM32F4xx/Include \
-I$ROOT/Libraries/STM32F4xx_HAL_Driver/Inc \
-I$ROOT/Board/System \
-I$ROOT/Board/Hardware \
-I$ROOT/Middleware/Command \
-I$ROOT/Middleware/Allocator \
-I$ROOT/Middleware/Felis \
-I$ROOT/Middleware/Felis/generated \
-I$ROOT/User"

# 优化级别必须与 Keil 工程对齐：Project/MDK-ARM 里 <Optim>2</Optim> 才是 -O1
# （MDK 的 <Optim> 是 1 基计数，写 1 等于 -O0，此处曾出错一次）。
# 原因：WS2812 的 DWT 时序靠 while 轮询 CYCCNT，-O0 下每圈十几条指令，
# 会把 1.25us 位周期的余量吃干净，实测纯白第一颗偏紫（G 通道最先被拉长）。
FLAGS="--target=arm-arm-none-eabi -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -O1 -std=c11 -Wall -Wno-invalid-source-encoding -DUSE_HAL_DRIVER -DSTM32F407xx"

# C++17：命令中间件的解析核心（无 STL/异常/RTTI），与 H743 工程配置保持一致
CXXFLAGS="--target=arm-arm-none-eabi -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -O1 -std=c++17 -Wno-invalid-source-encoding -Wall -fno-exceptions -fno-rtti -fno-threadsafe-statics -DUSE_HAL_DRIVER -DSTM32F407xx"

OBJ="$ROOT/Project/CMake/obj"
mkdir -p "$OBJ/hal"

fail=0
total=0

# 1. HAL 驱动（跳过 *_template.c 参考模板）
for f in "$ROOT"/Libraries/STM32F4xx_HAL_Driver/Src/*.c; do
  case "$(basename "$f")" in *_template.c) continue ;; esac
  total=$((total+1))
  if ! "$CLANG" $FLAGS $INC -c "$f" -o "$OBJ/hal/$(basename "$f" .c).o"; then
    echo "FAILED HAL: $f"
    fail=$((fail+1))
  fi
done

# 2. BSP 与用户源码（C）
for f in "$ROOT"/Board/System/*.c "$ROOT"/Board/Hardware/*.c "$ROOT"/User/*.c; do
  [ -f "$f" ] || continue
  total=$((total+1))
  name="$(basename "$f" .c)"
  if ! "$CLANG" $FLAGS $INC -c "$f" -o "$OBJ/$name.o"; then
    echo "FAILED: $f"
    fail=$((fail+1))
  else
    echo "OK: $name"
  fi
done

# 3. Middleware（C 部分）
for f in "$ROOT"/Middleware/Command/*.c "$ROOT"/Middleware/Allocator/*.c; do
  [ -f "$f" ] || continue
  total=$((total+1))
  name="$(basename "$f" .c)"
  if ! "$CLANG" $FLAGS $INC -c "$f" -o "$OBJ/$name.o"; then
    echo "FAILED MW: $f"
    fail=$((fail+1))
  else
    echo "OK: $name"
  fi
done

# 3b. Felis 引擎（显式列出；test_expr.c 与 generated 的 main.c 不参与编译）。
# MCU 构建采用纯解释模式：-DFL_USE_EXPR_BC=0 避免循环程序向引擎堆
# 申请 56 KiB 字节码池。
FELIS_FLAGS="$FLAGS -DFL_USE_EXPR_BC=0"
for f in felis_ast.c felis_expr.c felis_value.c felis_engine.c; do
  ff="$ROOT/Middleware/Felis/$f"
  total=$((total+1))
  if ! "$CLANG" $FELIS_FLAGS $INC -c "$ff" -o "$OBJ/$f.o"; then
    echo "FAILED MW: $ff"
    fail=$((fail+1))
  else
    echo "OK: $f (felis)"
  fi
done
for f in parser.c parser_token.c parser_table.c; do
  ff="$ROOT/Middleware/Felis/generated/$f"
  total=$((total+1))
  if ! "$CLANG" $FELIS_FLAGS $INC -c "$ff" -o "$OBJ/gen_$f.o"; then
    echo "FAILED MW: $ff"
    fail=$((fail+1))
  else
    echo "OK: gen_$f (felis)"
  fi
done

# 4. Middleware（C++17 部分）
for f in "$ROOT"/Middleware/Command/*.cpp; do
  [ -f "$f" ] || continue
  total=$((total+1))
  name="$(basename "$f" .cpp)"
  if ! "$CLANG" $CXXFLAGS $INC -c "$f" -o "$OBJ/$name.o"; then
    echo "FAILED MW++: $f"
    fail=$((fail+1))
  else
    echo "OK: $name (c++)"
  fi
done

# 5. 启动文件（legacy armasm）
"$ASM" --cpu Cortex-M4 \
  -I"$ROOT/Libraries/CMSIS/Device/ST/STM32F4xx/Include" \
  -I"$ROOT/Libraries/CMSIS/Core/Include" \
  -c "$ROOT/Libraries/CMSIS/Startup/startup_stm32f407vet6.s" -o "$OBJ/startup.o"

# 6. 链接（armclang 工具链的 C/C++ 运行时统一，armlink 无需 --cpp 选项）
"$LINK" --cpu=Cortex-M4.fp --scatter="$ROOT/Project/CMake/stm32f407vet6.sct" \
  --entry=Reset_Handler --info sizes -o "$OBJ/firmware.elf" \
  "$OBJ"/*.o "$OBJ"/hal/*.o
if [ $? -ne 0 ]; then
  echo "LINK FAILED"
  exit 1
fi

echo "Total: $total, Failed: $fail"
echo "ELF: $OBJ/firmware.elf"
exit $fail
