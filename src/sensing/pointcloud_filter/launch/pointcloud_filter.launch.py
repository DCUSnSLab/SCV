"""pointcloud_filter: the Velodyne cloud, filtered (output/points) and deskewed (output/deskewed).

ros2 launch pointcloud_filter pointcloud_filter.launch.py [container:=/<running container>] \
    [param_file:=<path>]

Without container it starts its own capa_component_container, which flux needs.
"""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.actions import OpaqueFunction
from launch.substitutions import LaunchConfiguration
from launch.substitutions import PathJoinSubstitution
from launch_ros.actions import ComposableNodeContainer
from launch_ros.actions import LoadComposableNodes
from launch_ros.descriptions import ComposableNode
from launch_ros.parameter_descriptions import ParameterValue
from launch_ros.substitutions import FindPackageShare


def launch_setup(context):
    use_sim_time = ParameterValue(LaunchConfiguration("use_sim_time"), value_type=bool)
    node = ComposableNode(
        package="pointcloud_filter",
        plugin="pointcloud_filter::PointcloudFilter",
        name="pointcloud_filter",
        parameters=[
            LaunchConfiguration("param_file"),
            {"use_sim_time": use_sim_time},
        ],
        remappings=[
            ("~/input/points", "/sensing/velodyne/output/points"),
            ("~/input/imu", "/sensing/gyro_bias_corrector/output/imu"),
            ("~/input/odom", "/odometry/local"),
            ("~/output/points", "/sensing/pointcloud_filter/output/points"),
            ("~/output/deskewed", "/sensing/pointcloud_filter/output/deskewed"),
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
            name="pointcloud_filter_container",
            namespace="",
            composable_node_descriptions=[node],
            output="screen",
        )
    ]


def generate_launch_description():
    default_params = PathJoinSubstitution(
        [FindPackageShare("pointcloud_filter"), "config", "pointcloud_filter.param.yaml"]
    )
    return LaunchDescription(
        [
            DeclareLaunchArgument("use_sim_time", default_value="false"),
            DeclareLaunchArgument("container", default_value=""),
            DeclareLaunchArgument("param_file", default_value=default_params),
            OpaqueFunction(function=launch_setup),
        ]
    )
