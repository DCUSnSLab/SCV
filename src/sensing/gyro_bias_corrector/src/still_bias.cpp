#include "still_bias.hpp"

#include <cmath>

namespace gyro_bias_corrector
{

StillBias::StillBias(const Params & params) : params_(params)
{
}

void StillBias::add_wheel_speed(double stamp, double speed)
{
  last_wheel_ = stamp;
  if (std::abs(speed) >= params_.speed_threshold) {
    still_since_.reset();
    sum_.setZero();
    count_ = 0;
  } else if (!still_since_) {
    still_since_ = stamp;
  }
}

std::optional<Eigen::Vector3d> StillBias::add_gyro(double stamp, const Eigen::Vector3d & rate)
{
  if (
    !still_since_ || stamp < *still_since_ + params_.settle_sec ||
    stamp > last_wheel_ + params_.wheel_timeout_sec) {
    return std::nullopt;
  }
  sum_ += rate;
  ++count_;
  if (count_ < params_.min_samples) {
    return std::nullopt;
  }
  return Eigen::Vector3d(sum_ / count_);
}

}  // namespace gyro_bias_corrector
