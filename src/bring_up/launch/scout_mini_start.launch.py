"""Scout Mini 베이스 bringup (hunter_start.launch.py 대응, 초안).

구성:
  scout_base (AgileX scout_ros2, CAN)  <-- /scout/cmd_vel --  scout_mini_bridge  <-- /final_cmd
  scout_base  -- /scout_status -->  scout_mini_bridge  -- /hunter_status, /hunter/velocity -->
  scout_base  -- odometry/wheel (hunter_base 와 같은 토픽명) -->

TODO(scout-mini): scout_ros2(scout_base, scout_msgs) 는 아직 저장소에 없다.
  src/vehicle/scout_ros2 서브모듈 추가가 필요하다(.gitmodules 변경 — 사용자 승인 대상).
  enable_base:=false 로 띄우면 scout_base 없이 브리지만 실행된다(건식 시험용).
TODO(scout-mini): scout_base 의 launch 인자 이름은 upstream 버전에 따라 다르다. 서브모듈
  고정 후 아래 parameters 를 실제 declare_parameter 목록과 대조할 것.
TODO(scout-mini): Scout Mini 용 URDF/TF(hunter2_description 대응)가 없다. 센서 마운트
  TF 를 실측한 뒤 description 패키지를 추가하고 robot_launch 를 채울 것.
"""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.conditions import IfCondition
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node
from launch_ros.parameter_descriptions import ParameterFile


def generate_launch_description():
    port_name = LaunchConfiguration('port_name')
    params_file = LaunchConfiguration('params_file')

    scout_base_node = Node(
        package='scout_base',
        executable='scout_base_node',
        output='screen',
        emulate_tty=True,
        condition=IfCondition(LaunchConfiguration('enable_base')),
        parameters=[{
            'use_sim_time': LaunchConfiguration('use_sim_time'),
            'port_name': port_name,
            'odom_frame': LaunchConfiguration('odom_frame'),
            'base_frame': LaunchConfiguration('base_frame'),
            'odom_topic_name': LaunchConfiguration('odom_topic_name'),
            'is_scout_mini': True,
            'is_omni_wheel': False,
            'simulated_robot': LaunchConfiguration('simulated_robot'),
            'control_rate': LaunchConfiguration('control_rate'),
            # TODO(scout-mini): upstream scout_base 는 odom->base_link TF 를 항상 발행한다.
            # SCV 는 localization 이 TF 를 내므로 hunter_base 처럼 publish_tf 파라미터를
            # 포크에 추가하거나 TF 를 다른 프레임으로 돌려야 한다(TF 이중 발행 방지).
            'publish_tf': LaunchConfiguration('publish_tf'),
        }],
        remappings=[
            # /cmd_vel 은 hunter_teleop_mux 의 자율주행 입력이다. 직접 물리면 mux·E-stop 우회.
            ('/cmd_vel', LaunchConfiguration('base_cmd_topic')),
            ('cmd_vel', LaunchConfiguration('base_cmd_topic')),
        ],
    )

    scout_mini_bridge = Node(
        package='bring_up',
        executable='scout_mini_bridge',
        output='screen',
        emulate_tty=True,
        parameters=[
            ParameterFile(params_file, allow_substs=True),
            {
                'use_sim_time': LaunchConfiguration('use_sim_time'),
                'output_cmd_topic': LaunchConfiguration('base_cmd_topic'),
            },
        ],
    )

    return LaunchDescription([
        DeclareLaunchArgument('use_sim_time', default_value='false'),
        DeclareLaunchArgument('port_name', default_value='can0',
                              description='CAN bus name, e.g. can0'),
        DeclareLaunchArgument('odom_frame', default_value='odom'),
        DeclareLaunchArgument('base_frame', default_value='base_link'),
        DeclareLaunchArgument('odom_topic_name', default_value='odometry/wheel',
                              description='hunter_base.launch.py 와 같은 토픽명 유지'),
        DeclareLaunchArgument('publish_tf', default_value='false'),
        DeclareLaunchArgument('simulated_robot', default_value='false'),
        DeclareLaunchArgument('control_rate', default_value='50'),
        DeclareLaunchArgument('base_cmd_topic', default_value='/scout/cmd_vel',
                              description='bridge -> scout_base 명령 토픽'),
        DeclareLaunchArgument('enable_base', default_value='true',
                              description='false: scout_base 없이 브리지만 실행'),
        DeclareLaunchArgument(
            'params_file',
            description='scout_mini_bridge 파라미터 YAML '
                        '(워크스페이스 config/params/scout_mini_params.yaml 의 절대 경로)'),
        scout_base_node,
        scout_mini_bridge,
        # TODO(scout-mini): hunter_teleop_mux 는 차종 무관(/cmd_vel,/remote/* -> /final_cmd)이라
        # 그대로 쓸 수 있다. hunter_start 와 같이 여기서는 띄우지 않고 상위 launch 에서 띄운다.
        # TODO(scout-mini): robot_launch (Scout Mini description/TF) 추가.
    ])
