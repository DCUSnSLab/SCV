#!/usr/bin/env bash
# Scout Mini / ARM(Jetson) 빌드·CAN 환경 스캐폴드 (초안).
#
# 사용:
#   scripts/scout_mini_arm_env.sh info        # 아키텍처·의존성 점검 (읽기 전용)
#   scripts/scout_mini_arm_env.sh colcon-args # 아키텍처별 colcon 인자를 stdout 으로 출력
#   scripts/scout_mini_arm_env.sh can-up      # can0 500k bring-up 명령을 "출력만" 한다
#
# 이 스크립트는 sudo 를 스스로 실행하지 않는다. can-up 은 실행할 명령을 보여 줄 뿐이다.
#
# 예) colcon build --symlink-install $(scripts/scout_mini_arm_env.sh colcon-args)
set -euo pipefail

ARCH="$(uname -m)"
CAN_IF="${SCV_CAN_IF:-can0}"
CAN_BITRATE="${SCV_CAN_BITRATE:-500000}"   # AgileX Scout/Hunter 공통 500k

# Jetson CUDA compute capability: Orin=87, Xavier=72. x86 개발기(RTX 30/40)=86(기존 기본값).
# TODO(scout-mini): 탑재 Jetson 모델 확정 후 기본값 고정.
JETSON_CUDA_ARCH="${SCV_CUDA_ARCH:-87}"

# ARM 에서 아직 빌드 검증이 안 된 패키지 — 1차 빌드에서는 건너뛴다.
# TODO(scout-mini): 하나씩 Jetson 에서 빌드해 보고 목록에서 제거.
ARM_SKIP_PACKAGES=(
  # ZED SDK(Stereolabs, 아키텍처별 바이너리) — Scout Mini 에 ZED 를 싣지 않으면 계속 제외
  zed_components zed_wrapper zed_ros2
  # Hunter 전용 베이스·모델 (hunter_msgs 는 /hunter_status 호환 때문에 빌드 유지)
  hunter_base hunter2_description
)

is_arm() { [[ "$ARCH" == "aarch64" || "$ARCH" == "arm64" ]]; }
is_jetson() { [[ -f /etc/nv_tegra_release ]] || grep -qi tegra /proc/device-tree/model 2>/dev/null; }

cmd_info() {
  echo "arch            : $ARCH"
  echo "jetson          : $(is_jetson && echo yes || echo no)"
  [[ -f /etc/nv_tegra_release ]] && echo "L4T             : $(head -1 /etc/nv_tegra_release)"
  echo "ROS_DISTRO      : ${ROS_DISTRO:-<unset>}"
  echo "nvcc            : $(command -v nvcc || echo '<none>')"
  echo "CAN iface $CAN_IF : $(ip -br link show "$CAN_IF" 2>/dev/null || echo '<absent>')"
  echo "gs_usb module   : $(lsmod 2>/dev/null | grep -q '^gs_usb' && echo loaded || echo 'not loaded')"
  python3 - <<'PY' 2>/dev/null || echo "torch           : <not importable>"
import torch
print(f"torch           : {torch.__version__} cuda={torch.cuda.is_available()}")
PY
  if is_arm; then
    cat <<'EOF'

[ARM 주의]
 - PyTorch: PyPI 기본 aarch64 휠은 CPU 전용이다. JetPack 버전에 맞는 NVIDIA 제공 휠을 써야
   smppi/sa_mppi(torch.cuda) 와 perception 이 GPU 로 돈다.
 - FAST_LIO_ROS2: CMake 가 x86 에서만 OpenMP 병렬(MP_EN)을 켠다 -> ARM 은 단일 스레드.
 - local_costmap: -march=native (네이티브 빌드는 되지만 교차 빌드·컨테이너 이미지 공유 불가).
 - SCV_localization_ros2: -DSCV_LOCALIZATION_CUDA_ARCHITECTURES 를 Jetson 값으로 지정.
 - Jetson 내장 CAN(mttcan) 을 쓰면 gs_usb 대신 mttcan 모듈 + 트랜시버가 필요하다.
EOF
  fi
}

cmd_colcon_args() {
  local args=()
  if is_arm; then
    args+=(--packages-skip "${ARM_SKIP_PACKAGES[@]}")
    args+=(--cmake-args -DCMAKE_BUILD_TYPE=Release
           "-DSCV_LOCALIZATION_CUDA_ARCHITECTURES=${JETSON_CUDA_ARCH}")
    if ! command -v nvcc >/dev/null 2>&1; then
      args+=(-DSCV_LOCALIZATION_ENABLE_CUDA=OFF)
    fi
  else
    args+=(--cmake-args -DCMAKE_BUILD_TYPE=Release)
  fi
  echo "${args[@]}"
}

cmd_can_up() {
  cat <<EOF
# 아래 명령을 직접 실행하세요 (이 스크립트는 실행하지 않습니다).
# USB-CAN(gs_usb, AgileX 동봉 어댑터):
sudo modprobe gs_usb
sudo ip link set $CAN_IF up type can bitrate $CAN_BITRATE
# Jetson 내장 CAN 을 쓰는 경우(트랜시버 필요):
#   sudo modprobe can && sudo modprobe can_raw && sudo modprobe mttcan
#   sudo ip link set $CAN_IF up type can bitrate $CAN_BITRATE
# 확인:
candump $CAN_IF   # Scout Mini 전원 ON 시 상태 프레임(0x211, 0x221 ...) 이 흘러야 한다
EOF
}

case "${1:-info}" in
  info) cmd_info ;;
  colcon-args) cmd_colcon_args ;;
  can-up) cmd_can_up ;;
  *) echo "usage: $0 {info|colcon-args|can-up}" >&2; exit 2 ;;
esac
