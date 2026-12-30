#ifndef DESKEW__DESKEW_HPP_
#define DESKEW__DESKEW_HPP_

#include "point_layout/point_layout.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace pointcloud_filter
{

using Vec3 = std::array<double, 3>;

struct Twist
{
  Vec3 linear;
  Vec3 angular;
};

// A rigid transform: p' = rotation * p + translation. Rows of the rotation matrix.
struct Rigid
{
  std::array<Vec3, 3> rotation;
  Vec3 translation;
};

// The twist of the sensor frame S from that of the base B, where `base_from_sensor` places S in B.
Twist sensor_twist(const Twist & base, const Rigid & base_from_sensor);

struct RateSample
{
  double time;
  Vec3 rate;
};

// The sensor's motion over one scan from its pose at the stamp (time 0): the linear velocity
// held, the angular velocity of the nearest IMU sample (time from the stamp, base frame).
class ScanMotion
{
public:
  // `rates` sorted by time, at least one. [first, last] spans the points' times.
  ScanMotion(
    const Vec3 & base_linear, const std::vector<RateSample> & rates, const Rigid & base_from_sensor,
    double first, double last);

  // The sensor pose at `time`, in the sensor frame at the stamp.
  Rigid pose(double time) const;

private:
  friend void deskew(
    std::uint8_t *, std::size_t, std::size_t, const XyzOffsets &, std::uint32_t,
    const ScanMotion &);
  std::size_t interval(double time, std::size_t hint) const;

  // Interval i: knots_[i] to knots_[i + 1], twists_[i], and poses_[i] at knots_[i].
  std::vector<double> knots_;
  std::vector<Twist> twists_;
  std::vector<Rigid> poses_;
};

// Moves each point measured `time` seconds after the stamp into the sensor pose at the stamp. In
// place; NaN points stay.
void deskew(
  std::uint8_t * data, std::size_t count, std::size_t step, const XyzOffsets & xyz,
  std::uint32_t time_offset, const ScanMotion & motion);

// Stamped samples of the base's linear velocity (odometry) and angular velocity (IMU).
class MotionHistory
{
public:
  void add_linear(double stamp, const Vec3 & velocity);
  void add_angular(double stamp, const Vec3 & velocity);
  // The mean linear velocity of the samples in [begin, end], or nothing without one.
  std::optional<Vec3> mean_linear(double begin, double end) const;
  // The angular samples in [begin, end], with times from `origin`.
  std::vector<RateSample> rates(double begin, double end, double origin) const;

private:
  struct Sample
  {
    double stamp;
    Vec3 value;
  };
  static void add(std::deque<Sample> & samples, double stamp, const Vec3 & value);

  std::deque<Sample> linear_;
  std::deque<Sample> angular_;
};

}  // namespace pointcloud_filter

#endif  // DESKEW__DESKEW_HPP_
