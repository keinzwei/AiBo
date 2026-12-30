#include "copycat_sima.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#define CHECK(cond) do { \
  if (!(cond)) { \
    std::fprintf (stderr, "FAIL line %d: %s\n", __LINE__, #cond); \
    std::exit (1); \
  } \
} while (0)

int main () {
  using namespace rbcc::sima;

  // 1. TeamChatReasoner (English + Indonesian natural-language tactical directives)
  {
    TeamChatReasoner reasoner;
    std::string reply;
    CHECK (reasoner.interpret (10.0f, "rush b fast with flash", reply));
    CHECK (!reply.empty ());
    const auto &d1 = reasoner.current (12.0f);
    CHECK (d1.active (12.0f) && d1.goal == DirectiveGoal::AttackB && d1.aggressionBias > 0.8f && d1.requestFlash);

    CHECK (reasoner.interpret (20.0f, "pelan jangan berisik ke A", reply));
    const auto &d2 = reasoner.current (22.0f);
    CHECK (d2.active (22.0f) && d2.goal == DirectiveGoal::AttackA && d2.stealthBias >= 0.85f);

    CHECK (reasoner.interpret (30.0f, "tahan jangan peek dulu", reply));
    const auto &d3 = reasoner.current (32.0f);
    CHECK (d3.active (32.0f) && d3.goal == DirectiveGoal::HoldAngle && d3.holdPosition);

    // Expiration check
    CHECK (!reasoner.current (65.0f).active (65.0f));
    std::printf ("[PASS] SIMA-2 Pillar 1: TeamChatReasoner (EN/ID Intent + Tempo + Utility + Expiry)\n");
  }

  // 2. RoundSelfImprover (Closed-loop learning from deaths, damage, kills & round decay)
  {
    RoundSelfImprover imp;
    const Vec3 midSpot { 512.0f, 1024.0f, 0.0f };
    const Vec3 awpThreat { 512.0f, 1600.0f, 0.0f }; // +90 deg yaw (north)
    imp.observeDeath (midSpot, awpThreat, true);
    imp.observeDeath (midSpot, awpThreat, true);

    const auto adv = imp.query (midSpot);
    CHECK (adv.danger >= 0.80f && adv.cautionPieSlice && adv.hasThreatYaw);
    CHECK (std::fabs (adv.threatYaw - 90.0f) < 5.0f);
    CHECK (adv.suggestedStealth >= 0.60f);

    // Next round decay keeps memory alive but adaptive
    imp.onNewRound ();
    const auto advNext = imp.query (midSpot);
    CHECK (advNext.danger < adv.danger && advNext.danger >= 0.65f);

    // Kill mastery lowers danger and boosts mastery
    const Vec3 goodAngle { -256.0f, 256.0f, 0.0f };
    imp.observeKill (goodAngle);
    imp.observeKill (goodAngle);
    const auto goodAdv = imp.query (goodAngle);
    CHECK (goodAdv.mastery >= 0.65f && !goodAdv.cautionPieSlice);
    std::printf ("[PASS] SIMA-2 Pillar 2: RoundSelfImprover (Spatial Risk + Threat Yaw + Round Decay + Mastery)\n");
  }

  // 3. FluidLocomotionEngine (Spline corner-cutting + 3D Obstacle Avoidance + Caution Pie-Slicing)
  {
    FluidLocomotionEngine fluid;
    FluidSensor s {};
    s.dt = 0.01f;
    s.now = 10.0f;
    s.pos = { 0.0f, 0.0f, 0.0f };
    s.currentTarget = { 100.0f, 0.0f, 0.0f };
    s.nextTarget = { 100.0f, 300.0f, 0.0f }; // 90 deg left corner ahead
    s.hasNextTarget = true;
    s.viewYaw = 0.0f;
    s.maxSpeed = 250.0f;
    s.onGround = true;

    // 3A. Spline corner-cutting smoothly pulls look-ahead yaw toward +Y (> 0 deg) before reaching waypoint
    FluidCommand cmd {};
    for (int i = 0; i < 15; ++i) {
      s.now += s.dt;
      cmd = fluid.update (s);
      s.viewYaw = cmd.desiredYaw;
    }
    CHECK (cmd.active && cmd.applyLook && cmd.desiredYaw > 12.0f && cmd.desiredYaw < 75.0f);

    // 3B. Left wall feeler blocked -> tangential wall-slide shifts lateral movement right (positive side)
    fluid.reset ();
    FluidSensor wall = s;
    wall.hasNextTarget = false;
    wall.viewYaw = 0.0f;
    wall.feelerLeft20 = 0.15f;
    wall.feelerLeft45 = 0.20f;
    wall.feelerRight20 = 1.0f;
    wall.feelerRight45 = 1.0f;
    FluidCommand wcmd {};
    for (int i = 0; i < 12; ++i) {
      wcmd = fluid.update (wall);
      wall.viewYaw = wcmd.desiredYaw;
    }
    CHECK (wcmd.active && wcmd.side > 25.0f);

    // 3C. Self-improvement caution zone -> stealth walk + pre-aim toward threatYaw
    fluid.reset ();
    FluidSensor caut = s;
    caut.hasNextTarget = false;
    caut.viewYaw = 0.0f;
    caut.advice.cautionPieSlice = true;
    caut.advice.hasThreatYaw = true;
    caut.advice.threatYaw = 60.0f;
    caut.advice.suggestedStealth = 0.80f;
    FluidCommand ccmd {};
    for (int i = 0; i < 20; ++i) {
      ccmd = fluid.update (caut);
      caut.viewYaw = ccmd.desiredYaw;
    }
    CHECK (ccmd.active && ccmd.walkStealth && ccmd.desiredYaw > 25.0f && std::hypot (ccmd.forward, ccmd.side) <= 135.0f);
    std::printf ("[PASS] SIMA-2 Pillar 3: FluidLocomotionEngine (Spline Corner-Cut, 3D Wall-Slide, Caution Pie-Slice)\n");
  }

  std::printf ("ALL AIBO 6.0 SIMA-2 EMBODIED FLUIDITY TESTS PASSED!\n");
  return 0;
}
