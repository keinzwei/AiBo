#pragma once
// AiBo 6.0.0 — Legends-Class Pro Bunny Hop (BHOP) Physics & Kinematics Engine
// Exact GoldSrc PM_AirAccelerate analytical air-strafing, 1-frame oldbuttons jump timing,
// ground pre-strafe launch (268-276 u/s), adaptive CS 1.6 1.2x speedcap control,
// obstacle-aware +/-28 deg hull lookahead steering + low-obstacle (<= 36u) auto-hop,
// multi-strafe cadence, mid-air corner carving, and critically-damped buttery-smooth yaw.
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdint>

namespace rbcc::bhop {

enum class BhopPhase : uint8_t {
  Inactive = 0,
  PreStrafe,      // Ground W+A / W+D pre-strafe boost right before initial jump
  AirStrafe,      // Exact PM_AirAccelerate analytical air-strafe + corner carving
  TouchdownHop,   // Exact 1-frame zero-friction ground hop
  SmoothExit      // Seamless momentum-preserving transition out of BHOP
};

// Per-tick GoldSrc physics & geometry snapshot fed from HumanMovement::Update.
struct BhopSensor {
  float now { 0.0f };
  float dt { 0.01f };

  // Kinematics (GoldSrc units: u, u/s, degrees)
  float velX { 0.0f };
  float velY { 0.0f };
  float velZ { 0.0f };
  float viewYaw { 0.0f };
  float viewPitch { 0.0f };
  float wishYaw { 0.0f };         // Desired navigation travel yaw (degrees)
  float maxSpeed { 250.0f };      // pev->maxspeed (250 knife/pistol, 221 AK, 230 M4, 210 AWP)
  float airAccelerate { 10.0f };  // Live sv_airaccelerate (10 competitive, 100+ KZ/BHOP)
  float gravity { 800.0f };       // Live sv_gravity

  // Engine flags
  bool onGround { true };
  bool ducking { false };
  bool oldJumpHeld { false };     // (pev->oldbuttons & IN_JUMP) != 0

  // Geometry clearance probes (GoldSrc trace results)
  float heightAboveGround { 0.0f };  // Feet-to-ground distance when airborne
  float headClearance { 128.0f };    // Overhead clearance above standing hull
  float corridorClearDist { 256.0f };// Forward hull clearance along travel direction (0 deg)
  float leftWallDist { 96.0f };      // Lateral clearance to left wall
  float rightWallDist { 96.0f };     // Lateral clearance to right wall
  bool floorAheadOk { true };        // Walkable floor exists ahead (no accidental pit drop)

  // Enhancement #1: Obstacle-Aware BHOP Steering (+/-28 deg hull lookahead + <=36u low obstacle)
  float lookaheadLeftDist { 160.0f };  // Forward hull clearance at +28 deg (left)
  float lookaheadRightDist { 160.0f }; // Forward hull clearance at -28 deg (right)
  float lowObstacleHeight { 0.0f };    // Height of low obstacle directly ahead (18u..36u hoppable)
  bool lowObstacleClearAbove { true }; // True if hull above the <=36u obstacle is clear

  // Tactical eligibility & tuning
  bool allowed { false };            // Master safety gate (no enemy, no stealth, no vault, no stuck, no objective)
  bool urgentRotate { false };       // True during spawn rollout, CT retake, bomb escape, long rotate
  bool approachingCorner { false };  // True when closing on contested corner or sharp doorway
  float distToTarget { 512.0f };     // Horizontal distance to current steer target
  float skill { 1.0f };              // Base skill or organic self-learned skill (no hard cap)
  uint32_t botSeed { 1u };

  // v9.1 Individual BHOP Playstyle & Self-Learned Motor Parameters (0 = default neutral)
  uint8_t bhopStyle { 0u };          // 1=Minimalist, 2=SmoothWideArc, 3=RapidMultiStrafe, 4=TacticalBurstHop, 5=AcrobaticChain, 6=PhoonCurveCarve, 7=ParkourKnifeFlow
  float eagerness { 0.85f };         // Personal tendency to initiate BHOP [0.10 .. 1.0]
  float strafeCadenceScale { 1.0f }; // <1.0 rapid KZ switches, >1.0 wide smooth arcs
  float yawSweepScale { 1.0f };      // Personal wrist turn speed multiplier
  float preStrafeScale { 1.0f };     // Personal pre-strafe duration multiplier
  float leadBiasDeg { 0.0f };        // Self-learned air-strafe lead angle bias (deg)
  int preferredMaxChain { 0 };       // 0 = unlimited; >0 = personal chain length preference
  float knifeOutTendency { 0.80f };  // Personal tendency to pull knife during urgent rotates
};

// Output motor & camera command for HumanMovement::Update (Single-Authority).
struct BhopCommand {
  bool active { false };          // True when BHOP owns jump/air-strafe/yaw this tick
  bool overrideMove { false };    // True when forward/side should be taken directly from BHOP
  bool overrideYaw { false };     // True when yaw should be set to targetYaw this tick
  bool overridePitch { false };   // True when pitch should be relaxed to targetPitch

  float forward { 0.0f };
  float side { 0.0f };
  float targetYaw { 0.0f };       // Buttery-smooth final yaw for this tick (degrees)
  float targetPitch { 0.0f };     // Calm horizon pitch for this tick (degrees)

  bool pressJump { false };
  bool clearJump { false };
  bool pressDuck { false };
  bool clearDuck { false };
  bool wantKnife { false };       // Advisory: holding Knife gives 250 u/s maxspeed for BHOP

  // Enhancement #1 telemetry
  float steerYawBias { 0.0f };    // Applied obstacle-avoidance yaw offset (deg)
  bool obstacleAvoided { false }; // True when +/-28 deg lookahead actively steered around obstacle
  bool lowObstacleHop { false };  // True when auto-hopping/tucking a <=36u obstacle

  BhopPhase phase { BhopPhase::Inactive };
  float strafeSync { 0.0f };      // [0, 1] instantaneous PM_AirAccelerate sync efficiency
  bool justHoppedClean { false }; // True on touchdown hop tick for live brain reinforcement
  float hopSpeedGain { 0.0f };    // Speed delta since takeoff for live brain reinforcement
  int chainLength { 0 };          // Current consecutive hop chain length
};

struct BhopStats {
  uint64_t totalHops { 0u };
  uint64_t perfectOneFrameHops { 0u };
  uint64_t speedCapSaves { 0u };
  uint64_t airStrafeTicks { 0u };
  uint64_t obstacleSteers { 0u };
  uint64_t lowObstacleHops { 0u };
  double strafeSyncSum { 0.0 };
  float peakSpeed { 0.0f };
  int maxChain { 0 };

  float avgSync () const noexcept {
    return airStrafeTicks > 0u ? static_cast<float> (strafeSyncSum / static_cast<double> (airStrafeTicks)) : 0.0f;
  }
};

class LegendsBhopController {
public:
  static constexpr float kLookaheadAngleDeg = 28.0f;
  static constexpr float kMaxLowObstacleHeight = 36.0f;

  LegendsBhopController () { reset (1u); }

  void reset (uint32_t seed = 1u) noexcept;
  void onRoundStart () noexcept;

  // Main per-tick update. Guaranteed finite outputs, zero snaps, instant safe disengage.
  BhopCommand update (const BhopSensor &s) noexcept;

  bool isActive () const noexcept { return phase_ != BhopPhase::Inactive; }
  BhopPhase phase () const noexcept { return phase_; }
  int consecutiveHops () const noexcept { return consecutiveHops_; }
  const BhopStats &stats () const noexcept { return stats_; }

  // Analytical GoldSrc PM_AirAccelerate physics helpers (public for direct unit testing).
  static float wrapAngle180 (float deg) noexcept;
  static float angleDiff (float target, float current) noexcept;
  static float exactOptimalLeadDeg (float speed2d, float airAccel, float maxSpeed, float dt) noexcept;
  static float exactAirTurnRateDegPerSec (float speed2d, float airAccel, float maxSpeed, float dt) noexcept;

private:
  float nextRand01 () noexcept;
  float stepSmoothYaw (float currentYaw, float desiredYaw, float feedforwardVel, float maxVel, float maxAccel, float dt) noexcept;
  void disarm (float now, float cooldownSec) noexcept;

  uint32_t rng_ { 0x9E3779B9u };
  BhopPhase phase_ { BhopPhase::Inactive };

  bool prevOnGround_ { true };
  int groundTicks_ { 0 };
  int airTicks_ { 0 };
  int consecutiveHops_ { 0 };

  // Strafe state (+1 = Right / D, -1 = Left / A)
  int strafeDir_ { 1 };
  float strafeSwitchAt_ { 0.0f };
  int strafesInJump_ { 0 };

  // Pre-strafe launch state
  float preStrafeStart_ { -10.0f };
  float preStrafeDuration_ { 0.14f };

  // Continuous buttery-smooth yaw velocity (deg/s) for zero-snap kinematics
  float yawVel_ { 0.0f };
  float cooldownUntil_ { 0.0f };
  float lastHopAt_ { -10.0f };
  float lastTakeoffSpeed_ { 0.0f };

  BhopStats stats_ {};
};

} // namespace rbcc::bhop
