import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, IncludeLaunchDescription
from launch.launch_description_sources import PythonLaunchDescriptionSource
from launch.substitutions import LaunchConfiguration


def generate_launch_description():
    nav2_share = get_package_share_directory('nav2_bringup')
    srr_share = get_package_share_directory('srr_navigation')
    params = os.path.join(srr_share, 'config', 'nav2_params.yaml')
    map_file = LaunchConfiguration('map')

    navigation = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(
            os.path.join(nav2_share, 'launch', 'navigation_launch.py')),
        launch_arguments={
            'use_sim_time': LaunchConfiguration('use_sim_time'),
            'params_file': params,
            'map': map_file,
        }.items())

    return LaunchDescription([
        DeclareLaunchArgument('use_sim_time', default_value='false'),
        DeclareLaunchArgument('map', default_value='',
                              description='已保存的地图 yaml；留空表示只启动定位/控制'),
        navigation,
    ])
