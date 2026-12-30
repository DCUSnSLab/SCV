#include "rear_sector/rear_sector.hpp"

#include <cmath>
#include <cstring>
#include <limits>

namespace pointcloud_filter
{

std::size_t mask_rear_sector(
  std::uint8_t * data, std::size_t count, std::size_t step, const XyzOffsets & xyz,
  const RearSector & sector)
{
  const float squared_radius = static_cast<float>(sector.radius * sector.radius);
  const float slope = static_cast<float>(std::tan(0.5 * sector.width_rad));
  const float nan = std::numeric_limits<float>::quiet_NaN();
  std::size_t masked = 0;
  for (std::size_t i = 0; i < count; ++i) {
    // memcpy: point_step need not keep the floats aligned (22 bytes for the VLP-32C).
    float x;
    float y;
    std::memcpy(&x, data + i * step + xyz.x, sizeof(float));
    std::memcpy(&y, data + i * step + xyz.y, sizeof(float));
    // A NaN point fails every comparison and stays as it is.
    if (x < 0.0F && std::abs(y) <= -x * slope && x * x + y * y <= squared_radius) {
      std::uint8_t * p = data + i * step;
      std::memcpy(p + xyz.x, &nan, sizeof(float));
      std::memcpy(p + xyz.y, &nan, sizeof(float));
      std::memcpy(p + xyz.z, &nan, sizeof(float));
      ++masked;
    }
  }
  return masked;
}

}  // namespace pointcloud_filter
