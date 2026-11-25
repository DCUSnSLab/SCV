# Scout Mini / ARM(Jetson) 포팅 — 1단계 초안

- 브랜치: `feature/scout-mini-arm_park` (로컬 전용, push·PR 없음)
  - **플레이스홀더 이름이다.** 연구실 Notion Tasks 에 이 작업의 Task 가 아직 없어 `GEN-####` 없이 만들었다.
    Task 가 생기면 브랜치명·커밋·PR 제목에 ID 를 붙여 정리한다.
- base: `feature/bt-planner` @ `67b2dd1e`
- 범위: 차량 베이스(AgileX Hunter 2.0, Ackermann) → **AgileX Scout Mini(4WD 스키드-스티어)**,
  컴퓨트 x86_64 → **ARM(aarch64, Jetson)**
- 상태: **초안 + TODO**. ARM 빌드·실차 연동은 하지 않았다.

## 1. 설계 방침 — 기존 계약 유지

서브모듈(command_center, localization, hunter_ros2 …)을 건드리지 않고 Scout Mini 를 붙이기 위해
Hunter 베이스가 스택에 제공하던 토픽 계약을 `bring_up` 안의 브리지로 재현한다.

| 계약 | Hunter (기존) | Scout Mini (이 브랜치) |
|---|---|---|
| 명령 입력 | `/final_cmd` Twist(v, ω) → `hunter_base` 가 조향각으로 역산 | `/final_cmd` → `scout_mini_bridge` → `/scout/cmd_vel` → `scout_base` |
| 상태 | `/hunter_status` (HunterStatus) | `/scout_status` → 브리지가 `/hunter_status` 로 변환(등가 조향각) |
| 속도 | `/hunter/velocity`, `current_speed`, `current_steer_angle` | 브리지가 같은 토픽으로 발행 |
| 휠 오도메트리 | `odometry/wheel` (bicycle model 적분) | `scout_base` 의 `odom_topic_name:=odometry/wheel` |
| 수동/자율 mux | `hunter_teleop_mux` (`/cmd_vel`,`/remote/*` → `/final_cmd`) | 그대로 재사용(차종 무관) |

`scout_base` 는 기본으로 `/cmd_vel` 을 구독하는데 SCV 에서 `/cmd_vel` 은 mux 의 자율주행 입력이다.
직접 물리면 mux·E-stop 을 우회하므로 launch 에서 `/scout/cmd_vel` 로 remap 한다.

## 2. 추가·수정 파일

| 경로 | 상태 | 내용 |
|---|---|---|
| `src/bring_up/bring_up/scout_mini_kinematics.py` | 초안 완료(단위 테스트 통과) | 명령 제한, 등가 조향각, 바퀴 속도, 유니사이클 적분 |
| `src/bring_up/bring_up/scout_mini_bridge.py` | 초안 완료(실행 미검증) | `/final_cmd`→Scout 명령, 워치독, Hunter 호환 상태 발행 |
| `src/bring_up/launch/scout_mini_start.launch.py` | TODO 스텁 | `scout_base` + 브리지. `scout_ros2` 서브모듈·URDF 없음 |
| `config/params/scout_mini_params.yaml` | 초안 완료(수치 미검증) | 브리지 파라미터 + command_center 변경 대상 값 메모 |
| `scripts/scout_mini_arm_env.sh` | TODO 스텁 | 아키텍처 점검, 아키텍처별 colcon 인자, CAN bring-up 안내(실행 안 함) |
| `src/bring_up/test/test_scout_mini_kinematics.py` | 초안 완료 | 기구학 pytest 5건 |
| `src/bring_up/setup.py`, `package.xml` | 수정 | `scout_mini_bridge` entry point, 메시지 의존성 |

## 3. 기구학 차이로 손봐야 할 모듈

Scout Mini 는 (v, ω) 를 직접 받고 제자리 회전이 가능하다. 반면 스택은 곳곳에서 Ackermann 을 가정한다.
현재 컨트롤러가 내는 (v, ω) 는 차동구동이 따라갈 수 있는 부분집합이므로 **브리지만으로 주행 자체는 가능**하고,
아래는 성능·정확도를 위해 뒤따라야 하는 수정이다(모두 서브모듈 내부 — 이 브랜치에서는 수정하지 않음).

- `command_center/controller/smppi`, `sa_mppi`
  - `motion_models/ackermann_model.py`: 상태 전이 ω = v·tan(δ)/L, 제어 [v, δ]. 차동구동 모델([v, ω]) 추가 필요.
  - `optimizer/smppi_optimizer.py` `get_control_command`: δ 한계·횡가속 캡(atan(L·ay/v²)).
  - `config/*_params.yaml`: `wheelbase 0.65`, `max_steering_angle 0.3665`, `min_turning_radius 1.70`,
    footprint(Hunter 980×745 → Scout Mini 612×580), `radius 0.6`.
- `command_center/Behavior_Planner/scv_bt_planner`
  - `profiles.cpp`, `bt_planner_node.cpp`: wheelbase / max_steering_angle / radius 기본값.
  - `hazard_waypoints.hpp`: `turn_radius 1.7`(Hunter 최소 회전반경), `clear_radius 0.75`(차체 반폭 0.37 기준).
  - `/hunter_status.control_mode`(1=CAN, 3=RC) 게이트 — Scout Mini 펌웨어 값 동일 여부 확인.
  - 제자리 회전 행동이 없다. 추가하면 브리지 `allow_pivot_turn` 을 연다.
- `localization/SCV_localization_ros2`: `/hunter/velocity` 를 바퀴 속도로 사용. 스키드-스티어는 회전 중
  바퀴 속도·yaw 오차가 크므로 wheel_scale 재보정, yaw 는 IMU/LIO 에 의존.
- `localization/robot_localization` (`dual_ekf_navsat*.yaml`): `odometry/wheel` 의 yaw·vyaw 융합 설정 재검토.
- `vehicle/hunter2_description`: 센서 마운트 TF·footprint 가 Hunter 기준. Scout Mini description 필요.
- `costmap/*`: footprint·inflation 반경.

## 4. x86 → ARM 전환 지점

| 위치 | 내용 | 조치 |
|---|---|---|
| `localization/FAST_LIO_ROS2/CMakeLists.txt` | x86/amd64 에서만 OpenMP 병렬(`MP_EN`) 활성, 그 외 `MP_PROC_NUM=1` | aarch64 분기 추가(서브모듈 수정 필요) |
| `localization/SCV_localization_ros2/CMakeLists.txt` | `SCV_LOCALIZATION_CUDA_ARCHITECTURES` 기본 `86` | Jetson Orin `87`/Xavier `72` 지정 — `scout_mini_arm_env.sh colcon-args` |
| `command_center/costmap/local_costmap/CMakeLists.txt` | `-O3 -march=native` | 네이티브 빌드는 가능, 교차 빌드·이미지 공유 불가 |
| `controller/smppi`, `sa_mppi` | PyTorch(`torch.cuda`) | Jetson 은 JetPack 용 NVIDIA 휠 필요(PyPI aarch64 휠은 CPU 전용). 샘플 수 K 재조정 |
| `perception/*` (ultralytics, pointpillars/OpenPCDet, terrain_seg, tl_roi_infer, pcd_ground_filter) | torch·CUDA·TensorRT 엔진 | 엔진 파일은 장치별 재생성, OpenPCDet(spconv) aarch64 빌드 확인 |
| `sensor_pkg/zed-ros2-wrapper` | ZED SDK(아키텍처별 바이너리), CUDA | 탑재 여부 결정. 미탑재면 빌드 제외 |
| `sensor_pkg/realsense-ros` | librealsense2 apt 는 Jetson 에서 소스/RSUSB 빌드가 흔함 | 설치 경로 확인 |
| `vehicle/ugv_sdk` | 아키텍처 중립(`CMAKE_SYSTEM_PROCESSOR` 로 경로 구성). CAN 은 `gs_usb` 전제 | Jetson 내장 CAN 사용 시 `mttcan` |
| `perception/build`, `perception/install` | x86_64 빌드 산출물이 서브모듈 워킹트리에 있음 | ARM 장치로 복사 금지, 새로 빌드 |

x86 전용 SIMD 인트린직(`immintrin` 등)을 직접 쓰는 코드와 저장소에 커밋된 바이너리(.so/.whl/.engine)는 찾지 못했다.

## 5. 이 브랜치에서 하지 않은 것 (승인 필요)

- **`src/vehicle/scout_ros2` 서브모듈 추가** — `scout_base`, `scout_msgs` 가 없으면 launch 의 베이스 노드와
  상태 브리지가 동작하지 않는다. `.gitmodules`·서브모듈 포인터 변경이라 보류.
- `ugv_sdk` 는 DCUSnSLab 포크 `scv-devel` 이다. `scout_ros2` 가 요구하는 ugv_sdk API 와 맞는지 미확인.
- 서브모듈 내부 수정(3·4절 전부).
- Scout Mini description 패키지 신설(디렉토리 추가).

## 6. 다음 단계

1. Notion Task 생성 → 브랜치명 정리, `scout_ros2` 서브모듈 추가 승인.
2. Jetson 모델·JetPack 확정 → `scripts/scout_mini_arm_env.sh info` 로 점검, 패키지별 ARM 빌드.
3. 차량을 띄운 채(바퀴 공중) CAN 연결 → `candump`, `/scout_status` 확인, `control_mode` 값 대조.
4. 브리지 건식 시험(`enable_base:=false`) → 저속 실차: 한계·워치독·E-stop 경로 확인.
5. 스키드-스티어 보정: `angular_gain`, 바퀴 속도 스케일, 오도메트리 yaw 신뢰도.
6. command_center 에 차동구동 모션 모델·Scout Mini 프로파일 추가, footprint/회전반경 갱신.

---

## 2단계 진행 — 차동구동 신규 제어기 (2026-11-25)

사용자 결정: **차동구동 신규 제어기**로 진행(Ackermann 브리지 유지가 아님), 로컬 전용(push 없음, 별도 분기 예정), scout_ros2 서브모듈 추가 승인.

### command_center 서브모듈 (부모 포인터는 일부러 안 옮김)
- 서브모듈 로컬 브랜치 **`scout-mini-diffdrive_park`** @ `67f3be4` (base `cfdb6f7`, offrec/pit-avoid).
- 부모 저장소의 command_center 포인터는 **갱신하지 않았다**: 서브모듈이 기존에 offrec/pit-avoid·미커밋 변경 상태라 이를 부모 커밋에 끌어들이지 않기 위함. 정식 분기 시 의도적으로 포인터를 지정할 것.
- 변경(smppi, Hunter 경로 불변):
  - `motion_models/differential_model.py` 신설 — `DifferentialDriveModel`, 액션 2채널=ω, v=0 제자리 회전.
  - `optimizer/smppi_optimizer.py` — `drive_type` 분기(odom→a0 ω 직접, 명령 출력 ω 직접).
  - `scripts/mppi_main_node.py` — `vehicle.drive_type`(기본 ackermann) 선언·모델/한계 선택.
  - `config/smppi_params_scout_mini.yaml` — Scout Mini 프로파일 초안.
- 검증: py_compile OK, 차동모델 수치검증(폐형=스텝 3.6e-7, 제자리회전, ω 클램프) OK. ROS2 실행·실차 미검증.
- 아직: **sa_mppi** 컨트롤러에 같은 drive_type 분기 미적용. 샘플링 noise_std·속도/각속도 한계 실차 튜닝.

### scout_ros2 서브모듈
- `src/vehicle/scout_ros2` ← `agilexrobotics/scout_ros2`(branch humble), **로컬 추가**.
- 규약상 다른 서브모듈은 전부 `DCUSnSLab/*` 포크다. 정식 분기 시 DCUSnSLab 포크로 교체 권장(포크 아직 없음).
- 다음: launch(`scout_mini_start.launch.py`)에서 `scout_base` 노드 + `/scout/cmd_vel` remap 연결, ugv_sdk(scv-devel) API 호환 확인.
