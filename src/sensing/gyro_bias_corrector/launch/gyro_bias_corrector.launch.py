"""gyro_bias_corrector: /vectornav/imu -> /imu/gyro_bias_corrected, and /lio/imu_consistent.

ros2 launch gyro_bias_corrector gyro_bias_corrector.launch.py [use_sim_time:=true] \
    [param_file:=<path>]

Without /lio/odometry (no FAST-LIO) only the standstill mean corrects the bias.
"""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.substitutions import LaunchConfiguration
from launch.substitutions import PathJoinSubstitution
from launch_ros.actions import Node
from launch_ros.parameter_descriptions import ParameterValue
from launch_ros.substitutions import FindPackageShare


def generate_launch_description():
    default_params = PathJoinSubstitution(
        [FindPackageShare("gyro_bias_corrector"), "config", "gyro_bias_corrector.param.yaml"]
    )
    use_sim_time = ParameterValue(LaunchConfiguration("use_sim_time"), value_type=bool)
    return LaunchDescription(
        [
            DeclareLaunchArgument("use_sim_time", default_value="false"),
            DeclareLaunchArgument("param_file", default_value=default_params),
            Node(
                package="gyro_bias_corrector",
                executable="gyro_bias_corrector_node",
                name="gyro_bias_corrector",
                parameters=[LaunchConfiguration("param_file"), {"use_sim_time": use_sim_time}],
                remappings=[
                    ("~/input/imu", "/vectornav/imu"),
                    ("~/input/wheel", "/odometry/wheel"),
                    ("~/input/lio", "/lio/odometry"),
                    ("~/output/imu", "/imu/gyro_bias_corrected"),
                    ("~/output/lio_consistent", "/lio/imu_consistent"),
                ],
                output="screen",
            ),
        ]
    )
