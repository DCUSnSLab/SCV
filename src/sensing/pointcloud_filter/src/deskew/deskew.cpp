#include "deskew/deskew.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <vector>

namespace pointcloud_filter
{
namespace
{

// Samples older than this before the newest are dropped; a scan lasts 0.1 s.
constexpr double kHistorySec = 1.0;

using Vec3f = std::array<float, 3>;

template <typename V>
V cross(const V & a, const V & b)
{
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

using Mat3 = std::array<Vec3, 3>;
using Mat3f = std::array<Vec3f, 3>;

Vec3 rotate(const Mat3 & r, const Vec3 & v)
{
  return {
    r[0][0] * v[0] + r[0][1] * v[1] + r[0][2] * v[2],
    r[1][0] * v[0] + r[1][1] * v[1] + r[1][2] * v[2],
    r[2][0] * v[0] + r[2][1] * v[1] + r[2][2] * v[2]};
}

// The transpose of `r` times `v`.
Vec3 rotate_back(const std::array<Vec3, 3> & r, const Vec3 & v)
{
  return {
    r[0][0] * v[0] + r[1][0] * v[1] + r[2][0] * v[2],
    r[0][1] * v[0] + r[1][1] * v[1] + r[2][1] * v[2],
    r[0][2] * v[0] + r[1][2] * v[1] + r[2][2] * v[2]};
}

// exp(dt * twist) in SE(3), for t = |w| dt: p' = p + a w x p + b w x (w x p) + dt v + b w x v
// + c w x (w x v), with a = sin(t) / |w|, b = (1 - cos(t)) / |w|^2, c = (t - sin(t)) / |w|^3.
template <typename T>
std::array<T, 3> coefficients(T wn, T dt)
{
  const T t = wn * dt;
  const T t2 = t * t;
  if (t2 < T(1e-4)) {
    return {
      dt * (T(1) - t2 / T(6)), dt * dt * (T(0.5) - t2 / T(24)),
      dt * dt * dt * (T(1) / T(6) - t2 / T(120))};
  }
  const T s = std::sin(t);
  return {s / wn, (T(1) - std::cos(t)) / (wn * wn), (t - s) / (wn * wn * wn)};
}

Rigid exp_twist(const Twist & twist, double dt)
{
  const Vec3 & w = twist.angular;
  const Vec3 & v = twist.linear;
  const auto [a, b, c] = coefficients(std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]), dt);
  Rigid e{};
  for (int col = 0; col < 3; ++col) {
    Vec3 unit{0.0, 0.0, 0.0};
    unit[col] = 1.0;
    const Vec3 wp = cross(w, unit);
    const Vec3 wwp = cross(w, wp);
    for (int row = 0; row < 3; ++row) {
      e.rotation[row][col] = unit[row] + a * wp[row] + b * wwp[row];
    }
  }
  const Vec3 wv = cross(w, v);
  const Vec3 wwv = cross(w, wv);
  for (int k = 0; k < 3; ++k) {
    e.translation[k] = dt * v[k] + b * wv[k] + c * wwv[k];
  }
  return e;
}

// p * q: q first.
Rigid compose(const Rigid & p, const Rigid & q)
{
  Rigid out{};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      out.rotation[r][c] = p.rotation[r][0] * q.rotation[0][c] +
                           p.rotation[r][1] * q.rotation[1][c] +
                           p.rotation[r][2] * q.rotation[2][c];
    }
  }
  const Vec3 t = rotate(p.rotation, q.translation);
  for (int k = 0; k < 3; ++k) {
    out.translation[k] = t[k] + p.translation[k];
  }
  return out;
}

Vec3f to_float(const Vec3 & v)
{
  return {static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])};
}

}  // namespace

Twist sensor_twist(const Twist & base, const Rigid & base_from_sensor)
{
  // The sensor moves with the base's velocity plus the rotation about the base's origin.
  const Vec3 lever = cross(base.angular, base_from_sensor.translation);
  const Vec3 linear{
    base.linear[0] + lever[0], base.linear[1] + lever[1], base.linear[2] + lever[2]};
  return {
    rotate_back(base_from_sensor.rotation, linear),
    rotate_back(base_from_sensor.rotation, base.angular)};
}

ScanMotion::ScanMotion(
  const Vec3 & base_linear, const std::vector<RateSample> & rates, const Rigid & base_from_sensor,
  double first, double last)
{
  // Knots: the ends of the scan, the stamp, and the midpoints between IMU samples, where the
  // nearest sample changes.
  const double lo = std::min(first, 0.0);
  const double hi = std::max(last, 0.0);
  knots_ = {lo, 0.0, hi};
  for (std::size_t k = 0; k + 1 < rates.size(); ++k) {
    const double m = 0.5 * (rates[k].time + rates[k + 1].time);
    if (m > lo && m < hi) {
      knots_.push_back(m);
    }
  }
  std::sort(knots_.begin(), knots_.end());
  knots_.erase(std::unique(knots_.begin(), knots_.end()), knots_.end());
  if (knots_.size() == 1) {
    knots_.push_back(knots_[0]);
  }
  for (std::size_t i = 0; i + 1 < knots_.size(); ++i) {
    const double mid = 0.5 * (knots_[i] + knots_[i + 1]);
    std::size_t nearest = 0;
    for (std::size_t k = 1; k < rates.size(); ++k) {
      if (std::abs(rates[k].time - mid) < std::abs(rates[nearest].time - mid)) {
        nearest = k;
      }
    }
    twists_.push_back(sensor_twist({base_linear, rates[nearest].rate}, base_from_sensor));
  }
  // From the identity at the stamp, outwards in both directions.
  const std::size_t zero =
    static_cast<std::size_t>(std::find(knots_.begin(), knots_.end(), 0.0) - knots_.begin());
  poses_.resize(knots_.size());
  poses_[zero] = Rigid{{Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}, {0, 0, 0}};
  for (std::size_t i = zero; i + 1 < knots_.size(); ++i) {
    poses_[i + 1] = compose(poses_[i], exp_twist(twists_[i], knots_[i + 1] - knots_[i]));
  }
  for (std::size_t i = zero; i > 0; --i) {
    poses_[i - 1] = compose(poses_[i], exp_twist(twists_[i - 1], knots_[i - 1] - knots_[i]));
  }
}

std::size_t ScanMotion::interval(double time, std::size_t hint) const
{
  const std::size_t last = twists_.size() - 1;
  if (hint <= last && knots_[hint] <= time && time <= knots_[hint + 1]) {
    return hint;
  }
  const auto it = std::upper_bound(knots_.begin(), knots_.end(), time);
  const std::size_t i =
    it == knots_.begin() ? 0 : static_cast<std::size_t>(it - knots_.begin()) - 1;
  return std::min(i, last);
}

Rigid ScanMotion::pose(double time) const
{
  const std::size_t i = interval(time, 0);
  return compose(poses_[i], exp_twist(twists_[i], time - knots_[i]));
}

void deskew(
  std::uint8_t * data, std::size_t count, std::size_t step, const XyzOffsets & xyz,
  std::uint32_t time_offset, const ScanMotion & motion)
{
  // Float per point: the error stays below 0.1 mm at 100 m, and doubles took 1.8 times as long.
  struct Interval
  {
    Vec3f w;
    Vec3f v;
    Vec3f wv;
    Vec3f wwv;
    float wn;
    Mat3f rotation;
    Vec3f translation;
  };
  std::vector<Interval> intervals;
  for (std::size_t i = 0; i < motion.twists_.size(); ++i) {
    const Twist & t = motion.twists_[i];
    const Rigid & p = motion.poses_[i];
    Interval in{};
    in.w = to_float(t.angular);
    in.v = to_float(t.linear);
    in.wv = cross(in.w, in.v);
    in.wwv = cross(in.w, in.wv);
    in.wn = std::sqrt(in.w[0] * in.w[0] + in.w[1] * in.w[1] + in.w[2] * in.w[2]);
    for (int r = 0; r < 3; ++r) {
      in.rotation[r] = to_float(p.rotation[r]);
    }
    in.translation = to_float(p.translation);
    intervals.push_back(in);
  }
  std::size_t hint = 0;
  for (std::size_t i = 0; i < count; ++i) {
    std::uint8_t * p = data + i * step;
    Vec3f q;
    float time;
    std::memcpy(&q[0], p + xyz.x, sizeof(float));
    std::memcpy(&q[1], p + xyz.y, sizeof(float));
    std::memcpy(&q[2], p + xyz.z, sizeof(float));
    std::memcpy(&time, p + time_offset, sizeof(float));
    if (std::isnan(q[0])) {
      continue;
    }
    // The pose at the point's time: the interval's pose at its start knot, then its own twist.
    hint = motion.interval(time, hint);
    const Interval & in = intervals[hint];
    const float dt = time - static_cast<float>(motion.knots_[hint]);
    const auto [a, b, c] = coefficients(in.wn, dt);
    const Vec3f wp = cross(in.w, q);
    const Vec3f wwp = cross(in.w, wp);
    Vec3f e;
    for (int k = 0; k < 3; ++k) {
      e[k] = q[k] + a * wp[k] + b * wwp[k] + dt * in.v[k] + b * in.wv[k] + c * in.wwv[k];
    }
    for (int k = 0; k < 3; ++k) {
      q[k] = in.rotation[k][0] * e[0] + in.rotation[k][1] * e[1] + in.rotation[k][2] * e[2] +
             in.translation[k];
    }
    std::memcpy(p + xyz.x, &q[0], sizeof(float));
    std::memcpy(p + xyz.y, &q[1], sizeof(float));
    std::memcpy(p + xyz.z, &q[2], sizeof(float));
  }
}

void MotionHistory::add_linear(double stamp, const Vec3 & velocity)
{
  add(linear_, stamp, velocity);
}

void MotionHistory::add_angular(double stamp, const Vec3 & velocity)
{
  add(angular_, stamp, velocity);
}

void MotionHistory::add(std::deque<Sample> & samples, double stamp, const Vec3 & value)
{
  // A stamp that goes back (a replayed bag restarting) starts the history again.
  if (!samples.empty() && stamp < samples.back().stamp) {
    samples.clear();
  }
  samples.push_back({stamp, value});
  while (samples.front().stamp < stamp - kHistorySec) {
    samples.pop_front();
  }
}

std::optional<Vec3> MotionHistory::mean_linear(double begin, double end) const
{
  Vec3 sum{0.0, 0.0, 0.0};
  int n = 0;
  for (const Sample & s : linear_) {
    if (s.stamp >= begin && s.stamp <= end) {
      for (int k = 0; k < 3; ++k) {
        sum[k] += s.value[k];
      }
      ++n;
    }
  }
  if (n == 0) {
    return std::nullopt;
  }
  return Vec3{sum[0] / n, sum[1] / n, sum[2] / n};
}

std::vector<RateSample> MotionHistory::rates(double begin, double end, double origin) const
{
  std::vector<RateSample> out;
  for (const Sample & s : angular_) {
    if (s.stamp >= begin && s.stamp <= end) {
      out.push_back({s.stamp - origin, s.value});
    }
  }
  return out;
}

}  // namespace pointcloud_filter
