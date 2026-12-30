#ifndef POINTCLOUD_FILTER_HPP_
#define POINTCLOUD_FILTER_HPP_

#include "deskew/deskew.hpp"
#include "rear_sector/rear_sector.hpp"
#include "ring_outlier/ring_outlier.hpp"

#include <flux_wrapper/flux_wrapper.hpp>
#include <rclcpp/rclcpp.hpp>
#include <tf2_ros/buffer.hpp>
#include <tf2_ros/transform_listener.hpp>

#include <nav_msgs/msg/odometry.hpp>
#include <sensor_msgs/msg/imu.hpp>
#include <sensor_msgs/msg/point_cloud2.hpp>
#include <sensor_msgs/msg/point_field.hpp>
#include <std_msgs/msg/header.hpp>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pointcloud_filter
{

// Sets the points of the robot's rear and the noise points on each ring to NaN, and publishes the
// result twice: as measured, and deskewed to the stamp with the odometry's velocity and the IMU.
class PointcloudFilter : public rclcpp::Node
{
public:
  explicit PointcloudFilter(const rclcpp::NodeOptions & options);

private:
  using Cloud = flux_wrapper::View<sensor_msgs::msg::PointCloud2>;
  using Publisher = flux_wrapper::Publisher<sensor_msgs::msg::PointCloud2>;

  struct Layout
  {
    XyzOffsets xyz;
    std::uint32_t ring;
    std::uint32_t time;
  };

  void on_cloud(const Cloud & cloud);
  void on_imu(const sensor_msgs::msg::Imu & imu);
  void on_odom(const nav_msgs::msg::Odometry & odom);
  static std::optional<Layout> layout_of(const Cloud & cloud);
  // The motion of the cloud's frame over its points' time span, or nothing without the samples.
  std::optional<ScanMotion> scan_motion(const Cloud & cloud, const Layout & layout);
  std::optional<Rigid> base_from(const std::string & frame);
  void copy_meta(const Cloud & cloud, flux_wrapper::Loan<sensor_msgs::msg::PointCloud2> & loan);
  void publish(Publisher & pub, flux_wrapper::Loan<sensor_msgs::msg::PointCloud2> && loan);

  RearSector sector_;
  RingOutlier ring_outlier_;
  RingIndices rings_;
  std::string base_frame_;
  MotionHistory motion_;
  // Static transforms into the base, looked up once per frame.
  std::map<std::string, Rigid> base_from_;
  // Reused so a cloud does not allocate its header and field list.
  std_msgs::msg::Header header_;
  std::vector<sensor_msgs::msg::PointField> fields_;

  std::shared_ptr<tf2_ros::Buffer> tf_buffer_;
  std::shared_ptr<tf2_ros::TransformListener> tf_listener_;
  std::unique_ptr<Publisher> pub_;
  std::unique_ptr<Publisher> deskewed_pub_;
  std::unique_ptr<flux_wrapper::Subscription<sensor_msgs::msg::PointCloud2>> sub_;
  rclcpp::Subscription<sensor_msgs::msg::Imu>::SharedPtr imu_sub_;
  rclcpp::Subscription<nav_msgs::msg::Odometry>::SharedPtr odom_sub_;
};

}  // namespace pointcloud_filter

#endif  // POINTCLOUD_FILTER_HPP_
