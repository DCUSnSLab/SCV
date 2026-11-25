"""Scout Mini (4WD skid-steer) 기구학 헬퍼 — ROS 비의존 순수 함수.

SCV 기존 스택은 Hunter 2.0(Ackermann) 기준이다.
  * smppi/sa_mppi 는 [v, delta] 를 최적화한 뒤 omega = v*tan(delta)/L 로 바꿔
    geometry_msgs/Twist(v, omega) 를 /final_cmd 로 낸다.
  * hunter_base 는 그 Twist 를 다시 조향각으로 되돌려(AngelVelocity2Angel) CAN 에 싣는다.
  * /hunter_status.steering_angle, /hunter/velocity 를 planner·localization 이 읽는다.

Scout Mini 는 CAN 으로 (v, omega) 를 직접 받으므로 조향각 변환이 필요 없다.
이 모듈은 (1) 명령 제한, (2) 기존 소비자용 "등가 조향각" 역산,
(3) 좌우 바퀴 속도/오도메트리 적분을 제공한다.

수치는 AgileX scout_ros2(scout_base/scout_params.hpp)·ugv_sdk ScoutMiniLimits 기준의
초기값이다. TODO(scout-mini): 실차 매뉴얼·실측으로 전부 재확인할 것.
"""

import math
from dataclasses import dataclass


@dataclass(frozen=True)
class ScoutMiniParams:
    """Scout Mini 기구 파라미터 (초기값, 실측 검증 필요)."""

    track: float = 0.416          # 좌우 바퀴 간격 [m]  TODO(scout-mini): 실측
    wheelbase: float = 0.3132     # 앞뒤 축간 거리 [m]  TODO(scout-mini): 실측
    wheel_radius: float = 0.08    # [m]                 TODO(scout-mini): 실측
    max_linear: float = 3.0       # ugv_sdk ScoutMiniLimits::max_linear [m/s]
    max_angular: float = 2.5235   # ugv_sdk ScoutMiniLimits::max_angular [rad/s]
    length: float = 0.612         # 차체 길이 [m] (footprint 용)
    width: float = 0.580          # 차체 폭 [m]


def clamp(value: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, value))


def limit_twist(v: float, w: float, max_v: float, max_w: float,
                min_v: float = None) -> tuple:
    """(v, omega) 를 운용 한계로 자른다. NaN/inf 는 정지로 취급."""
    if not (math.isfinite(v) and math.isfinite(w)):
        return 0.0, 0.0
    lo_v = -max_v if min_v is None else min_v
    return clamp(v, lo_v, max_v), clamp(w, -max_w, max_w)


def apply_skid_steer_compensation(w: float, angular_gain: float) -> float:
    """스키드-스티어 미끄럼 보정.

    4WD 스키드-스티어는 회전 시 타이어가 옆으로 미끄러져 실제 yaw rate 가
    명령보다 작게 나온다(노면 의존). angular_gain(>=1) 을 곱해 보상한다.
    TODO(scout-mini): 노면별(아스팔트/보도블록/잔디) 실측으로 gain 을 구할 것.
    """
    return w * angular_gain


def equivalent_steering_angle(v: float, w: float, virtual_wheelbase: float,
                              min_speed: float = 0.05,
                              max_angle: float = math.pi / 2) -> float:
    """(v, omega) 를 Ackermann 등가 조향각 delta = atan(L*omega/v) 로 역산한다.

    /hunter_status.steering_angle 을 읽는 기존 소비자(planner 로그·분석 스크립트)
    호환용이다. 제자리 회전(|v| < min_speed)은 Ackermann 으로 표현할 수 없으므로
    부호만 살려 max_angle 로 포화시킨다.
    """
    if abs(v) < min_speed:
        if abs(w) < 1e-6:
            return 0.0
        return math.copysign(max_angle, w)
    return clamp(math.atan(virtual_wheelbase * w / v), -max_angle, max_angle)


def wheel_speeds(v: float, w: float, track: float) -> tuple:
    """차동구동 좌/우 바퀴 선속도 [m/s]. (left, right)"""
    half = track / 2.0
    return v - w * half, v + w * half


def body_twist_from_wheels(v_left: float, v_right: float, track: float) -> tuple:
    """좌/우 바퀴 선속도 -> (v, omega). 미끄럼 미보정 이상 모델."""
    return (v_right + v_left) / 2.0, (v_right - v_left) / track


def integrate_unicycle(x: float, y: float, yaw: float, v: float, w: float,
                       dt: float) -> tuple:
    """유니사이클 모델 정확 적분(원호). hunter_base 의 bicycle_model 대응.

    TODO(scout-mini): scout_base 가 내는 오도메트리를 그대로 쓸지, 이 함수로
    IMU yaw rate 를 섞어 다시 적분할지 결정. 스키드-스티어의 바퀴 기반 yaw 는
    신뢰도가 낮다 — localization 에서는 속도만 쓰고 yaw 는 IMU/LIO 에 맡기는 편이 안전.
    """
    if abs(w) < 1e-9:
        return x + v * math.cos(yaw) * dt, y + v * math.sin(yaw) * dt, yaw
    r = v / w
    new_yaw = yaw + w * dt
    return (x + r * (math.sin(new_yaw) - math.sin(yaw)),
            y - r * (math.cos(new_yaw) - math.cos(yaw)),
            math.atan2(math.sin(new_yaw), math.cos(new_yaw)))
