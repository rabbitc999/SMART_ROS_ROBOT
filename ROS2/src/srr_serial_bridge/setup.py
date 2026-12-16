from setuptools import setup

setup(
    name='srr_serial_bridge',
    version='0.1.0',
    packages=['srr_serial_bridge'],
    data_files=[
        ('share/ament_index/resource_index/packages',
         ['resource/srr_serial_bridge']),
        ('share/srr_serial_bridge', ['package.xml']),
        ('share/srr_serial_bridge/launch', ['launch/bridge.launch.py']),
        ('share/srr_serial_bridge/config', ['config/bridge.yaml']),
    ],
    install_requires=['pyserial'],
    zip_safe=True,
    maintainer='小兔糖糖_OvO',
    maintainer_email='rabbitc999@outlook.com',
    description='STM32F407 HEX 协议 <-> ROS 2 话题桥接（Rust 核心 + Python 节点）',
    license='MIT',
    entry_points={
        'console_scripts': [
            'srr_serial_bridge = srr_serial_bridge.bridge_node:main',
            'srr_protocol_check = srr_serial_bridge.protocol_check:main',
        ],
    },
)
