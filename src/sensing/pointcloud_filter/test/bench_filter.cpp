// Not a test: prints the time of each step of the node on recorded VLP-32C scans. Pin it to a
// core with taskset.
// bench_filter <scans.bin>: repeated [uint32 point count, count * 22 bytes of x y z i ring time].
#include "deskew/deskew.hpp"
#include "rear_sector/rear_sector.hpp"
#include "ring_outlier/ring_outlier.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace
{

using Clock = std::chrono::steady_clock;
constexpr std::size_t kStep = 22;
constexpr pointcloud_filter::XyzOffsets kXyz{0, 4, 8};

double us_since(Clock::time_point start)
{
  return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}

void print(const char * name, std::vector<double> & us)
{
  std::sort(us.begin(), us.end());
  std::printf(
    "%-14s p50 %7.1f us  p99 %7.1f us  max %7.1f us\n", name, us[us.size() / 2],
    us[us.size() * 99 / 100], us.back());
}

}  // namespace

int main(int argc, char ** argv)
{
  if (argc != 2) {
    std::fprintf(stderr, "usage: bench_filter <scans.bin>\n");
    return 1;
  }
  std::ifstream f(argv[1], std::ios::binary);
  std::vector<std::vector<std::uint8_t>> scans;
  std::uint32_t n = 0;
  while (f.read(reinterpret_cast<char *>(&n), sizeof(n))) {
    scans.emplace_back(static_cast<std::size_t>(n) * kStep);
    f.read(
      reinterpret_cast<char *>(scans.back().data()),
      static_cast<std::streamsize>(scans.back().size()));
  }
  const pointcloud_filter::RearSector sector{1.3, 3.14159265358979323846 / 2.0};
  const pointcloud_filter::RingOutlier ring{1.03, 0.05, 3.14159265358979323846 / 180.0};
  // 1.5 m/s, turning up to 90 degrees a second (the Hunter's fastest), sampled at 100 Hz.
  const pointcloud_filter::Vec3 linear{1.5, 0.0, 0.0};
  std::vector<pointcloud_filter::RateSample> rates;
  for (int k = -11; k <= 1; ++k) {
    rates.push_back({0.01 * k, {0.0, 0.0, 1.5708 * (1.0 + 0.1 * k)}});
  }
  const pointcloud_filter::Rigid identity{{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}, {0, 0, 0}};
  pointcloud_filter::RingIndices rings;
  std::vector<double> copy_us;
  std::vector<double> rear_us;
  std::vector<double> ring_us;
  std::vector<double> deskew_us;
  std::size_t points = 0;
  std::size_t rear = 0;
  std::size_t noise = 0;
  std::vector<std::uint8_t> out;
  std::vector<std::uint8_t> deskewed;
  for (int rep = 0; rep < 5; ++rep) {
    for (const auto & s : scans) {
      const std::size_t count = s.size() / kStep;
      out.resize(s.size());
      deskewed.resize(s.size());
      auto t = Clock::now();
      std::memcpy(out.data(), s.data(), s.size());
      copy_us.push_back(us_since(t));
      t = Clock::now();
      const std::size_t r =
        pointcloud_filter::mask_rear_sector(out.data(), count, kStep, kXyz, sector);
      rear_us.push_back(us_since(t));
      t = Clock::now();
      const std::size_t o =
        pointcloud_filter::mask_ring_outliers(out.data(), count, kStep, kXyz, 16, ring, rings);
      ring_us.push_back(us_since(t));
      t = Clock::now();
      std::memcpy(deskewed.data(), out.data(), s.size());
      const pointcloud_filter::ScanMotion motion(linear, rates, identity, -0.1, 0.001);
      pointcloud_filter::deskew(deskewed.data(), count, kStep, kXyz, 18, motion);
      deskew_us.push_back(us_since(t));
      if (rep == 0) {
        points += count;
        rear += r;
        noise += o;
      }
    }
  }
  std::printf(
    "%zu scans, %.0f points a scan; set to NaN a scan: rear %.0f, ring noise %.1f\n", scans.size(),
    static_cast<double>(points) / scans.size(), static_cast<double>(rear) / scans.size(),
    static_cast<double>(noise) / scans.size());
  print("input copy", copy_us);
  print("rear sector", rear_us);
  print("ring outlier", ring_us);
  print("deskew (+copy)", deskew_us);
  return 0;
}
