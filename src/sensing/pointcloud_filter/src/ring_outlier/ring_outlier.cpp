#include "ring_outlier/ring_outlier.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace pointcloud_filter
{
namespace
{

struct Xyz
{
  float x;
  float y;
  float z;
};

Xyz read(const std::uint8_t * p, const XyzOffsets & xyz)
{
  Xyz v;
  std::memcpy(&v.x, p + xyz.x, sizeof(float));
  std::memcpy(&v.y, p + xyz.y, sizeof(float));
  std::memcpy(&v.z, p + xyz.z, sizeof(float));
  return v;
}

void set_nan(std::uint8_t * p, const XyzOffsets & xyz)
{
  const float nan = std::numeric_limits<float>::quiet_NaN();
  std::memcpy(p + xyz.x, &nan, sizeof(float));
  std::memcpy(p + xyz.y, &nan, sizeof(float));
  std::memcpy(p + xyz.z, &nan, sizeof(float));
}

}  // namespace

std::size_t mask_ring_outliers(
  std::uint8_t * data, std::size_t count, std::size_t step, const XyzOffsets & xyz,
  std::uint32_t ring_offset, const RingOutlier & params, RingIndices & rings)
{
  for (auto & ring : rings) {
    ring.clear();
  }
  for (std::size_t i = 0; i < count; ++i) {
    const std::uint8_t * p = data + i * step;
    float x;
    std::memcpy(&x, p + xyz.x, sizeof(float));
    if (std::isnan(x)) {
      continue;
    }
    std::uint16_t ring;
    std::memcpy(&ring, p + ring_offset, sizeof(ring));
    if (ring >= rings.size()) {
      rings.resize(ring + 1U);
    }
    rings[ring].push_back(static_cast<std::uint32_t>(i));
  }

  const float ratio = static_cast<float>(params.distance_ratio);
  const float squared_length = static_cast<float>(params.object_length * params.object_length);
  // Azimuth gap below the limit: the xy directions point the same way and |cross| < tan * dot.
  const float tan_gap = static_cast<float>(std::tan(params.max_azimuth_gap_rad));
  std::size_t masked = 0;
  for (const auto & ring : rings) {
    std::size_t first = 0;
    Xyz first_point{};
    Xyz prev{};
    float prev_range = 0.0F;
    for (std::size_t k = 0; k <= ring.size(); ++k) {
      bool ends = k == ring.size();
      Xyz cur{};
      float range = 0.0F;
      if (!ends) {
        cur = read(data + ring[k] * step, xyz);
        range = std::sqrt(cur.x * cur.x + cur.y * cur.y + cur.z * cur.z);
        if (k == 0) {
          first_point = cur;
        } else {
          const float dot = prev.x * cur.x + prev.y * cur.y;
          const float cross = prev.x * cur.y - prev.y * cur.x;
          const bool near_range = std::max(range, prev_range) < std::min(range, prev_range) * ratio;
          const bool near_azimuth = dot > 0.0F && std::abs(cross) < tan_gap * dot;
          ends = !(near_range && near_azimuth);
        }
      }
      if (ends && k > 0) {
        // The walk is ring[first .. k-1]; its length is from its first to its last point.
        const float dx = first_point.x - prev.x;
        const float dy = first_point.y - prev.y;
        const float dz = first_point.z - prev.z;
        if (dx * dx + dy * dy + dz * dz < squared_length) {
          for (std::size_t j = first; j < k; ++j) {
            set_nan(data + ring[j] * step, xyz);
          }
          masked += k - first;
        }
        first = k;
        first_point = cur;
      }
      prev = cur;
      prev_range = range;
    }
  }
  return masked;
}

}  // namespace pointcloud_filter
