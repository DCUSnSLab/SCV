#include "gyro_bias_corrector.hpp"

#include <Eigen/Geometry>
#include <rclcpp_components/register_node_macro.hpp>

#include <cmath>
#include <string>

namespace gyro_bias_corrector
{
namespace
{

double seconds(const builtin_interfaces::msg::Time & stamp)
{
  return stamp.sec + stamp.nanosec * 1e-9;
}

double radians(double deg)
{
  return deg * M_PI / 180.0;
}

Eigen::Matrix3d rotation(const geometry_msgs::msg::Quaternion & q)
{
  return Eigen::Quaterniond(q.w, q.x, q.y, q.z).toRotationMatrix();
}

}  // namespace

GyroBiasCorrector::GyroBiasCorrector(const rclcpp::NodeOptions & options)
: Node("gyro_bias_corrector", options),
  base_frame_(declare_parameter<std::string>("base_frame")),
  imu_frame_(declare_parameter<std::string>("imu_frame")),
  check_window_sec_(declare_parameter<double>("lio.check_window_sec")),
  hold_sec_(declare_parameter<double>("lio.hold_sec")),
  still_(StillBias::Params{
    declare_parameter<double>("still.speed_threshold"),
    declare_parameter<double>("still.settle_sec"),
    static_cast<int>(declare_parameter<std::int64_t>("still.min_samples")),
    declare_parameter<double>("still.wheel_timeout_sec")}),
  lio_(LioYawBias::Params{
    declare_parameter<double>("lio.bias_time_constant_sec"), check_window_sec_,
    radians(declare_parameter<double>("lio.check_threshold_deg")),
    declare_parameter<double>("lio.check_turn_ratio"), hold_sec_}),
  tf_buffer_(get_clock()),
  tf_listener_(tf_buffer_)
{
  imu_pub_ = create_publisher<sensor_msgs::msg::Imu>("~/output/imu", 50);
  consistent_pub_ = create_publisher<std_msgs::msg::Bool>("~/output/lio_consistent", 10);
  imu_sub_ = create_subscription<sensor_msgs::msg::Imu>(
    "~/input/imu", rclcpp::SensorDataQoS(),
    [this](const sensor_msgs::msg::Imu & msg) { on_imu(msg); });
  wheel_sub_ = create_subscription<nav_msgs::msg::Odometry>(
    "~/input/wheel", rclcpp::SensorDataQoS(),
    [this](const nav_msgs::msg::Odometry & msg) { on_wheel(msg); });
  lio_sub_ = create_subscription<nav_msgs::msg::Odometry>(
    "~/input/lio", rclcpp::SensorDataQoS(),
    [this](const nav_msgs::msg::Odometry & msg) { on_lio(msg); });
}

bool GyroBiasCorrector::has_mount()
{
  if (mount_) {
    return true;
  }
  // tf_static can arrive after the first IMU sample or LIO pose.
  if (!tf_buffer_.canTransform(base_frame_, imu_frame_, tf2::TimePointZero)) {
    return false;
  }
  mount_ = rotation(
    tf_buffer_.lookupTransform(base_frame_, imu_frame_, tf2::TimePointZero).transform.rotation);
  return true;
}

void GyroBiasCorrector::on_wheel(const nav_msgs::msg::Odometry & msg)
{
  still_.add_wheel_speed(seconds(msg.header.stamp), msg.twist.twist.linear.x);
}

void GyroBiasCorrector::on_imu(sensor_msgs::msg::Imu msg)
{
  if (!has_mount()) {
    return;
  }
  const double stamp = seconds(msg.header.stamp);
  auto & av = msg.angular_velocity;
  const Eigen::Vector3d base_rate = *mount_ * Eigen::Vector3d(av.x, av.y, av.z);
  lio_.add_imu(stamp, base_rate.z());
  if (const auto still = still_.add_gyro(stamp, base_rate)) {
    base_bias_ = *still;
    lio_.set_bias(still->z());
  }
  const Eigen::Vector3d bias =
    mount_->transpose() * Eigen::Vector3d(base_bias_.x(), base_bias_.y(), lio_.bias());
  av.x -= bias.x();
  av.y -= bias.y();
  av.z -= bias.z();
  imu_pub_->publish(msg);
}

void GyroBiasCorrector::on_lio(const nav_msgs::msg::Odometry & msg)
{
  if (!has_mount()) {
    return;
  }
  const double stamp = seconds(msg.header.stamp);
  // FAST-LIO gives the IMU's orientation in its start frame.
  const Eigen::Matrix3d r = rotation(msg.pose.pose.orientation);
  if (prev_lio_stamp_) {
    const double dt = stamp - *prev_lio_stamp_;
    const Eigen::AngleAxisd turn(prev_lio_rotation_.transpose() * r);
    const double yaw_step = (*mount_ * (turn.angle() * turn.axis())).z();
    if (const std::optional<double> gap = lio_.add_lio(stamp - dt, stamp, yaw_step)) {
      RCLCPP_WARN(
        get_logger(),
        "LIO yaw disagrees with the IMU by %.2f deg over %.1f s; withholding LIO "
        "for %.0f s",
        *gap * 180.0 / M_PI, check_window_sec_, hold_sec_);
    }
    std_msgs::msg::Bool consistent;
    consistent.data = !lio_.lio_withheld(stamp);
    consistent_pub_->publish(consistent);
  }
  prev_lio_stamp_ = stamp;
  prev_lio_rotation_ = r;
}

}  // namespace gyro_bias_corrector

RCLCPP_COMPONENTS_REGISTER_NODE(gyro_bias_corrector::GyroBiasCorrector)
