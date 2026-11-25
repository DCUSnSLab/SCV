import math

from bring_up.scout_mini_kinematics import (
    body_twist_from_wheels,
    equivalent_steering_angle,
    integrate_unicycle,
    limit_twist,
    wheel_speeds,
)


def test_limit_twist_clamps_and_rejects_nan():
    assert limit_twist(2.0, -3.0, 1.0, 0.8) == (1.0, -0.8)
    assert limit_twist(-2.0, 0.1, 1.0, 0.8, min_v=-0.5) == (-0.5, 0.1)
    assert limit_twist(float('nan'), 0.1, 1.0, 0.8) == (0.0, 0.0)
    assert limit_twist(0.5, float('inf'), 1.0, 0.8) == (0.0, 0.0)


def test_equivalent_steering_matches_ackermann_roundtrip():
    wheelbase, v, delta = 0.65, 1.0, 0.3
    w = v * math.tan(delta) / wheelbase   # smppi 의 변환
    assert math.isclose(equivalent_steering_angle(v, w, wheelbase), delta, abs_tol=1e-9)
    # 후진 시 부호: hunter_base AngelVelocity2Angel 과 같이 delta 부호가 뒤집힌다
    assert equivalent_steering_angle(-1.0, w, wheelbase) < 0


def test_equivalent_steering_pivot_saturates():
    assert equivalent_steering_angle(0.0, 0.0, 0.65) == 0.0
    assert equivalent_steering_angle(0.0, 0.5, 0.65) == math.pi / 2
    assert equivalent_steering_angle(0.0, -0.5, 0.65) == -math.pi / 2


def test_wheel_speeds_roundtrip():
    track = 0.416
    left, right = wheel_speeds(0.8, 0.5, track)
    assert left < right
    v, w = body_twist_from_wheels(left, right, track)
    assert math.isclose(v, 0.8) and math.isclose(w, 0.5)


def test_integrate_unicycle():
    x, y, yaw = integrate_unicycle(0.0, 0.0, 0.0, 1.0, 0.0, 2.0)
    assert (x, y, yaw) == (2.0, 0.0, 0.0)
    # 반지름 1 m 원을 1/4 바퀴
    x, y, yaw = integrate_unicycle(0.0, 0.0, 0.0, 1.0, 1.0, math.pi / 2)
    assert math.isclose(x, 1.0, abs_tol=1e-9)
    assert math.isclose(y, 1.0, abs_tol=1e-9)
    assert math.isclose(yaw, math.pi / 2, abs_tol=1e-9)
    # 제자리 회전
    x, y, yaw = integrate_unicycle(1.0, 2.0, 0.0, 0.0, 1.0, 0.5)
    assert math.isclose(x, 1.0) and math.isclose(y, 2.0) and math.isclose(yaw, 0.5)
