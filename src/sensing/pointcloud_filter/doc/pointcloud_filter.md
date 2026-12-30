# pointcloud_filter

VLP-32C 점군을 받아 세 가지를 한다.

1. 로봇 뒤쪽 몸체에 맞은 점을 NaN으로 바꾼다. 이 점이 남으면 격자지도에 로봇 뒤 0.5~1 m가 장애물로 찍히고, MPPI가 자기 몸을 피하려다 멈춘다.
2. ring 노이즈 점을 NaN으로 바꾼다. 한 ring에서 이웃과 이어지지 않는 짧은 점 묶음이다.
3. deskew한 사본을 따로 낸다. 한 scan(0.1 s) 동안 로봇이 움직인 만큼 점을 옮겨, 모든 점을 scan stamp 시각의 라이다 자세 기준으로 놓는다.

```
/sensing/velodyne/output/points ─────────┬─> pointcloud_filter ─┬─> /sensing/pointcloud_filter/output/points   (1, 2)    ──> FAST-LIO, prior_map_matcher, simple_local_grid
/sensing/gyro_bias_corrector/output/imu ─┤                      └─> /sensing/pointcloud_filter/output/deskewed (1, 2, 3) ──> 라이다 디텍션
/odometry/local ─────────────────────────┘
```

`filtered`는 deskew하지 않는다. FAST-LIO는 자기 필터 안에서 직접 deskew한다. IMU로 예측한 움직임으로 점을 옮기고, 옮긴 점으로 위치, 속도, IMU 편향을 고친다. 그래서 deskew된 점을 받으면 두 번 보정된다. 또 `/odometry/local`은 FAST-LIO의 결과로 만들어지므로, 그것으로 FAST-LIO의 입력을 고치면 순환이 된다.

deskew에 쓰는 움직임은 localization이 낸다. 바퀴 속도의 스케일(0.935)과 뒷바퀴 축 기준은 localization에, gyro 편향 보정은 `gyro_bias_corrector`에만 있고, 이 노드는 받은 값을 점에 적용하기만 한다. 그래서 localization(`ekf_odom`)이 돌지 않으면 `deskewed`는 보정되지 않은 채 나온다.

## 구조

노드 하나 안에서 단계마다 라이브러리 하나를 둔다. 단계를 노드로 나누지 않는 이유는 복사 때문이다. 구독자가 받는 점군은 읽기 전용이라(`flux_wrapper::View`), 노드가 나뉘면 점을 고치는 단계마다 점군 전체를 새 버퍼에 복사해야 한다.

| 라이브러리     | 파일                | 하는 일                                                    |
| -------------- | ------------------- | ---------------------------------------------------------- |
| `rear_sector`  | `src/rear_sector/`  | 1. 뒤쪽 몸체                                               |
| `ring_outlier` | `src/ring_outlier/` | 2. ring 노이즈                                             |
| `deskew`       | `src/deskew/`       | 3. deskew와 움직임 샘플                                    |
| (헤더만)       | `src/point_layout/` | 점의 x, y, z 위치(`XyzOffsets`). 세 라이브러리가 함께 쓴다 |

- 세 라이브러리는 ROS와 서로를 모른다. 버퍼 하나의 점을 그 자리에서 고친다.
- 노드(`src/pointcloud_filter.cpp`)는 입력을 발행할 버퍼에 한 번 복사하고, 세 단계를 차례로 그 버퍼에 적용한다.
- 복사는 scan마다 두 번이다. 입력에서 `filtered`로 한 번, `filtered`에서 `deskewed`로 한 번이다. 두 번째는 FAST-LIO가 deskew 전 점을 받아야 해서 생긴다.

## 1. 뒤쪽 몸체

라이다 좌표계(`velodyne`)에서 뒤쪽(-x)을 가운데로 한 부채꼴이다. 높이는 보지 않는다.

```
                +x (앞)
                  ^
                  |
   +y (왼) <------L------> -y (오)
                 /|\
                / | \       좌우 45도씩, 합쳐 90도
               /  |  \      반지름 1.3 m (수평 거리)
              '---+---'
                -x (뒤)
```

판정은 비교만 쓴다: `x < 0`, `|y| <= -x * tan(width / 2)`, `x² + y² <= radius²`.

## 2. ring 노이즈

Autoware의 ring outlier filter와 같은 판정이다.

- ring마다 저장 순서(발사 순서, 곧 방위각 순서)로 점을 훑는다. NaN 점은 건너뛴다.
- 이웃한 두 점이 아래 두 조건을 모두 만족하면 같은 묶음(walk)으로 잇는다.
  - 먼 쪽 거리 < 가까운 쪽 거리 x `distance_ratio`
  - 두 점의 수평 방향 차이 < `max_azimuth_gap_deg`
- 묶음의 첫 점과 끝 점 사이 거리가 `object_length`보다 짧으면 그 묶음의 점을 모두 NaN으로 바꾼다.

방향 차이는 `atan2` 없이 외적과 내적으로 판정한다(`|cross| < tan(gap) * dot`). Autoware 코드는 ring의 마지막 점을 출력에서 빠뜨리는데, 여기서는 마지막 점도 판정한다.

bag `20261029_171234_hunter_restamped`의 scan 100장에서 유효한 점의 4.3%(scan당 2,168개)가 지워졌다.

| 거리      | 지워진 비율 |
| --------- | ----------- |
| 0~2 m     | 7.2%        |
| 2~5 m     | 2.2%        |
| 5~10 m    | 0.8%        |
| 10~20 m   | 1.6%        |
| 20~40 m   | 5.7%        |
| 40~80 m   | 12.1%       |
| 80 m 이상 | 7.6%        |

멀리서는 방위각 0.2도 간격이 이웃 점 사이를 벌려, 나뭇잎처럼 점이 하나씩 떨어진 표면이 지워진다. 위쪽 ring일수록 많이 지워진다(ring 0은 0.9%, ring 29는 9.0%).

## 3. deskew

### 움직임

| 성분   | 출처                                                                                                                                            | 쓰는 방식                                                                                                           |
| ------ | ----------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------- |
| 선속도 | `/odometry/local`(`ekf_odom`, 50 Hz)의 twist. 바퀴 속도(스케일 적용), FAST-LIO, IMU를 합친 값이다. child frame이 `deskew.base_frame`이어야 한다 | scan의 점 시각 범위에 들어온 샘플의 평균. scan 동안 일정하다고 놓는다                                               |
| 각속도 | `/sensing/gyro_bias_corrector/output/imu`(`gyro_bias_corrector`가 gyro 편향을 뺀 IMU, 100 Hz)                                                                  | 샘플마다 따로 쓴다. 각 시각에는 가장 가까운 샘플의 각속도가 적용된다. 그래서 회전은 IMU 샘플을 차례로 적분한 값이다 |

- 각속도 샘플은 점 시각 범위보다 양쪽으로 0.02 s(IMU 두 주기) 넓게 모은다. 처음과 끝의 점도 가장 가까운 샘플을 갖게 하려는 것이다.
- base의 twist를 라이다의 twist로 바꿀 때, 회전 때문에 라이다가 base 원점 주위로 움직이는 몫(`w x 라이다 위치`)을 더한다.
- TF(`base_link`에서 라이다, IMU로)는 frame마다 처음 한 번 찾고 다시 찾지 않는다(정적 변환이다).

scan 구간에 오도메트리 샘플이 없거나, 넓힌 구간에 IMU 샘플이 없거나, TF가 아직 없으면 그 scan의 `deskewed`는 보정하지 않은 채(`filtered`와 같은 점으로) 내고 WARN을 남긴다(5초 간격). Autoware의 distortion corrector와 같은 처리다.

### 보정

scan을 시각 구간으로 나눈다. 구간의 경계는 scan의 처음과 끝, stamp(시각 0), 이웃한 IMU 샘플 사이의 가운데다. 구간마다 twist가 하나다(선속도는 공통, 각속도는 그 구간의 IMU 샘플).

1. stamp의 자세를 단위 변환으로 놓고, 구간 경계의 자세를 stamp에서 양쪽으로 차례로 쌓는다. 경계 k에서 k+1로 갈 때 `P(k+1) = P(k) exp((t(k+1) - t(k)) * twist(k))`다.
2. 시각 `t`(stamp 기준, 대개 음수)에 잰 점 `p`는 그 시각이 들어 있는 구간 k에서 `p' = P(k) exp((t - t(k)) * twist(k)) p`로 옮긴다.

`exp`는 SE(3) 지수 사상이다.

```
exp(dt * twist) p = p + a (w x p) + b w x (w x p) + dt v + b (w x v) + c w x (w x v)
     a = sin(θ)/|w|,  b = (1 - cos θ)/|w|²,  c = (θ - sin θ)/|w|³,  θ = |w| dt
```

- `θ²`가 1e-4보다 작으면 a, b, c를 급수로 계산한다.
- 구간 경계의 자세는 double로, 점마다의 계산은 float로 한다. float가 double보다 1.8배 빠르고, 100 m에서도 오차는 0.1 mm 아래다.
- `t > 0`인 점(stamp보다 늦게 잰 점, VLP-32C에서 최대 0.6 ms)도 같은 식으로 옮긴다.
- 시험(`test_deskew`): scan 동안 회전이 0에서 1 rad/s로 고르게 빨라지는 경우를 100 Hz 샘플로 넣었다. 20 m 거리의 점이 작은 시간 간격으로 직접 적분한 값과 1 mm 안에서 맞았다. 같은 경우를 scan 구간의 평균 각속도 하나로 옮기면 16~25 cm 틀어졌다.

velodyne 드라이버의 scan stamp는 마지막 패킷의 시각이다(`timestamp_first_packet: false`). 점의 `time`은 패킷 시각에서 이 stamp를 뺀 값이라 -0.1 s~0 s다.

### 검증

FAST-LIO가 IMU로 deskew한 점(`/cloud_registered_body`)과 비교했다. 같은 측정점을 두 방식으로 옮긴 것이라 deskew가 맞으면 두 점군이 겹친다.

- FAST-LIO 점을 IMU frame에서 라이다 frame으로 옮긴 뒤, 이 노드의 출력(`filtered`과 `deskewed` 각각)에 강체 ICP로 맞췄다.
- ICP가 남긴 최근접 거리를 비교했다. 강체 ICP는 두 방식이 고른 기준 자세 차이만 없앤다. 그래서 남는 거리는 점마다 다르게 옮긴 정도의 차이다.
- bag `20261029_171234_hunter_restamped`의 처음 40 s(정지, 직진, 회전), scan 393장이다.

| 회전 속도 \|wz\| | scan | 속도    | FAST-LIO와 보정 전 점군 (중앙값 / p90) | FAST-LIO와 deskewed (중앙값 / p90) | 참고: 이전 방식 (중앙값 / p90) |
| ---------------- | ---- | ------- | -------------------------------------- | ---------------------------------- | ------------------------------ |
| 0.05 rad/s 미만  | 218  | 0 m/s   | 0.6 / 1.1 mm                           | 0.7 / 1.3 mm                       | 0.6 / 1.1 mm                   |
| 0.05~0.3 rad/s   | 77   | 0.4 m/s | 21.2 / 56.2 mm                         | 8.6 / 26.2 mm                      | 9.6 / 25.8 mm                  |
| 0.3~0.6 rad/s    | 57   | 1.4 m/s | 52.2 / 159.7 mm                        | 13.8 / 41.4 mm                     | 12.0 / 37.2 mm                 |
| 0.6 rad/s 이상   | 41   | 1.3 m/s | 66.4 / 209.4 mm                        | 14.9 / 41.6 mm                     | 16.1 / 40.3 mm                 |

- 이번 실행에서는 `prior_map_localization`(`method:=fastlio_gps`)을 함께 돌려 `/odometry/local`과 `/imu/corrected`(그때의 이름. yaw 편향만 고친 IMU)를 만들었다. 비교용 FAST-LIO는 따로 하나 더 띄워 `/cloud_registered_body`를 받았다.
- "이전 방식"은 `/odometry/wheel`(스케일 없음, `base_link`)의 속도와 scan 구간 평균 각속도를 쓰던 때의 값이다.
- 지금 방식과 이전 방식의 차이는 1~2 mm로, 이 비교로는 구분되지 않는다. 이 구간의 회전 속도가 scan 0.1 s 안에서는 거의 일정했기 때문으로 보인다.
- 남은 9~15 mm가 어느 쪽의 오차인지는 이 비교로 알 수 없다. 이 노드는 EKF의 속도를 scan 동안 일정하게 쓰고, FAST-LIO는 자기가 추정한 속도와 IMU 가속도로 scan 안의 속도 변화까지 따라간다.

## 출력

- 두 출력 모두 지운 점을 빼지 않고 x, y, z를 NaN으로 바꾼다. 점 개수, 정렬된 형태(organized), intensity, ring, time은 입력과 같다.
- velodyne 드라이버도 반사가 없는 점을 NaN으로 내므로 소비자는 NaN을 이미 처리한다.
- `is_dense`는 `false`로 낸다.
- 입력에 float32 `x`, `y`, `z`, `time`과 uint16 `ring`이 없으면 그 점군을 버리고 ERROR를 남긴다.

## 토픽

| 노드 안             | launch remap                | 형식                                                            |
| ------------------- | --------------------------- | --------------------------------------------------------------- |
| `~/input/points`    | `/sensing/velodyne/output/points`          | `sensor_msgs/PointCloud2`, `flux_wrapper` 구독, reliable        |
| `~/input/imu`       | `/sensing/gyro_bias_corrector/output/imu`  | `sensor_msgs/Imu`, ROS 구독. `gyro_bias_corrector`가 낸다       |
| `~/input/odom`      | `/odometry/local`           | `nav_msgs/Odometry`, ROS 구독. localization의 `ekf_odom`이 낸다 |
| `~/output/points`   | `/sensing/pointcloud_filter/output/points` | 1, 2를 적용한 점군                                              |
| `~/output/deskewed` | `/sensing/pointcloud_filter/output/deskewed` | 1, 2, 3을 적용한 점군                                           |

## 파라미터

| 이름                               | 값          | 뜻                                                         |
| ---------------------------------- | ----------- | ---------------------------------------------------------- |
| `rear_sector.radius`               | 1.3         | 반지름(m). 수평 거리다                                     |
| `rear_sector.width_deg`            | 90.0        | 부채꼴 전체 각도(도). 0보다 크고 180보다 작아야 한다       |
| `ring_outlier.distance_ratio`      | 1.03        | 이웃 점을 같은 묶음으로 잇는 거리 비율의 상한              |
| `ring_outlier.object_length`       | 0.05        | 이보다 짧은 묶음(m)은 노이즈다                             |
| `ring_outlier.max_azimuth_gap_deg` | 1.0         | 이웃 점을 잇는 수평 방향 차이의 상한(도)                   |
| `deskew.base_frame`                | `base_link` | 오도메트리 twist의 frame. IMU 각속도를 이 frame으로 돌린다 |

ring outlier의 세 값은 Autoware의 기본값이다.

## 전송

점군 입력과 출력은 `flux_wrapper`로 주고받는다. 경로는 프로세스 환경의 `ENABLE_FLUX`로 정해진다. `1`이면 flux, 아니면 DDS다. ROS mirror는 내지 않으므로 `ENABLE_FLUX=1`에서는 rviz2와 `ros2 bag`이 출력을 받지 못한다. IMU와 오도메트리는 작은 메시지라 ROS로 받는다.

```bash
ros2 launch pointcloud_filter pointcloud_filter.launch.py                 # ENABLE_FLUX=1: flux in, flux out
ENABLE_FLUX=0 ros2 launch pointcloud_filter pointcloud_filter.launch.py   # DDS로 녹화한 bag을 ros2 bag play로 재생할 때
```

## 측정

### 단계별 시간

bag `20261029_171234_hunter_restamped`의 scan 100장을 5번 돌렸다(57,984점, 22 byte/점). Jetson AGX Orin, 코어 11 고정, 격리 코어 아님. deskew의 선속도는 1.5 m/s, 각속도는 100 Hz 샘플 13개로 초당 -9도에서 99도까지 고르게 늘렸다(`bench_filter`).

| 단계                                   | p50      | p99      |
| -------------------------------------- | -------- | -------- |
| 입력 복사 (1.27 MB)                    | 120 us   | 137 us   |
| 뒤쪽 몸체                              | 107 us   | 128 us   |
| ring 노이즈                            | 814 us   | 874 us   |
| deskew (사본 복사 포함, IMU 샘플 13개) | 1,493 us | 1,590 us |

scan 한 장에 약 2.5 ms, 10 Hz에서 한 코어의 약 2.5%다. 한 실행에서 잰 값이다.

```bash
taskset -c 11 build/pointcloud_filter/bench_filter <scans.bin>    # [uint32 점 수, 점 수 x 22 byte]의 반복
taskset -c 11 build/pointcloud_filter/bench_rear_sector <cloud.bin> 22
```

### 뒤쪽 몸체 (이전 측정)

bag `20261110_180614_hunter`의 점군 한 장으로 잰 값이다.

| 항목                           | 값                                                                                                     |
| ------------------------------ | ------------------------------------------------------------------------------------------------------ |
| 부채꼴 안의 점                 | 3,422개                                                                                                |
| `mask_rear_sector` (복사 포함) | p50 86 us, p99 100 us. `bench_rear_sector`, i7-14700K 코어 27 고정, 격리 코어 아님, governor powersave |
| 발행 속도                      | DDS 입력 10.24 Hz, DDS 출력 10.14 Hz. flux 출력 10.29 Hz(입력 10.41 Hz)                                |

같은 bag을 재생하며 격자지도와 MPPI를 함께 돌렸을 때, 로봇 주변(앞뒤 1.5 m, 좌우 1 m)의 점유 칸은 0개였다. MPPI가 "no collision-free solution"으로 멈춘 횟수도 0이었다. 필터를 넣기 전에는 같은 범위에 점유 칸이 남았고, 명령의 약 21%가 정지였다.

## 한계

- bag `20261029_171234_hunter_restamped`에서는 부채꼴 밖, 라이다 높이(z 약 0)에 거리 0.9~1.9 m인 점이 scan마다 약 14,700개 있다. 방위각 120도에서 -60도까지(뒤와 오른쪽)다. 로봇 몸체나 실은 짐으로 보이고, 지금의 부채꼴은 이것을 덮지 못한다. 몸체 영역을 상자로 정하는 기능(crop box)은 보류 중이다.
- twist를 scan 동안 일정하게 놓으므로, scan 안에서 급히 가속하거나 회전 방향을 바꾸면 그만큼 남는다.
