"""STM32F407 HEX <-> ROS 2 话题桥接节点。

串口协议由 `protocol` 模块提供（Rust 核心优先）。节点只做 ROS 侧的事：
/cmd_vel -> 0x05；0x03/0x04/0x06 -> /odom、/srr/chassis_state、/imu/data；
0x0C -> /srr/chassis_diagnostic；启动时开广播，退出时关广播并急停。
"""

from __future__ import annotations

import math
import threading
import time

import rclpy
from geometry_msgs.msg import Quaternion, TransformStamped, Twist
from nav_msgs.msg import Odometry
from rclpy.node import Node
from rclpy.qos import QoSProfile, ReliabilityPolicy
from sensor_msgs.msg import Imu
from std_msgs.msg import Float32, Header
from std_srvs.srv import Trigger

from srr_msgs.msg import ChassisDiagnostic, ChassisState

from . import protocol as proto


def euler_to_quaternion(roll_deg: float, pitch_deg: float, yaw_deg: float) -> Quaternion:
    """度 -> 四元数（roll=X, pitch=Y, yaw=Z），用于 /imu/data 与 /odom。"""
    roll, pitch, yaw = [math.radians(v) * 0.5 for v in (roll_deg, pitch_deg, yaw_deg)]
    cr, sr = math.cos(roll), math.sin(roll)
    cp, sp = math.cos(pitch), math.sin(pitch)
    cy, sy = math.cos(yaw), math.sin(yaw)
    q = Quaternion()
    q.w = cr * cp * cy + sr * sp * sy
    q.x = sr * cp * cy - cr * sp * sy
    q.y = cr * sp * cy + sr * cp * sy
    q.z = cr * cp * sy - sr * sp * cy
    return q


class SerialBridge(Node):
    def __init__(self):
        super().__init__('srr_serial_bridge')
        self.declare_parameter('port', '/dev/ttyUSB0')
        self.declare_parameter('baudrate', 115200)
        self.declare_parameter('odom_frame', 'odom')
        self.declare_parameter('base_frame', 'base_link')
        self.declare_parameter('imu_frame', 'imu_link')
        self.declare_parameter('broadcast_period_ms', 50)
        self.declare_parameter('control_rate_hz', 20.0)
        self.declare_parameter('cmd_vel_timeout_s', 0.5)
        self.declare_parameter('diagnostic_period_s', 1.0)
        self.declare_parameter('strict_crc', True)
        self.declare_parameter('publish_tf', False)

        self.port = self.get_parameter('port').value
        self.baudrate = int(self.get_parameter('baudrate').value)
        self.odom_frame = self.get_parameter('odom_frame').value
        self.base_frame = self.get_parameter('base_frame').value
        self.imu_frame = self.get_parameter('imu_frame').value
        self.broadcast_ms = int(self.get_parameter('broadcast_period_ms').value)
        self.cmd_timeout = float(self.get_parameter('cmd_vel_timeout_s').value)
        self.publish_tf = bool(self.get_parameter('publish_tf').value)

        self.get_logger().info(
            "协议后端=%s (%s)；串口=%s @%d" %
            (proto.BACKEND, proto.LIBRARY_PATH or proto.LOAD_ERROR or "纯 Python", self.port, self.baudrate))

        self._io_lock = threading.Lock()
        self._stop = threading.Event()
        self._serial = None
        self._decoder = proto.HexStreamDecoder(strict_crc=bool(self.get_parameter('strict_crc').value))
        self._cmd = (0.0, 0.0)
        self._last_cmd = 0.0
        self._cmd_active = False
        self._released = False
        self._frame_count = 0

        sensor_qos = QoSProfile(depth=10, reliability=ReliabilityPolicy.BEST_EFFORT)
        self.pub_odom = self.create_publisher(Odometry, '/odom', sensor_qos)
        self.pub_state = self.create_publisher(ChassisState, '/srr/chassis_state', 10)
        self.pub_diag = self.create_publisher(ChassisDiagnostic, '/srr/chassis_diagnostic', 10)
        self.pub_battery = self.create_publisher(Float32, '/battery_voltage', 10)
        self.pub_imu = self.create_publisher(Imu, '/imu/data', sensor_qos)
        if self.publish_tf:
            from tf2_ros import TransformBroadcaster
            self.tf_broadcaster = TransformBroadcaster(self)
        else:
            self.tf_broadcaster = None

        self.create_subscription(Twist, '/cmd_vel', self.on_cmd_vel, 10)
        self.create_service(Trigger, '/reset_odometry', self.on_reset_odometry)

        self._open_serial()
        period = 1.0 / max(1.0, float(self.get_parameter('control_rate_hz').value))
        self.create_timer(period, self.on_control_tick)
        self.create_timer(float(self.get_parameter('diagnostic_period_s').value), self.on_diagnostic_tick)

        self.reader = threading.Thread(target=self._read_loop, name='srr_serial_reader', daemon=True)
        self.reader.start()

        # 时间基准对齐下位机日志；打开广播，状态帧成为 20 Hz odom 流
        self._send(proto.CMD_SET_TIME, b'')
        self._send(proto.CMD_SET_BROADCAST, proto.build_broadcast_cmd(self.broadcast_ms))

    # ------------------------------ 串口 ------------------------------

    def _open_serial(self) -> bool:
        import serial
        try:
            # serial_for_url 同时支持 /dev/ttyUSB*、COM* 与 socket:// 假固件
            self._serial = serial.serial_for_url(
                self.port, baudrate=self.baudrate, timeout=0.05, write_timeout=1.0)
            # COM7 这类 USB 下载电路：打开时若 RTS/DTR 被断言会进 bootloader
            try:
                self._serial.rts = False
                self._serial.dtr = False
            except (AttributeError, NotImplementedError):
                pass  # socket:// 没有调制解调器控制线
            self.get_logger().info("串口已打开: %s" % self.port)
            return True
        except Exception as exc:
            self._serial = None
            self.get_logger().error("串口打开失败: %s" % exc)
            return False

    def _close_serial(self) -> None:
        if self._serial is None:
            return
        try:
            self._serial.close()
        except Exception:
            pass
        self._serial = None

    def _send(self, command_id: int, payload: bytes = b"", func: int = proto.FUNC_OK) -> bool:
        with self._io_lock:
            if self._serial is None:
                return False
            try:
                self._serial.write(proto.build_frame(command_id, func, payload))
                self._serial.flush()
                return True
            except Exception as exc:
                self.get_logger().warn("发送 0x%02X 失败: %s" % (command_id, exc), throttle_duration_sec=5.0)
                return False

    def _read_loop(self) -> None:
        while not self._stop.is_set():
            if self._serial is None:
                if not self._open_serial():
                    self._stop.wait(1.0)
                continue
            try:
                with self._io_lock:
                    chunk = self._serial.read(4096)
                if chunk:
                    for frame in self._decoder.feed(bytes(chunk)):
                        self._handle_frame(frame)
            except Exception as exc:
                self.get_logger().warn("串口读取异常，准备重连: %s" % exc, throttle_duration_sec=5.0)
                self._close_serial()
                self._stop.wait(1.0)

    # ------------------------------ 回调 ------------------------------

    def on_cmd_vel(self, msg: Twist) -> None:
        line = msg.linear.x
        angular = msg.angular.z
        if not math.isfinite(line) or not math.isfinite(angular):
            self.get_logger().warn("收到非法 cmd_vel（NaN/Inf），忽略")
            return
        self._cmd = (line, angular)
        self._last_cmd = time.monotonic()
        self._cmd_active = True
        self._released = False
        # 立即发一帧，20 Hz 周期只负责保活
        self._send(proto.CMD_SET_VELOCITY, proto.build_velocity_cmd(line, angular))

    def on_control_tick(self) -> None:
        """周期性重发速度，让下位机的距离式看门狗不会误触发。"""
        if not self._cmd_active or self._released:
            return
        if time.monotonic() - self._last_cmd <= self.cmd_timeout:
            self._send(proto.CMD_SET_VELOCITY, proto.build_velocity_cmd(*self._cmd))
        else:
            # 先归零，再发 0x0F 让下位机切回 LOCAL：手柄/本地命令才能接管
            self._send(proto.CMD_SET_VELOCITY, proto.build_velocity_cmd(0.0, 0.0))
            self._send(proto.CMD_ESTOP, b'')
            self._released = True
            self._cmd_active = False
            self.get_logger().warn("cmd_vel 超时，已停车并交还本地控制")

    def on_diagnostic_tick(self) -> None:
        self._send(proto.CMD_DIAGNOSTIC, b'')

    def on_reset_odometry(self, request, response):
        ok = self._send(proto.CMD_RESET_ODOM, b'')
        response.success = ok
        response.message = "已发送 0x0B" if ok else "串口未连接"
        return response

    # ------------------------------ 帧处理 ------------------------------

    def _handle_frame(self, frame) -> None:
        self._frame_count += 1
        if frame.func_id == proto.FUNC_ERROR:
            code = frame.payload[0] if frame.payload else -1
            self.get_logger().error("下位机拒绝 0x%02X: %s" % (frame.command_id, proto.error_text(code)))
            return
        if frame.func_id != proto.FUNC_DATA:
            return
        if frame.command_id in (proto.CMD_STATE_BROADCAST, proto.CMD_STATE_AUTO, proto.CMD_QUERY_STATE):
            self._publish_state(frame)
        elif frame.command_id == proto.CMD_DIAGNOSTIC:
            self._publish_diagnostic(frame)

    def _publish_state(self, frame) -> None:
        try:
            state = proto.decode_state(frame.payload)
        except ValueError as exc:
            self.get_logger().warn("状态帧解析失败: %s" % exc, throttle_duration_sec=5.0)
            return
        stamp = self.get_clock().now().to_msg()

        odom = Odometry()
        odom.header.stamp = stamp
        odom.header.frame_id = self.odom_frame
        odom.child_frame_id = self.base_frame
        odom.pose.pose.position.x = state.odom_x
        odom.pose.pose.position.y = state.odom_y
        odom.pose.pose.orientation = euler_to_quaternion(0.0, 0.0, math.degrees(state.odom_yaw))
        odom.twist.twist.linear.x = state.linear_mps
        odom.twist.twist.angular.z = state.angular_rps
        # 轮式里程计经验协方差；SLAM 建图闭合误差才是刻度的最终判据
        odom.pose.covariance[0] = odom.pose.covariance[7] = 0.01
        odom.pose.covariance[14] = 0.02
        odom.pose.covariance[21] = odom.pose.covariance[28] = 0.04
        odom.pose.covariance[35] = 0.05
        odom.twist.covariance[0] = odom.twist.covariance[35] = 0.01
        self.pub_odom.publish(odom)

        chassis = ChassisState()
        chassis.header.stamp = stamp
        chassis.header.frame_id = self.base_frame
        chassis.odom_x = state.odom_x
        chassis.odom_y = state.odom_y
        chassis.odom_yaw = state.odom_yaw
        chassis.linear_mps = state.linear_mps
        chassis.angular_rps = state.angular_rps
        chassis.wheel_left_mps = state.wheel_left_mps
        chassis.wheel_right_mps = state.wheel_right_mps
        chassis.imu_yaw_deg = state.imu_yaw_deg
        chassis.imu_roll_deg = state.imu_roll_deg
        chassis.imu_pitch_deg = state.imu_pitch_deg
        chassis.ultrasound_front = state.ultrasound_front
        chassis.ultrasound_back = state.ultrasound_back
        chassis.battery_mv = state.battery_mv
        chassis.system_clock_khz = state.system_clock_khz
        chassis.runtime_ms = state.runtime_ms
        self.pub_state.publish(chassis)

        battery = Float32()
        battery.data = state.battery_mv / 1000.0
        self.pub_battery.publish(battery)

        imu = Imu()
        imu.header = Header(stamp=stamp, frame_id=self.imu_frame)
        imu.orientation = euler_to_quaternion(state.imu_roll_deg, state.imu_pitch_deg, state.imu_yaw_deg)
        # 下位机只上报姿态角，没有角速度/加速度；给大方差，避免 EKF 过度信任
        imu.orientation_covariance[0] = imu.orientation_covariance[4] = 0.05
        imu.orientation_covariance[8] = 0.1
        imu.angular_velocity_covariance[0] = -1.0
        imu.linear_acceleration_covariance[0] = -1.0
        self.pub_imu.publish(imu)

        if self.tf_broadcaster is not None:
            tf = TransformStamped()
            tf.header.stamp = stamp
            tf.header.frame_id = self.odom_frame
            tf.child_frame_id = self.base_frame
            tf.transform.translation.x = state.odom_x
            tf.transform.translation.y = state.odom_y
            tf.transform.rotation = odom.pose.pose.orientation
            self.tf_broadcaster.sendTransform(tf)

    def _publish_diagnostic(self, frame) -> None:
        try:
            diag = proto.decode_diagnostic(frame.payload)
        except ValueError as exc:
            self.get_logger().warn("诊断帧解析失败: %s" % exc, throttle_duration_sec=5.0)
            return
        msg = ChassisDiagnostic()
        msg.header.stamp = self.get_clock().now().to_msg()
        msg.flags = diag.flags
        msg.estop_count = diag.estop_count
        msg.watchdog_count = diag.watchdog_count
        msg.guard_ms = diag.guard_ms
        msg.silent_ms = diag.silent_ms
        msg.broadcast_ms = diag.broadcast_ms
        msg.estop_hold_ms = diag.estop_hold_ms
        self.pub_diag.publish(msg)
        if diag.estop_latched:
            self.get_logger().error("急停锁存中！需物理长按 1.5 s 解除", throttle_duration_sec=5.0)
        if diag.watchdog_count:
            self.get_logger().warn("看门狗累计触发 %d 次" % diag.watchdog_count,
                                   throttle_duration_sec=10.0)

    def destroy_node(self):
        self._stop.set()
        self._send(proto.CMD_SET_BROADCAST, proto.build_broadcast_cmd(0))
        self._send(proto.CMD_SET_VELOCITY, proto.build_velocity_cmd(0.0, 0.0))
        self._send(proto.CMD_ESTOP, b'')  # 停底盘并切回 LOCAL，退出后手柄可接管
        self._close_serial()
        self.reader.join(timeout=1.0)
        super().destroy_node()


def main(args=None):
    rclpy.init(args=args)
    node = SerialBridge()
    try:
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        node.destroy_node()
        rclpy.shutdown()


if __name__ == '__main__':
    main()
