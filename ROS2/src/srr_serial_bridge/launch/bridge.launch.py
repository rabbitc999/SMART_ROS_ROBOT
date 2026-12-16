import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node


def generate_launch_description():
    share = get_package_share_directory('srr_serial_bridge')
    config = os.path.join(share, 'config', 'bridge.yaml')

    port_arg = DeclareLaunchArgument(
        'port', default_value='/dev/ttyUSB0',
        description='串口路径；假固件可用 socket://127.0.0.1:5000')
    baud_arg = DeclareLaunchArgument('baudrate', default_value='115200')

    bridge = Node(
        package='srr_serial_bridge',
        executable='srr_serial_bridge',
        name='srr_serial_bridge',
        output='screen',
        parameters=[config, {
            'port': LaunchConfiguration('port'),
            'baudrate': LaunchConfiguration('baudrate'),
        }],
    )
    return LaunchDescription([port_arg, baud_arg, bridge])
