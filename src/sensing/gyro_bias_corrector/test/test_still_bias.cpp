#include "still_bias.hpp"

#include <gtest/gtest.h>

#include <optional>

namespace gyro_bias_corrector
{
namespace
{

StillBias::Params params()
{
  return {0.01, 1.0, 100, 0.2};
}

const Eigen::Vector3d kBias(0.001, -0.002, 0.003);

// 50 Hz wheel speed and 100 Hz gyro over [t0, t1). Returns the last mean, if any.
std::optional<Eigen::Vector3d> run(StillBias & s, double t0, double t1, double speed)
{
  std::optional<Eigen::Vector3d> last;
  for (int i = 0; t0 + i * 0.01 < t1; ++i) {
    const double t = t0 + i * 0.01;
    if (i % 2 == 0) {
      s.add_wheel_speed(t, speed);
    }
    // A sway of +-0.01 rad/s on top of the bias, averaging out over the samples.
    const Eigen::Vector3d sway = Eigen::Vector3d::Constant(i % 2 == 0 ? 0.01 : -0.01);
    if (const auto mean = s.add_gyro(t, kBias + sway)) {
      last = mean;
    }
  }
  return last;
}

TEST(StillBias, MeansTheGyroAfterTheWheelsSettle)
{
  StillBias s(params());
  EXPECT_FALSE(run(s, 0.0, 1.9, 0.0));  // 1 s to settle, then fewer than 100 samples
  const auto mean = run(s, 1.9, 3.0, 0.0);
  ASSERT_TRUE(mean);
  EXPECT_NEAR(mean->x(), kBias.x(), 1e-4);
  EXPECT_NEAR(mean->y(), kBias.y(), 1e-4);
  EXPECT_NEAR(mean->z(), kBias.z(), 1e-4);
}

TEST(StillBias, DrivingEndsTheStandstill)
{
  StillBias s(params());
  ASSERT_TRUE(run(s, 0.0, 3.0, 0.0));
  EXPECT_FALSE(run(s, 3.0, 5.0, 0.5));
  EXPECT_FALSE(run(s, 5.0, 6.5, 0.0));  // stopped again, still settling and collecting
}

TEST(StillBias, NoWheelSpeedMeansNoStandstill)
{
  StillBias s(params());
  run(s, 0.0, 3.0, 0.0);
  // The wheel odometry stops; the gyro goes on.
  bool any = false;
  for (int i = 0; i < 100; ++i) {
    any = any || s.add_gyro(3.3 + i * 0.01, kBias).has_value();
  }
  EXPECT_FALSE(any);
}

}  // namespace
}  // namespace gyro_bias_corrector
