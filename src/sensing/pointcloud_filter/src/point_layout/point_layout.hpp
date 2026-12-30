#ifndef POINT_LAYOUT__POINT_LAYOUT_HPP_
#define POINT_LAYOUT__POINT_LAYOUT_HPP_

#include <cstdint>

namespace pointcloud_filter
{

// Byte offsets of the float32 x, y, z of a point. Every stage works on the points in place, in
// the buffer the node publishes, so a cloud is copied once (out of the read-only input).
struct XyzOffsets
{
  std::uint32_t x;
  std::uint32_t y;
  std::uint32_t z;
};

}  // namespace pointcloud_filter

#endif  // POINT_LAYOUT__POINT_LAYOUT_HPP_
