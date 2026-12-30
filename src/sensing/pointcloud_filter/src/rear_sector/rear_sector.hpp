#ifndef REAR_SECTOR__REAR_SECTOR_HPP_
#define REAR_SECTOR__REAR_SECTOR_HPP_

#include "point_layout/point_layout.hpp"

#include <cstddef>
#include <cstdint>

namespace pointcloud_filter
{

// A sector of the horizontal plane centred on the sensor's -x axis, at any height.
struct RearSector
{
  double radius;
  double width_rad;
};

// Sets x, y, z of the points inside the sector to NaN, in place. Returns how many.
std::size_t mask_rear_sector(
  std::uint8_t * data, std::size_t count, std::size_t step, const XyzOffsets & xyz,
  const RearSector & sector);

}  // namespace pointcloud_filter

#endif  // REAR_SECTOR__REAR_SECTOR_HPP_
