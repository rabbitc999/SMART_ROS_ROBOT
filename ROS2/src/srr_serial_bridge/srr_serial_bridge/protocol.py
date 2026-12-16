"""统一协议入口：Rust 核心优先，Python 实现兜底。

上层节点只 import 这个模块，不关心后端是谁。用 `protocol.BACKEND` 可以在
日志里确认当前实际跑的是 Rust 还是 Python。
"""

from . import protocol_py as _fallback

try:
    from .protocol_rs import *  # noqa: F401,F403
    from .protocol_rs import LIB_PATH as _lib_path

    BACKEND = "rust"
    LIBRARY_PATH = _lib_path
    LOAD_ERROR = ""
except (ImportError, OSError) as exc:  # 缺动态库 / ABI 不符 / 平台不支持
    from .protocol_py import *  # noqa: F401,F403

    BACKEND = "python"
    LIBRARY_PATH = ""
    LOAD_ERROR = str(exc)

__all__ = list(_fallback.__all__) + ["BACKEND", "LIBRARY_PATH", "LOAD_ERROR"]
