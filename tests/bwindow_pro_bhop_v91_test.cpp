// AiBo 6.0.0 — v9.1 Verification Suite:
// 1. de_dust2 B Window Inside -> Outside .TNAV multi-step crate climb & crouch-window connectivity
// 2. Pro BHOP Styles (PhoonCurveCarve & ParkourKnifeFlow) + head-level crosshair lock + knife-to-gun switch
// SPDX-License-Identifier: GPL-2.0-or-later

#include "nav_mesh.h"
#include "copycat_bhop.h"
#include "copycat_individuality.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace {

void testBWindowInsideToOutsideTNav () {
  assert (aibo::NavMesh::kTNavVersion == 5u);

  // Synthetic de_dust2 B Site -> Green Crate (50u) -> Wood Crate (100u) -> Crouch B Window (148u, lintel +44u) -> Outside Mid (112u)
  auto floorHeightAt = [] (float x, float y, bool &crouch_only) -> bool {
    if (y < 0.0f || y > 96.0f || x < 0.0f || x > 224.0f) return false;
    crouch_only = false;
    if (x < 64.0f) return true;   // B Site floor (0u)
    if (x < 96.0f) return true;   // Green crate (50u)
    if (x < 128.0f) return true;  // Wood crate (100u)
    if (x < 160.0f) {
      crouch_only = true;         // B Window crouch sill (148u, ceiling at 192u)
      return true;
    }
    return true;                  // Outside CT Mid (112u)
  };

  auto rawFloorZ = [] (float x) -> float {
    if (x < 64.0f) return 0.0f;
    if (x < 96.0f) return 50.0f;
    if (x < 128.0f) return 100.0f;
    if (x < 160.0f) return 148.0f;
    return 112.0f;
  };

  aibo::WorldQuery world {};
  world.findFloor = [&] (const aibo::Vec3 &probe, float &out_z, bool &out_crouch) -> bool {
    bool crouch = false;
    if (!floorHeightAt (probe.x, probe.y, crouch)) return false;
    const float fz = rawFloorZ (probe.x);
    // Simulate GoldSrc probe reach (v9.1 probes up to cur.z + 64u standing / crouch)
    if (fz > probe.z + 48.0f) return false;
    out_z = fz;
    out_crouch = crouch;
    return true;
  };

  world.isHullClear = [&] (const aibo::Vec3 &a, const aibo::Vec3 &b, bool duck) -> bool {
    // B Window lintel ceiling at x in [128, 160] has ceiling at z = 192u (44u above sill 148u):
    // Standing hull (+36u half-height) or high trace (z + 18 > 192) would hit lintel!
    const float max_x = std::max (a.x, b.x);
    const float min_x = std::min (a.x, b.x);
    if (max_x >= 128.0f && min_x <= 160.0f) {
      const float half_h = duck ? 18.0f : 36.0f;
      const float top_z = std::max (a.z, b.z) + half_h;
      if (top_z > 192.0f) return false;
    }
    return true;
  };

  aibo::NavMesh mesh;
  // Seed ONLY on inside B Site floor (z = 0)! Must flood upward all the way out through B Window!
  std::vector<aibo::NavSeed> seeds = { { { 16.0f, 48.0f, 0.0f }, aibo::NAV_BOMBSITE_B } };
  const size_t area_count = mesh.generateFromWorld (seeds, world, 32.0f, 1024);
  assert (area_count >= 5u);

  const auto path = mesh.computePath ({ 16.0f, 48.0f, 0.0f }, { 208.0f, 48.0f, 112.0f });
  assert (path.valid);
  assert (path.area_ids.size () >= 4u);

  bool passed_crouch_window = false;
  for (uint32_t id : path.area_ids) {
    const aibo::NavArea *a = mesh.getAreaById (id);
    assert (a != nullptr);
    if ((a->flags & aibo::NAV_CROUCH) && a->center.x >= 128.0f && a->center.x <= 160.0f) {
      passed_crouch_window = true;
    }
  }
  assert (passed_crouch_window);
  std::printf ("[PASS] B Window Inside->Outside .TNAV flood-fill & A* climb (%zu areas, %zu path hops)\n",
               area_count, path.area_ids.size ());
}

void testProBhopStylesV91 () {
  // 1. Verify diverse roster generates PhoonCurveCarve & ParkourKnifeFlow organically
  std::set<uint8_t> seen_styles;
  for (int slot = 0; slot < 24; ++slot) {
    rbcc::individuality::BotCharacterBrain brain;
    brain.initIndividual (slot, "ProBot_" + std::to_string (slot), slot % 3, static_cast<uint32_t> (slot * 17 + 3));
    seen_styles.insert (static_cast<uint8_t> (brain.bhopStyle ()));
  }
  assert (seen_styles.count (static_cast<uint8_t> (rbcc::individuality::BhopStyle::PhoonCurveCarve)) == 1u);
  assert (seen_styles.count (static_cast<uint8_t> (rbcc::individuality::BhopStyle::ParkourKnifeFlow)) == 1u);

  // 2. ParkourKnifeFlow: knife-out speed build -> instant weapon switch on corner approach, head-level pitch lock, 40u parapet hop
  rbcc::bhop::LegendsBhopController parkour;
  parkour.reset (77u);
  rbcc::bhop::BhopSensor s {};
  s.now = 10.0f;
  s.dt = 0.01f;
  s.velX = 245.0f;
  s.velY = 0.0f;
  s.viewYaw = 0.0f;
  s.viewPitch = 5.0f;
  s.wishYaw = 0.0f;
  s.maxSpeed = 250.0f;
  s.airAccelerate = 10.0f;
  s.onGround = true;
  s.allowed = true;
  s.urgentRotate = false;
  s.approachingCorner = false;
  s.distToTarget = 420.0f;
  s.skill = 0.92f;
  s.bhopStyle = static_cast<uint8_t> (rbcc::individuality::BhopStyle::ParkourKnifeFlow);
  s.knifeOutTendency = 0.75f;
  s.eagerness = 0.90f;

  // Entry tick -> PreStrafe with knife out even when urgentRotate is false (clear long lane!)
  auto cmd1 = parkour.update (s);
  assert (cmd1.active);
  assert (cmd1.wantKnife == true);

  // Approaching corner -> immediately drops wantKnife so bot pulls rifle/AWP before peeking!
  s.now += 0.01f;
  s.approachingCorner = true;
  auto cmd_corner = parkour.update (s);
  assert (cmd_corner.wantKnife == false);

  // Airborne head-level pitch lock + 40u parkour parapet duck-tuck
  s.now += 0.05f;
  s.approachingCorner = false;
  s.onGround = false;
  s.velZ = 60.0f;
  s.heightAboveGround = 26.0f;
  s.lowObstacleHeight = 40.0f;
  s.lowObstacleClearAbove = true;
  auto cmd_air = parkour.update (s);
  assert (cmd_air.active);
  assert (cmd_air.lowObstacleHop == true);
  assert (cmd_air.pressDuck == true);
  assert (cmd_air.targetPitch < s.viewPitch); // pulling crisply toward 0.0 deg head-level

  // 3. PhoonCurveCarve: sustains chain through tight 90-degree corner-wrap bend!
  rbcc::bhop::LegendsBhopController phoon;
  phoon.reset (1337u);
  rbcc::bhop::BhopSensor ps = s;
  ps.now = 20.0f;
  ps.onGround = false;
  ps.velX = 260.0f;
  ps.velY = 0.0f;
  ps.velZ = -45.0f;
  ps.viewYaw = 0.0f;
  ps.wishYaw = 0.0f;
  ps.lowObstacleHeight = 0.0f;
  ps.bhopStyle = static_cast<uint8_t> (rbcc::individuality::BhopStyle::PhoonCurveCarve);
  auto p1 = phoon.update (ps);
  assert (p1.active);

  // Touchdown into a 90-deg corner wrap (standard 82 deg limit would abort, PhoonCurveCarve continues!)
  ps.now += 0.01f;
  ps.onGround = true;
  ps.wishYaw = 90.0f;
  ps.oldJumpHeld = false;
  auto p2 = phoon.update (ps);
  assert (p2.active && p2.pressJump);

  std::printf ("[PASS] Pro BHOP v9.1 Styles (PhoonCurveCarve + ParkourKnifeFlow + Knife->Gun + Head-Level + 40u Parapet)\n");
}

} // namespace

int main () {
  testBWindowInsideToOutsideTNav ();
  testProBhopStylesV91 ();
  std::printf ("ALL v9.1 TESTS PASSED!\n");
  return 0;
}
