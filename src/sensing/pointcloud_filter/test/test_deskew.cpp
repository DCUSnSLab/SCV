#include "deskew/deskew.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace pointcloud_filter
{
namespace
{

constexpr std::size_t kStep = 22;
constexpr XyzOffsets kXyz{0, 4, 8};
constexpr std::uint32_t kTime = 18;

std::vector<std::uint8_t> one_point(const Vec3 & p, float time)
{
  std::vector<std::uint8_t> data(kStep, 0);
  const float f[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
  std::memcpy(data.data(), f, sizeof(f));
  std::memcpy(data.data() + kTime, &time, sizeof(time));
  return data;
}

const Rigid kIdentity{{Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}, {0, 0, 0}};

Vec3 deskewed(const Vec3 & p, float time, const ScanMotion & motion);

// One IMU sample: the rate is constant over the scan.
ScanMotion constant(const Twist & t, double first)
{
  return ScanMotion(t.linear, {{0.0, t.angular}}, kIdentity, first, 0.0);
}

Vec3 deskewed(const Vec3 & p, float time, const ScanMotion & motion)
{
  auto data = one_point(p, time);
  deskew(data.data(), 1, kStep, kXyz, kTime, motion);
  float f[3];
  std::memcpy(f, data.data(), sizeof(f));
  return {f[0], f[1], f[2]};
}

// The point in the frame at the stamp, by many small steps from its own time. `rate(s)` is the
// angular velocity at time s.
template <typename Rate>
Vec3 integrated(const Vec3 & p, double time, const Vec3 & linear, Rate rate)
{
  // Pose of the frame at `time` in the frame at 0, moved backwards in time from the identity.
  double r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  double pos[3] = {0, 0, 0};
  const int n = 100000;
  const double h = time / n;
  for (int s = 0; s < n; ++s) {
    double dv[3];
    for (int i = 0; i < 3; ++i) {
      dv[i] = r[i][0] * linear[0] + r[i][1] * linear[1] + r[i][2] * linear[2];
    }
    for (int i = 0; i < 3; ++i) {
      pos[i] += dv[i] * h;
    }
    const Vec3 a = rate(h * (s + 0.5));
    const double w[3] = {a[0] * h, a[1] * h, a[2] * h};
    double next[3][3];
    for (int i = 0; i < 3; ++i) {
      // r * (I + [w]x), first order in h
      next[i][0] = r[i][0] + r[i][1] * w[2] - r[i][2] * w[1];
      next[i][1] = r[i][1] + r[i][2] * w[0] - r[i][0] * w[2];
      next[i][2] = r[i][2] + r[i][0] * w[1] - r[i][1] * w[0];
    }
    std::memcpy(r, next, sizeof(r));
  }
  Vec3 out{};
  for (int i = 0; i < 3; ++i) {
    out[i] = r[i][0] * p[0] + r[i][1] * p[1] + r[i][2] * p[2] + pos[i];
  }
  return out;
}

TEST(Deskew, ZeroTwistKeepsThePoint)
{
  const Vec3 p = deskewed({5.0, 1.0, 0.5}, -0.05F, constant(Twist{{0, 0, 0}, {0, 0, 0}}, -0.05));
  EXPECT_FLOAT_EQ(p[0], 5.0F);
  EXPECT_FLOAT_EQ(p[1], 1.0F);
  EXPECT_FLOAT_EQ(p[2], 0.5F);
}

TEST(Deskew, ForwardMotionBringsAnEarlierPointCloser)
{
  // 1 m/s forward: 0.1 s before the stamp the sensor was 0.1 m back.
  const Vec3 p = deskewed({5.0, 0.0, 0.0}, -0.1F, constant(Twist{{1, 0, 0}, {0, 0, 0}}, -0.1));
  EXPECT_NEAR(p[0], 4.9, 1e-6);
  EXPECT_NEAR(p[1], 0.0, 1e-6);
}

TEST(Deskew, TurningLeftMovesAnEarlierPointToTheRight)
{
  const Vec3 p = deskewed({5.0, 0.0, 0.0}, -0.1F, constant(Twist{{0, 0, 0}, {0, 0, 1}}, -0.1));
  EXPECT_NEAR(p[0], 5.0 * std::cos(0.1), 1e-5);
  EXPECT_NEAR(p[1], -5.0 * std::sin(0.1), 1e-5);
}

TEST(Deskew, MatchesTheIntegratedConstantTwist)
{
  const Twist t{{1.5, 0.2, 0.05}, {0.1, -0.2, 1.57}};
  for (const float time : {-0.1F, -0.05F, 0.01F}) {
    const Vec3 p{30.0, -12.0, 2.0};
    const Vec3 got =
      deskewed(p, time, ScanMotion(t.linear, {{0.0, t.angular}}, kIdentity, -0.1, 0.01));
    const Vec3 want = integrated(p, time, t.linear, [&](double) { return t.angular; });
    for (int k = 0; k < 3; ++k) {
      EXPECT_NEAR(got[k], want[k], 1e-3) << time << " " << k;
    }
  }
}

TEST(Deskew, FollowsAChangingRateSampleBySample)
{
  // The turn rate grows from 0 to 1 rad/s over the scan, sampled at 100 Hz as the IMU is.
  const auto rate = [](double s) { return Vec3{0.0, 0.0, 1.0 + s / 0.1}; };
  std::vector<RateSample> samples;
  for (int k = -10; k <= 1; ++k) {
    samples.push_back({0.01 * k, rate(0.01 * k)});
  }
  const ScanMotion motion({1.5, 0.0, 0.0}, samples, kIdentity, -0.1, 0.0);
  const ScanMotion averaged({1.5, 0.0, 0.0}, {{-0.05, {0.0, 0.0, 0.5}}}, kIdentity, -0.1, 0.0);
  for (const float time : {-0.1F, -0.05F, -0.02F}) {
    const Vec3 p{20.0, 0.0, 0.0};
    const Vec3 want = integrated(p, time, {1.5, 0.0, 0.0}, rate);
    const Vec3 got = deskewed(p, time, motion);
    const Vec3 mean = deskewed(p, time, averaged);
    // At 20 m: within 1 mm, where the mean rate is 16 to 25 cm off.
    EXPECT_NEAR(got[1], want[1], 1e-3) << time;
    if (time > -0.09F) {
      EXPECT_GT(std::abs(mean[1] - want[1]), 0.05) << time;
    }
  }
}

TEST(Deskew, SensorTwistAddsTheLeverOfTheRotation)
{
  Rigid base_from_sensor{{Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}, {0.5, 0.0, 0.3}};
  const Twist s = sensor_twist(Twist{{1, 0, 0}, {0, 0, 1}}, base_from_sensor);
  EXPECT_NEAR(s.linear[0], 1.0, 1e-12);
  EXPECT_NEAR(s.linear[1], 0.5, 1e-12);
  EXPECT_NEAR(s.angular[2], 1.0, 1e-12);
  // A sensor mounted backwards (yaw 180 degrees) sees the forward motion as -x.
  base_from_sensor.rotation = {Vec3{-1, 0, 0}, Vec3{0, -1, 0}, Vec3{0, 0, 1}};
  base_from_sensor.translation = {0, 0, 0};
  const Twist back = sensor_twist(Twist{{1, 0, 0}, {0, 0, 0}}, base_from_sensor);
  EXPECT_NEAR(back.linear[0], -1.0, 1e-12);
}

TEST(MotionHistory, MeansTheLinearAndListsTheRatesInsideTheWindow)
{
  MotionHistory h;
  EXPECT_FALSE(h.mean_linear(0.0, 1.0));
  h.add_linear(10.00, {1, 0, 0});
  h.add_linear(10.05, {3, 0, 0});
  h.add_linear(10.20, {9, 0, 0});
  h.add_angular(10.02, {0, 0, 2});
  h.add_angular(10.12, {0, 0, 4});
  const auto v = h.mean_linear(9.95, 10.10);
  ASSERT_TRUE(v);
  EXPECT_DOUBLE_EQ((*v)[0], 2.0);
  const auto r = h.rates(9.95, 10.10, 10.10);
  ASSERT_EQ(r.size(), 1U);
  EXPECT_NEAR(r[0].time, -0.08, 1e-9);
  EXPECT_DOUBLE_EQ(r[0].rate[2], 2.0);
}

}  // namespace
}  // namespace pointcloud_filter
