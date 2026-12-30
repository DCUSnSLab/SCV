// Not a test: prints the time of mask_rear_sector on one cloud. Pin it to a core with taskset.
// bench_rear_sector <file of a cloud's data field> <point_step>, x, y, z at 0, 4, 8.
#include "rear_sector/rear_sector.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

int main(int argc, char ** argv)
{
  if (argc != 3) {
    std::fprintf(stderr, "usage: bench_rear_sector <cloud.bin> <point_step>\n");
    return 1;
  }
  std::ifstream file(argv[1], std::ios::binary);
  const std::vector<std::uint8_t> in(std::istreambuf_iterator<char>(file), {});
  const std::size_t step = std::strtoul(argv[2], nullptr, 10);
  std::vector<std::uint8_t> out(in.size());
  const pointcloud_filter::RearSector sector{1.3, 3.14159265358979323846 / 2.0};
  std::vector<double> us;
  std::size_t masked = 0;
  for (int i = 0; i < 2000; ++i) {
    const auto start = std::chrono::steady_clock::now();
    // With the copy out of the input, as the node does it.
    std::memcpy(out.data(), in.data(), in.size());
    masked =
      pointcloud_filter::mask_rear_sector(out.data(), in.size() / step, step, {0, 4, 8}, sector);
    us.push_back(
      std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
  }
  std::sort(us.begin(), us.end());
  std::printf(
    "%zu points, %zu masked: p50 %.1f us, p99 %.1f us, max %.1f us\n", in.size() / step, masked,
    us[us.size() / 2], us[us.size() * 99 / 100], us.back());
  return 0;
}
