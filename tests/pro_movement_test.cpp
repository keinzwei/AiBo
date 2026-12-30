// AiBo 5.5 — Complete CS 1.6 Pro Movement System Unit Tests (with GoldSrc Physics Sim)
// Verifies all 33 techniques across Advanced Mechanics, Tactical Combat, KZ/HNS,
// GoldSrc Air-Strafe velocity gain, Duel Jump Safety, and Anti-Spam Smoothness.
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_movement.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

using namespace rbcc;
using namespace rbcc::pro_move;

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    if (!(cond)) {                                                                       \
      std::fprintf (stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
      std::exit (1);                                                                     \
    }                                                                                    \
  } while (0)

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// Authentic GoldSrc PM_AirAccelerate step (sv_airaccelerate=10, wishcap=30 u/s)
void stepGoldSrcAir (Vec &vel, float yawDeg, float forward, float side, float dt, float airAccel = 10.0f) {
  const float rad = yawDeg * kDegToRad;
  const float c = std::cos (rad);
  const float s = std::sin (rad);
  // GoldSrc basis: forward=(cos,sin), right=(sin,-cos)
  float wx = c * forward + s * side;
  float wy = s * forward - c * side;
  float wishspd = std::sqrt (wx * wx + wy * wy);
  if (wishspd > 1e-4f) {
    wx /= wishspd;
    wy /= wishspd;
    const float capped = std::min (wishspd, 30.0f);
    const float currentspeed = vel.x * wx + vel.y * wy;
    const float addspeed = capped - currentspeed;
    if (addspeed > 0.0f) {
      float accelspeed = airAccel * wishspd * dt;
      if (accelspeed > addspeed) accelspeed = addspeed;
      vel.x += accelspeed * wx;
      vel.y += accelspeed * wy;
    }
  }
  vel.z -= 800.0f * dt;
}

MovementSensor baseSensor (float now = 10.0f) {
  MovementSensor s {};
  s.now = now;
  s.dt = 0.01f;
  s.maxSpeed = 250.0f;
  s.onGround = true;
  s.skillMastery = 0.85f;
  s.aggression = 0.55f;
  s.caution = 0.50f;
  s.urgency = 0.50f;
  s.leftWallDist = 160.0f;
  s.rightWallDist = 160.0f;
  s.headClearance = 128.0f;
  s.baseForward = 250.0f;
  return s;
}

// ---------------------------------------------------------------------------
// Suite 1: GoldSrc Air Strafing & Strafe Jumping Physics Gain
// ---------------------------------------------------------------------------
void testAirStrafePhysics () {
  ProMovementController ctrl;
  ctrl.reset (42u);

  Vec vel { 250.0f, 0.0f, 268.3f };
  float yaw = 0.0f;
  float t = 1.0f;
  const float startSpd = ProMovementController::horizontalSpeed (vel);
  float peakSpd = startSpd;

  for (int i = 0; i < 62; ++i) {
    MovementSensor s = baseSensor (t);
    s.onGround = false;
    s.velocity = vel;
    s.viewYaw = yaw;
    s.wishYaw = yaw;
    s.heightAboveGround = 48.0f;
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::AirStrafe);
    CHECK (std::fabs (mc.forward) < 1e-3f); // Must release W during air strafe!
    CHECK (std::fabs (mc.side) > 200.0f);
    if (mc.applyYawDelta) {
      CHECK (std::fabs (mc.yawDelta) <= 14.0f); // Smooth, never jerky
      yaw = ProMovementController::wrapAngle180 (yaw + mc.yawDelta);
    }
    stepGoldSrcAir (vel, yaw, mc.forward, mc.side, s.dt);
    const float spd = ProMovementController::horizontalSpeed (vel);
    if (spd > peakSpd) peakSpd = spd;
    t += s.dt;
  }

  CHECK (peakSpd > 268.0f); // Genuine GoldSrc speed gain from synchronized air-strafing
  CHECK (ctrl.stats ().avgAirStrafeSync () >= 0.60f);
  std::printf ("[PASS] Suite 1 GoldSrc Air Strafing Physics: start=%.1f peak=%.1f u/s sync=%.2f\n",
    startSpd, peakSpd, ctrl.stats ().avgAirStrafeSync ());
}

// ---------------------------------------------------------------------------
// Suite 2: Pre-Strafe -> Edge Jump -> Long Jump Sequence
// ---------------------------------------------------------------------------
void testPreStrafeEdgeLongJump () {
  ProMovementController ctrl;
  ctrl.reset (77u);

  bool sawPreStrafe = false;
  bool sawLongJumpTakeoff = false;
  bool sawLateDuckTuck = false;

  // Approach gap at 70u -> Pre-Strafe
  MovementSensor s = baseSensor (5.0f);
  s.velocity = { 240.0f, 0.0f, 0.0f };
  s.distToLedgeAhead = 70.0f;
  s.dropHeightAhead = 96.0f;
  s.gapWidthAhead = 140.0f;
  auto mc = ctrl.update (s);
  sawPreStrafe = (mc.activeTechnique == MoveTechnique::PreStrafe && mc.applyYawDelta);

  // Reach edge at 10u -> Edge Jump + Long Jump takeoff
  s.now = 5.20f;
  s.distToLedgeAhead = 10.0f;
  mc = ctrl.update (s);
  sawLongJumpTakeoff = (mc.activeTechnique == MoveTechnique::LongJump && mc.pressJump);

  // Late airborne phase of Long Jump -> Duck tuck
  s.now = 5.65f;
  s.onGround = false;
  s.velocity = { 285.0f, 0.0f, -90.0f };
  s.heightAboveGround = 34.0f;
  mc = ctrl.update (s);
  sawLateDuckTuck = (mc.activeTechnique == MoveTechnique::LongJump && mc.pressDuck);

  CHECK (sawPreStrafe);
  CHECK (sawLongJumpTakeoff);
  CHECK (sawLateDuckTuck);
  CHECK (ctrl.stats ().techniqueCounts[static_cast<size_t> (MoveTechnique::EdgeJump)] >= 1u);
  std::printf ("[PASS] Suite 2 Pre-Strafe -> Edge Jump -> Long Jump: pre=%d edgeLj=%d duckTuck=%d\n",
    sawPreStrafe ? 1 : 0, sawLongJumpTakeoff ? 1 : 0, sawLateDuckTuck ? 1 : 0);
}

// ---------------------------------------------------------------------------
// Suite 3: Duck Jump, Duck Tap, Double Duck, Wall Strafe, Bhop Drop, Weird Jump
// ---------------------------------------------------------------------------
void testAdvancedMechanicsSuite () {
  // Duck Jump (48u crate)
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (2.0f);
    s.obstacleHeightAhead = 48.0f;
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::DuckJump && mc.pressJump && mc.pressDuck);
  }
  // Duck Tap (24u step)
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (2.0f);
    s.velocity = { 210.0f, 0.0f, 0.0f };
    s.obstacleHeightAhead = 24.0f;
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::DuckTap && mc.pressDuck && !mc.pressJump);
  }
  // Double Duck (stealth cadence: duck -> release -> duck)
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (2.0f);
    s.velocity = { 120.0f, 0.0f, 0.0f };
    s.stealthIntent = 0.80f;
    s.brainDoubleDuckProb = 0.85f;
    auto mc1 = ctrl.update (s);
    CHECK (mc1.activeTechnique == MoveTechnique::DoubleDuck && mc1.pressDuck);
    s.now = 2.08f;
    auto mc2 = ctrl.update (s);
    CHECK (mc2.activeTechnique == MoveTechnique::DoubleDuck && mc2.clearDuck);
    s.now = 2.15f;
    auto mc3 = ctrl.update (s);
    CHECK (mc3.activeTechnique == MoveTechnique::DoubleDuck && mc3.pressDuck);
  }
  // Wall Strafing
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (3.0f);
    s.onGround = false;
    s.velocity = { 240.0f, 0.0f, 80.0f };
    s.heightAboveGround = 48.0f;
    s.rightWallDist = 20.0f;
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::WallStrafe && mc.side > 0.0f);
  }
  // Bhop Drop & Weird Jump
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (4.0f);
    s.velocity = { 220.0f, 0.0f, 0.0f };
    s.distToLedgeAhead = 24.0f;
    s.dropHeightAhead = 90.0f;
    s.gapWidthAhead = 0.0f;
    auto mc1 = ctrl.update (s);
    CHECK (mc1.activeTechnique == MoveTechnique::BhopDrop && mc1.clearJump);
    s.now = 4.35f;
    s.onGround = false;
    s.velocity = { 230.0f, 0.0f, -240.0f };
    s.heightAboveGround = 10.0f;
    auto mc2 = ctrl.update (s);
    CHECK (mc2.activeTechnique == MoveTechnique::BhopDrop && mc2.pressJump);

    ProMovementController ctrl2;
    MovementSensor sw = baseSensor (4.0f);
    sw.velocity = { 220.0f, 0.0f, 0.0f };
    sw.distToLedgeAhead = 24.0f;
    sw.dropHeightAhead = 90.0f;
    sw.gapWidthAhead = 95.0f;
    auto mw1 = ctrl2.update (sw);
    CHECK (mw1.activeTechnique == MoveTechnique::WeirdJump && mw1.clearJump);
    sw.now = 4.35f;
    sw.onGround = false;
    sw.velocity = { 230.0f, 0.0f, -240.0f };
    sw.heightAboveGround = 10.0f;
    auto mw2 = ctrl2.update (sw);
    CHECK (mw2.activeTechnique == MoveTechnique::WeirdJump && mw2.pressJump);
  }
  std::printf ("[PASS] Suite 3 Advanced Mechanics (DuckJump, DuckTap, DoubleDuck, WallStrafe, BhopDrop, WeirdJump)\n");
}

// ---------------------------------------------------------------------------
// Suite 4: Ladder Strafing & Ladder Jump
// ---------------------------------------------------------------------------
void testLadderMechanics () {
  ProMovementController ctrl;
  MovementSensor s = baseSensor (6.0f);
  s.onLadder = true;
  s.onGround = false;
  s.ladderNormal = { -1.0f, 0.0f, 0.0f };
  s.ladderTopDist = 140.0f;
  s.urgency = 0.75f;
  const auto mc1 = ctrl.update (s);
  CHECK (mc1.activeTechnique == MoveTechnique::LadderStrafe);
  CHECK (mc1.forward > 200.0f && std::fabs (mc1.side) > 200.0f);
  CHECK (mc1.applyYawDelta && mc1.applyPitchDelta);

  s.now = 6.5f;
  s.ladderTopDist = 20.0f;
  const auto mc2 = ctrl.update (s);
  CHECK (mc2.activeTechnique == MoveTechnique::LadderJump && mc2.pressJump && mc2.pressDuck);
  std::printf ("[PASS] Suite 4 Ladder Mastery (LadderStrafe + LadderJump)\n");
}

// ---------------------------------------------------------------------------
// Suite 5: All Tactical Combat Techniques & Weapon Duel Jump Safety
// ---------------------------------------------------------------------------
void testTacticalCombatAndSafety () {
  // Counter-Strafing + AWP/AK-47/M4A1 duel jump ban
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (8.0f);
    s.enemyVisible = true;
    s.wantsToFire = true;
    s.weaponClass = WeaponMoveClass::Rifle;
    s.forbidDuelJump = true;
    s.viewYaw = 0.0f;
    s.velocity = { 0.0f, -210.0f, 0.0f }; // Moving right (+side) at 210 u/s
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::CounterStrafe);
    CHECK (mc.side < -200.0f); // Opposite-key brake!
    CHECK (mc.holdFireForAccuracy);
    CHECK (!mc.pressJump && mc.clearJump);
  }

  // Exercise all corner peek types via varied tactical contexts
  std::set<MoveTechnique> observedPeeks;
  for (int trial = 0; trial < 48; ++trial) {
    ProMovementController ctrl;
    ctrl.reset (static_cast<uint32_t> (100 + trial * 17));
    MovementSensor s = baseSensor (10.0f);
    s.nearCorner = true;
    s.cornerCoverSide = (trial % 2 == 0) ? -1 : 1;
    s.distToCover = 42.0f;
    s.enemySuspectedNear = true;
    s.enemyDist = 480.0f + static_cast<float> ((trial % 5) * 120);
    s.enemySniperSuspected = (trial % 4 == 0);
    s.enemyRecentlyMissedOrReload = (trial % 6 == 1);
    s.enemyFlashedOrVuln = (trial % 6 == 2);
    s.caution = (trial % 5 == 3) ? 0.80f : 0.40f;
    s.aggression = (trial % 5 == 4) ? 0.85f : 0.45f;
    s.weaponClass = (trial % 3 == 0) ? WeaponMoveClass::Rifle : WeaponMoveClass::Pistol;

    // Run full peek lifecycle including Re-Peek
    for (int step = 0; step < 160; ++step) {
      s.now = 10.0f + static_cast<float> (step) * 0.01f;
      const auto mc = ctrl.update (s);
      if (techniqueCategory (mc.activeTechnique) == MoveCategory::TacticalCombat) {
        observedPeeks.insert (mc.activeTechnique);
      }
    }
  }
  CHECK (observedPeeks.count (MoveTechnique::ShoulderPeek) > 0);
  CHECK (observedPeeks.count (MoveTechnique::JigglePeek) > 0);
  CHECK (observedPeeks.count (MoveTechnique::WideSwing) > 0);
  CHECK (observedPeeks.count (MoveTechnique::TightAnglePeek) > 0);
  CHECK (observedPeeks.count (MoveTechnique::JumpPeek) > 0);
  CHECK (observedPeeks.count (MoveTechnique::CrouchPeek) > 0);
  CHECK (observedPeeks.count (MoveTechnique::StrafePeek) > 0);
  CHECK (observedPeeks.count (MoveTechnique::CounterPeek) > 0);
  CHECK (observedPeeks.count (MoveTechnique::RePeek) > 0);

  // Silent Walk & Silent Drop
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (12.0f);
    s.stealthIntent = 0.85f;
    s.urgency = 0.30f;
    const auto mcWalk = ctrl.update (s);
    CHECK (mcWalk.activeTechnique == MoveTechnique::SilentWalk);
    CHECK (std::fabs (mcWalk.forward) <= s.maxSpeed * 0.51f);

    s.now = 12.1f;
    s.distToLedgeAhead = 25.0f;
    s.dropHeightAhead = 110.0f;
    const auto mcDrop = ctrl.update (s);
    CHECK (mcDrop.activeTechnique == MoveTechnique::SilentDrop && mcDrop.pressDuck);
  }
  std::printf ("[PASS] Suite 5 Tactical Combat (CounterStrafe + all 9 Peek types + SilentWalk + SilentDrop + DuelJumpBan)\n");
}

// ---------------------------------------------------------------------------
// Suite 6: Advanced KZ / HNS Techniques
// ---------------------------------------------------------------------------
void testKzHnsTechniques () {
  // Edge Bug
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (15.0f);
    s.onGround = false;
    s.velocity = { 120.0f, 0.0f, -540.0f };
    s.heightAboveGround = 42.0f;
    s.hasEdgeBugLip = true;
    s.edgeBugTarget = { 30.0f, 25.0f, -40.0f };
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::EdgeBug && mc.clearDuck && mc.clearJump);
    CHECK (ctrl.stats ().edgeBugTriggers == 1u);
  }
  // Jump Bug (duck in late fall -> uncrouch + jump right before impact)
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (16.0f);
    s.onGround = false;
    s.velocity = { 80.0f, 0.0f, -610.0f };
    s.heightAboveGround = 48.0f;
    const auto mcPrep = ctrl.update (s);
    CHECK (mcPrep.activeTechnique == MoveTechnique::JumpBug && mcPrep.pressDuck);

    s.now = 16.06f;
    s.heightAboveGround = 10.0f;
    const auto mcTrig = ctrl.update (s);
    CHECK (mcTrig.activeTechnique == MoveTechnique::JumpBug && mcTrig.clearDuck && mcTrig.pressJump);
    CHECK (ctrl.stats ().jumpBugTriggers == 1u);
  }
  // Air Control & Precision Landing
  {
    ProMovementController ctrl;
    MovementSensor s = baseSensor (17.0f);
    s.onGround = false;
    s.velocity = { 240.0f, 0.0f, 40.0f };
    s.viewYaw = 0.0f;
    s.wishYaw = 65.0f; // Carve 65 deg mid-air
    s.heightAboveGround = 52.0f;
    const auto mcAir = ctrl.update (s);
    CHECK (mcAir.activeTechnique == MoveTechnique::AirControl && mcAir.applyYawDelta);

    s.now = 17.3f;
    s.velocity = { 210.0f, 0.0f, -120.0f };
    s.heightAboveGround = 20.0f;
    s.narrowSpace = true;
    const auto mcLand = ctrl.update (s);
    CHECK (mcLand.activeTechnique == MoveTechnique::PrecisionLanding && mcLand.pressDuck);
  }
  std::printf ("[PASS] Suite 6 Advanced KZ/HNS (EdgeBug, JumpBug, AirControl, PrecisionLanding)\n");
}

// ---------------------------------------------------------------------------
// Suite 7: Anti-Spam, Normal Movement Discipline & Fleet Manager
// ---------------------------------------------------------------------------
void testHumanDisciplineAndFleet () {
  ProMovementManager mgr;
  mgr.resetAll ();

  // Calm open ground run: must NOT spam jumps or random crouches
  int jumpCount = 0;
  int duckCount = 0;
  for (int i = 0; i < 200; ++i) {
    MovementSensor s = baseSensor (20.0f + static_cast<float> (i) * 0.01f);
    s.velocity = { 250.0f, 0.0f, 0.0f };
    s.urgency = 0.35f; // Normal pace
    const auto mc = mgr.update (0, s);
    if (mc.pressJump) ++jumpCount;
    if (mc.pressDuck) ++duckCount;
    CHECK (mc.activeTechnique == MoveTechnique::NormalRun);
  }
  CHECK (jumpCount == 0 && duckCount == 0);

  const auto agg = mgr.aggregateStats ();
  CHECK (agg.totalTicks == 200u);
  std::printf ("[PASS] Suite 7 Human Discipline & Anti-Spam: calmJumps=%d calmDucks=%d ticks=%u\n",
    jumpCount, duckCount, agg.totalTicks);
}

// ---------------------------------------------------------------------------
// Suite 8: Apex Kinetic — BhopChain, Speedcap SGS, Stair SGS & Pro AWPer Loop
// ---------------------------------------------------------------------------
void testApexKineticAndProAwper () {
  // 8A. Continuous BhopChain + mid-air clearJump + GoldSrc 1.18x speedcap SGS guard
  {
    ProMovementController ctrl;
    ctrl.reset (88u);
    MovementSensor s = baseSensor (30.0f);
    s.velocity = { 245.0f, 0.0f, 0.0f };
    s.hasSniperInInventory = true;
    s.bhopChainAllowed = true;
    s.urgency = 0.75f;
    const auto hop1 = ctrl.update (s);
    CHECK (hop1.activeTechnique == MoveTechnique::BhopChain && hop1.pressJump && hop1.requestKnifeForBhop);

    // Mid-air: must release jump (clearJump) and air-strafe with W=0
    s.now = 30.15f;
    s.onGround = false;
    s.velocity = { 275.0f, 0.0f, 120.0f };
    s.heightAboveGround = 42.0f;
    const auto mid = ctrl.update (s);
    CHECK (mid.activeTechnique == MoveTechnique::BhopChain && mid.clearJump && std::fabs (mid.forward) < 1e-3f);

    // Mid-air approaching contested corner with Knife -> must signal Mid-Air AWP Pre-Draw!
    s.now = 30.42f;
    s.weaponClass = WeaponMoveClass::Knife;
    s.approachingCombatCorner = true;
    s.velocity = { 290.0f, 0.0f, -80.0f };
    s.heightAboveGround = 24.0f;
    const auto predraw = ctrl.update (s);
    CHECK (predraw.requestPrimaryPreDraw);

    // Touchdown above GoldSrc 1.18x speedcap (~302 u/s) -> must transition to GroundStrafeSGS instead of bhop cap penalty!
    s.now = 30.55f;
    s.onGround = true;
    s.approachingCombatCorner = false;
    s.velocity = { 302.0f, 0.0f, 0.0f };
    s.heightAboveGround = 0.0f;
    const auto capGuard = ctrl.update (s);
    CHECK (capGuard.activeTechnique == MoveTechnique::GroundStrafeSGS && capGuard.pressDuck && capGuard.clearJump);
  }

  // 8B. Fast Stair Climb SGS (Inferno Boiler stairs style)
  {
    ProMovementController ctrl;
    ctrl.reset (91u);
    MovementSensor s = baseSensor (35.0f);
    s.velocity = { 185.0f, 0.0f, 0.0f };
    s.onStairs = true;
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::GroundStrafeSGS && mc.pressDuck && mc.forward > 200.0f);
  }

  // 8C. Post-Shot AWP Bhop Escape + Counter-Strafe Fast-Scope
  {
    ProMovementController ctrl;
    ctrl.reset (99u);
    MovementSensor s = baseSensor (40.0f);
    s.weaponClass = WeaponMoveClass::Sniper;
    s.enemyVisible = true;
    s.wantsToFire = true;
    s.forbidDuelJump = true;
    s.velocity = { 0.0f, -190.0f, 0.0f };
    const auto brake = ctrl.update (s);
    CHECK (brake.activeTechnique == MoveTechnique::CounterStrafe && brake.requestFastScope && brake.holdFireForAccuracy);

    // Immediately after AWP shot -> PostShotBhopEscape requests Knife + explosive escape
    s.now = 40.12f;
    s.enemyVisible = false;
    s.forbidDuelJump = false;
    s.weaponClass = WeaponMoveClass::Knife;
    s.justFiredSniper = true;
    s.velocity = { 50.0f, 0.0f, 0.0f };
    const auto esc = ctrl.update (s);
    CHECK (esc.activeTechnique == MoveTechnique::PostShotBhopEscape && esc.requestKnifeForBhop && esc.pressJump);
    CHECK (ctrl.stats ().postShotEscapes == 1u);
  }

  std::printf ("[PASS] Suite 8 Apex Kinetic (BhopChain, Speedcap SGS Guard, Mid-Air AWP Pre-Draw, Stair SGS, PostShotBhopEscape)\n");
}


// ---------------------------------------------------------------------------
// 9. Kingz0r AWP Mastery (v5.7.0)
// ---------------------------------------------------------------------------
void testKingz0rAwpMastery () {
  // 9A. Close-Range AWP Counter-Strafe Micro-Crouch Stop (<= 420u, spd <= 65u)
  {
    ProMovementController ctrl;
    ctrl.reset (105u);
    MovementSensor s = baseSensor (50.0f);
    s.weaponClass = WeaponMoveClass::Sniper;
    s.enemyVisible = true;
    s.enemyDist = 310.0f;
    s.wantsToFire = true;
    s.forbidDuelJump = true;
    s.velocity = { 0.0f, -55.0f, 0.0f };
    const auto mc = ctrl.update (s);
    CHECK (mc.activeTechnique == MoveTechnique::CounterStrafe && mc.requestFastScope && mc.pressDuck);
  }

  // 9B. Post-Shot Cover Tuck -> Bolt-Cycle Re-Peek (+0.95s)
  {
    ProMovementController ctrl;
    ctrl.reset (112u);
    MovementSensor s = baseSensor (60.0f);
    s.weaponClass = WeaponMoveClass::Sniper;
    s.enemyVisible = true;
    s.enemySuspectedNear = true;
    s.enemyDist = 650.0f;
    s.cornerCoverSide = 1;
    s.justFiredSniper = true;
    s.velocity = { 0.0f, 30.0f, 0.0f };
    const auto tuck = ctrl.update (s);
    CHECK (tuck.activeTechnique == MoveTechnique::PostShotBhopEscape);

    // Advance past bolt-cycle (+1.00s) -> should trigger RePeek
    s.now = 61.00f;
    s.justFiredSniper = false;
    s.enemyVisible = false;
    s.enemySuspectedNear = true;
    s.velocity = { 0.0f, 0.0f, 0.0f };
    const auto repeek = ctrl.update (s);
    CHECK (repeek.activeTechnique == MoveTechnique::RePeek);
  }

  std::printf ("[PASS] Suite 9 Kingz0r AWP Mastery (Close Micro-Crouch Fast-Scope, Bolt-Cycle Cover Re-Peek)\n");
}

} // namespace

int main () {
  testAirStrafePhysics ();
  testPreStrafeEdgeLongJump ();
  testAdvancedMechanicsSuite ();
  testLadderMechanics ();
  testTacticalCombatAndSafety ();
  testKzHnsTechniques ();
  testHumanDisciplineAndFleet ();
  testApexKineticAndProAwper ();
  testKingz0rAwpMastery ();
  std::printf ("ALL AIBO 5.7 KINGZ0R AWP + APEX KINETIC TESTS PASSED!\n");
  return 0;
}
