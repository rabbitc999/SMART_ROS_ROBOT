# HEX 0x0C 的 20 字节诊断帧
std_msgs/Header header

uint32 flags                # bit0 硬件使能 / bit1 急停锁存 / bit2 软件使能 / bit3 HOST / bit4 参数区有效
uint32 estop_count          # 累计
uint32 watchdog_count       # 累计
uint16 guard_ms             # 当前速度反算的看门狗阈值
uint16 silent_ms            # HOST 下静默时间，LOCAL 时恒 0
uint16 broadcast_ms         # 广播间隔，0 = 未开启
uint16 estop_hold_ms        # 解除急停需长按的时长（常量 1500）
