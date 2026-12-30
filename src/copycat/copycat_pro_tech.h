#pragma once
// AiBo 6.0.0 — Legends Pro Movement Tech Engine (v4)
// Implements:
//   #2 Jiggle / Shoulder Peek (bait enemy/AWP shots & gather info)
//   #3 Fast Ladder Climb (W+A / W+D diagonal 1.41x) & Top Exit Boost
//   #4 Wide-Swing / Ferrari Peek & Mid-Air Crossing Duck-Tuck
//   #5 Jumpbug (JB) & Silent Drop (zero fall damage, silent landing)
//   #6 LongJump (LJ) / CountJump (CJ) (structured wide-gap crossing)
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdint>

namespace rbcc::pro_tech {

enum class TechMode : uint8_t {
  None = 0,
  JigglePeek,
  FastLadder,
  LadderExitBoost,
  WideSwing,
  MidAirDuckTuck,
  Jumpbug,
  SilentDrop,
  LongJump,
  CountJump
};

struct ProTechSensor {
  float now { 0.0f };
  float dt { 0.01f };

  // Kinematics
  float velX { 0.0f };
  float velY { 0.0f };
  float velZ { 0.0f };
  float viewYaw { 0.0f };
  float viewPitch { 0.0f };
  float wishYaw { 0.0f };
  float maxSpeed { 250.0f };
  float airAccelerate { 10.0f };

  // State flags
  bool onGround { true };
  bool ducking { false };
  bool onLadder { false };
  bool oldJumpHeld { false };
  bool enemyVisible { false };
  bool enemySuspected { false };
  bool enemyHasAwp { false };
  bool crossingFireLine { false };

  // Geometry / environment probes
  float heightAboveGround { 0.0f }; // Feet-to-ground distance when airborne
  float dropHeight { 0.0f };        // Total estimated drop height (u)
  float gapWidthAhead { 0.0f };     // Wide gap width ahead (140..245u triggers LJ/CJ)
  bool gapLandingOk { false };      // Valid landing surface across gap
  float ladderNormalYaw { 0.0f };   // Outward normal yaw of ladder wall (deg)
  float ladderDistToTop { 999.0f }; // Vertical distance remaining to ladder top (u)
  bool ladderGoingUp { true };      // Climbing up vs down
  float cornerPeekDir { 1.0f };     // +1 = peek right, -1 = peek left
  float distToCorner { 999.0f };    // Horizontal distance to contested corner (u)
  bool nearCover { false };         // Standing adjacent to corner cover

  // Tuning
  float skill { 1.0f };
  uint32_t botSeed { 1u };

  // v9 Individual Peek Style & Self-Learned Jiggle/Wide-Swing Parameters (0 = default)
  uint8_t peekStyle { 0u };            // 1=MicroShoulder, 2=DoubleJiggle, 3=WideFerrari, 4=CrouchPeek, 5=Methodical
  float learnedJiggleOutDur { 0.0f };  // 0 = use adaptive default; >0 = bot's own learned timing
  float learnedJiggleBackDur { 0.0f };
  float learnedWideSwingDur { 0.0f };
  float jiggleEagerness { 0.70f };     // Replaces static skill>=0.60 hard wall
  float wideSwingEagerness { 0.70f };  // Replaces static skill>=0.65 hard wall
  float doubleJiggleChance { 0.0f };   // Probability of 2-beat double-jiggle feint
  float crouchPeekChance { 0.0f };     // Probability of crouch-peek pop
};

struct ProTechCommand {
  bool active { false };
  bool overrideMove { false };
  bool overrideYaw { false };
  bool overridePitch { false };

  float forward { 0.0f };
  float side { 0.0f };
  float targetYaw { 0.0f };
  float targetPitch { 0.0f };

  bool pressJump { false };
  bool clearJump { false };
  bool pressDuck { false };
  bool clearDuck { false };
  bool holdFire { false };

  TechMode mode { TechMode::None };
};

struct ProTechStats {
  uint64_t jigglePeeks { 0u };
  uint64_t fastLadderTicks { 0u };
  uint64_t ladderExitBoosts { 0u };
  uint64_t wideSwings { 0u };
  uint64_t midAirDuckTucks { 0u };
  uint64_t jumpbugsTriggered { 0u };
  uint64_t silentDropsTriggered { 0u };
  uint64_t longJumpsStarted { 0u };
  uint64_t countJumpsStarted { 0u };
};

class LegendsProTechController {
public:
  LegendsProTechController () { reset (1u); }

  void reset (uint32_t seed = 1u) noexcept;
  void onRoundStart () noexcept;

  ProTechCommand update (const ProTechSensor &s) noexcept;

  TechMode activeMode () const noexcept { return mode_; }
  const ProTechStats &stats () const noexcept { return stats_; }

  static float wrapAngle180 (float deg) noexcept;
  static float angleDiff (float target, float current) noexcept;

private:
  TechMode mode_ { TechMode::None };
  uint32_t rng_ { 0xA5A5A5A5u };

  // #2 Jiggle / Shoulder Peek state
  float jiggleStart_ { -10.0f };
  float jiggleCooldownUntil_ { 0.0f };
  float jiggleOutDur_ { 0.105f };
  float jiggleBackDur_ { 0.135f };
  float jiggleDir_ { 1.0f };
  int jiggleBeatsLeft_ { 1 };
  bool jiggleCrouchPop_ { false };

  // #3 Fast Ladder state
  float ladderBoostUntil_ { -10.0f };
  float ladderStrafeSign_ { 1.0f };

  // #4 Wide-Swing / Ferrari Peek & Mid-Air Duck-Tuck state
  float wideSwingStart_ { -10.0f };
  float wideSwingEnd_ { -10.0f };
  float wideSwingCooldownUntil_ { 0.0f };
  float wideSwingDir_ { 1.0f };
  float duckTuckUntil_ { -10.0f };

  // #5 Jumpbug & Silent Drop state
  bool jbArmed_ { false };
  bool jbTriggeredThisFall_ { false };
  bool silentDropActive_ { false };

  // #6 LongJump / CountJump state
  bool ljUseCountJump_ { false };
  bool ljCountDuckDone_ { false };
  bool ljLaunched_ { false };
  float ljStart_ { -10.0f };
  float ljStrafeSwitchAt_ { 0.0f };
  int ljStrafeDir_ { 1 };
  float ljCooldownUntil_ { 0.0f };

  ProTechStats stats_ {};
};

} // namespace rbcc::pro_tech
