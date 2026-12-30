#include "pointcloud_filter.hpp"

#include <flux_wrapper/flux_wrapper.hpp>
#include <tf2_ros/static_transform_broadcaster.hpp>

#include <geometry_msgs/msg/transform_stamped.hpp>
#include <nav_msgs/msg/odometry.hpp>
#include <sensor_msgs/msg/imu.hpp>
#include <sensor_msgs/msg/point_field.hpp>

#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace pointcloud_filter
{
namespace
{

using sensor_msgs::msg::PointCloud2;
using sensor_msgs::msg::PointField;

// flux topics are host-wide, so the pid keeps parallel runs apart.
std::string prefix()
{
  return "/pointcloud_filter_test_" + std::to_string(::getpid());
}

rclcpp::NodeOptions filter_options()
{
  rclcpp::NodeOptions options;
  options.parameter_overrides(
    {{"rear_sector.radius", 1.3},
     {"rear_sector.width_deg", 90.0},
     {"ring_outlier.distance_ratio", 1.03},
     {"ring_outlier.object_length", 0.05},
     {"ring_outlier.max_azimuth_gap_deg", 1.0},
     {"deskew.base_frame", "base_link"}});
  options.arguments(
    {"--ros-args", "-r", "~/input/points:=" + prefix() + "/points", "-r",
     "~/output/points:=" + prefix() + "/filtered", "-r",
     "~/output/deskewed:=" + prefix() + "/deskewed", "-r", "~/input/imu:=" + prefix() + "/imu",
     "-r", "~/input/odom:=" + prefix() + "/odom"});
  return options;
}

// x, y, z, intensity, ring, time as the VLP-32C sends them. Ring 0: a point behind the LiDAR and,
// in front, a wall of `kWall` points 0.2 degrees apart, the first measured 0.1 s before the stamp.
constexpr std::size_t kStep = 22;
constexpr int kWall = 10;

PointCloud2 cloud()
{
  PointCloud2 msg;
  msg.header.frame_id = "velodyne";
  msg.header.stamp.sec = 12;
  msg.height = 1;
  msg.width = 1 + kWall;
  const std::pair<const char *, std::uint8_t> fields[] = {
    {"x", PointField::FLOAT32},   {"y", PointField::FLOAT32},
    {"z", PointField::FLOAT32},   {"intensity", PointField::FLOAT32},
    {"ring", PointField::UINT16}, {"time", PointField::FLOAT32}};
  std::uint32_t offset = 0;
  for (const auto & [name, type] : fields) {
    PointField f;
    f.name = name;
    f.offset = offset;
    f.datatype = type;
    f.count = 1;
    msg.fields.push_back(f);
    offset += type == PointField::UINT16 ? 2 : 4;
  }
  msg.point_step = kStep;
  msg.row_step = kStep * msg.width;
  msg.data.resize(kStep * msg.width, 0);
  const auto put = [&](std::size_t i, float x, float y, float time) {
    const float xyzi[4] = {x, y, 0.5F, 3.0F};
    std::memcpy(msg.data.data() + i * kStep, xyzi, sizeof(xyzi));
    std::memcpy(msg.data.data() + i * kStep + 18, &time, sizeof(time));
  };
  put(0, -1.0F, 0.0F, -0.1F);
  for (int k = 0; k < kWall; ++k) {
    const double a = 0.2 * k * M_PI / 180.0;
    put(
      1 + k, static_cast<float>(5.0 * std::cos(a)), static_cast<float>(5.0 * std::sin(a)),
      k == 0 ? -0.1F : 0.0F);
  }
  return msg;
}

float at(const PointCloud2 & msg, std::size_t i)
{
  float v;
  std::memcpy(&v, msg.data.data() + i, sizeof(float));
  return v;
}

// Byte offset of x, y of point i.
std::size_t x_at(std::size_t i)
{
  return i * kStep;
}

std::size_t y_at(std::size_t i)
{
  return i * kStep + 4;
}

TEST(PointcloudFilterNode, PublishesTheFilteredAndTheDeskewedCloud)
{
  rclcpp::init(0, nullptr);
  auto filter = std::make_shared<PointcloudFilter>(filter_options());
  auto probe = std::make_shared<rclcpp::Node>("probe");
  tf2_ros::StaticTransformBroadcaster tf(*probe);
  geometry_msgs::msg::TransformStamped t;
  t.header.frame_id = "base_link";
  t.child_frame_id = "velodyne";
  t.transform.rotation.w = 1.0;
  tf.sendTransform(t);
  t.child_frame_id = "imu";
  tf.sendTransform(t);
  flux_wrapper::Publisher<PointCloud2> pub(*probe, prefix() + "/points", rclcpp::QoS(1));
  auto imu_pub = probe->create_publisher<sensor_msgs::msg::Imu>(prefix() + "/imu", 10);
  auto odom_pub = probe->create_publisher<nav_msgs::msg::Odometry>(prefix() + "/odom", 10);
  std::optional<PointCloud2> filtered;
  std::optional<PointCloud2> deskewed;
  const auto keep = [](std::optional<PointCloud2> & into) {
    return [&into](const flux_wrapper::View<PointCloud2> & v) {
      if (!into) {
        into = v.to_msg();
      }
    };
  };
  flux_wrapper::Subscription<PointCloud2> filtered_sub(
    *probe, prefix() + "/filtered", rclcpp::QoS(1), keep(filtered));
  // The latest: the first ones go out uncorrected, before the IMU, odometry and TF arrive.
  flux_wrapper::Subscription<PointCloud2> deskewed_sub(
    *probe, prefix() + "/deskewed", rclcpp::QoS(1),
    [&](const flux_wrapper::View<PointCloud2> & v) { deskewed = v.to_msg(); });
  const auto corrected = [&] { return deskewed && at(*deskewed, x_at(1)) < 4.95F; };
  flux_wrapper::Executor executor;
  executor.add_node(filter);
  executor.add_node(probe);
  // 1 m/s forward, no rotation, inside the scan's time span.
  sensor_msgs::msg::Imu imu;
  imu.header.frame_id = "imu";
  imu.header.stamp.sec = 11;
  imu.header.stamp.nanosec = 950000000;
  nav_msgs::msg::Odometry odom;
  odom.header.stamp = imu.header.stamp;
  odom.child_frame_id = "base_link";
  odom.twist.twist.linear.x = 1.0;
  std::promise<void> never;
  const std::shared_future<void> wait = never.get_future().share();
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!(filtered && corrected()) && std::chrono::steady_clock::now() < end) {
    imu_pub->publish(imu);
    odom_pub->publish(odom);
    ASSERT_TRUE(pub.publish(cloud()));
    executor.spin_until_future_complete(wait, std::chrono::milliseconds(100));
  }
  ASSERT_TRUE(filtered);
  ASSERT_TRUE(deskewed);
  for (const auto * out : {&*filtered, &*deskewed}) {
    EXPECT_EQ(out->header.frame_id, "velodyne");
    EXPECT_EQ(out->header.stamp.sec, 12);
    EXPECT_EQ(out->width, 1U + kWall);
    EXPECT_EQ(out->fields.size(), 6U);
    EXPECT_FALSE(out->is_dense);
    EXPECT_TRUE(std::isnan(at(*out, x_at(0))));  // the rear
  }
  EXPECT_FLOAT_EQ(at(*filtered, x_at(1)), 5.0F);
  // Measured 0.1 s before the stamp at 1 m/s: 0.1 m closer at the stamp.
  EXPECT_NEAR(at(*deskewed, x_at(1)), 4.9F, 1e-5);
  EXPECT_NEAR(at(*deskewed, y_at(1)), 0.0F, 1e-6);
  EXPECT_FLOAT_EQ(at(*deskewed, x_at(2)), at(*filtered, x_at(2)));
  rclcpp::shutdown();
}

TEST(PointcloudFilterNode, WithoutMotionTheDeskewedCloudIsTheFilteredOne)
{
  rclcpp::init(0, nullptr);
  auto filter = std::make_shared<PointcloudFilter>(filter_options());
  auto probe = std::make_shared<rclcpp::Node>("probe");
  flux_wrapper::Publisher<PointCloud2> pub(*probe, prefix() + "/points", rclcpp::QoS(1));
  std::optional<PointCloud2> deskewed;
  flux_wrapper::Subscription<PointCloud2> sub(
    *probe, prefix() + "/deskewed", rclcpp::QoS(1), [&](const flux_wrapper::View<PointCloud2> & v) {
      if (!deskewed) {
        deskewed = v.to_msg();
      }
    });
  flux_wrapper::Executor executor;
  executor.add_node(filter);
  executor.add_node(probe);
  std::promise<void> never;
  const std::shared_future<void> wait = never.get_future().share();
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!deskewed && std::chrono::steady_clock::now() < end) {
    ASSERT_TRUE(pub.publish(cloud()));
    executor.spin_until_future_complete(wait, std::chrono::milliseconds(100));
  }
  ASSERT_TRUE(deskewed);
  EXPECT_TRUE(std::isnan(at(*deskewed, x_at(0))));
  EXPECT_FLOAT_EQ(at(*deskewed, x_at(1)), 5.0F);  // not moved
  rclcpp::shutdown();
}

}  // namespace
}  // namespace pointcloud_filter
