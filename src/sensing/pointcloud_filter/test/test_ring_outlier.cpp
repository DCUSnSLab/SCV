#include "ring_outlier/ring_outlier.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace pointcloud_filter
{
namespace
{

// The VLP-32C layout: x, y, z, intensity at 0, 4, 8, 12, ring at 16, time at 18, 22 bytes.
constexpr std::size_t kStep = 22;
constexpr XyzOffsets kXyz{0, 4, 8};
constexpr std::uint32_t kRing = 16;
constexpr RingOutlier kParams{1.03, 0.05, M_PI / 180.0};
constexpr double kDeg = M_PI / 180.0;

struct Cloud
{
  std::vector<std::uint8_t> data;

  void add(double range, double azimuth, std::uint16_t ring)
  {
    const float p[3] = {
      static_cast<float>(range * std::cos(azimuth)), static_cast<float>(range * std::sin(azimuth)),
      0.0F};
    add_xyz(p, ring);
  }
  void add_nan(std::uint16_t ring)
  {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float p[3] = {nan, nan, nan};
    add_xyz(p, ring);
  }
  void add_xyz(const float (&p)[3], std::uint16_t ring)
  {
    const std::size_t at = data.size();
    data.resize(at + kStep, 0);
    std::memcpy(data.data() + at, p, sizeof(p));
    std::memcpy(data.data() + at + kRing, &ring, sizeof(ring));
  }
  bool is_nan(std::size_t i) const
  {
    float x;
    std::memcpy(&x, data.data() + i * kStep, sizeof(float));
    return std::isnan(x);
  }
  std::size_t mask()
  {
    RingIndices rings;
    return mask_ring_outliers(data.data(), data.size() / kStep, kStep, kXyz, kRing, kParams, rings);
  }
};

TEST(RingOutlier, KeepsAWallAndRemovesALonePointInFrontOfIt)
{
  Cloud c;
  for (int i = 0; i < 20; ++i) {
    c.add(10.0, 0.2 * i * kDeg, 0);
  }
  c.add(4.0, 4.0 * kDeg, 0);  // a single return, 6 m in front of the wall's continuation
  for (int i = 21; i < 40; ++i) {
    c.add(10.0, 0.2 * i * kDeg, 0);
  }
  EXPECT_EQ(c.mask(), 1U);
  EXPECT_TRUE(c.is_nan(20));
  for (std::size_t i = 0; i < 40; ++i) {
    if (i != 20) {
      EXPECT_FALSE(c.is_nan(i)) << i;
    }
  }
}

TEST(RingOutlier, KeepsTheLastPointOfAWalk)
{
  Cloud c;
  for (int i = 0; i < 5; ++i) {
    c.add(10.0, 0.2 * i * kDeg, 0);
  }
  EXPECT_EQ(c.mask(), 0U);
}

TEST(RingOutlier, AnAzimuthGapEndsTheWalk)
{
  Cloud c;
  c.add(10.0, 0.0, 0);
  c.add(10.0, 2.0 * kDeg, 0);  // same range, 2 degrees on: each alone is a walk of length 0
  EXPECT_EQ(c.mask(), 2U);
}

TEST(RingOutlier, NaNPointsAreSkippedAndRingsAreSeparate)
{
  Cloud c;
  // Ring 0 and ring 1 interleaved as a VLP-32C row stores them; a NaN in between on ring 0.
  for (int i = 0; i < 10; ++i) {
    c.add(10.0, 0.2 * i * kDeg, 0);
    if (i == 5) {
      c.add_nan(0);
    }
    c.add(i == 4 ? 3.0 : 20.0, 0.2 * i * kDeg, 1);
  }
  EXPECT_EQ(c.mask(), 1U);  // only the 3 m point on ring 1
  EXPECT_TRUE(c.is_nan(9));
}

}  // namespace
}  // namespace pointcloud_filter
