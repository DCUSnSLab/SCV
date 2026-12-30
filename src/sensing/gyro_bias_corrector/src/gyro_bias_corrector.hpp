#ifndef GYRO_BIAS_CORRECTOR_HPP_
#define GYRO_BIAS_CORRECTOR_HPP_

#include "lio_yaw_bias.hpp"
#include "still_bias.hpp"

#include <Eigen/Core>
#include <rclcpp/rclcpp.hpp>
#include <tf2_ros/buffer.hpp>
#include <tf2_ros/transform_listener.hpp>

#include <nav_msgs/msg/odometry.hpp>
#include <sensor_msgs/msg/imu.hpp>
#include <std_msgs/msg/bool.hpp>

#include <optional>
#include <string>

namespace gyro_bias_corrector
{

// The IMU with its gyro bias removed. The bias of all three axes is the gyro's mean while the
// wheels stand still; while driving, the yaw bias follows what LIO observes, unless LIO and the
// IMU disagree, which this node also publishes so the LIO twist can be withheld.
class GyroBiasCorrector : public rclcpp::Node
{
public:
  explicit GyroBiasCorrector(const rclcpp::NodeOptions & options);

private:
  bool has_mount();
  void on_imu(sensor_msgs::msg::Imu msg);
  void on_wheel(const nav_msgs::msg::Odometry & msg);
  void on_lio(const nav_msgs::msg::Odometry & msg);

  std::string base_frame_;
  std::string imu_frame_;
  double check_window_sec_;
  double hold_sec_;
  StillBias still_;
  LioYawBias lio_;
  // base <- imu rotation, once tf_static has it.
  std::optional<Eigen::Matrix3d> mount_;
  // The bias of the x and y axes of the base frame; the yaw bias is lio_'s.
  Eigen::Vector3d base_bias_ = Eigen::Vector3d::Zero();
  std::optional<double> prev_lio_stamp_;
  Eigen::Matrix3d prev_lio_rotation_;

  tf2_ros::Buffer tf_buffer_;
  tf2_ros::TransformListener tf_listener_;
  rclcpp::Publisher<sensor_msgs::msg::Imu>::SharedPtr imu_pub_;
  rclcpp::Publisher<std_msgs::msg::Bool>::SharedPtr consistent_pub_;
  rclcpp::Subscription<sensor_msgs::msg::Imu>::SharedPtr imu_sub_;
  rclcpp::Subscription<nav_msgs::msg::Odometry>::SharedPtr wheel_sub_;
  rclcpp::Subscription<nav_msgs::msg::Odometry>::SharedPtr lio_sub_;
};

}  // namespace gyro_bias_corrector

#endif  // GYRO_BIAS_CORRECTOR_HPP_
