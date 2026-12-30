# gyro_bias_corrector

IMU의 gyro 편향(가만히 있어도 도는 것처럼 읽히는 값)을 빼서 다시 낸다. 편향은 두 방법으로 알아낸다.

| 방법      | 언제                                                                     | 고치는 축     |
| --------- | ------------------------------------------------------------------------ | ------------- |
| 정지 평균 | 바퀴 속도가 0인 동안. 조향은 보지 않는다                                 | x, y, z 세 축 |
| LIO 비교  | 주행 중. scan마다 gyro로 잰 yaw 회전과 FAST-LIO가 잰 yaw 회전을 비교한다 | z(yaw)        |

라이다가 없거나 FAST-LIO가 돌지 않으면 정지 평균만 쓴다.

```
/sensing/vectornav/output/imu ─┬─> gyro_bias_corrector ─┬─> /sensing/gyro_bias_corrector/output/imu            ──> ekf_odom, ekf_map, pointcloud_filter
/odometry/wheel ───────────────┤                        └─> /sensing/gyro_bias_corrector/output/lio_consistent ──> lio_twist_relay
/lio/odometry ─────────────────┘
```

## 처리

### 정지 평균

로봇이 멈춰 있으면 실제 회전은 0이다. 그때 gyro가 읽는 값이 곧 편향이다.

1. 바퀴 속도가 `still.speed_threshold`보다 작아지면 정지로 본다.
2. 멈춘 뒤 `still.settle_sec` 동안은 세지 않는다. 멈춘 직후에는 차체가 흔들린다.
3. 그 뒤의 gyro 샘플을 모아 평균낸다. `still.min_samples`개가 모이면 그 평균이 세 축의 편향이 된다. 정지가 이어지는 동안 평균은 계속 갱신된다.
4. 바퀴가 움직이면 모은 샘플을 버린다. 편향은 마지막 평균을 유지한다.
5. 마지막 바퀴 속도가 `still.wheel_timeout_sec`보다 오래되면 샘플을 세지 않는다. 바퀴 오도메트리가 끊긴 동안 움직이는 로봇을 정지로 잘못 보지 않으려는 것이다.

정지 평균이 나오면 LIO 비교의 yaw 편향도 그 값으로 바꾼다. 정지 중의 평균이 주행 중의 추정보다 정확하기 때문이다.

### LIO 비교 (yaw)

전에 `prior_map_localization`의 `lio_twist_relay` 안에 있던 계산(`GyroBias`)을 그대로 옮겼다(`LioYawBias`).

- scan마다 IMU의 yaw 회전(base frame z축)과 FAST-LIO의 yaw 회전 차이로 편향을 갱신한다. 시간 상수는 `lio.bias_time_constant_sec`다. 급하게 바꾸지 않고 천천히 따라간다.
- `lio.check_window_sec` 동안 두 회전의 차이가 `lio.check_threshold_deg + lio.check_turn_ratio x 회전량`을 넘으면, FAST-LIO가 틀어졌다고 본다. 그러면 `lio.hold_sec` 동안 편향을 갱신하지 않는다. 그 동안은 `/sensing/gyro_bias_corrector/output/lio_consistent`에 `false`를 낸다.
- `lio_twist_relay`는 `false`를 받는 동안 LIO 속도(`/lio/twist`)를 EKF에 보내지 않는다. 보고는 다른 노드에서 오므로, 판정이 한 scan(0.1 s) 늦게 반영될 수 있다.

### 출력

입력 IMU 메시지를 그대로 두고 각속도에서 편향만 뺀다. 편향은 base frame에서 정하고(x, y는 정지 평균, z는 LIO 비교 또는 정지 평균), IMU frame으로 돌려서 뺀다. 방향, 가속도, 공분산은 바꾸지 않는다.

`/sensing/vectornav/output/imu`는 이미 VectorNav 장치가 보정한 각속도다(장치 안의 자세 필터 VPE, 방향 모드 absolute, 자력계 보정 HSI 실행). 이 노드는 장치가 남긴 편향을 다시 뺀다.

## 토픽

| 노드 안                   | launch remap               | 형식                                         |
| ------------------------- | -------------------------- | -------------------------------------------- |
| `~/input/imu`             | `/sensing/vectornav/output/imu`           | `sensor_msgs/Imu`                            |
| `~/input/wheel`           | `/odometry/wheel`          | `nav_msgs/Odometry`. `twist.linear.x`만 본다 |
| `~/input/lio`             | `/lio/odometry`            | `nav_msgs/Odometry`. FAST-LIO의 IMU 자세     |
| `~/output/imu`            | `/sensing/gyro_bias_corrector/output/imu` | `sensor_msgs/Imu`                            |
| `~/output/lio_consistent` | `/sensing/gyro_bias_corrector/output/lio_consistent`      | `std_msgs/Bool`. LIO 자세마다 하나           |

## 파라미터

`config/gyro_bias_corrector.param.yaml`에 있다. 코드에 기본값은 없다.

| 이름                         | 값                       | 뜻                                                                        |
| ---------------------------- | ------------------------ | ------------------------------------------------------------------------- |
| `base_frame`, `imu_frame`    | `base_link`, `vectornav` | TF로 IMU의 장착 방향을 찾는다                                             |
| `still.speed_threshold`      | 0.01 m/s                 | 이보다 느리면 정지                                                        |
| `still.settle_sec`           | 1.0 s                    | 멈춘 뒤 세지 않는 시간                                                    |
| `still.min_samples`          | 100                      | 평균을 쓰기 전에 모을 샘플 수(100 Hz IMU의 1 s)                           |
| `still.wheel_timeout_sec`    | 0.2 s                    | 바퀴 속도가 이보다 오래되면 정지로 보지 않는다                            |
| `lio.bias_time_constant_sec` | 10.0 s                   | LIO 비교로 편향을 따라가는 시간 상수                                      |
| `lio.check_window_sec`       | 2.0 s                    | 불일치 판정 구간                                                          |
| `lio.check_threshold_deg`    | 1.0 도                   | 불일치 판정의 기본 한계                                                   |
| `lio.check_turn_ratio`       | 0.03                     | 회전량에 비례해 더하는 한계. IMU와 LIO의 yaw 배율이 약 1% 다르기 때문이다 |
| `lio.hold_sec`               | 30.0 s                   | 불일치 뒤 LIO를 믿지 않는 시간                                            |

`lio.*` 값과 그 근거는 `lio_twist_relay`에 있던 것을 그대로 옮겼다.

## 실행

```bash
ros2 launch gyro_bias_corrector gyro_bias_corrector.launch.py [use_sim_time:=true] [param_file:=<path>]
```

## 검증

bag `20261029_171234_hunter_restamped`의 처음 150 s를 재생했다. 이 노드의 launch와 `prior_map_localization`의 `localization.launch.py`(`method:=fastlio_gps`)를 따로 띄웠다. 편향은 `/sensing/vectornav/output/imu`와 `/sensing/gyro_bias_corrector/output/imu`의 차이다.

| 시각  | 상태                                             | x            | y            | z (yaw)                    |
| ----- | ------------------------------------------------ | ------------ | ------------ | -------------------------- |
| 5 s   | 정지 중, 첫 평균                                 | -0.16 mrad/s | +0.04 mrad/s | -0.11 mrad/s (-0.006 도/s) |
| 20 s  | 주행. x, y는 처음 정지가 끝날 때(약 11 s)의 평균 | -0.04        | +0.19        | +0.25 (LIO 비교)           |
| 60 s  | 주행. x, y는 20~40 s 사이 정지 때의 평균         | +0.35        | -0.34        | +0.72 (+0.041 도/s)        |
| 149 s | 주행                                             | +0.35        | -0.34        | +0.60 (+0.034 도/s)        |

- `/sensing/gyro_bias_corrector/output/lio_consistent`는 1,490번 모두 `true`였다.
- yaw 편향은 0.04 도/s 안이었다. 이 bag의 기록(-0.02~+0.15 도/s)과 같은 범위다.

## 한계

- x, y의 편향은 정지할 때만 바뀐다. 오래 쉬지 않고 달리면 처음 정지 때의 값이 남는다.
- 정지 판정은 바퀴 속도만 본다. 바퀴는 멈췄는데 차체가 움직이는 경우(밀리거나 경사에서 미끄러짐)는 구분하지 못한다.
- 배율(실제보다 크게 재는 정도)은 고치지 않는다.
