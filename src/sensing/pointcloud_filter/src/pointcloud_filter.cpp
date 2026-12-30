#include "pointcloud_filter.hpp"

#include <rclcpp_components/register_node_macro.hpp>
#include <tf2/LinearMath/Matrix3x3.hpp>
#include <tf2/LinearMath/Quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace pointcloud_filter
{
namespace
{

using sensor_msgs::msg::PointCloud2;
using sensor_msgs::msg::PointField;

constexpr double kPi = 3.14159265358979323846;
constexpr int kThrottleMs = 5000;
// Two periods of the 100 Hz IMU.
constexpr double kRateMarginSec = 0.02;

double seconds(const builtin_interfaces::msg::Time & t)
{
  return static_cast<double>(t.sec) + 1e-9 * static_cast<double>(t.nanosec);
}

Vec3 apply_rotation(const Rigid & r, const Vec3 & v)
{
  Vec3 out{};
  for (int i = 0; i < 3; ++i) {
    out[i] = r.rotation[i][0] * v[0] + r.rotation[i][1] * v[1] + r.rotation[i][2] * v[2];
  }
  return out;
}

}  // namespace

PointcloudFilter::PointcloudFilter(const rclcpp::NodeOptions & options)
: Node("pointcloud_filter", options)
{
  sector_.radius = declare_parameter<double>("rear_sector.radius");
  const double width_deg = declare_parameter<double>("rear_sector.width_deg");
  // The test is a slope against -x, so the sector must stay in front of the y axis.
  if (!(width_deg > 0.0 && width_deg < 180.0)) {
    throw std::invalid_argument("rear_sector.width_deg must be in (0, 180)");
  }
  sector_.width_rad = width_deg * kPi / 180.0;
  ring_outlier_.distance_ratio = declare_parameter<double>("ring_outlier.distance_ratio");
  ring_outlier_.object_length = declare_parameter<double>("ring_outlier.object_length");
  ring_outlier_.max_azimuth_gap_rad =
    declare_parameter<double>("ring_outlier.max_azimuth_gap_deg") * kPi / 180.0;
  base_frame_ = declare_parameter<std::string>("deskew.base_frame");

  tf_buffer_ = std::make_shared<tf2_ros::Buffer>(get_clock());
  tf_listener_ = std::make_shared<tf2_ros::TransformListener>(*tf_buffer_, this, false);
  // Arena on flux: the cloud's data goes to the publisher's arena, sized by the cloud.
  pub_ = std::make_unique<Publisher>(*this, "~/output/points", rclcpp::QoS(1));
  deskewed_pub_ = std::make_unique<Publisher>(*this, "~/output/deskewed", rclcpp::QoS(1));
  // Reliable: over DDS a best-effort subscriber loses the whole cloud with one fragment.
  sub_ = std::make_unique<flux_wrapper::Subscription<PointCloud2>>(
    *this, "~/input/points", rclcpp::QoS(1).reliable(),
    [this](const Cloud & cloud) { on_cloud(cloud); });
  // Depth: one scan spans 10 IMU and 5 odometry messages; the callbacks keep up at this depth.
  imu_sub_ = create_subscription<sensor_msgs::msg::Imu>(
    "~/input/imu", rclcpp::SensorDataQoS().keep_last(100),
    [this](const sensor_msgs::msg::Imu & imu) { on_imu(imu); });
  odom_sub_ = create_subscription<nav_msgs::msg::Odometry>(
    "~/input/odom", rclcpp::SensorDataQoS().keep_last(100),
    [this](const nav_msgs::msg::Odometry & odom) { on_odom(odom); });
}

std::optional<Rigid> PointcloudFilter::base_from(const std::string & frame)
{
  const auto it = base_from_.find(frame);
  if (it != base_from_.end()) {
    return it->second;
  }
  geometry_msgs::msg::TransformStamped t;
  try {
    t = tf_buffer_->lookupTransform(base_frame_, frame, tf2::TimePointZero);
  } catch (const tf2::TransformException & e) {
    RCLCPP_WARN_THROTTLE(
      get_logger(), *get_clock(), kThrottleMs, "no transform %s <- %s yet: %s", base_frame_.c_str(),
      frame.c_str(), e.what());
    return std::nullopt;
  }
  const auto & q = t.transform.rotation;
  const tf2::Matrix3x3 m(tf2::Quaternion(q.x, q.y, q.z, q.w));
  Rigid r{};
  for (int i = 0; i < 3; ++i) {
    r.rotation[i] = {m[i][0], m[i][1], m[i][2]};
  }
  r.translation = {t.transform.translation.x, t.transform.translation.y, t.transform.translation.z};
  base_from_.emplace(frame, r);
  return r;
}

void PointcloudFilter::on_imu(const sensor_msgs::msg::Imu & imu)
{
  const auto r = base_from(imu.header.frame_id);
  if (!r) {
    return;
  }
  const auto & w = imu.angular_velocity;
  motion_.add_angular(seconds(imu.header.stamp), apply_rotation(*r, {w.x, w.y, w.z}));
}

void PointcloudFilter::on_odom(const nav_msgs::msg::Odometry & odom)
{
  // The odometry twist is in its child frame; the deskew reads it as the base's.
  if (odom.child_frame_id != base_frame_) {
    RCLCPP_ERROR_THROTTLE(
      get_logger(), *get_clock(), kThrottleMs, "odometry twist in %s, not in %s",
      odom.child_frame_id.c_str(), base_frame_.c_str());
    return;
  }
  const auto & v = odom.twist.twist.linear;
  motion_.add_linear(seconds(odom.header.stamp), {v.x, v.y, v.z});
}

std::optional<PointcloudFilter::Layout> PointcloudFilter::layout_of(const Cloud & cloud)
{
  std::optional<std::uint32_t> x;
  std::optional<std::uint32_t> y;
  std::optional<std::uint32_t> z;
  std::optional<std::uint32_t> ring;
  std::optional<std::uint32_t> time;
  for (std::size_t i = 0; i < cloud.fields_size(); ++i) {
    const flux_wrapper::Field f = cloud.field(i);
    const bool is_float = f.datatype == PointField::FLOAT32;
    if (is_float && f.name == "x") {
      x = f.offset;
    } else if (is_float && f.name == "y") {
      y = f.offset;
    } else if (is_float && f.name == "z") {
      z = f.offset;
    } else if (is_float && f.name == "time") {
      time = f.offset;
    } else if (f.datatype == PointField::UINT16 && f.name == "ring") {
      ring = f.offset;
    }
  }
  if (!x || !y || !z || !ring || !time) {
    return std::nullopt;
  }
  return Layout{{*x, *y, *z}, *ring, *time};
}

std::optional<ScanMotion> PointcloudFilter::scan_motion(const Cloud & cloud, const Layout & layout)
{
  const auto r = base_from(std::string(cloud.frame_id()));
  if (!r) {
    return std::nullopt;
  }
  const auto data = cloud.data();
  const std::size_t step = cloud.point_step();
  float first = std::numeric_limits<float>::infinity();
  float last = -std::numeric_limits<float>::infinity();
  for (std::size_t i = 0; i + step <= data.size(); i += step) {
    float t;
    std::memcpy(&t, data.data() + i + layout.time, sizeof(float));
    first = std::min(first, t);
    last = std::max(last, t);
  }
  const double stamp = seconds(cloud.stamp());
  const auto linear = motion_.mean_linear(stamp + first, stamp + last);
  // IMU samples a little past both ends, so the first and last points take their nearest one.
  const auto rates =
    motion_.rates(stamp + first - kRateMarginSec, stamp + last + kRateMarginSec, stamp);
  if (!linear || rates.empty()) {
    RCLCPP_WARN_THROTTLE(
      get_logger(), *get_clock(), kThrottleMs,
      "deskewed cloud left uncorrected: no odometry or IMU sample inside the scan");
    return std::nullopt;
  }
  return ScanMotion(*linear, rates, *r, first, last);
}

void PointcloudFilter::copy_meta(const Cloud & cloud, flux_wrapper::Loan<PointCloud2> & loan)
{
  header_.stamp = cloud.stamp();
  header_.frame_id = cloud.frame_id();
  loan.set_header(header_);
  loan.set_height(cloud.height());
  loan.set_width(cloud.width());
  fields_.resize(cloud.fields_size());
  for (std::size_t i = 0; i < fields_.size(); ++i) {
    const flux_wrapper::Field f = cloud.field(i);
    fields_[i].name = f.name;
    fields_[i].offset = f.offset;
    fields_[i].datatype = f.datatype;
    fields_[i].count = f.count;
  }
  loan.set_fields(fields_);
  loan.set_is_bigendian(cloud.is_bigendian());
  loan.set_point_step(cloud.point_step());
  loan.set_row_step(cloud.row_step());
  loan.set_is_dense(false);
}

void PointcloudFilter::publish(Publisher & pub, flux_wrapper::Loan<PointCloud2> && loan)
{
  const flux_wrapper::PublishResult result = pub.publish(std::move(loan));
  if (!result && result.status() != flux_wrapper::Published::Backpressure) {
    RCLCPP_ERROR_THROTTLE(
      get_logger(), *get_clock(), kThrottleMs, "cloud not published: status %d",
      static_cast<int>(result.status()));
  }
}

void PointcloudFilter::on_cloud(const Cloud & cloud)
{
  const auto layout = layout_of(cloud);
  if (!layout) {
    RCLCPP_ERROR_THROTTLE(
      get_logger(), *get_clock(), kThrottleMs,
      "dropped a cloud without float32 x, y, z, time and uint16 ring");
    return;
  }
  auto loan = pub_->loan();
  if (!loan) {
    return;  // Backpressure: every flux slot is held, this cloud is dropped.
  }
  copy_meta(cloud, loan);
  const auto in = cloud.data();
  const std::size_t step = cloud.point_step();
  const std::size_t count = in.size() / step;
  const auto out = loan.alloc_data(in.size());
  if (out.size() != in.size()) {
    publish(*pub_, std::move(loan));  // The loan reports the overflow on publish.
    return;
  }
  // The one copy out of the read-only input; every stage then works on `out` in place.
  std::memcpy(out.data(), in.data(), in.size());
  mask_rear_sector(out.data(), count, step, layout->xyz, sector_);
  mask_ring_outliers(out.data(), count, step, layout->xyz, layout->ring, ring_outlier_, rings_);

  // A second buffer only because `filtered` stays as measured for FAST-LIO; it is made before
  // the first publish hands `out` over.
  // Without the motion the cloud goes out uncorrected, as Autoware's distortion corrector does.
  const auto motion = scan_motion(cloud, *layout);
  auto deskewed = deskewed_pub_->loan();
  if (deskewed) {
    copy_meta(cloud, deskewed);
    const auto d = deskewed.alloc_data(in.size());
    if (d.size() == in.size()) {
      std::memcpy(d.data(), out.data(), in.size());
      if (motion) {
        deskew(d.data(), count, step, layout->xyz, layout->time, *motion);
      }
    }
  }
  publish(*pub_, std::move(loan));
  if (deskewed) {
    publish(*deskewed_pub_, std::move(deskewed));
  }
}

}  // namespace pointcloud_filter

RCLCPP_COMPONENTS_REGISTER_NODE(pointcloud_filter::PointcloudFilter)
