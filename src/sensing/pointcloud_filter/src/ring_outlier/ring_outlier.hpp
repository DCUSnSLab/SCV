#ifndef RING_OUTLIER__RING_OUTLIER_HPP_
#define RING_OUTLIER__RING_OUTLIER_HPP_

#include "point_layout/point_layout.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pointcloud_filter
{

struct RingOutlier
{
  // Neighbours on a ring stay in one walk while the longer range is below the shorter times this.
  double distance_ratio;
  // A walk whose first and last points are closer than this is noise.
  double object_length;
  double max_azimuth_gap_rad;
};

using RingIndices = std::vector<std::vector<std::uint32_t>>;

// Sets x, y, z of the noise points of `data` to NaN, in place. Each ring is walked in storage
// order, which is the firing order. NaN points take no part. Returns the number set to NaN.
std::size_t mask_ring_outliers(
  std::uint8_t * data, std::size_t count, std::size_t step, const XyzOffsets & xyz,
  std::uint32_t ring_offset, const RingOutlier & params, RingIndices & rings);

}  // namespace pointcloud_filter

#endif  // RING_OUTLIER__RING_OUTLIER_HPP_
