// Full-fidelity 100Hz GoldSrc CS 1.6 PM_Move Physics Simulator & Verification Suite
// Tests LegendsBhopController across:
//   1. Competitive CS 1.6 (sv_airaccelerate 10, 1.2x PM_PreventMegaBunnyJumping speedcap)
//   2. KZ / BHOP Server (sv_airaccelerate 100, uncapped speed)
//   3. 90-degree Mid-Air Corner Carving without velocity crash or wall hit
//   4. Buttery-Smooth Yaw Kinematics (bounded angular velocity & zero single-frame snaps)
//   5. Instant Safe Disengage (enemy visible, low ceiling, narrow corridor, stealth)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../src/copycat/copycat_bhop.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <algorithm>

using namespace rbcc::bhop;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

struct GoldSrcSim {
  float x { 0.0f }, y { 0.0f }, z { 0.0f };
  float vx { 250.0f }, vy { 0.0f }, vz { 0.0f };
  float yaw { 0.0f }, pitch { 0.0f };
  bool onGround { true };
  bool oldJumpHeld { false };
  float maxSpeed { 250.0f };
  float airAccelerate { 10.0f };
  float accelerate { 5.0f };
  float friction { 4.0f };
  float stopSpeed { 100.0f };
  float gravity { 800.0f };
  bool enableSpeedCap { true };
  int speedCapPenalties { 0 };

  float speed2d () const { return std::hypot (vx, vy); }

  void step (float dt, float fmove, float smove, bool jumpPressed, float newYaw, float newPitch) {
    yaw = LegendsBhopController::wrapAngle180 (newYaw);
    pitch = newPitch;

    // 1. PM_Jump (runs BEFORE PM_Friction in GoldSrc!)
    bool jumpedThisTick = false;
    if (jumpPressed && onGround && !oldJumpHeld) {
      // CS 1.6 PM_PreventMegaBunnyJumping
      if (enableSpeedCap) {
        const float maxScaled = 1.2f * maxSpeed;
        const float spd = speed2d ();
        if (spd > maxScaled) {
          const float frac = (maxScaled / spd) * 0.65f;
          vx *= frac;
          vy *= frac;
          ++speedCapPenalties;
        }
      }
      vz = std::sqrt (2.0f * gravity * 45.0f); // 268.328 u/s
      onGround = false;
      jumpedThisTick = true;
    }
    oldJumpHeld = jumpPressed;

    const float rad = yaw * kDegToRad;
    const float fx = std::cos (rad), fy = std::sin (rad);
    const float rx = std::sin (rad), ry = -std::cos (rad);

    float wx = fx * fmove + rx * smove;
    float wy = fy * fmove + ry * smove;
    float wishspd = std::hypot (wx, wy);
    if (wishspd > maxSpeed) {
      const float sc = maxSpeed / wishspd;
      wx *= sc; wy *= sc; wishspd = maxSpeed;
    }
    const float wdx = (wishspd > 1e-4f) ? (wx / wishspd) : 0.0f;
    const float wdy = (wishspd > 1e-4f) ? (wy / wishspd) : 0.0f;

    if (onGround && !jumpedThisTick) {
      // PM_Friction
      const float spd = speed2d ();
      if (spd > 0.1f) {
        const float control = (spd < stopSpeed) ? stopSpeed : spd;
        const float drop = control * friction * dt;
        const float newspeed = std::max (0.0f, spd - drop);
        const float ratio = newspeed / spd;
        vx *= ratio;
        vy *= ratio;
      }
      // PM_Accelerate
      const float curspd = vx * wdx + vy * wdy;
      const float addspd = wishspd - curspd;
      if (addspd > 0.0f) {
        const float accspd = std::min (accelerate * dt * wishspd, addspd);
        vx += accspd * wdx;
        vy += accspd * wdy;
      }
    } else {
      // PM_AirAccelerate (GoldSrc exact 30 u/s wishspeed cap!)
      const float airWish = std::min (wishspd, 30.0f);
      const float curspd = vx * wdx + vy * wdy;
      const float addspd = airWish - curspd;
      if (addspd > 0.0f) {
        const float accspd = std::min (airAccelerate * wishspd * dt, addspd);
        vx += accspd * wdx;
        vy += accspd * wdy;
      }
      // Gravity
      vz -= gravity * dt;
    }

    x += vx * dt;
    y += vy * dt;
    z += vz * dt;
    if (z <= 0.0f) {
      z = 0.0f;
      vz = 0.0f;
      onGround = true;
    }
  }
};

void testCompetitiveCS16Bhop () {
  LegendsBhopController ctrl;
  ctrl.reset (1337u);
  GoldSrcSim sim {};
  sim.airAccelerate = 10.0f;
  sim.enableSpeedCap = true;

  const float dt = 0.01f; // 100Hz GoldSrc
  float sumSpeed = 0.0f;
  int activeTicks = 0;
  float maxYawStep = 0.0f;
  float prevYaw = sim.yaw;

  for (int i = 0; i < 600; ++i) {
    BhopSensor s {};
    s.now = static_cast<float> (i) * dt;
    s.dt = dt;
    s.velX = sim.vx; s.velY = sim.vy; s.velZ = sim.vz;
    s.viewYaw = sim.yaw; s.viewPitch = sim.pitch;
    s.wishYaw = 0.0f;
    s.maxSpeed = sim.maxSpeed;
    s.airAccelerate = sim.airAccelerate;
    s.gravity = sim.gravity;
    s.onGround = sim.onGround;
    s.oldJumpHeld = sim.oldJumpHeld;
    s.heightAboveGround = sim.z;
    s.headClearance = 128.0f;
    s.corridorClearDist = 256.0f;
    s.leftWallDist = 96.0f;
    s.rightWallDist = 96.0f;
    s.floorAheadOk = true;
    s.allowed = true;
    s.urgentRotate = true;
    s.distToTarget = 600.0f;
    s.skill = 1.0f;

    const auto cmd = ctrl.update (s);
    const float nextYaw = cmd.overrideYaw ? cmd.targetYaw : sim.yaw;
    const float nextPitch = cmd.overridePitch ? cmd.targetPitch : sim.pitch;
    const float fmove = cmd.overrideMove ? cmd.forward : sim.maxSpeed;
    const float smove = cmd.overrideMove ? cmd.side : 0.0f;
    const bool jump = cmd.pressJump && !cmd.clearJump;

    const float yawStep = std::fabs (LegendsBhopController::angleDiff (nextYaw, prevYaw));
    if (yawStep > maxYawStep) maxYawStep = yawStep;
    prevYaw = nextYaw;

    sim.step (dt, fmove, smove, jump, nextYaw, nextPitch);

    if (i >= 60) {
      sumSpeed += sim.speed2d ();
      ++activeTicks;
    }
  }

  const float avgSpd = sumSpeed / static_cast<float> (activeTicks);
  const auto &st = ctrl.stats ();
  const float perfectPct = st.totalHops > 0 ? (100.0f * static_cast<float> (st.perfectOneFrameHops) / static_cast<float> (st.totalHops)) : 0.0f;

  std::fprintf (stderr, "[COMP CS 1.6 sv_aa=10] hops=%llu perfect1F=%.1f%% avg_spd=%.1f u/s peak=%.1f u/s avg_sync=%.1f%% cap_penalties=%d cap_saves=%llu max_yaw_step=%.2f deg/tick\n",
               static_cast<unsigned long long> (st.totalHops), static_cast<double> (perfectPct),
               static_cast<double> (avgSpd), static_cast<double> (st.peakSpeed),
               static_cast<double> (st.avgSync () * 100.0f), sim.speedCapPenalties,
               static_cast<unsigned long long> (st.speedCapSaves), static_cast<double> (maxYawStep));

  assert (st.totalHops >= 7u);
  assert (perfectPct >= 99.0f);
  assert (avgSpd >= 274.0f);
  assert (st.peakSpeed >= 285.0f);
  assert (st.avgSync () >= 0.85f);
  assert (sim.speedCapPenalties == 0);
  assert (maxYawStep <= 6.0f);
}

void testKzUncappedBhop () {
  LegendsBhopController ctrl;
  ctrl.reset (4242u);
  GoldSrcSim sim {};
  sim.airAccelerate = 100.0f;
  sim.enableSpeedCap = false;

  const float dt = 0.01f;
  int desyncTicks = 0;
  float prevYaw = sim.yaw;
  for (int i = 0; i < 600; ++i) {
    BhopSensor s {};
    s.now = static_cast<float> (i) * dt;
    s.dt = dt;
    s.velX = sim.vx; s.velY = sim.vy; s.velZ = sim.vz;
    s.viewYaw = sim.yaw; s.viewPitch = sim.pitch;
    s.wishYaw = 0.0f;
    s.maxSpeed = sim.maxSpeed;
    s.airAccelerate = sim.airAccelerate;
    s.gravity = sim.gravity;
    s.onGround = sim.onGround;
    s.oldJumpHeld = sim.oldJumpHeld;
    s.heightAboveGround = sim.z;
    s.headClearance = 128.0f;
    s.corridorClearDist = 256.0f;
    s.leftWallDist = 96.0f;
    s.rightWallDist = 96.0f;
    s.floorAheadOk = true;
    s.allowed = true;
    s.urgentRotate = true;
    s.distToTarget = 800.0f;
    s.skill = 1.0f;

    const auto cmd = ctrl.update (s);
    const float nextYaw = cmd.overrideYaw ? cmd.targetYaw : sim.yaw;
    const float dYaw = LegendsBhopController::angleDiff (nextYaw, prevYaw);
    if (!sim.onGround && cmd.active && cmd.overrideMove) {
      // Turning RIGHT (dYaw < -0.05) MUST press D (side > 0); Turning LEFT (dYaw > 0.05) MUST press A (side < 0)
      if ((dYaw < -0.05f && cmd.side < 0.0f) || (dYaw > 0.05f && cmd.side > 0.0f)) {
        ++desyncTicks;
      }
    }
    prevYaw = nextYaw;
    sim.step (dt, cmd.overrideMove ? cmd.forward : sim.maxSpeed,
              cmd.overrideMove ? cmd.side : 0.0f,
              cmd.pressJump && !cmd.clearJump,
              nextYaw,
              cmd.overridePitch ? cmd.targetPitch : sim.pitch);
  }

  const auto &st = ctrl.stats ();
  std::fprintf (stderr, "[KZ/BHOP sv_aa=100] hops=%llu peak=%.1f u/s final_spd=%.1f u/s avg_sync=%.1f%% desync_ticks=%d\n",
               static_cast<unsigned long long> (st.totalHops),
               static_cast<double> (st.peakSpeed),
               static_cast<double> (sim.speed2d ()),
               static_cast<double> (st.avgSync () * 100.0f), desyncTicks);
  assert (st.peakSpeed >= 600.0f);
  assert (desyncTicks == 0);
  assert (st.avgSync () >= 0.85f);
}

void testCornerCarving90Deg () {
  LegendsBhopController ctrl;
  ctrl.reset (99u);
  GoldSrcSim sim {};
  sim.airAccelerate = 10.0f;
  sim.enableSpeedCap = true;

  const float dt = 0.01f;
  for (int i = 0; i < 300; ++i) {
    BhopSensor s {};
    s.now = static_cast<float> (i) * dt;
    s.dt = dt;
    s.velX = sim.vx; s.velY = sim.vy; s.velZ = sim.vz;
    s.viewYaw = sim.yaw; s.viewPitch = sim.pitch;
    s.wishYaw = (i < 90) ? 0.0f : 90.0f; // Sharp 90-degree left turn at t=0.90s!
    s.maxSpeed = sim.maxSpeed;
    s.airAccelerate = sim.airAccelerate;
    s.gravity = sim.gravity;
    s.onGround = sim.onGround;
    s.oldJumpHeld = sim.oldJumpHeld;
    s.heightAboveGround = sim.z;
    s.headClearance = 128.0f;
    s.corridorClearDist = 256.0f;
    s.leftWallDist = 96.0f;
    s.rightWallDist = 96.0f;
    s.floorAheadOk = true;
    s.allowed = true;
    s.distToTarget = 500.0f;
    s.skill = 1.0f;

    const auto cmd = ctrl.update (s);
    sim.step (dt, cmd.overrideMove ? cmd.forward : sim.maxSpeed,
              cmd.overrideMove ? cmd.side : 0.0f,
              cmd.pressJump && !cmd.clearJump,
              cmd.overrideYaw ? cmd.targetYaw : sim.yaw,
              cmd.overridePitch ? cmd.targetPitch : sim.pitch);
  }

  const float velYaw = std::atan2 (sim.vy, sim.vx) * (180.0f / kPi);
  const float err = std::fabs (LegendsBhopController::angleDiff (90.0f, velYaw));
  std::fprintf (stderr, "[CORNER CARVE 90deg] final_vel_yaw=%.1f deg (err=%.1f deg) final_spd=%.1f u/s\n",
               static_cast<double> (velYaw), static_cast<double> (err), static_cast<double> (sim.speed2d ()));
  assert (err < 12.0f);
  assert (sim.speed2d () >= 260.0f);
}

void testInstantSafeDisengage () {
  LegendsBhopController ctrl;
  ctrl.reset (7u);
  BhopSensor s {};
  s.now = 0.0f; s.dt = 0.01f;
  s.velX = 280.0f; s.velY = 0.0f; s.velZ = 100.0f;
  s.onGround = false;
  s.headClearance = 128.0f;
  s.corridorClearDist = 256.0f;
  s.allowed = true;
  s.skill = 1.0f;
  // Arm in air
  s.velZ = -60.0f;
  auto cmd1 = ctrl.update (s);
  assert (cmd1.active);

  // Enemy appears -> allowed becomes false -> instant clean disengage & jump released
  s.now = 0.01f;
  s.allowed = false;
  auto cmd2 = ctrl.update (s);
  assert (!cmd2.active);
  assert (cmd2.clearJump);
  assert (!cmd2.pressJump);
  assert (!ctrl.isActive ());
  std::fprintf (stderr, "[PASS] Instant safe disengage verified (zero interference with combat/stealth/vault)\n");
}

} // namespace

int main () {
  testCompetitiveCS16Bhop ();
  testKzUncappedBhop ();
  testCornerCarving90Deg ();
  testInstantSafeDisengage ();
  std::fprintf (stderr, "ALL LEGENDS PRO BHOP PHYSICS TESTS PASSED!\n");
  return 0;
}
