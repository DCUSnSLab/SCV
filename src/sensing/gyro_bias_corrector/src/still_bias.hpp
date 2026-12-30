#ifndef STILL_BIAS_HPP_
#define STILL_BIAS_HPP_

#include <Eigen/Core>

#include <optional>

namespace gyro_bias_corrector
{

// The gyro bias of all three axes: the gyro's mean while the wheels stand still.
class StillBias
{
public:
  struct Params
  {
    double speed_threshold;
    // The body still sways right after a stop.
    double settle_sec;
    int min_samples;
    // A stopped wheel odometry must not make a moving robot read as standing still.
    double wheel_timeout_sec;
  };

  explicit StillBias(const Params & params);

  void add_wheel_speed(double stamp, double speed);
  // The mean of this standstill, once it has enough samples.
  std::optional<Eigen::Vector3d> add_gyro(double stamp, const Eigen::Vector3d & rate);

private:
  Params params_;
  std::optional<double> still_since_;
  double last_wheel_ = 0.0;
  Eigen::Vector3d sum_ = Eigen::Vector3d::Zero();
  int count_ = 0;
};

}  // namespace gyro_bias_corrector

#endif  // STILL_BIAS_HPP_
