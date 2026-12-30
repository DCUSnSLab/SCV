"""gyro_bias_corrector: the VectorNav IMU without its gyro bias, and whether LIO agrees with it.

ros2 launch gyro_bias_corrector gyro_bias_corrector.launch.py [use_sim_time:=true] \
    [param_file:=<path>] [container:=<running container>]

Without /lio/odometry (no FAST-LIO) only the standstill mean corrects the bias.
"""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, OpaqueFunction
from launch.substitutions import LaunchConfiguration, PathJoinSubstitution
from launch_ros.actions import ComposableNodeContainer, LoadComposableNodes
from launch_ros.descriptions import ComposableNode
from launch_ros.parameter_descriptions import ParameterValue
from launch_ros.substitutions import FindPackageShare


def launch_setup(context):
    use_sim_time = ParameterValue(LaunchConfiguration("use_sim_time"), value_type=bool)
    node = ComposableNode(
        package="gyro_bias_corrector",
        plugin="gyro_bias_corrector::GyroBiasCorrector",
        name="gyro_bias_corrector",
        parameters=[LaunchConfiguration("param_file"), {"use_sim_time": use_sim_time}],
        remappings=[
            ("~/input/imu", "/sensing/vectornav/output/imu"),
            ("~/input/wheel", "/odometry/wheel"),
            ("~/input/lio", "/lio/odometry"),
            ("~/output/imu", "/sensing/gyro_bias_corrector/output/imu"),
            ("~/output/lio_consistent", "/sensing/gyro_bias_corrector/output/lio_consistent"),
        ],
    )
    container = LaunchConfiguration("container").perform(context)
    if container:
        return [
            LoadComposableNodes(target_container=container, composable_node_descriptions=[node])
        ]
    return [
        ComposableNodeContainer(
            package="capa_components",
            executable="capa_component_container",
            name="gyro_bias_corrector_container",
            namespace="",
            composable_node_descriptions=[node],
            output="screen",
        )
    ]


def generate_launch_description():
    default_params = PathJoinSubstitution(
        [FindPackageShare("gyro_bias_corrector"), "config", "gyro_bias_corrector.param.yaml"]
    )
    return LaunchDescription(
        [
            DeclareLaunchArgument("use_sim_time", default_value="false"),
            DeclareLaunchArgument("container", default_value=""),
            DeclareLaunchArgument("param_file", default_value=default_params),
            OpaqueFunction(function=launch_setup),
        ]
    )
