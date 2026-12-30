cmake_minimum_required(VERSION 3.16)
project(pointcloud_filter)

# colcon passes no build type.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

find_package(ament_cmake REQUIRED)
find_package(flux_wrapper REQUIRED)
find_package(geometry_msgs REQUIRED)
find_package(nav_msgs REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_components REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(std_msgs REQUIRED)
find_package(tf2 REQUIRED)
find_package(tf2_ros REQUIRED)

# One library per stage. Each changes the points of one buffer in place and knows nothing of ROS
# or of the other stages; the node runs them in turn on the buffer it publishes.
foreach(stage rear_sector ring_outlier deskew)
  add_library(${stage} STATIC src/${stage}/${stage}.cpp)
  set_target_properties(${stage} PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_features(${stage} PUBLIC cxx_std_17)
  target_compile_options(${stage} PRIVATE -Wall -Wextra -Wpedantic)
  target_include_directories(${stage} PUBLIC src)
endforeach()

add_library(pointcloud_filter_component SHARED src/pointcloud_filter.cpp)
target_compile_features(pointcloud_filter_component PRIVATE cxx_std_17)
target_compile_options(pointcloud_filter_component PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(pointcloud_filter_component
  rear_sector ring_outlier deskew flux_wrapper::flux_wrapper)
target_link_libraries(pointcloud_filter_component
  ${nav_msgs_TARGETS} ${rclcpp_TARGETS} ${rclcpp_components_TARGETS} ${sensor_msgs_TARGETS}
  ${std_msgs_TARGETS} ${tf2_TARGETS} ${tf2_ros_TARGETS})
rclcpp_components_register_node(pointcloud_filter_component
  PLUGIN "pointcloud_filter::PointcloudFilter" EXECUTABLE pointcloud_filter_node)

install(TARGETS pointcloud_filter_component
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin)
install(DIRECTORY config launch DESTINATION share/${PROJECT_NAME})

if(BUILD_TESTING)
  find_package(ament_cmake_gtest REQUIRED)
  foreach(stage rear_sector ring_outlier deskew)
    ament_add_gtest(test_${stage} test/test_${stage}.cpp)
    target_link_libraries(test_${stage} ${stage})
  endforeach()

  # Both paths of flux_wrapper. A private domain keeps other publishers of the test topics on this
  # host out of the ROS path.
  ament_add_gtest_executable(test_pointcloud_filter_node test/test_pointcloud_filter_node.cpp)
  target_compile_features(test_pointcloud_filter_node PRIVATE cxx_std_17)
  target_include_directories(test_pointcloud_filter_node PRIVATE src)
  target_link_libraries(test_pointcloud_filter_node pointcloud_filter_component flux_wrapper::flux_wrapper)
  target_link_libraries(test_pointcloud_filter_node
    ${geometry_msgs_TARGETS} ${nav_msgs_TARGETS} ${rclcpp_TARGETS} ${sensor_msgs_TARGETS}
    ${tf2_ros_TARGETS})
  foreach(run 0 1)
    ament_add_gtest_test(test_pointcloud_filter_node TEST_NAME test_pointcloud_filter_node_flux${run}
      ENV ENABLE_FLUX=${run} ROS_DOMAIN_ID=91 ROS_AUTOMATIC_DISCOVERY_RANGE=LOCALHOST)
  endforeach()

  # Not a test: prints the time of one cloud. Pin it to a core with taskset.
  add_executable(bench_rear_sector test/bench_rear_sector.cpp)
  target_link_libraries(bench_rear_sector rear_sector)
  add_executable(bench_filter test/bench_filter.cpp)
  target_link_libraries(bench_filter rear_sector ring_outlier deskew)
endif()

ament_package()
