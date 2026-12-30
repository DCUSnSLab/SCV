#include "rear_sector/rear_sector.hpp"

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
constexpr RearSector kSector{1.3, M_PI / 2.0};

struct Point
{
  float x;
  float y;
  float z;
  float intensity;
};

std::vector<std::uint8_t> cloud(const std::vector<Point> & points)
{
  std::vector<std::uint8_t> data(points.size() * kStep, 0xAB);
  for (std::size_t i = 0; i < points.size(); ++i) {
    std::memcpy(data.data() + i * kStep, &points[i], sizeof(Point));
  }
  return data;
}

float x_of(const std::vector<std::uint8_t> & data, std::size_t i)
{
  float x;
  std::memcpy(&x, data.data() + i * kStep, sizeof(float));
  return x;
}

struct Masked
{
  std::vector<std::uint8_t> out;
  std::size_t count;
};

Masked mask(const std::vector<Point> & points)
{
  auto out = cloud(points);
  const std::size_t n = mask_rear_sector(out.data(), points.size(), kStep, kXyz, kSector);
  return {out, n};
}

TEST(RearSector, MasksAPointBehindWithinTheRadiusAtAnyHeight)
{
  const auto m = mask({{-1.0F, 0.1F, -0.9F, 5.0F}, {-0.8F, 0.0F, 2.0F, 5.0F}});
  EXPECT_EQ(m.count, 2U);
  for (std::size_t i = 0; i < 2; ++i) {
    for (std::size_t offset : {0U, 4U, 8U}) {
      float v;
      std::memcpy(&v, m.out.data() + i * kStep + offset, sizeof(float));
      EXPECT_TRUE(std::isnan(v));
    }
  }
}

TEST(RearSector, KeepsPointsOutsideTheRadiusTheAngleOrInFront)
{
  // 1.4 m behind; 50 degrees off the -x axis; in front; to the side.
  const auto m = mask(
    {{-1.4F, 0.0F, 0.0F, 1.0F},
     {-0.6F, 0.72F, 0.0F, 1.0F},
     {1.0F, 0.0F, 0.0F, 1.0F},
     {0.0F, 1.0F, 0.0F, 1.0F}});
  EXPECT_EQ(m.count, 0U);
  EXPECT_EQ(
    m.out, cloud(
             {{-1.4F, 0.0F, 0.0F, 1.0F},
              {-0.6F, 0.72F, 0.0F, 1.0F},
              {1.0F, 0.0F, 0.0F, 1.0F},
              {0.0F, 1.0F, 0.0F, 1.0F}}));
}

TEST(RearSector, MasksTheEdgeOfTheSectorAndKeepsJustOutside)
{
  // 44 and 46 degrees off the -x axis, 1 m out.
  const float in = static_cast<float>(44.0 * M_PI / 180.0);
  const float out = static_cast<float>(46.0 * M_PI / 180.0);
  const auto m =
    mask({{-std::cos(in), std::sin(in), 0.0F, 1.0F}, {-std::cos(out), -std::sin(out), 0.0F, 1.0F}});
  EXPECT_EQ(m.count, 1U);
  EXPECT_TRUE(std::isnan(x_of(m.out, 0)));
  EXPECT_FALSE(std::isnan(x_of(m.out, 1)));
}

TEST(RearSector, KeepsTheOtherBytesOfAMaskedPoint)
{
  const auto m = mask({{-1.0F, 0.0F, 0.0F, 7.0F}});
  float intensity;
  std::memcpy(&intensity, m.out.data() + 12, sizeof(float));
  EXPECT_EQ(intensity, 7.0F);
  for (std::size_t i = 16; i < kStep; ++i) {
    EXPECT_EQ(m.out[i], 0xAB);
  }
}

TEST(RearSector, LeavesAPointWithoutAReturnAsItIs)
{
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const auto m = mask({{nan, nan, nan, 0.0F}});
  EXPECT_EQ(m.count, 0U);
  EXPECT_TRUE(std::isnan(x_of(m.out, 0)));
}

}  // namespace
}  // namespace pointcloud_filter
