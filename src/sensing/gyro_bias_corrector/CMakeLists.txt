cmake_minimum_required(VERSION 3.16)
project(gyro_bias_corrector)

# colcon passes no build type.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

find_package(ament_cmake REQUIRED)
find_package(Eigen3 REQUIRED)
find_package(nav_msgs REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_components REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(std_msgs REQUIRED)
find_package(tf2_ros REQUIRED)

# The two estimators know nothing of ROS; the node feeds them and applies the bias.
add_library(gyro_bias STATIC src/lio_yaw_bias.cpp src/still_bias.cpp)
set_target_properties(gyro_bias PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_features(gyro_bias PUBLIC cxx_std_17)
target_compile_options(gyro_bias PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(gyro_bias PUBLIC src)
target_link_libraries(gyro_bias Eigen3::Eigen)

add_library(gyro_bias_corrector_component SHARED src/gyro_bias_corrector.cpp)
target_compile_features(gyro_bias_corrector_component PRIVATE cxx_std_17)
target_compile_options(gyro_bias_corrector_component PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(gyro_bias_corrector_component gyro_bias)
target_link_libraries(gyro_bias_corrector_component
  ${nav_msgs_TARGETS} ${rclcpp_TARGETS} ${rclcpp_components_TARGETS} ${sensor_msgs_TARGETS}
  ${std_msgs_TARGETS} ${tf2_ros_TARGETS})
rclcpp_components_register_node(gyro_bias_corrector_component
  PLUGIN "gyro_bias_corrector::GyroBiasCorrector" EXECUTABLE gyro_bias_corrector_node)

install(TARGETS gyro_bias_corrector_component
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin)
install(DIRECTORY config launch DESTINATION share/${PROJECT_NAME})

if(BUILD_TESTING)
  find_package(ament_cmake_gtest REQUIRED)
  foreach(name lio_yaw_bias still_bias)
    ament_add_gtest(test_${name} test/test_${name}.cpp)
    target_link_libraries(test_${name} gyro_bias)
  endforeach()
endif()

ament_package()
