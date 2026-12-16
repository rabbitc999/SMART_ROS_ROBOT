import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, IncludeLaunchDescription
from launch.launch_description_sources import PythonLaunchDescriptionSource
from launch.substitutions import LaunchConfiguration


def generate_launch_description():
    slam_share = get_package_share_directory('slam_toolbox')
    nav_share = get_package_share_directory('srr_navigation')
    params = os.path.join(nav_share, 'config', 'slam_toolbox.yaml')

    slam = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(
            os.path.join(slam_share, 'launch', 'online_async_launch.py')),
        launch_arguments={
            'slam_params_file': params,
            'use_sim_time': LaunchConfiguration('use_sim_time'),
        }.items())

    return LaunchDescription([
        DeclareLaunchArgument('use_sim_time', default_value='false'),
        slam,
    ])
