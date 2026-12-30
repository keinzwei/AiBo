// AiBo 6.0.0 — Legends-Class Pro Bunny Hop (BHOP) Physics & Kinematics Engine
// Exact GoldSrc PM_AirAccelerate analytical air-strafing, 1-frame oldbuttons jump timing,
// ground pre-strafe launch (268-276 u/s), adaptive CS 1.6 1.2x speedcap control,
// obstacle-aware +/-28 deg hull lookahead steering + low-obstacle (<= 36u) auto-hop,
// 100% locked A/D <-> mouse-sweep synchronization, multi-strafe cadence,
// mid-air corner carving, and critically-damped buttery-smooth yaw.
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_bhop.h"

#include <algorithm>
#include <cmath>

namespace rbcc::bhop {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kDegToRad = kPi / 180.0f;

// Classic GoldSrc CS 1.6 PM_AirAccelerate & PM_PreventMegaBunnyJumping constants
constexpr float kGoldSrcAirWishCap = 30.0f;
constexpr float kSafeCoastRatio = 1.174f;           // Competitive sv_aa<=15: coast cleanly at ~293.5 u/s (Knife)
constexpr float kEmergencyFeatherRatio = 1.188f;    // Competitive sv_aa<=15: gentle air-brake if > 297 u/s

inline float clampf (float v, float lo, float hi) noexcept {
  return std::isfinite (v) ? (v < lo ? lo : (v > hi ? hi : v)) : lo;
}

inline float lerpf (float a, float b, float t) noexcept {
  return a + (b - a) * clampf (t, 0.0f, 1.0f);
}

inline float yawFrom2D (float x, float y) noexcept {
  return std::atan2 (y, x) * kRadToDeg;
}

} // namespace

float LegendsBhopController::wrapAngle180 (float deg) noexcept {
  if (!std::isfinite (deg)) return 0.0f;
  float a = std::fmod (deg, 360.0f);
  if (a > 180.0f) a -= 360.0f;
  if (a < -180.0f) a += 360.0f;
  return a;
}

float LegendsBhopController::angleDiff (float target, float current) noexcept {
  return wrapAngle180 (target - current);
}

float LegendsBhopController::exactOptimalLeadDeg (float speed2d, float airAccel, float maxSpeed, float dt) noexcept {
  const float v = std::max (speed2d, 120.0f);
  const float effDt = clampf (dt, 0.004f, 0.05f);
  const float effAccel = clampf (airAccel, 5.0f, 1000.0f);
  const float effMax = clampf (maxSpeed, 150.0f, 400.0f);
  const float aMax = std::min (kGoldSrcAirWishCap, effAccel * effMax * effDt);
  const float sinOpt = clampf (std::max (0.0f, kGoldSrcAirWishCap - aMax) / v, 0.0f, 0.94f);
  return std::asin (sinOpt) * kRadToDeg;
}

float LegendsBhopController::exactAirTurnRateDegPerSec (float speed2d, float airAccel, float maxSpeed, float dt) noexcept {
  const float v = std::max (speed2d, 120.0f);
  const float effDt = clampf (dt, 0.004f, 0.05f);
  const float effAccel = clampf (airAccel, 5.0f, 1000.0f);
  const float effMax = clampf (maxSpeed, 150.0f, 400.0f);
  const float aMax = std::min (kGoldSrcAirWishCap, effAccel * effMax * effDt);
  const float leadRad = exactOptimalLeadDeg (v, effAccel, effMax, effDt) * kDegToRad;
  const float dVelYawRad = std::atan2 (aMax * std::cos (leadRad), v + aMax * std::sin (leadRad));
  return clampf ((dVelYawRad * kRadToDeg) / effDt, 90.0f, 620.0f);
}

void LegendsBhopController::reset (uint32_t seed) noexcept {
  rng_ = seed ? (seed * 2654435761u ^ 0x9E3779B9u) : 0x9E3779B9u;
  phase_ = BhopPhase::Inactive;
  prevOnGround_ = true;
  groundTicks_ = 0;
  airTicks_ = 0;
  consecutiveHops_ = 0;
  strafeDir_ = (rng_ & 1u) ? 1 : -1;
  strafeSwitchAt_ = 0.0f;
  strafesInJump_ = 0;
  preStrafeStart_ = -10.0f;
  preStrafeDuration_ = 0.10f;
  yawVel_ = 0.0f;
  cooldownUntil_ = 0.0f;
  lastHopAt_ = -10.0f;
  stats_ = BhopStats {};
}

void LegendsBhopController::onRoundStart () noexcept {
  phase_ = BhopPhase::Inactive;
  prevOnGround_ = true;
  groundTicks_ = 0;
  airTicks_ = 0;
  consecutiveHops_ = 0;
  strafeSwitchAt_ = 0.0f;
  strafesInJump_ = 0;
  preStrafeStart_ = -10.0f;
  yawVel_ = 0.0f;
  cooldownUntil_ = 0.0f;
  lastHopAt_ = -10.0f;
}

float LegendsBhopController::nextRand01 () noexcept {
  uint32_t x = rng_;
  x ^= x << 13u;
  x ^= x >> 17u;
  x ^= x << 5u;
  rng_ = x ? x : 0x9E3779B9u;
  return static_cast<float> (rng_ & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

void LegendsBhopController::disarm (float now, float cooldownSec) noexcept {
  phase_ = BhopPhase::Inactive;
  consecutiveHops_ = 0;
  strafesInJump_ = 0;
  preStrafeStart_ = -10.0f;
  yawVel_ *= 0.25f;
  if (cooldownSec > 0.0f) {
    cooldownUntil_ = std::max (cooldownUntil_, now + cooldownSec);
  }
}

float LegendsBhopController::stepSmoothYaw (float currentYaw, float desiredYaw, float feedforwardVel,
                                            float maxVel, float maxAccel, float dt) noexcept {
  const float err = angleDiff (desiredYaw, currentYaw);
  const float kp = 42.0f;
  const float desiredVel = clampf (feedforwardVel + err * kp, -maxVel, maxVel);

  const float maxDeltaVel = maxAccel * dt;
  const float dv = clampf (desiredVel - yawVel_, -maxDeltaVel, maxDeltaVel);
  yawVel_ = clampf (yawVel_ + dv, -maxVel, maxVel);

  const float maxStep = clampf (maxVel * dt, 0.8f, 16.0f);
  const float step = clampf (yawVel_ * dt, -maxStep, maxStep);
  return wrapAngle180 (currentYaw + step);
}

BhopCommand LegendsBhopController::update (const BhopSensor &s) noexcept {
  BhopCommand out {};
  const float dt = clampf (s.dt, 0.004f, 0.05f);
  // Organic self-developed skill (soft-mapped above 1.0 instead of hard-capped)
  const float rawSkill = std::isfinite (s.skill) ? std::max (0.0f, s.skill) : 0.5f;
  const float skill = (rawSkill <= 1.0f) ? rawSkill : (1.0f + 0.18f * std::tanh (rawSkill - 1.0f));
  const float cadenceScale = clampf (s.strafeCadenceScale, 0.65f, 1.45f);
  const float yawScale = clampf (s.yawSweepScale, 0.72f, 1.45f);
  const float preScale = clampf (s.preStrafeScale, 0.70f, 1.40f);
  const float leadBias = clampf (s.leadBiasDeg, -4.5f, 4.5f);
  const bool isPhoonCurve = (s.bhopStyle == 6u);
  const bool isParkourKnife = (s.bhopStyle == 7u);
  // v9.2 Distinct Visual Style Signatures:
  // - ParkourKnifeFlow (failure): pulls Knife on clear lanes -> instant gun draw at corners + mid-air duck-tuck rhythm + 0 deg head-level lock
  // - PhoonCurveCarve (nohat1337): aggressive gun-out entry hops (knife only on urgent rotates), wide rhythmic S-curve arcs & 105 deg corner-wrap
  const bool knifeLaneClear = !s.approachingCorner && (s.distToTarget > 220.0f);
  const bool wantKnifePersonal = knifeLaneClear &&
    ((isParkourKnife && s.knifeOutTendency >= 0.20f) ||
     (!isPhoonCurve && s.urgentRotate && s.knifeOutTendency >= 0.45f) ||
     (isPhoonCurve && s.urgentRotate && s.distToTarget > 520.0f && s.knifeOutTendency >= 0.65f));
  const float headLevelPitch = isParkourKnife ? 0.0f : (isPhoonCurve ? 0.8f : 1.5f);
  const float pitchRelaxRate = isParkourKnife ? 18.0f : 8.0f;
  const float styleCadence = isPhoonCurve ? 0.86f : (isParkourKnife ? 1.18f : (s.bhopStyle == 3u ? 0.68f : (s.bhopStyle == 2u ? 1.38f : 1.0f)));
  const float styleYawMult = isPhoonCurve ? 1.30f : (isParkourKnife ? 0.84f : (s.bhopStyle == 3u ? 1.24f : (s.bhopStyle == 2u ? 0.80f : 1.0f)));
  const float maxSpd = clampf (s.maxSpeed, 150.0f, 400.0f);
  const float airAccel = clampf (s.airAccelerate, 5.0f, 1000.0f);
  const float speed2d = std::hypot (s.velX, s.velY);
  const bool competitiveSpeedCap = (airAccel <= 15.0f);

  if (s.onGround) {
    ++groundTicks_;
    airTicks_ = 0;
  } else {
    ++airTicks_;
    groundTicks_ = 0;
  }

  if (phase_ != BhopPhase::Inactive && speed2d > stats_.peakSpeed) {
    stats_.peakSpeed = speed2d;
  }

  // Enhancement #1 + v9.1 Parkour Edge Duck-Tuck (<=42u for ParkourKnifeFlow / PhoonCurveCarve / AcrobaticChain)
  const float maxHopObsHeight = (isParkourKnife || isPhoonCurve || s.bhopStyle == 5u) ? 42.0f : kMaxLowObstacleHeight;
  const bool lowObstacleHoppable = (s.lowObstacleHeight > 18.0f &&
                                    s.lowObstacleHeight <= maxHopObsHeight &&
                                    s.lowObstacleClearAbove &&
                                    s.headClearance >= 42.0f);

  float steerYawBias = 0.0f;
  bool obstacleAvoided = false;
  const bool centerBlocked = (s.corridorClearDist < 108.0f) && !lowObstacleHoppable;
  if (centerBlocked) {
    const float bestSideClear = std::max (s.lookaheadLeftDist, s.lookaheadRightDist);
    if (bestSideClear >= 72.0f) {
      if (s.lookaheadLeftDist >= s.lookaheadRightDist + 8.0f) {
        steerYawBias = kLookaheadAngleDeg; // +28 deg (Left / A)
        obstacleAvoided = true;
      } else if (s.lookaheadRightDist >= s.lookaheadLeftDist + 8.0f) {
        steerYawBias = -kLookaheadAngleDeg; // -28 deg (Right / D)
        obstacleAvoided = true;
      } else {
        // Equal clearance: pick side with more lateral wall room
        steerYawBias = (s.leftWallDist >= s.rightWallDist) ? kLookaheadAngleDeg : -kLookaheadAngleDeg;
        obstacleAvoided = true;
      }
    }
  } else if (s.lookaheadLeftDist < 54.0f && s.lookaheadRightDist > 88.0f) {
    steerYawBias = -kLookaheadAngleDeg * 0.55f;
    obstacleAvoided = true;
  } else if (s.lookaheadRightDist < 54.0f && s.lookaheadLeftDist > 88.0f) {
    steerYawBias = kLookaheadAngleDeg * 0.55f;
    obstacleAvoided = true;
  }

  out.steerYawBias = steerYawBias;
  out.obstacleAvoided = obstacleAvoided;
  if (obstacleAvoided && phase_ != BhopPhase::Inactive) {
    ++stats_.obstacleSteers;
  }

  // 1. Immediate Safe Disengage Gate (combat, stealth, vaulting, low ceiling, stuck, objective)
  const bool ceilingOk = (s.headClearance >= 40.0f);
  const float effectiveCorridorClear = obstacleAvoided
    ? std::max (s.corridorClearDist, std::max (s.lookaheadLeftDist, s.lookaheadRightDist))
    : s.corridorClearDist;
  const bool corridorOk = (effectiveCorridorClear >= 64.0f) || lowObstacleHoppable;
  const bool widthOk = (s.leftWallDist + s.rightWallDist >= 44.0f) || obstacleAvoided;

  if (!s.allowed || skill < 0.05f || !ceilingOk) {
    if (phase_ != BhopPhase::Inactive) {
      if (!s.onGround) out.clearJump = true;
      disarm (s.now, 0.18f);
    }
    prevOnGround_ = s.onGround;
    return out;
  }

  if (s.onGround && (!corridorOk || !widthOk || !s.floorAheadOk)) {
    if (phase_ != BhopPhase::Inactive) {
      disarm (s.now, 0.22f);
      out.phase = BhopPhase::SmoothExit;
    }
    prevOnGround_ = s.onGround;
    return out;
  }

  // v9.2 PhoonCurveCarve: alternating wide S-wave curve weave (+/-9.5 deg per hop) when corridor is open!
  const float phoonWeaveDeg = (isPhoonCurve && !obstacleAvoided && s.leftWallDist > 42.0f && s.rightWallDist > 42.0f)
    ? ((consecutiveHops_ & 1) ? 9.5f : -9.5f)
    : 0.0f;
  const float effectiveWishYaw = wrapAngle180 (s.wishYaw + steerYawBias + phoonWeaveDeg);
  const float velYaw = (speed2d > 25.0f) ? yawFrom2D (s.velX, s.velY) : s.viewYaw;
  const float pathYawErr = angleDiff (effectiveWishYaw, velYaw);
  const float viewToPathErr = angleDiff (effectiveWishYaw, s.viewYaw);

  // Smooth pro wrist kinematics scaled by skill & personal BHOP style
  const float maxYawVel = lerpf (280.0f, 580.0f, clampf (skill, 0.0f, 1.0f)) * yawScale * styleYawMult * (skill > 1.0f ? skill : 1.0f);
  const float maxYawAccel = lerpf (4500.0f, 22000.0f, clampf (skill, 0.0f, 1.0f)) * yawScale * styleYawMult;

  // =========================================================================
  // 2. AIRBORNE PHASE: Exact PM_AirAccelerate Multi-Strafe + 100% Locked A/D Sync
  // =========================================================================
  if (!s.onGround) {
    if (phase_ == BhopPhase::Inactive) {
      if (s.now >= cooldownUntil_ && corridorOk && widthOk && speed2d >= maxSpd * 0.65f &&
          s.velZ < -30.0f && std::fabs (viewToPathErr) <= 85.0f) {
        phase_ = BhopPhase::AirStrafe;
        strafeDir_ = (pathYawErr >= 0.0f) ? -1 : 1;
        strafeSwitchAt_ = s.now + 0.19f;
        strafesInJump_ = 1;
        yawVel_ = 0.0f;
      } else {
        prevOnGround_ = false;
        return out;
      }
    }

    if (phase_ != BhopPhase::AirStrafe) {
      phase_ = BhopPhase::AirStrafe;
      strafesInJump_ = 1;
      const int prevDir = strafeDir_;
      if (obstacleAvoided && std::fabs (steerYawBias) > 10.0f) {
        strafeDir_ = (steerYawBias > 0.0f) ? -1 : 1;
      } else if (std::fabs (pathYawErr) > 20.0f) {
        strafeDir_ = (pathYawErr >= 0.0f) ? -1 : 1;
      }
      if (strafeDir_ != prevDir) {
        yawVel_ = 0.0f;
      }
      strafeSwitchAt_ = s.now + lerpf (0.23f, 0.175f, clampf (skill, 0.0f, 1.0f)) * cadenceScale + nextRand01 () * 0.025f;
    }

    out.clearJump = true;
    out.pressJump = false;

    // Auto duck-tuck mid-air when clearing a <= 36..42u low obstacle, OR ParkourKnifeFlow signature stand-up crouch-bhop rhythm!
    // v9.3 Slope-safe apex duck-tuck: higher clearance (24u) & early release (20u / velZ <= -75) so uphill ramps never clip speed
    const bool parkourApexTuck = isParkourKnife && ((consecutiveHops_ & 1) == 1) &&
                                 (s.heightAboveGround >= 24.0f) && (s.velZ < 80.0f && s.velZ > -75.0f);
    if ((lowObstacleHoppable && s.heightAboveGround <= 44.0f) || parkourApexTuck) {
      out.pressDuck = true;
      out.clearDuck = false;
      if (lowObstacleHoppable) out.lowObstacleHop = true;
    } else if (isParkourKnife && (s.heightAboveGround < 20.0f || s.velZ <= -75.0f)) {
      out.clearDuck = true;
    }

    const int prevDir = strafeDir_;
    const bool nearLeftWall = (s.leftWallDist < 28.0f);
    const bool nearRightWall = (s.rightWallDist < 28.0f);
    if (obstacleAvoided && std::fabs (steerYawBias) >= 14.0f) {
      // Highest priority: +/-28 deg hull lookahead obstacle avoidance carve
      const int avoidDir = (steerYawBias > 0.0f) ? -1 : 1; // +28 deg = Left (A = -1), -28 deg = Right (D = +1)
      if (strafeDir_ != avoidDir) {
        strafeDir_ = avoidDir;
        strafeSwitchAt_ = s.now + 0.18f;
        ++strafesInJump_;
      }
    } else if (nearLeftWall && !nearRightWall && strafeDir_ == -1) {
      strafeDir_ = 1;
      strafeSwitchAt_ = s.now + 0.17f;
    } else if (nearRightWall && !nearLeftWall && strafeDir_ == 1) {
      strafeDir_ = -1;
      strafeSwitchAt_ = s.now + 0.17f;
    } else if (std::fabs (pathYawErr) > (isPhoonCurve ? 15.0f : 24.0f)) {
      // v9.1 PhoonCurveCarve: tighter corner-wrap mid-air curve carving through chokes & bends
      const int carveDir = (pathYawErr > 0.0f) ? -1 : 1;
      if (strafeDir_ != carveDir) {
        strafeDir_ = carveDir;
        strafeSwitchAt_ = s.now + (isPhoonCurve ? 0.15f : 0.18f);
        ++strafesInJump_;
      }
    } else if (s.now >= strafeSwitchAt_ && strafesInJump_ < (s.bhopStyle == 3u || s.bhopStyle == 5u || isPhoonCurve ? 5 : (s.bhopStyle == 2u || isParkourKnife ? 3 : 4)) && s.heightAboveGround > 14.0f) {
      int nextDir = -strafeDir_;
      if (std::fabs (pathYawErr) > 3.5f) {
        nextDir = (pathYawErr > 0.0f) ? -1 : 1;
      }
      if (nextDir != strafeDir_) {
        strafeDir_ = nextDir;
        ++strafesInJump_;
      }
      strafeSwitchAt_ = s.now + lerpf (0.22f, 0.165f, clampf (skill, 0.0f, 1.0f)) * cadenceScale * styleCadence + nextRand01 () * 0.025f;
    }

    if (strafeDir_ != prevDir) {
      yawVel_ = 0.0f;
    }

    const float styleLeadBoost = isPhoonCurve ? 4.0f : (isParkourKnife ? -0.5f : 0.0f);
    const float leadDeg = clampf (exactOptimalLeadDeg (speed2d, airAccel, maxSpd, dt) + leadBias + styleLeadBoost, 0.0f, 65.0f);
    const float turnRate = exactAirTurnRateDegPerSec (speed2d, airAccel, maxSpd, dt);

    const float coastThreshold = maxSpd * kSafeCoastRatio;
    const float brakeThreshold = maxSpd * kEmergencyFeatherRatio;
    const bool needCapCoast = competitiveSpeedCap && (speed2d >= coastThreshold) && (std::fabs (pathYawErr) <= 18.0f) && !obstacleAvoided;
    const bool needCapBrake = competitiveSpeedCap && (speed2d >= brakeThreshold);

    if (needCapBrake) {
      const float nextYaw = stepSmoothYaw (s.viewYaw, velYaw, 0.0f, maxYawVel, maxYawAccel, dt);
      out.active = true;
      out.overrideMove = true;
      out.overrideYaw = true;
      out.overridePitch = true;
      out.forward = -maxSpd * 0.45f;
      out.side = 0.0f;
      out.targetYaw = nextYaw;
      out.targetPitch = clampf (s.viewPitch * (1.0f - clampf (dt * 8.0f, 0.0f, 1.0f)) + 1.5f * clampf (dt * 8.0f, 0.0f, 1.0f), -4.5f, 6.5f);
      out.wantKnife = wantKnifePersonal;
      out.phase = BhopPhase::AirStrafe;
      ++stats_.speedCapSaves;
      prevOnGround_ = false;
      return out;
    }

    if (needCapCoast) {
      const float coastYaw = stepSmoothYaw (s.viewYaw, velYaw, 0.0f, maxYawVel * 0.65f, maxYawAccel * 0.6f, dt);
      out.active = true;
      out.overrideMove = true;
      out.overrideYaw = true;
      out.overridePitch = true;
      out.forward = 0.0f;
      out.side = 0.0f;
      out.targetYaw = coastYaw;
      out.targetPitch = clampf (s.viewPitch * (1.0f - clampf (dt * 8.0f, 0.0f, 1.0f)) + 1.5f * clampf (dt * 8.0f, 0.0f, 1.0f), -4.5f, 6.5f);
      out.wantKnife = wantKnifePersonal;
      out.phase = BhopPhase::AirStrafe;
      out.strafeSync = 1.0f;
      ++stats_.speedCapSaves;
      ++stats_.airStrafeTicks;
      stats_.strafeSyncSum += 1.0;
      prevOnGround_ = false;
      return out;
    }

    const float idealYaw = wrapAngle180 (velYaw + static_cast<float> (strafeDir_) * (leadDeg + 0.6f));
    const float errToIdeal = angleDiff (idealYaw, s.viewYaw);
    const bool idealInSweepDir = (strafeDir_ > 0) ? (errToIdeal < 0.0f) : (errToIdeal > 0.0f);
    const float ffVel = idealInSweepDir ? (-static_cast<float> (strafeDir_) * turnRate * 0.25f) : 0.0f;
    float nextYaw = stepSmoothYaw (s.viewYaw, idealYaw, ffVel, maxYawVel, maxYawAccel, dt);
    const float postOff = static_cast<float> (strafeDir_) * angleDiff (nextYaw, velYaw);
    if (postOff < leadDeg) {
      const float clampedYaw = wrapAngle180 (velYaw + static_cast<float> (strafeDir_) * (leadDeg + 0.3f));
      const float clampedDelta = angleDiff (clampedYaw, s.viewYaw);
      if ((strafeDir_ > 0 && clampedDelta <= 0.0f) || (strafeDir_ < 0 && clampedDelta >= 0.0f)) {
        nextYaw = clampedYaw;
        yawVel_ = clampedDelta / dt;
      } else {
        nextYaw = s.viewYaw;
        yawVel_ = 0.0f;
      }
    }

    const float rawDelta = angleDiff (nextYaw, s.viewYaw);
    if ((strafeDir_ > 0 && rawDelta > 0.0f) || (strafeDir_ < 0 && rawDelta < 0.0f)) {
      yawVel_ = 0.0f;
      nextYaw = s.viewYaw;
    }
    const float lockedSide = static_cast<float> (strafeDir_) * maxSpd;

    out.active = true;
    out.overrideMove = true;
    out.overrideYaw = true;
    out.overridePitch = true;
    out.forward = 0.0f;
    out.side = lockedSide;
    out.targetYaw = nextYaw;
    out.targetPitch = clampf (s.viewPitch * (1.0f - clampf (dt * pitchRelaxRate, 0.0f, 1.0f)) + headLevelPitch * clampf (dt * pitchRelaxRate, 0.0f, 1.0f), -4.5f, 6.5f);
    out.wantKnife = wantKnifePersonal;
    out.phase = BhopPhase::AirStrafe;

    const int activeDir = (lockedSide >= 0.0f) ? 1 : -1;
    const float signedOff = angleDiff (nextYaw, velYaw);
    const float idealOff = static_cast<float> (activeDir) * leadDeg;
    const float syncErr = std::fabs (signedOff - idealOff);
    const float sync = clampf (1.0f - syncErr / 26.0f, 0.35f, 1.0f);
    out.strafeSync = sync;
    ++stats_.airStrafeTicks;
    stats_.strafeSyncSum += static_cast<double> (sync);

    prevOnGround_ = false;
    return out;
  }

  // =========================================================================
  // 3. GROUND TOUCHDOWN: Exact 1-Frame Zero-Friction Hop Timing + Low-Obstacle Auto-Hop
  // =========================================================================
  const bool justLanded = !prevOnGround_;
  if (phase_ == BhopPhase::AirStrafe || phase_ == BhopPhase::TouchdownHop) {
    const bool personalChainDone = (s.preferredMaxChain > 0 && consecutiveHops_ >= s.preferredMaxChain && !s.urgentRotate);
    const float maxChainYawErr = isPhoonCurve ? 105.0f : (s.bhopStyle == 5u ? 98.0f : 82.0f);
    const bool canContinueChain = !personalChainDone && corridorOk && widthOk && s.floorAheadOk &&
                                  std::fabs (pathYawErr) <= maxChainYawErr &&
                                  (speed2d >= maxSpd * 0.55f);
    if (!canContinueChain) {
      disarm (s.now, 0.18f);
      out.phase = BhopPhase::SmoothExit;
      prevOnGround_ = true;
      return out;
    }

    if (s.oldJumpHeld) {
      out.active = true;
      out.clearJump = true;
      out.pressJump = false;
      out.phase = BhopPhase::TouchdownHop;
      phase_ = BhopPhase::TouchdownHop;
      prevOnGround_ = true;
      return out;
    }

    const bool hitTiming = lowObstacleHoppable || (skill >= 0.95f) || (groundTicks_ >= 2) ||
                           (nextRand01 () <= lerpf (0.65f, 0.99f, skill));
    if (hitTiming) {
      out.active = true;
      out.pressJump = true;
      out.clearJump = false;
      out.clearDuck = true;
      out.overrideMove = true;
      out.overrideYaw = true;
      out.overridePitch = true;

      if (lowObstacleHoppable) {
        out.lowObstacleHop = true;
        ++stats_.lowObstacleHops;
      }

      const bool capCoast = competitiveSpeedCap && (speed2d >= maxSpd * kSafeCoastRatio) && !obstacleAvoided;
      const float leadDeg = exactOptimalLeadDeg (speed2d, airAccel, maxSpd, dt);
      const float idealYaw = capCoast ? velYaw : wrapAngle180 (velYaw + static_cast<float> (strafeDir_) * (leadDeg + 0.6f));
      const float turnRate = exactAirTurnRateDegPerSec (speed2d, airAccel, maxSpd, dt);
      const float ffVel = capCoast ? 0.0f : (-static_cast<float> (strafeDir_) * turnRate * 0.20f);
      float nextYaw = stepSmoothYaw (s.viewYaw, idealYaw, ffVel, maxYawVel, maxYawAccel, dt);
      if (!capCoast) {
        const float tdDelta = angleDiff (nextYaw, s.viewYaw);
        if ((strafeDir_ > 0 && tdDelta > 0.0f) || (strafeDir_ < 0 && tdDelta < 0.0f)) {
          yawVel_ = 0.0f;
          nextYaw = s.viewYaw;
        }
      }
      out.forward = 0.0f;
      out.side = capCoast ? 0.0f : (static_cast<float> (strafeDir_) * maxSpd);
      out.targetYaw = nextYaw;
      out.targetPitch = clampf (s.viewPitch, -4.5f, 6.5f);
      out.wantKnife = wantKnifePersonal;
      out.phase = BhopPhase::TouchdownHop;

      phase_ = BhopPhase::TouchdownHop;
      lastHopAt_ = s.now;
      ++consecutiveHops_;
      ++stats_.totalHops;
      if (justLanded || groundTicks_ <= 1) {
        ++stats_.perfectOneFrameHops;
      }
      if (consecutiveHops_ > stats_.maxChain) {
        stats_.maxChain = consecutiveHops_;
      }
      out.justHoppedClean = (justLanded || groundTicks_ <= 1);
      out.hopSpeedGain = speed2d - lastTakeoffSpeed_;
      out.chainLength = consecutiveHops_;
      lastTakeoffSpeed_ = speed2d;
      prevOnGround_ = true;
      return out;
    } else {
      out.active = true;
      out.clearJump = true;
      out.phase = BhopPhase::TouchdownHop;
      phase_ = BhopPhase::TouchdownHop;
      prevOnGround_ = true;
      return out;
    }
  }

  // =========================================================================
  // 4. GROUND PRE-STRAFE LAUNCH (Snappy 0.08-0.11s Takeoff Boost -> 268-276 u/s!)
  // =========================================================================
  if (phase_ == BhopPhase::PreStrafe) {
    const float elapsed = s.now - preStrafeStart_;
    if (!corridorOk || !widthOk || !s.floorAheadOk || speed2d < maxSpd * 0.60f || elapsed > 0.30f) {
      disarm (s.now, 0.18f);
      prevOnGround_ = true;
      return out;
    }

    const bool readyToLaunch = lowObstacleHoppable ||
                               (speed2d >= maxSpd * 1.07f && elapsed >= 0.05f) ||
                               (elapsed >= preStrafeDuration_);
    if (readyToLaunch && !s.oldJumpHeld) {
      out.active = true;
      out.pressJump = true;
      out.clearJump = false;
      out.clearDuck = true;
      out.overrideMove = true;
      out.overrideYaw = true;
      out.overridePitch = true;
      out.forward = 0.0f;
      out.side = static_cast<float> (strafeDir_) * maxSpd;
      if (lowObstacleHoppable) {
        out.lowObstacleHop = true;
        ++stats_.lowObstacleHops;
      }
      float launchYaw = stepSmoothYaw (s.viewYaw, wrapAngle180 (velYaw + static_cast<float> (strafeDir_) * exactOptimalLeadDeg (speed2d, airAccel, maxSpd, dt)),
                                       -static_cast<float> (strafeDir_) * 140.0f, maxYawVel, maxYawAccel, dt);
      const float launchDelta = angleDiff (launchYaw, s.viewYaw);
      if ((strafeDir_ > 0 && launchDelta > 0.0f) || (strafeDir_ < 0 && launchDelta < 0.0f)) {
        yawVel_ = 0.0f;
        launchYaw = s.viewYaw;
      }
      out.targetYaw = launchYaw;
      out.targetPitch = clampf (s.viewPitch, -4.5f, 6.5f);
      out.wantKnife = wantKnifePersonal;
      out.phase = BhopPhase::TouchdownHop;

      phase_ = BhopPhase::TouchdownHop;
      lastHopAt_ = s.now;
      consecutiveHops_ = 1;
      ++stats_.totalHops;
      ++stats_.perfectOneFrameHops;
      if (consecutiveHops_ > stats_.maxChain) stats_.maxChain = consecutiveHops_;
      lastTakeoffSpeed_ = speed2d;
      out.chainLength = consecutiveHops_;
      prevOnGround_ = true;
      return out;
    }

    const float preTurnRate = lerpf (95.0f, 130.0f, skill);
    const float preYawVel = -static_cast<float> (strafeDir_) * preTurnRate;
    const float nextYaw = stepSmoothYaw (s.viewYaw, wrapAngle180 (s.viewYaw + preYawVel * dt * 2.5f),
                                         preYawVel, 190.0f, 4000.0f, dt);

    out.active = true;
    out.overrideMove = true;
    out.overrideYaw = true;
    out.overridePitch = true;
    out.forward = maxSpd;
    out.side = static_cast<float> (strafeDir_) * maxSpd;
    out.targetYaw = nextYaw;
    out.targetPitch = clampf (s.viewPitch, -4.5f, 6.5f);
    out.clearJump = true;
    out.wantKnife = wantKnifePersonal;
    out.phase = BhopPhase::PreStrafe;
    prevOnGround_ = true;
    return out;
  }

  // =========================================================================
  // 5. ENTRY TRIGGER: Initiate Pre-Strafe immediately when running in clear path
  // =========================================================================
  // Individual BHOP Style gate: Minimalist bots only BHOP on urgent rotates; others follow personal eagerness
  const bool styleAllowsStart = (s.bhopStyle == 0u) ||
                                (s.bhopStyle == 1u ? s.urgentRotate :
                                 (s.urgentRotate || s.eagerness >= 0.40f || nextRand01 () <= s.eagerness));
  const bool readyToStart = styleAllowsStart &&
                            (s.now >= cooldownUntil_) &&
                            corridorOk && widthOk && s.floorAheadOk &&
                            !s.ducking && !s.approachingCorner &&
                            (speed2d >= maxSpd * 0.78f) &&
                            (std::fabs (viewToPathErr) <= 44.0f);

  if (readyToStart) {
    if (obstacleAvoided && std::fabs (steerYawBias) > 10.0f) {
      strafeDir_ = (steerYawBias > 0.0f) ? -1 : 1;
    } else if (std::fabs (pathYawErr) > 6.0f) {
      strafeDir_ = (pathYawErr > 0.0f) ? -1 : 1;
    } else if (s.leftWallDist < s.rightWallDist - 10.0f) {
      strafeDir_ = 1;
    } else if (s.rightWallDist < s.leftWallDist - 10.0f) {
      strafeDir_ = -1;
    } else {
      strafeDir_ = -strafeDir_;
    }

    // Immediate auto-hop over <=36u obstacle even on initial entry tick
    if (lowObstacleHoppable && !s.oldJumpHeld) {
      phase_ = BhopPhase::TouchdownHop;
      lastHopAt_ = s.now;
      consecutiveHops_ = 1;
      ++stats_.totalHops;
      ++stats_.lowObstacleHops;
      out.active = true;
      out.pressJump = true;
      out.clearDuck = true;
      out.lowObstacleHop = true;
      out.overrideMove = true;
      out.forward = 0.0f;
      out.side = static_cast<float> (strafeDir_) * maxSpd;
      out.phase = BhopPhase::TouchdownHop;
      prevOnGround_ = true;
      return out;
    }

    phase_ = BhopPhase::PreStrafe;
    preStrafeStart_ = s.now;
    preStrafeDuration_ = clampf (lerpf (0.12f, 0.09f, clampf (skill, 0.0f, 1.0f)) * preScale, 0.055f, 0.18f);
    yawVel_ = 0.0f;

    out.active = true;
    out.overrideMove = true;
    out.overrideYaw = false;
    out.forward = maxSpd;
    out.side = static_cast<float> (strafeDir_) * maxSpd;
    out.clearJump = true;
    out.wantKnife = wantKnifePersonal;
    out.phase = BhopPhase::PreStrafe;
  }

  prevOnGround_ = true;
  return out;
}

} // namespace rbcc::bhop
