#!/usr/bin/env python3
"""Scout Mini 베이스 <-> SCV 주행 스택 브리지 (초안).

SCV 스택의 차량 베이스 계약(Hunter 기준)을 Scout Mini 에서도 그대로 유지한다.

  명령   : /final_cmd (Twist v, omega)  --[제한·워치독·미끄럼 보정]-->  scout_base cmd_vel
  상태   : /scout_status (scout_msgs/ScoutStatus)  -->  /hunter_status (hunter_msgs/HunterStatus)
                                                    -->  /hunter/velocity, current_speed,
                                                         current_steer_angle (std_msgs/Float64)

이렇게 하면 command_center(smppi, scv_bt_planner, simple_behavior_planner),
SCV_localization_ros2(/hunter/velocity), hunter_teleop_mux(/cmd_vel -> /final_cmd) 를
서브모듈 수정 없이 재사용할 수 있다.

주의: scout_base 는 기본으로 /cmd_vel 을 구독하는데, SCV 에서는 /cmd_vel 이
hunter_teleop_mux 의 "자율주행 입력"이다. 반드시 scout_base 의 cmd_vel 을
이 노드의 출력 토픽(기본 /scout/cmd_vel)으로 remap 해야 mux·E-stop 을 우회하지 않는다
(scout_mini_start.launch.py 참고).

TODO(scout-mini): scout_ros2(scout_base, scout_msgs) 서브모듈 추가 후 실차에서 검증.
TODO(scout-mini): 성능이 필요하면 hunter_base 처럼 C++(ugv_sdk ScoutRobot 직접 사용)로 이식.
"""

import math

import rclpy
from geometry_msgs.msg import Twist
from rclpy.node import Node
from std_msgs.msg import Float64

from bring_up.scout_mini_kinematics import (
    ScoutMiniParams,
    apply_skid_steer_compensation,
    equivalent_steering_angle,
    limit_twist,
)

try:
    from hunter_msgs.msg import HunterStatus
except ImportError:  # hunter_msgs 없는 환경(단독 테스트)에서도 명령 브리지는 동작
    HunterStatus = None

try:
    # TODO(scout-mini): scout_ros2 서브모듈이 없으면 상태 브리지는 비활성화된다.
    from scout_msgs.msg import ScoutStatus
except ImportError:
    ScoutStatus = None


class ScoutMiniBridge(Node):

    def __init__(self):
        super().__init__('scout_mini_bridge')
        defaults = ScoutMiniParams()

        # --- topics -------------------------------------------------------
        self.declare_parameter('input_cmd_topic', '/final_cmd')
        self.declare_parameter('output_cmd_topic', '/scout/cmd_vel')
        self.declare_parameter('scout_status_topic', '/scout_status')
        self.declare_parameter('hunter_status_topic', '/hunter_status')
        self.declare_parameter('velocity_topic', '/hunter/velocity')
        self.declare_parameter('speed_topic', 'current_speed')
        self.declare_parameter('steer_topic', 'current_steer_angle')
        self.declare_parameter('publish_hunter_compat', True)

        # --- limits -------------------------------------------------------
        # 운용 한계는 차량 한계(3.0 m/s, 2.52 rad/s)보다 훨씬 낮게 시작한다.
        # TODO(scout-mini): 실차 시험 후 단계적으로 상향.
        self.declare_parameter('max_linear_velocity', 1.0)
        self.declare_parameter('min_linear_velocity', -0.5)
        self.declare_parameter('max_angular_velocity', 0.8)
        self.declare_parameter('angular_gain', 1.0)
        self.declare_parameter('allow_pivot_turn', False)
        self.declare_parameter('pivot_min_speed', 0.05)

        # --- safety -------------------------------------------------------
        self.declare_parameter('cmd_timeout', 0.5)
        self.declare_parameter('rate', 50.0)

        # --- Hunter 호환 상태 -----------------------------------------------
        # 등가 조향각 계산용 가상 휠베이스. 상위 smppi 가 Hunter(0.65 m) 모델로
        # omega 를 만들므로 같은 값을 쓰면 /hunter_status.steering_angle 이
        # 컨트롤러의 delta 와 일치한다.
        self.declare_parameter('virtual_wheelbase', 0.65)
        self.declare_parameter('track', defaults.track)

        gp = self.get_parameter
        self.max_v = gp('max_linear_velocity').value
        self.min_v = gp('min_linear_velocity').value
        self.max_w = min(gp('max_angular_velocity').value, defaults.max_angular)
        self.angular_gain = gp('angular_gain').value
        self.allow_pivot = gp('allow_pivot_turn').value
        self.pivot_min_speed = gp('pivot_min_speed').value
        self.cmd_timeout = gp('cmd_timeout').value
        self.virtual_wheelbase = gp('virtual_wheelbase').value
        self.compat = gp('publish_hunter_compat').value

        self.last_cmd = Twist()
        self.last_cmd_time = None
        self.timed_out = True

        self.cmd_pub = self.create_publisher(Twist, gp('output_cmd_topic').value, 10)
        self.create_subscription(Twist, gp('input_cmd_topic').value, self.cmd_callback, 10)

        self.status_pub = None
        self.velocity_pub = None
        self.speed_pub = None
        self.steer_pub = None
        if self.compat and ScoutStatus is not None:
            self.velocity_pub = self.create_publisher(Float64, gp('velocity_topic').value, 10)
            self.speed_pub = self.create_publisher(Float64, gp('speed_topic').value, 10)
            self.steer_pub = self.create_publisher(Float64, gp('steer_topic').value, 10)
            if HunterStatus is not None:
                self.status_pub = self.create_publisher(
                    HunterStatus, gp('hunter_status_topic').value, 10)
            self.create_subscription(
                ScoutStatus, gp('scout_status_topic').value, self.status_callback, 10)
        elif self.compat:
            self.get_logger().warn(
                'scout_msgs 없음 — /hunter_status 호환 상태 브리지 비활성 '
                '(scout_ros2 서브모듈 추가 필요)')

        self.create_timer(1.0 / gp('rate').value, self.tick)
        self.get_logger().info(
            f'Scout Mini bridge: {gp("input_cmd_topic").value} -> '
            f'{gp("output_cmd_topic").value}, v<={self.max_v} m/s, '
            f'|w|<={self.max_w} rad/s, pivot={self.allow_pivot}')

    # ------------------------------------------------------------------ cmd
    def cmd_callback(self, msg: Twist):
        self.last_cmd = msg
        self.last_cmd_time = self.get_clock().now()

    def map_command(self, v_in: float, w_in: float) -> tuple:
        """Ackermann 가정의 (v, omega) 를 Scout Mini 명령으로 매핑한다."""
        v, w = limit_twist(v_in, w_in, self.max_v, self.max_w, self.min_v)
        if not self.allow_pivot and abs(v) < self.pivot_min_speed:
            # 상위 컨트롤러는 Ackermann 이라 정지 상태 회전을 의도하지 않는다.
            # 잔여 omega 로 제자리에서 도는 일을 막는다.
            # TODO(scout-mini): BT planner 에 제자리 회전 행동(ALIGN 등)을 넣으면
            # allow_pivot_turn=true 로 열 것.
            w = 0.0
        w = apply_skid_steer_compensation(w, self.angular_gain)
        return v, max(-self.max_w, min(self.max_w, w))

    def tick(self):
        out = Twist()
        now = self.get_clock().now()
        stale = (self.last_cmd_time is None or
                 (now - self.last_cmd_time).nanoseconds * 1e-9 > self.cmd_timeout)
        if stale:
            if not self.timed_out and self.last_cmd_time is not None:
                self.get_logger().warn(
                    f'/final_cmd {self.cmd_timeout:.2f}s 무수신 — 정지 명령 송출')
            self.timed_out = True
        else:
            self.timed_out = False
            out.linear.x, out.angular.z = self.map_command(
                self.last_cmd.linear.x, self.last_cmd.angular.z)
        # 정지(0) 도 계속 내보낸다 — scout 펌웨어의 CAN 명령 타임아웃과 무관하게 명시적으로 정지.
        self.cmd_pub.publish(out)

    # --------------------------------------------------------------- status
    def status_callback(self, msg):
        v = float(msg.linear_velocity)
        w = float(getattr(msg, 'angular_velocity', 0.0))
        steer = equivalent_steering_angle(v, w, self.virtual_wheelbase)

        self.velocity_pub.publish(Float64(data=v))
        self.speed_pub.publish(Float64(data=v))
        self.steer_pub.publish(Float64(data=math.degrees(steer)))  # hunter_state_parser 와 같은 deg

        if self.status_pub is None:
            return
        out = HunterStatus()
        out.header = msg.header
        out.linear_velocity = v
        out.steering_angle = steer
        # AgileX 프로토콜 공통 값(0 standby / 1 CAN / 3 RC)이라 그대로 넘긴다.
        # scv_bt_planner·simple_behavior_planner 의 control_mode 게이트가 이 값에 의존.
        # TODO(scout-mini): Scout Mini 펌웨어(프로토콜 V1/V2)에서 값이 같은지 실차 확인.
        out.vehicle_state = msg.vehicle_state
        out.control_mode = msg.control_mode
        out.error_code = msg.error_code
        out.battery_voltage = msg.battery_voltage
        # TODO(scout-mini): actuator_states — HunterStatus 는 3개(조향1+구동2),
        # Scout 는 구동 4개라 1:1 대응이 안 된다. 전용 메시지(scout_msgs) 구독으로 전환 검토.
        self.status_pub.publish(out)


def main(args=None):
    rclpy.init(args=args)
    node = ScoutMiniBridge()
    try:
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        try:
            node.cmd_pub.publish(Twist())  # 종료 시 정지
        except Exception:
            pass
        node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()


if __name__ == '__main__':
    main()
