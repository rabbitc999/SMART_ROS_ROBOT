import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.substitutions import LaunchConfiguration, PathJoinSubstitution
from launch_ros.actions import Node

description_share = get_package_share_directory('srr_description')
urdf_path = os.path.join(description_share, 'urdf', 'smart_ros_robot.urdf')
with open(urdf_path, 'r', encoding='utf-8') as f:
    robot_description = f.read()

# 机械臂关节没有位置回读，joint_state_publisher 补零，保证 TF 树完整
joint_states = Node(
    package='joint_state_publisher',
    executable='joint_state_publisher',
    name='joint_state_publisher',
    parameters=[{'use_sim_time': LaunchConfiguration('use_sim_time')}],
)


def generate_launch_description():
    return LaunchDescription([
        DeclareLaunchArgument('use_sim_time', default_value='false'),
        Node(
            package='robot_state_publisher',
            executable='robot_state_publisher',
            name='robot_state_publisher',
            output='screen',
            parameters=[{
                'robot_description': robot_description,
                'use_sim_time': LaunchConfiguration('use_sim_time'),
            }],
        ),
        joint_states,
    ])
