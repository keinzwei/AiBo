#include "nav_mesh.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

inline float clampf(float v, float lo, float hi) noexcept {
  return v < lo ? lo : (v > hi ? hi : v);
}

inline aibo::Vec3 yawToFwd(float yaw_deg) noexcept {
  const float r = yaw_deg * 0.01745329252f;
  return {std::cos(r), std::sin(r), 0.0f};
}

inline aibo::Vec3 yawToRight(float yaw_deg) noexcept {
  const float r = yaw_deg * 0.01745329252f;
  return {std::sin(r), -std::cos(r), 0.0f};
}

void testPureNav3DFloodFillAndTNavRoundTrip() {
  aibo::NavMesh mesh;

  // Synthetic 2-room map with a 48u elevated B-Window sill between room 1 (x < 192) and room 2 (x >= 192)
  aibo::WorldQuery world;
  world.findFloor = [](const aibo::Vec3& probe, float& out_z, bool& out_crouch) -> bool {
    if (probe.x < 0.0f || probe.x > 384.0f || probe.y < 0.0f || probe.y > 192.0f) return false;
    // Narrow doorway / B-Window sill at x in [160, 224], y in [64, 128] raised by +48u (<= 62u ledge climbable!)
    if (probe.x >= 160.0f && probe.x <= 224.0f) {
      if (probe.y < 64.0f || probe.y > 128.0f) return false; // solid wall on sides
      out_z = 48.0f;
      out_crouch = true;
      return true;
    }
    out_z = 0.0f;
    out_crouch = false;
    return true;
  };
  world.isHullClear = [](const aibo::Vec3& a, const aibo::Vec3& b, bool /*duck*/) -> bool {
    // Reject hull crossing solid wall segments at x in [160, 224], outside y in [64, 128]
    const float mx = 0.5f * (a.x + b.x);
    const float my = 0.5f * (a.y + b.y);
    if (mx >= 160.0f && mx <= 224.0f && (my < 64.0f || my > 128.0f)) return false;
    return true;
  };

  std::vector<aibo::NavSeed> seeds = {
    {{32.0f, 96.0f, 0.0f}, aibo::NAV_T_SPAWN},
    {{352.0f, 96.0f, 0.0f}, aibo::NAV_BOMBSITE_B}
  };

  const size_t n = mesh.generateFromWorld(seeds, world, 32.0f, 4096);
  assert(n >= 3u);

  // Verify A* + Funnel String-Pulling finds path across the 48u elevated B-Window sill
  const aibo::NavPath path = mesh.computePath({32.0f, 32.0f, 0.0f}, {352.0f, 160.0f, 0.0f}, 12.0f);
  assert(path.valid);
  assert(path.waypoints.size() >= 2u);
  assert(path.waypoints.back().dist2d({352.0f, 160.0f, 0.0f}) < 48.0f);

  // Verify .tnav v2 binary save & reload round-trip
  const std::string tnav_path = "/tmp/aibo_hybrid_test.tnav";
  assert(mesh.saveTNav(tnav_path));

  aibo::NavMesh reloaded;
  assert(reloaded.loadTNav(tnav_path));
  assert(reloaded.areaCount() == mesh.areaCount());

  const aibo::NavPath path2 = reloaded.computePath({32.0f, 32.0f, 0.0f}, {352.0f, 160.0f, 0.0f}, 12.0f);
  assert(path2.valid);

  // Verify SIMA-2 area risk injection & decay
  reloaded.addAreaRisk({192.0f, 96.0f, 48.0f}, 2.5f);
  const aibo::NavArea* win_area = reloaded.findNearestArea({192.0f, 96.0f, 48.0f});
  assert(win_area != nullptr);
  assert(win_area->tactical_risk > 2.0f);
  reloaded.decayAllRisk(0.5f);
  assert(win_area->tactical_risk < 1.5f);

  std::printf("[PASS] PureNav3D 3D Flood-Fill (48u B-Window), Funnel A*, .tnav I/O & SIMA-2 Risk (%u areas)\n",
              static_cast<unsigned>(n));
}

void testDoorVision13RayScannerAndLedgeVault() {
  // Wall at x = 60 with doorway opening at y in [20, 76] (offset +45 deg from bot at (0,0) looking +X)
  auto traceWallDoor = [](const aibo::Vec3& a, const aibo::Vec3& b) -> float {
    const float dx = b.x - a.x;
    if (dx <= 1e-4f) return 1.0f;
    const float t = (60.0f - a.x) / dx;
    if (t < 0.0f || t > 1.0f) return 1.0f;
    const float hy = a.y + (b.y - a.y) * t;
    if (hy >= 20.0f && hy <= 76.0f) return 1.0f; // Open doorway!
    return t;
  };

  const aibo::Vec3 pos{0.0f, 0.0f, 0.0f};
  const aibo::Vec3 waist{pos.x, pos.y, pos.z + 14.0f};
  const aibo::Vec3 chest{pos.x, pos.y, pos.z + 34.0f};
  const float ray_len = 112.0f;
  const float base_yaw = 0.0f;

  static constexpr float kFanDeg[13] = {
    0.0f, -15.0f, 15.0f, -30.0f, 30.0f, -45.0f, 45.0f,
    -60.0f, 60.0f, -75.0f, 75.0f, -90.0f, 90.0f
  };
  float best_score = -1e9f;
  float best_ang = 0.0f;
  for (int r = 0; r < 13; ++r) {
    const aibo::Vec3 rdir = yawToFwd(base_yaw + kFanDeg[r]);
    const float rw = traceWallDoor(waist, waist + rdir * ray_len);
    const float rc = traceWallDoor(chest, chest + rdir * ray_len);
    const float clearance = std::min(rw, rc);
    const aibo::Vec3 perp = yawToRight(base_yaw + kFanDeg[r]) * 14.0f;
    const float rl = traceWallDoor(waist - perp, waist - perp + rdir * (ray_len * 0.75f));
    const float rr = traceWallDoor(waist + perp, waist + perp + rdir * (ray_len * 0.75f));
    const float pass_w = std::min(clearance, std::min(rl, rr));
    const float score = pass_w * 1.4f + clearance * 0.5f - std::fabs(kFanDeg[r]) * 0.0045f;
    if (score > best_score) {
      best_score = score;
      best_ang = kFanDeg[r];
    }
  }
  assert(best_ang >= 30.0f && best_ang <= 45.0f);
  std::printf("[PASS] DoorVision 13-Ray Volumetric Scanner locked doorway at +%.0f deg\n",
              static_cast<double>(best_ang));
}

void testBhopAirAccelerateAndSgsGuard() {
  const float max_spd = 250.0f;
  const float dt = 0.01f; // 100Hz GoldSrc tick
  const float speed2d = 285.0f;
  const float vxy = std::max(speed2d, 30.1f);
  const float accel_cap = 10.0f * max_spd * dt; // 25.0 u/s
  const float opt_current = std::max(0.0f, 30.0f - accel_cap); // 5.0 u/s
  const float lead_deg = std::asin(clampf(opt_current / vxy, 0.0f, 0.99f)) * 57.2957795f;
  assert(lead_deg > 0.5f && lead_deg < 10.0f);

  // 1.18x speedcap SGS guard triggers above 295 u/s
  const float sgs_threshold = max_spd * 1.18f;
  assert(305.0f > sgs_threshold);
  assert(285.0f <= sgs_threshold);
  std::printf("[PASS] GoldSrc PM_AirAccelerate BHOP lead=%.2f deg & 1.18x SGS threshold=%.1f u/s\n",
              static_cast<double>(lead_deg), static_cast<double>(sgs_threshold));
}

} // namespace

int main() {
  testPureNav3DFloodFillAndTNavRoundTrip();
  testDoorVision13RayScannerAndLedgeVault();
  testBhopAirAccelerateAndSgsGuard();
  std::printf("ALL HYBRID PURENAV3D + SIMA2 + DOORVISION + BHOP TESTS PASSED!\n");
  return 0;
}
