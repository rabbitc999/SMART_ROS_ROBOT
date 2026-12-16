"""ROS 2 上位机与 STM32F407 下位机之间的 HEX 协议桥接。

协议核心优先由 Rust crate `srr_protocol` 提供（通过 ctypes 加载 cdylib）；
动态库不存在时自动回退到同目录下的纯 Python 实现，保证没有 Rust 工具链也能跑。
"""
