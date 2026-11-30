# OLED 像素导出

把固件里真实的 OLED 界面渲染成 BMP 图片，**不用烧板子、不用拍照**。

改 UI 布局后跑一遍，就能看到 128x64 的实际效果——数字宽度、单位对齐、
进度条位置、标题反白、缺字方框这些问题都能直接看出来。

> **日常请用 `Project/CMake/shot.sh`**，它是对本目录的封装，还能做实机截屏：
>
> ```bash
> cd Project/CMake
> bash shot.sh 6                  # 实机截屏（发 oledb 取真实显存）
> bash shot.sh --page 主菜单 6     # 离线渲染该页（走本目录）
> bash shot.sh --list             # 列可用页面
> ```

## 直接跑本目录

```bash
# 编译并导出全部页面（3 倍放大，便于看小字）
bash build.sh run 3

# 只编译
bash build.sh

# 只列页面清单
./oled_capture.exe --list

# 1:1 导出
./oled_capture.exe out
```

输出在 `out/`，文件名形如 `03-主菜单.bmp`、`17-page17.bmp`
（有中文标题的用标题，没有的用编号兜底）。

## 原理

```
build.sh
  ├── 编 bsp_oled.c        固件里的真驱动，显存 s_OledGram 就是实际内容
  ├── 编 gui.c / gui_page.c 固件里的真界面代码，draw 回调画进显存
  └── 编 oled_capture.c    遍历 g_GuiPages[]，逐像素读显存写 BMP
```

**没有重写任何绘制逻辑**——渲染的是固件自己的代码，所以看到的和实机一致。

菜单页走的是框架的公开接口：`GUI_Invalidate()` + `GUI_Goto()` + `GUI_Step()`，
因为真正画菜单的 `GUI_DrawMenu()` 是 `gui.c` 的 static 函数，外部调不到。
自己拼 `GUI_DrawTitle` + `GUI_DrawRow` 也能出图，但会漏掉右上角「选中/总数」角标，
和实机对不上——那种"差不多"的截图比没有更误导。

## 文件说明

| 文件 | 作用 |
|---|---|
| `oled_capture.c` | 主程序：遍历页面、读显存、写 24 位 BMP |
| `oled_stub.c` | GPIO / DWT / 内存工具的空实现 |
| `oled_data_stub.c` | 界面数据假值（电池 11.51 V、底盘 0.25 m/s 等） |
| `bsp_system.h` | 替代固件同名头，避免拉进 STM32 HAL |
| `bsp_periph.h` | 替代固件同名头，只给 GPIO 桩和引脚宏 |
| `bsp_dwt.h` | 替代固件同名头，延时给空实现 |
| `build.sh` | 构建脚本 |

## 为什么需要那几个替代头

固件的 `bsp_oled.h` 直接 `#include "bsp_system.h"`，而后者会一次拉进
**全部 BSP 模块 + STM32 HAL**。宿主机上既编不过（没有 CMSIS 寄存器定义），
也没必要。

`build.sh` 里 `-I` 的顺序让本目录排在 `Board/System` 之前，同名头文件
就被这里的精简版覆盖，固件源码一行不改。

## 加新数据字段时

`oled_data_stub.c` 里的桩**不是猜的**，符号清单来自：

```bash
nm -u gui.o gui_page.o
```

界面代码新增了对某个 BSP 函数的调用后，链接会报 `undefined reference`，
按报错补桩即可。**补之前回固件头文件核对接名与参数**——本项目里
`Attitude_GetAngle()` 返回 `const AttitudeAngle_T *`、
`Param_Get()` 返回 `const Param_T *`，都不是传结构体进去，凭印象写必错。

## 已知限制

- **不模拟 SPI 时序**：导出的是显存内容，不是总线波形。要验时序得上示波器。
- **数据是假的**：`oled_data_stub.c` 给固定值（电池 11.51 V、里程 2.345 m 等），
  只用于看排版，不反映真实传感器。
- **一个页面会被跳过**：27 个页面里导出 26 个，`GUI_PAGE_NONE` 或既无
  `draw` 也无 `items` 的槽位会打印 `skip`。
