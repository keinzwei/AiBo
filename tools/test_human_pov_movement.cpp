// Headless verification suite for AiBo 6.0.0 Authentic Human First-Person POV Movement & Camera
// Verifies stair climb cleanliness, disciplined hops, single-arc drop air-strafe,
// combat burst->evade-strafe->counter-strafe cadence, HumanAim reaction coasting & recoil ramp,
// and ProWeaponSwitchController rifle safe-sprint / pre-corner pre-draw / post-kill Q-Q.
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_aim.h"
#include "copycat_core.h"
#include "copycat_movement.h"
#include "nav_mesh.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace rbcc;
using namespace rbcc::pro_move;

static void testStairClimbNoSgsSpam () {
  ProMovementController ctrl;
  ctrl.reset (42u);
  for (int i = 0; i < 120; ++i) {
    MovementSensor s {};
    s.now = static_cast<float> (i) * 0.01f;
    s.dt = 0.01f;
    s.onGround = true;
    s.onStairs = true;
    s.velocity = Vec (200.0f, 0.0f, 20.0f);
    s.maxSpeed = 221.0f;
    s.weaponClass = WeaponMoveClass::Rifle;
    s.skillMastery = 0.90f;
    s.baseForward = 221.0f;
    const auto cmd = ctrl.update (s);
    assert (cmd.activeTechnique != MoveTechnique::GroundStrafeSGS);
    assert (!cmd.pressDuck);
  }
  assert (ctrl.stats ().sgsPulses == 0u);
  std::printf ("[PASS] Stair ascent: 0 SGS duck-spam pulses (smooth NormalRun)\n");
}

static void testRifleNoAutoBhopAndSingleArcDrop () {
  ProMovementController ctrl;
  ctrl.reset (77u);
  // 1. Normal rifle run down an open corridor -> 0 chained auto-bhops
  for (int i = 0; i < 200; ++i) {
    MovementSensor s {};
    s.now = static_cast<float> (i) * 0.01f;
    s.dt = 0.01f;
    s.onGround = true;
    s.bhopChainAllowed = true;
    s.urgency = 0.85f;
    s.velocity = Vec (221.0f, 0.0f, 0.0f);
    s.maxSpeed = 221.0f;
    s.weaponClass = WeaponMoveClass::Rifle;
    s.skillMastery = 0.95f;
    s.baseForward = 221.0f;
    s.headClearance = 128.0f;
    s.leftWallDist = 128.0f;
    s.rightWallDist = 128.0f;
    const auto cmd = ctrl.update (s);
    assert (!cmd.pressJump);
    assert (cmd.activeTechnique != MoveTechnique::BhopChain);
    assert (cmd.activeTechnique != MoveTechnique::GroundStrafeSGS);
  }
  assert (ctrl.stats ().bhopChainHops == 0u);

  // 2. Elevated drop with 90-degree left turn -> release W, pure A strafe, smooth single-arc yaw curve
  // Integrate simplified GoldSrc PM_AirAccelerate so velocity rotates realistically during the air-strafe!
  float yaw = 0.0f;
  float vx = 220.0f, vy = 0.0f;
  int signFlips = 0;
  float prevSide = 0.0f;
  for (int i = 0; i < 38; ++i) {
    const float dt = 0.01f;
    MovementSensor s {};
    s.now = 3.0f + static_cast<float> (i) * dt;
    s.dt = dt;
    s.onGround = false;
    s.velocity = Vec (vx, vy, -120.0f - static_cast<float> (i) * 6.0f);
    s.viewYaw = yaw;
    s.wishYaw = 90.0f; // 90 deg left turn during drop
    s.maxSpeed = 250.0f;
    s.airAccelerate = 10.0f;
    s.heightAboveGround = 120.0f - static_cast<float> (i) * 2.0f;
    s.weaponClass = WeaponMoveClass::Knife;
    s.skillMastery = 0.92f;
    const auto cmd = ctrl.update (s);
    assert (std::fabs (cmd.forward) < 1e-3f);
    assert (std::fabs (std::fabs (cmd.side) - 250.0f) < 1.0f);
    if (prevSide != 0.0f && (cmd.side * prevSide) < 0.0f) {
      std::fprintf (stderr, "FLIP at i=%d yaw=%.2f wishErr=%.2f prevSide=%.0f side=%.0f yawDelta=%.2f tech=%s\n",
                    i, static_cast<double> (yaw), static_cast<double> (ProMovementController::angleDiff (90.0f, yaw)),
                    static_cast<double> (prevSide), static_cast<double> (cmd.side),
                    static_cast<double> (cmd.yawDelta), techniqueName (cmd.activeTechnique));
      ++signFlips;
    }
    prevSide = cmd.side;
    assert (cmd.applyYawDelta);
    if (ProMovementController::angleDiff (90.0f, yaw) > 10.0f) {
      assert (cmd.yawDelta >= 0.0f);
    }
    yaw = ProMovementController::wrapAngle180 (yaw + cmd.yawDelta);
    // GoldSrc PM_AirAccelerate step
    const float rad = yaw * (3.14159265f / 180.0f);
    const float rx = std::sin (rad), ry = -std::cos (rad);
    const float wishdirX = (cmd.side >= 0.0f) ? rx : -rx;
    const float wishdirY = (cmd.side >= 0.0f) ? ry : -ry;
    const float wishspd = std::min (std::fabs (cmd.side), 30.0f);
    const float curspd = vx * wishdirX + vy * wishdirY;
    const float addspd = wishspd - curspd;
    if (addspd > 0.0f) {
      const float accelspd = std::min (10.0f * std::fabs (cmd.side) * dt, addspd);
      vx += accelspd * wishdirX;
      vy += accelspd * wishdirY;
    }
  }
  assert (signFlips == 0);
  std::printf ("[PASS] Rifle zero auto-bhop & single-arc drop air-strafe: flips=%d avg_sync=%.1f%% end_yaw=%.1f end_spd=%.1f\n",
               signFlips, static_cast<double> (ctrl.stats ().avgAirStrafeSync () * 100.0f),
               static_cast<double> (yaw), static_cast<double> (std::hypot (vx, vy)));
}

static void testCombatBurstEvadeAndCounterStrafe () {
  ProMovementController ctrl;
  ctrl.reset (123u);
  // Phase 1: Inter-burst pause -> active lateral evade-strafe (never locked at 0)
  MovementSensor pauseS {};
  pauseS.now = 1.0f;
  pauseS.dt = 0.01f;
  pauseS.onGround = true;
  pauseS.enemyVisible = true;
  pauseS.inBurstPause = true;
  pauseS.wantsToFire = false;
  pauseS.weaponClass = WeaponMoveClass::Rifle;
  pauseS.forbidDuelJump = true;
  pauseS.maxSpeed = 221.0f;
  pauseS.velocity = Vec (0.0f, 0.0f, 0.0f);
  const auto evadeCmd = ctrl.update (pauseS);
  assert (evadeCmd.overrideSide && std::fabs (evadeCmd.side) > 100.0f);
  assert (!evadeCmd.pressJump);

  // Phase 2: Ready to fire while moving fast -> crisp opposite-key CounterStrafe brake + holdFireForAccuracy
  MovementSensor fireS = pauseS;
  fireS.now = 1.25f;
  fireS.inBurstPause = false;
  fireS.wantsToFire = true;
  fireS.aimErrorDeg = 2.5f;
  fireS.velocity = Vec (0.0f, -180.0f, 0.0f); // moving right at viewYaw=0 (right=(0,-1))
  fireS.viewYaw = 0.0f;
  const auto brakeCmd = ctrl.update (fireS);
  assert (brakeCmd.activeTechnique == MoveTechnique::CounterStrafe);
  assert (brakeCmd.holdFireForAccuracy);
  assert (brakeCmd.overrideSide && brakeCmd.side < -150.0f); // counter-strafe left (A) against rightward velocity
  assert (!brakeCmd.pressJump);
  std::printf ("[PASS] Combat burst->evade-strafe (side=%.0f) -> counter-strafe brake (side=%.0f, holdFire=%d)\n",
               static_cast<double> (evadeCmd.side), static_cast<double> (brakeCmd.side), brakeCmd.holdFireForAccuracy ? 1 : 0);
}

static void testHumanAimReactionCoastNoLiftAndRecoilRamp () {
  HumanAim aim;
  SkillModel m {};
  m.turnRate = 480.0f;
  m.reactionMs = 160.0f;
  m.aimError = 0.35f;
  m.recoil[28] = 1.0f;
  m.recoilSamples[28] = 10u;
  aim.reset (Vec (0.0f, 0.0f, 0.0f), 99u);

  // Build smooth pre-reaction panning toward yaw=45 deg
  AimOutput out {};
  for (int i = 0; i < 6; ++i) {
    out = aim.update (0.01f, Vec (0.0f, 45.0f, 0.0f), Vec (), 28u, 0u, false, 0.0f, m, 0.0f, 220.0f, false, true, 1.0f, true);
  }
  const float yawAtSight = out.angles.y;

  // Frame 0..5 of enemy acquisition (inside 160ms reaction latency): camera MUST continue panning smoothly (no freeze!)
  AimOutput reactOut = out;
  for (int i = 0; i < 5; ++i) {
    reactOut = aim.update (0.01f, Vec (0.0f, -20.0f, 0.0f), Vec (), 28u, 1001u, true, 0.0f, m, 500.0f, 0.0f, false, true, 1.0f, true);
  }
  const float yawMovedDuringReaction = std::fabs (angleDelta (reactOut.angles.y, yawAtSight));
  assert (yawMovedDuringReaction > 1.5f);

  // Two separate 65-degree turns with a reversal in between -> no mouse-lift stutter freeze!
  HumanAim panAim;
  panAim.reset (Vec (0.0f, 0.0f, 0.0f), 55u);
  for (int i = 0; i < 30; ++i) {
    panAim.update (0.01f, Vec (0.0f, 65.0f, 0.0f), Vec (), 28u, 0u, false, 0.0f, m, 0.0f, 220.0f, false, true, 1.0f, true);
  }
  float prevY = 65.0f;
  int stalledFrames = 0;
  for (int i = 0; i < 30; ++i) {
    const auto o = panAim.update (0.01f, Vec (0.0f, 0.0f, 0.0f), Vec (), 28u, 0u, false, 0.0f, m, 0.0f, 220.0f, false, true, 1.0f, true);
    if (i >= 3 && i < 18 && std::fabs (angleDelta (o.angles.y, prevY)) < 0.01f) ++stalledFrames;
    prevY = o.angles.y;
  }
  assert (stalledFrames == 0);

  // Recoil onset ramp: warm up past reaction latency first, then compare shot 1 vs sustained spray at t=+120ms
  HumanAim recAim;
  recAim.reset (Vec (0.0f, 0.0f, 0.0f), 77u);
  for (int i = 0; i < 22; ++i) {
    recAim.update (0.01f, Vec (0.0f, 0.0f, 0.0f), Vec (), 28u, 5u, true, 0.0f, m, 400.0f, 0.0f, false, true, 1.0f, true);
  }
  const auto r1 = recAim.update (0.01f, Vec (0.0f, 0.0f, 0.0f), Vec (-2.0f, 0.0f, 0.0f), 28u, 5u, true, 0.0f, m, 400.0f, 0.0f, false, true, 1.0f, true);
  // Step 12 frames with sustained negative punchangle
  AimOutput r2 = r1;
  for (int i = 0; i < 12; ++i) {
    r2 = recAim.update (0.01f, Vec (0.0f, 0.0f, 0.0f), Vec (-2.0f, 0.0f, 0.0f), 28u, 5u, true, 0.0f, m, 400.0f, 0.0f, false, true, 1.0f, true);
  }
  assert (r2.angles.x > r1.angles.x);
  std::printf ("[PASS] HumanAim: reaction_coast=%.2fdeg stalled_frames=%d recoil_ramp(r1=%.2f->r2=%.2f)\n",
               static_cast<double> (yawMovedDuringReaction), stalledFrames,
               static_cast<double> (r1.angles.x), static_cast<double> (r2.angles.x));
}

static void testRifleMobilityPreDrawAndPostKillQQ () {
  ProWeaponSwitchController sw;
  sw.reset ();
  const uint32_t mask = (1u << ProWeaponSwitchController::kWeaponAK47) |
                        (1u << ProWeaponSwitchController::kWeaponDeagle) |
                        (1u << ProWeaponSwitchController::kWeaponKnife);

  // 1. Safe clear corridor -> AK-47 switches to Knife or Deagle for mobility sprint
  const auto d1 = sw.evaluate (1.0f, ProWeaponSwitchController::kWeaponAK47, mask, 30, 7, false,
                               false, 9999.0f, false, 0u, AimStyle::Balanced, true, false, false, nullptr, true, 1u);
  assert (d1.shouldSwitch && (d1.targetWeapon == ProWeaponSwitchController::kWeaponKnife || d1.targetWeapon == ProWeaponSwitchController::kWeaponDeagle));
  assert (d1.reason == SwitchReason::RifleMobilitySprint);

  // 2. Approaching corner -> IMMEDIATELY pre-draws AK-47 before exposure!
  const auto d2 = sw.evaluate (1.3f, d1.targetWeapon, mask, 30, 7, false,
                               false, 9999.0f, false, 0u, AimStyle::Balanced, true, false, true, nullptr, false, 1u);
  assert (d2.shouldSwitch && d2.targetWeapon == ProWeaponSwitchController::kWeaponAK47);
  assert (d2.reason == SwitchReason::PreCornerPrimaryDraw);

  // 3. Post-kill Q-Q quick-switch: find a deterministic seed that triggers the 52% habit
  ProWeaponSwitchController qq;
  bool triggered = false;
  uint32_t hitSeed = 1u;
  for (uint32_t seed = 1u; seed <= 64u; ++seed) {
    qq.reset ();
    qq.onKillConfirmed (10.0f, ProWeaponSwitchController::kWeaponAK47, mask, 24, false, seed);
    const auto q1 = qq.evaluate (10.15f, ProWeaponSwitchController::kWeaponAK47, mask, 24, 7, false,
                                 false, 9999.0f, false, 0u, AimStyle::Balanced, false, false, false, nullptr, false, seed);
    if (q1.shouldSwitch && q1.reason == SwitchReason::PostKillQuickSwitch) {
      // Hold briefly then return to AK-47
      const auto q2 = qq.evaluate (10.45f, q1.targetWeapon, mask, 24, 7, false,
                                   false, 9999.0f, false, 0u, AimStyle::Balanced, false, false, false, nullptr, false, seed);
      assert (q2.shouldSwitch && q2.targetWeapon == ProWeaponSwitchController::kWeaponAK47);
      triggered = true;
      hitSeed = seed;
      break;
    }
  }
  assert (triggered);
  std::printf ("[PASS] ProWeaponSwitch: RifleSprint->%u PreCornerDraw->AK47 PostKillQQ(seed=%u)->AK47\n",
               d1.targetWeapon, hitSeed);
}

static void testNoKnifeLockAfterSpawnRollout () {
  ProWeaponSwitchController sw;
  sw.reset ();
  const uint32_t m4Mask = (1u << ProWeaponSwitchController::kWeaponM4A1) |
                          (1u << ProWeaponSwitchController::kWeaponDeagle) |
                          (1u << ProWeaponSwitchController::kWeaponKnife);

  // 1. Safe spawn rollout -> M4A1 switches to Knife/Deagle
  const auto d1 = sw.evaluate (1.0f, ProWeaponSwitchController::kWeaponM4A1, m4Mask, 30, 7, false,
                               false, 9999.0f, false, 0u, AimStyle::Balanced, true, false, false, nullptr, true, 1u);
  assert (d1.shouldSwitch);
  assert (d1.reason == SwitchReason::RifleMobilitySprint);

  // 2. Spawn rollout ends (safeForKnifeSprint=false, approachingCombatCorner=true) while holding Knife with primaryClip=30
  //    MUST immediately return to M4A1 — NEVER get stuck holding Knife for 30s!
  const auto d2 = sw.evaluate (6.0f, d1.targetWeapon, m4Mask, 30, 7, false,
                               false, 9999.0f, false, 0u, AimStyle::Balanced, false, false, true, nullptr, false, 1u);
  assert (d2.shouldSwitch && d2.targetWeapon == ProWeaponSwitchController::kWeaponM4A1);
  assert (!d2.holdingSecondary);
  std::printf ("[PASS] No Knife lock: returned cleanly to M4A1 after spawn rollout\n");
}

static void testNavMeshPrefersFlatAroundCrate () {
  aibo::NavMesh mesh;
  // Row 0: floor start (0..64), crate top (64..128, z=+48), floor goal (128..192)
  const uint32_t idStart = mesh.addArea ({0, 0, 0}, {64, 64, 0}, 0, 0);
  const uint32_t idCrate = mesh.addArea ({64, 0, 48}, {128, 64, 48}, 48, 48);
  const uint32_t idGoal  = mesh.addArea ({128, 0, 0}, {192, 64, 0}, 0, 0);
  // Flat bypass along Y=64..128 around the crate (slightly longer horizontally, ZERO climb!)
  const uint32_t idBypass0 = mesh.addArea ({0, 64, 0}, {64, 128, 0}, 0, 0);
  const uint32_t idBypass1 = mesh.addArea ({64, 64, 0}, {128, 128, 0}, 0, 0);
  const uint32_t idBypass2 = mesh.addArea ({128, 64, 0}, {192, 128, 0}, 0, 0);

  mesh.autoConnectTouchingAreas (62.0f, 96.0f, nullptr);
  const auto path = mesh.computePath ({32, 32, 0}, {160, 32, 0}, 8.0f);
  assert (path.valid);
  for (uint32_t aid : path.area_ids) {
    assert (aid != idCrate);
  }
  (void) idStart; (void) idGoal; (void) idBypass0; (void) idBypass1; (void) idBypass2;
  std::printf ("[PASS] NavMesh A*: routed cleanly around 48u crate on flat floor (areas=%zu)\n", path.area_ids.size ());
}

static void testUtilityNeverHijackedByWeaponSwitcher () {
  ProWeaponSwitchController sw;
  sw.reset ();
  const uint32_t mask = (1u << ProWeaponSwitchController::kWeaponAK47) |
                        (1u << ProWeaponSwitchController::kWeaponDeagle) |
                        (1u << ProWeaponSwitchController::kWeaponKnife) |
                        (1u << 25u) | (1u << 4u);

  // Enter RifleMobilitySprint first
  const auto sprint = sw.evaluate (1.0f, ProWeaponSwitchController::kWeaponAK47, mask, 30, 7, false,
                                   false, 9999.0f, false, 0u, AimStyle::Balanced, true, false, false, nullptr, true, 1u);
  assert (sprint.shouldSwitch && sprint.reason == SwitchReason::RifleMobilitySprint);

  // Equip Flashbang (25u) while approaching a combat corner -> MUST NOT hijack back to AK-47!
  const auto flashDec = sw.evaluate (1.2f, 25u, mask, 30, 7, false,
                                     false, 9999.0f, false, 0u, AimStyle::Balanced, false, false, true, nullptr, false, 1u);
  assert (!flashDec.shouldSwitch);

  // Test PostKillQuickSwitch -> HE Grenade (4u) MUST NOT be hijacked either!
  sw.reset ();
  for (uint32_t seed = 1u; seed <= 64u; ++seed) {
    sw.reset ();
    sw.onKillConfirmed (10.0f, ProWeaponSwitchController::kWeaponAK47, mask, 24, false, seed);
    const auto q1 = sw.evaluate (10.15f, ProWeaponSwitchController::kWeaponAK47, mask, 24, 7, false,
                                 false, 9999.0f, false, 0u, AimStyle::Balanced, false, false, false, nullptr, false, seed);
    if (q1.shouldSwitch && q1.reason == SwitchReason::PostKillQuickSwitch) {
      const auto heDec = sw.evaluate (10.30f, 4u, mask, 24, 7, false,
                                      false, 9999.0f, false, 0u, AimStyle::Balanced, false, false, true, nullptr, false, seed);
      assert (!heDec.shouldSwitch);
      break;
    }
  }
  std::printf ("[PASS] Utility protection: Flashbang (25) and HE (4) never hijacked by ProWeaponSwitch\n");
}

static void testNavMeshParapetVaultConnection () {
  // Raised B_Back_Plat (Z=64) dropping over a 32u stone parapet (Z=64..96) onto B_Site_Sand (Z=0)
  aibo::NavMesh mesh;
  mesh.addArea ({0, 0, 64}, {64, 64, 64}, 64, 64);
  mesh.addArea ({64, 0, 0}, {128, 64, 0}, 0, 0);

  aibo::WorldQuery lowParapetWorld {};
  lowParapetWorld.isHullClear = [](const aibo::Vec3& a, const aibo::Vec3& b, bool duck) -> bool {
    const float minX = std::min (a.x, b.x);
    const float maxX = std::max (a.x, b.x);
    if (minX <= 64.0f && maxX >= 64.0f) {
      const float bottom = std::min (a.z, b.z) - (duck ? 18.0f : 36.0f);
      // 32u stone parapet at X=64 spans Z=[64..96] (solid); Z>96 is completely open!
      if (bottom < 96.0f) return false;
    }
    return true;
  };

  mesh.autoConnectTouchingAreas (62.0f, 96.0f, &lowParapetWorld);
  const auto pathOk = mesh.computePath ({32, 32, 64}, {96, 32, 0}, 8.0f);
  assert (pathOk.valid);

  // Tall 72u wall at X=64 spans Z=[64..136] -> MUST NOT connect!
  aibo::NavMesh blockedMesh;
  blockedMesh.addArea ({0, 0, 64}, {64, 64, 64}, 64, 64);
  blockedMesh.addArea ({64, 0, 0}, {128, 64, 0}, 0, 0);

  aibo::WorldQuery tallWallWorld {};
  tallWallWorld.isHullClear = [](const aibo::Vec3& a, const aibo::Vec3& b, bool duck) -> bool {
    const float minX = std::min (a.x, b.x);
    const float maxX = std::max (a.x, b.x);
    if (minX <= 64.0f && maxX >= 64.0f) {
      const float bottom = std::min (a.z, b.z) - (duck ? 18.0f : 36.0f);
      if (bottom < 136.0f) return false;
    }
    return true;
  };

  blockedMesh.autoConnectTouchingAreas (62.0f, 96.0f, &tallWallWorld);
  const auto pathBlocked = blockedMesh.computePath ({32, 32, 64}, {96, 32, 0}, 8.0f);
  assert (!pathBlocked.valid);
  std::printf ("[PASS] NavMesh parapet vault: 32u parapet connected (valid=1), 72u wall blocked (valid=0)\n");
}

int main () {
  testStairClimbNoSgsSpam ();
  testRifleNoAutoBhopAndSingleArcDrop ();
  testCombatBurstEvadeAndCounterStrafe ();
  testHumanAimReactionCoastNoLiftAndRecoilRamp ();
  testRifleMobilityPreDrawAndPostKillQQ ();
  testNoKnifeLockAfterSpawnRollout ();
  testNavMeshPrefersFlatAroundCrate ();
  testUtilityNeverHijackedByWeaponSwitcher ();
  testNavMeshParapetVaultConnection ();
  std::printf ("[ALL PASS] AiBo 6.0.0 Human First-Person POV verification complete!\n");
  return 0;
}
