// AiBo 5.6 — Apex Kinetic Pro Movement System Implementation (GoldSrc / CS 1.6 Physics)
// Exact PM_AirAccelerate optimal strafing, Continuous Bhop Chain with speedcap guard,
// Stand-Up Ground Strafe (SGS) & Fast Stair climb, Post-Shot AWP Bhop Escape,
// Balcony High-Turn Air-Control Drop, and Pro AWPer Pre-Draw / Fast-Scope coordination.
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_movement.h"
#include <algorithm>
#include <cmath>

namespace rbcc::pro_move {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kGoldSrcAirWishCap = 30.0f;   // Classic CS 1.6 sv_airaccelerate wishspeed cap
constexpr float kGoldSrcBhopCapRatio = 1.18f; // CS 1.6 official bhop slowdown triggers above ~1.20 * maxspeed

inline float clampf (float v, float lo, float hi) noexcept {
  return std::max (lo, std::min (hi, v));
}

inline float lerp (float a, float b, float t) noexcept {
  return a + (b - a) * clampf (t, 0.0f, 1.0f);
}

inline float signf (float v) noexcept {
  return v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);
}

// Project a world-space 2D velocity onto the player's local forward/right basis (GoldSrc yaw convention).
inline void velocityToLocal (const Vec &vel, float viewYawDeg, float &outFwd, float &outSide) noexcept {
  const float rad = viewYawDeg * kDegToRad;
  const float c = std::cos (rad);
  const float s = std::sin (rad);
  // GoldSrc: forward = (cos, sin), right = (sin, -cos)
  outFwd = vel.x * c + vel.y * s;
  outSide = vel.x * s - vel.y * c;
}

inline float yawFrom2D (float dx, float dy) noexcept {
  return std::atan2 (dy, dx) * kRadToDeg;
}

} // namespace

const char *techniqueName (MoveTechnique t) noexcept {
  switch (t) {
    case MoveTechnique::NormalRun: return "NormalRun";
    case MoveTechnique::NormalWalk: return "NormalWalk";
    case MoveTechnique::AirStrafe: return "AirStrafe";
    case MoveTechnique::StrafeJump: return "StrafeJump";
    case MoveTechnique::LongJump: return "LongJump";
    case MoveTechnique::PreStrafe: return "PreStrafe";
    case MoveTechnique::DuckJump: return "DuckJump";
    case MoveTechnique::DoubleDuck: return "DoubleDuck";
    case MoveTechnique::DuckTap: return "DuckTap";
    case MoveTechnique::LadderJump: return "LadderJump";
    case MoveTechnique::LadderStrafe: return "LadderStrafe";
    case MoveTechnique::EdgeJump: return "EdgeJump";
    case MoveTechnique::WallStrafe: return "WallStrafe";
    case MoveTechnique::BhopDrop: return "BhopDrop";
    case MoveTechnique::WeirdJump: return "WeirdJump";
    case MoveTechnique::CounterStrafe: return "CounterStrafe";
    case MoveTechnique::JigglePeek: return "JigglePeek";
    case MoveTechnique::ShoulderPeek: return "ShoulderPeek";
    case MoveTechnique::WideSwing: return "WideSwing";
    case MoveTechnique::TightAnglePeek: return "TightAnglePeek";
    case MoveTechnique::JumpPeek: return "JumpPeek";
    case MoveTechnique::CrouchPeek: return "CrouchPeek";
    case MoveTechnique::StrafePeek: return "StrafePeek";
    case MoveTechnique::CounterPeek: return "CounterPeek";
    case MoveTechnique::RePeek: return "RePeek";
    case MoveTechnique::SilentWalk: return "SilentWalk";
    case MoveTechnique::SilentDrop: return "SilentDrop";
    case MoveTechnique::EdgeBug: return "EdgeBug";
    case MoveTechnique::JumpBug: return "JumpBug";
    case MoveTechnique::AirControl: return "AirControl";
    case MoveTechnique::PrecisionLanding: return "PrecisionLanding";
    case MoveTechnique::MomentumPreserve: return "MomentumPreserve";
    case MoveTechnique::JumpTiming: return "JumpTiming";
    case MoveTechnique::DynamicDirChange: return "DynamicDirChange";
    case MoveTechnique::AdvancedCrouch: return "AdvancedCrouch";
    case MoveTechnique::BhopChain: return "BhopChain";
    case MoveTechnique::GroundStrafeSGS: return "GroundStrafeSGS";
    case MoveTechnique::PostShotBhopEscape: return "PostShotBhopEscape";
    default: return "None";
  }
}

MoveCategory techniqueCategory (MoveTechnique t) noexcept {
  switch (t) {
    case MoveTechnique::AirStrafe:
    case MoveTechnique::StrafeJump:
    case MoveTechnique::LongJump:
    case MoveTechnique::PreStrafe:
    case MoveTechnique::DuckJump:
    case MoveTechnique::DoubleDuck:
    case MoveTechnique::DuckTap:
    case MoveTechnique::LadderJump:
    case MoveTechnique::LadderStrafe:
    case MoveTechnique::EdgeJump:
    case MoveTechnique::WallStrafe:
    case MoveTechnique::BhopDrop:
    case MoveTechnique::WeirdJump:
    case MoveTechnique::BhopChain:
    case MoveTechnique::GroundStrafeSGS:
      return MoveCategory::AdvancedMechanics;

    case MoveTechnique::CounterStrafe:
    case MoveTechnique::JigglePeek:
    case MoveTechnique::ShoulderPeek:
    case MoveTechnique::WideSwing:
    case MoveTechnique::TightAnglePeek:
    case MoveTechnique::JumpPeek:
    case MoveTechnique::CrouchPeek:
    case MoveTechnique::StrafePeek:
    case MoveTechnique::CounterPeek:
    case MoveTechnique::RePeek:
    case MoveTechnique::SilentWalk:
    case MoveTechnique::SilentDrop:
    case MoveTechnique::PostShotBhopEscape:
      return MoveCategory::TacticalCombat;

    case MoveTechnique::EdgeBug:
    case MoveTechnique::JumpBug:
    case MoveTechnique::AirControl:
    case MoveTechnique::PrecisionLanding:
    case MoveTechnique::MomentumPreserve:
    case MoveTechnique::JumpTiming:
    case MoveTechnique::DynamicDirChange:
    case MoveTechnique::AdvancedCrouch:
      return MoveCategory::KzHns;

    default:
      return MoveCategory::Normal;
  }
}

float ProMovementController::wrapAngle180 (float deg) noexcept {
  float a = std::fmod (deg, 360.0f);
  if (a > 180.0f) a -= 360.0f;
  if (a < -180.0f) a += 360.0f;
  return a;
}

float ProMovementController::angleDiff (float target, float current) noexcept {
  return wrapAngle180 (target - current);
}

float ProMovementController::horizontalSpeed (const Vec &v) noexcept {
  return std::sqrt (v.x * v.x + v.y * v.y);
}

float ProMovementController::accurateSpeedThreshold (WeaponMoveClass wc) noexcept {
  switch (wc) {
    case WeaponMoveClass::Sniper: return 14.0f; // Crisp GoldSrc AWP scoped accuracy stop (< 15 u/s)
    case WeaponMoveClass::Rifle: return 34.0f;
    case WeaponMoveClass::Deagle: return 46.0f;
    case WeaponMoveClass::Pistol: return 65.0f;
    case WeaponMoveClass::SmgShotgun: return 115.0f;
    case WeaponMoveClass::Knife:
    case WeaponMoveClass::Utility:
    default: return 250.0f;
  }
}

float ProMovementController::exactGoldSrcOptimalLeadDeg (float speed2d, float airAccel, float maxWish, float dt) noexcept {
  // Exact GoldSrc PM_AirAccelerate analytical optimum:
  // wishspeed is capped at 30 u/s; accelspeed = min(30 - dot(vel, wishdir), airAccel * maxWish * dt).
  // Speed gain |v'|^2 - |v|^2 = 2*|v|*a*sin(lead) + a^2 is maximized precisely where
  // |v| * sin(lead) = max(0, 30 - a_max).
  const float v = std::max (speed2d, 120.0f);
  const float effDt = clampf (dt, 0.004f, 0.05f);
  const float aMax = std::min (kGoldSrcAirWishCap, airAccel * std::min (maxWish, 250.0f) * effDt);
  const float sinOpt = clampf (std::max (0.0f, kGoldSrcAirWishCap - aMax) / v, 0.0f, 0.90f);
  return std::asin (sinOpt) * kRadToDeg;
}

float ProMovementController::optimalAirStrafeYawRateDeg (float speed2d, float airAccel, float maxWish, float dt) noexcept {
  // Exact GoldSrc velocity rotation per tick under maximal air acceleration:
  // d(velYaw) = atan2(aMax * cos(lead), v + aMax * sin(lead))
  const float v = std::max (speed2d, 120.0f);
  const float effDt = clampf (dt, 0.004f, 0.05f);
  const float aMax = std::min (kGoldSrcAirWishCap, airAccel * std::min (maxWish, 250.0f) * effDt);
  const float leadRad = exactGoldSrcOptimalLeadDeg (v, airAccel, maxWish, effDt) * kDegToRad;
  const float turnPerTickRad = std::atan2 (aMax * std::cos (leadRad), v + aMax * std::sin (leadRad));
  const float degPerSec = (turnPerTickRad * kRadToDeg) / effDt;
  return clampf (degPerSec, 115.0f, 440.0f);
}

void ProMovementController::reset (uint32_t seed) noexcept {
  rng_ = seed ? (seed * 2654435761u ^ 0x9E3779B9u) : 0x9E3779B9u;
  active_ = MoveTechnique::NormalRun;
  lastPeek_ = MoveTechnique::None;
  history_ = { MoveTechnique::None, MoveTechnique::None, MoveTechnique::None };
  historyIdx_ = 0;
  techStart_ = 0.0f;
  techEnd_ = 0.0f;
  globalCooldownUntil_ = 0.0f;
  jumpCooldownUntil_ = 0.0f;
  duckCooldownUntil_ = 0.0f;
  peekCooldownUntil_ = 0.0f;
  prevOnGround_ = true;
  airTime_ = 0.0f;
  groundTime_ = 0.0f;
  peakFallSpeed_ = 0.0f;
  strafeDir_ = (rng_ & 1u) ? 1 : -1;
  strafeSwitchAt_ = 0.0f;
  peekSide_ = 1;
  peekPhase_ = 0;
  peekPhaseUntil_ = 0.0f;
  pendingRePeek_ = false;
  rePeekAt_ = 0.0f;
  bhopDropArmed_ = false;
  weirdJumpArmed_ = false;
  preStrafeReady_ = false;
  preStrafeDir_ = 1;
  smoothFwd_ = 0.0f;
  smoothSide_ = 0.0f;
  smoothYawDelta_ = 0.0f;
  prevSpeed2d_ = 0.0f;
  bhopConsecutiveHops_ = 0;
  bhopChainActive_ = false;
  bhopChainUntil_ = 0.0f;
  postShotEscapeUntil_ = 0.0f;
  sgsNextPulseAt_ = 0.0f;
  sgsHoldingDuck_ = false;
  stats_ = {};
}

void ProMovementController::onRoundStart () noexcept {
  active_ = MoveTechnique::NormalRun;
  lastPeek_ = MoveTechnique::None;
  techStart_ = 0.0f;
  techEnd_ = 0.0f;
  globalCooldownUntil_ = 0.0f;
  jumpCooldownUntil_ = 0.0f;
  duckCooldownUntil_ = 0.0f;
  peekCooldownUntil_ = 0.0f;
  prevOnGround_ = true;
  airTime_ = 0.0f;
  groundTime_ = 0.0f;
  peakFallSpeed_ = 0.0f;
  pendingRePeek_ = false;
  rePeekAt_ = 0.0f;
  bhopDropArmed_ = false;
  weirdJumpArmed_ = false;
  preStrafeReady_ = false;
  smoothFwd_ = 0.0f;
  smoothSide_ = 0.0f;
  smoothYawDelta_ = 0.0f;
  prevSpeed2d_ = 0.0f;
  bhopConsecutiveHops_ = 0;
  bhopChainActive_ = false;
  bhopChainUntil_ = 0.0f;
  postShotEscapeUntil_ = 0.0f;
  sgsNextPulseAt_ = 0.0f;
  sgsHoldingDuck_ = false;
}

float ProMovementController::nextRand01 () noexcept {
  rng_ ^= rng_ << 13u;
  rng_ ^= rng_ >> 17u;
  rng_ ^= rng_ << 5u;
  return static_cast<float> (rng_ & 0x00FFFFFFu) / static_cast<float> (0x01000000u);
}

bool ProMovementController::recentlyUsed (MoveTechnique t) const noexcept {
  return history_[0] == t || history_[1] == t || history_[2] == t;
}

void ProMovementController::recordTechnique (MoveTechnique t) noexcept {
  if (t == MoveTechnique::None || t == MoveTechnique::NormalRun || t == MoveTechnique::NormalWalk) return;
  const size_t idx = static_cast<size_t> (t);
  if (idx < stats_.techniqueCounts.size ()) ++stats_.techniqueCounts[idx];
  if (history_[historyIdx_] != t) {
    historyIdx_ = static_cast<uint8_t> ((historyIdx_ + 1u) % history_.size ());
    history_[historyIdx_] = t;
  }
}

void ProMovementController::startTechnique (MoveTechnique t, float now, float duration) noexcept {
  if (active_ != t) {
    recordTechnique (t);
  }
  active_ = t;
  techStart_ = now;
  techEnd_ = now + std::max (duration, 0.04f);
}

void ProMovementController::finishTechnique (float now, float cooldown) noexcept {
  active_ = MoveTechnique::NormalRun;
  techStart_ = 0.0f;
  techEnd_ = 0.0f;
  globalCooldownUntil_ = std::max (globalCooldownUntil_, now + cooldown);
}

bool ProMovementController::isPeeking () const noexcept {
  switch (active_) {
    case MoveTechnique::JigglePeek:
    case MoveTechnique::ShoulderPeek:
    case MoveTechnique::WideSwing:
    case MoveTechnique::TightAnglePeek:
    case MoveTechnique::JumpPeek:
    case MoveTechnique::CrouchPeek:
    case MoveTechnique::StrafePeek:
    case MoveTechnique::CounterPeek:
    case MoveTechnique::RePeek:
      return true;
    default:
      return false;
  }
}

// ---------------------------------------------------------------------------
// 1. Natural Drop Handling: Silent Drop (TAS EdgeBug / JumpBug retired for 100% human POV)
// ---------------------------------------------------------------------------
bool ProMovementController::tryKzFallSurvival (const MovementSensor &s, MovementCommand &out) noexcept {
  if (s.onGround || s.inWater || s.onLadder) return false;
  const float vz = s.velocity.z;
  if (vz > -220.0f) return false;

  const bool lethalOrHighFall = (vz <= -480.0f || peakFallSpeed_ >= 500.0f);

  // SILENT DROP: Stealth crouch cushion on medium drops (45..170u)
  if (s.stealthIntent > 0.55f && s.heightAboveGround <= 56.0f && !lethalOrHighFall) {
    out.pressDuck = true;
    out.overrideForward = true;
    out.overrideSide = true;
    out.forward = s.baseForward * 0.35f;
    out.side = s.baseSide * 0.35f;
    if (active_ != MoveTechnique::SilentDrop) {
      startTechnique (MoveTechnique::SilentDrop, s.now, 0.35f);
    }
    out.activeTechnique = MoveTechnique::SilentDrop;
    return true;
  }

  return false;
}

// ---------------------------------------------------------------------------
// 2. Ladder Mastery: Ladder Strafing & Ladder Jump
// ---------------------------------------------------------------------------
bool ProMovementController::tryLadderMovement (const MovementSensor &s, MovementCommand &out) noexcept {
  if (!s.onLadder) return false;
  const float dt = clampf (s.dt, 0.005f, 0.05f);

  // A. LADDER JUMP: Near top of ladder and moving urgently or jumping toward flank
  if (s.ladderTopDist <= 38.0f && s.urgency > 0.45f && s.now >= jumpCooldownUntil_) {
    out.overrideForward = true;
    out.overrideSide = true;
    out.forward = s.maxSpeed;
    out.side = static_cast<float> (strafeDir_) * s.maxSpeed * 0.65f;
    out.pressJump = true;
    out.pressDuck = true;
    jumpCooldownUntil_ = s.now + 0.45f;
    startTechnique (MoveTechnique::LadderJump, s.now, 0.35f);
    out.activeTechnique = MoveTechnique::LadderJump;
    return true;
  }

  // B. LADDER STRAFING: Diagonal W + A/D (~42 deg yaw offset) for ~1.41x GoldSrc climb speed.
  if (s.stealthIntent <= 0.55f && !s.enemyVisible && s.skillMastery >= 0.30f) {
    const float ladderYaw = yawFrom2D (-s.ladderNormal.x, -s.ladderNormal.y);
    const float desiredYaw = wrapAngle180 (ladderYaw + static_cast<float> (strafeDir_) * 40.0f);
    const float yawErr = angleDiff (desiredYaw, s.viewYaw);
    out.overrideForward = true;
    out.overrideSide = true;
    out.forward = s.maxSpeed;
    out.side = static_cast<float> (strafeDir_) * s.maxSpeed;
    out.applyYawDelta = true;
    out.yawDelta = clampf (yawErr * 0.28f, -180.0f * dt, 180.0f * dt);
    out.applyPitchDelta = true;
    const float pitchErr = clampf (-32.0f - s.viewPitch, -45.0f, 45.0f);
    out.pitchDelta = clampf (pitchErr * 0.22f, -120.0f * dt, 120.0f * dt);
    if (active_ != MoveTechnique::LadderStrafe) {
      startTechnique (MoveTechnique::LadderStrafe, s.now, 0.60f);
    }
    out.activeTechnique = MoveTechnique::LadderStrafe;
    return true;
  }

  // Silent climb when stealthing on ladder
  if (s.stealthIntent > 0.55f) {
    out.overrideForward = true;
    out.overrideSide = true;
    out.forward = clampf (s.baseForward, -s.maxSpeed * 0.42f, s.maxSpeed * 0.42f);
    out.side = 0.0f;
    out.activeTechnique = MoveTechnique::SilentWalk;
    ++stats_.silentWalkTicks;
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// 3. Professional Tactical Combat Movement + Post-Shot AWP Bhop Escape
// ---------------------------------------------------------------------------
void ProMovementController::executeCounterStrafe (const MovementSensor &s, MovementCommand &out) noexcept {
  float fwdVel = 0.0f, sideVel = 0.0f;
  velocityToLocal (s.velocity, s.viewYaw, fwdVel, sideVel);
  const float spd = horizontalSpeed (s.velocity);
  const float accThresh = accurateSpeedThreshold (s.weaponClass);

  out.overrideForward = true;
  out.overrideSide = true;
  if (spd > accThresh) {
    // Crisp full-authority opposite-key braking proportional to GoldSrc velocity vector
    out.forward = (std::fabs (fwdVel) > 10.0f) ? (-signf (fwdVel) * s.maxSpeed) : 0.0f;
    out.side = (std::fabs (sideVel) > 10.0f) ? (-signf (sideVel) * s.maxSpeed) : 0.0f;
    out.holdFireForAccuracy = (s.weaponClass == WeaponMoveClass::Rifle ||
                               s.weaponClass == WeaponMoveClass::Sniper ||
                               s.weaponClass == WeaponMoveClass::Deagle);
    if (s.weaponClass == WeaponMoveClass::Sniper) {
      out.requestFastScope = true;
      // Kingz0r close-range Fast-Zoom micro-crouch stop (<= 420u) for instant 0 u/s stability & smaller hitbox
      if (s.enemyVisible && s.enemyDist <= 420.0f && spd <= 65.0f) {
        out.pressDuck = true;
      }
    }
    if (active_ != MoveTechnique::CounterStrafe) {
      ++stats_.counterStrafeStops;
      startTechnique (MoveTechnique::CounterStrafe, s.now, 0.14f);
    }
  } else {
    out.forward = 0.0f;
    out.side = 0.0f;
    out.holdFireForAccuracy = false;
    if (s.weaponClass == WeaponMoveClass::Sniper) {
      out.requestFastScope = true;
      // Kingz0r close-range Fast-Zoom micro-crouch stop (<= 420u) for instant 0 u/s stability & smaller hitbox
      if (s.enemyVisible && s.enemyDist <= 420.0f && spd <= 65.0f) {
        out.pressDuck = true;
      }
    }
  }
  out.activeTechnique = MoveTechnique::CounterStrafe;
}

MoveTechnique ProMovementController::chooseBestPeek (const MovementSensor &s) noexcept {
  if (s.enemyRecentlyMissedOrReload) return MoveTechnique::CounterPeek;

  if (s.enemyFlashedOrVuln || (s.aggression > 0.65f && s.enemyDist < 620.0f && !recentlyUsed (MoveTechnique::WideSwing))) {
    return MoveTechnique::WideSwing;
  }

  if (s.enemySniperSuspected) {
    const float r = nextRand01 ();
    if (r < 0.42f && !recentlyUsed (MoveTechnique::ShoulderPeek)) return MoveTechnique::ShoulderPeek;
    if (r < 0.78f && !recentlyUsed (MoveTechnique::JigglePeek)) return MoveTechnique::JigglePeek;
    if (!s.forbidDuelJump && s.weaponClass != WeaponMoveClass::Sniper && !recentlyUsed (MoveTechnique::JumpPeek)) {
      return MoveTechnique::JumpPeek;
    }
    return MoveTechnique::ShoulderPeek;
  }

  if (s.caution > 0.58f && s.enemyDist > 520.0f) {
    if (!recentlyUsed (MoveTechnique::TightAnglePeek)) return MoveTechnique::TightAnglePeek;
    if (!recentlyUsed (MoveTechnique::JigglePeek)) return MoveTechnique::JigglePeek;
  }

  const float r = nextRand01 ();
  if (s.weaponClass == WeaponMoveClass::Rifle || s.weaponClass == WeaponMoveClass::SmgShotgun) {
    if (r < 0.35f && !recentlyUsed (MoveTechnique::CrouchPeek)) return MoveTechnique::CrouchPeek;
    if (r < 0.70f && !recentlyUsed (MoveTechnique::StrafePeek)) return MoveTechnique::StrafePeek;
    return MoveTechnique::WideSwing;
  }

  // Sniper / Pistol default: crisp pure lateral StrafePeek or TightAnglePeek
  return (r < 0.55f) ? MoveTechnique::StrafePeek : MoveTechnique::TightAnglePeek;
}

void ProMovementController::executePeekSequence (const MovementSensor &s, MovementCommand &out) noexcept {
  const float dir = static_cast<float> (peekSide_);
  out.overrideForward = true;
  out.overrideSide = true;
  out.activeTechnique = active_;

  if (active_ == MoveTechnique::JumpPeek) {
    if (peekPhase_ == 0) {
      out.forward = s.maxSpeed * 0.25f;
      out.side = dir * s.maxSpeed;
      if (s.onGround && !s.forbidDuelJump) {
        out.pressJump = true;
        peekPhase_ = 1;
        peekPhaseUntil_ = s.now + 0.42f;
      } else if (s.now >= peekPhaseUntil_) {
        finishTechnique (s.now, 0.35f);
      }
    } else {
      out.forward = -s.maxSpeed * 0.20f;
      out.side = -dir * s.maxSpeed;
      if (!s.enemyVisible) {
        const float dt = clampf (s.dt, 0.005f, 0.05f);
        out.applyYawDelta = true;
        out.yawDelta = -dir * clampf (175.0f * dt, -8.0f, 8.0f);
      }
      if (s.onGround || s.now >= peekPhaseUntil_) {
        finishTechnique (s.now, 0.45f);
      }
    }
    return;
  }

  if (peekPhase_ == 0) {
    out.forward = 0.0f;
    const float speedScale = (active_ == MoveTechnique::TightAnglePeek) ? 0.68f : 1.0f;
    out.side = dir * s.maxSpeed * speedScale;
    // Pro AWPer pre-scope as we clear the corner lip
    if (s.weaponClass == WeaponMoveClass::Sniper &&
        (active_ == MoveTechnique::TightAnglePeek || active_ == MoveTechnique::StrafePeek ||
         active_ == MoveTechnique::CounterPeek || active_ == MoveTechnique::RePeek)) {
      out.requestFastScope = true;
    }
    if (active_ == MoveTechnique::CrouchPeek && (peekPhaseUntil_ - s.now) < 0.09f) {
      out.pressDuck = true;
    }
    if (s.now >= peekPhaseUntil_) {
      peekPhase_ = 1;
      if (active_ == MoveTechnique::ShoulderPeek || active_ == MoveTechnique::JigglePeek) {
        peekPhaseUntil_ = s.now + 0.09f;
      } else if (active_ == MoveTechnique::WideSwing || active_ == MoveTechnique::CounterPeek) {
        peekPhaseUntil_ = s.now + 0.22f;
      } else {
        peekPhaseUntil_ = s.now + 0.16f;
      }
    }
  } else if (peekPhase_ == 1) {
    if (active_ == MoveTechnique::ShoulderPeek || active_ == MoveTechnique::JigglePeek) {
      out.forward = 0.0f;
      out.side = -dir * s.maxSpeed;
      if (s.now >= peekPhaseUntil_) {
        peekPhase_ = 2;
        peekPhaseUntil_ = s.now + 0.12f;
      }
    } else {
      executeCounterStrafe (s, out);
      if (active_ == MoveTechnique::CrouchPeek) out.pressDuck = true;
      out.activeTechnique = active_;
      if (s.now >= peekPhaseUntil_) {
        peekPhase_ = 2;
        peekPhaseUntil_ = s.now + 0.18f;
      }
    }
  } else {
    out.forward = 0.0f;
    out.side = -dir * s.maxSpeed * 0.92f;
    out.clearDuck = true;
    if (s.now >= peekPhaseUntil_) {
      lastPeek_ = active_;
      if ((s.enemySuspectedNear || s.enemyVisible) && s.health > 35.0f &&
          active_ != MoveTechnique::RePeek && nextRand01 () < (0.45f + 0.25f * s.aggression)) {
        pendingRePeek_ = true;
        rePeekAt_ = s.now + 0.35f + nextRand01 () * 0.45f;
      }
      peekCooldownUntil_ = s.now + 0.45f + nextRand01 () * 0.35f;
      finishTechnique (s.now, 0.20f);
    }
  }
}

bool ProMovementController::tryCombatMovement (const MovementSensor &s, MovementCommand &out) noexcept {
  if (s.hasProgressBar || s.hasBombTask || s.holdingSpot) return false;
  const float spd = horizontalSpeed (s.velocity);

  // Post-Kill Cover Tuck: briefly glide laterally into cover while quick-switching (reference video 00:08.75-00:09.87)
  if (s.justGotKill && !s.enemyVisible && s.onGround && s.nearCorner && s.cornerCoverSide != 0) {
    out.overrideSide = true;
    out.side = static_cast<float> (s.cornerCoverSide) * s.maxSpeed;
    out.overrideForward = true;
    out.forward = -s.maxSpeed * 0.25f;
    out.activeTechnique = MoveTechnique::DynamicDirChange;
    return true;
  }

  // 0. POST-SHOT AWP BHOP ESCAPE (Signature Pro AWPer kinetic loop: Shot -> Knife Quick-Switch -> Escape behind cover)
  if (s.justFiredSniper && s.skillMastery >= 0.45f && !s.narrowSpace) {
    if (active_ != MoveTechnique::PostShotBhopEscape) {
      ++stats_.postShotEscapes;
      postShotEscapeUntil_ = s.now + 0.85f;
      bhopChainActive_ = true;
      bhopChainUntil_ = s.now + 1.25f;
      bhopConsecutiveHops_ = 0;
      // Pick escape side toward nearest cover wall if available
      if (s.cornerCoverSide != 0) {
        strafeDir_ = s.cornerCoverSide;
        if (s.enemySuspectedNear || s.enemyVisible) {
          peekSide_ = -s.cornerCoverSide;
          pendingRePeek_ = true;
          rePeekAt_ = s.now + 0.95f;
        }
      } else {
        strafeDir_ = (s.leftWallDist < s.rightWallDist) ? -1 : 1;
      }
      startTechnique (MoveTechnique::PostShotBhopEscape, s.now, 0.85f);
    }
    // Request Knife for 250 u/s escape mobility (unless enemy is point-blank < 420u where Deagle defends)
    if (!s.enemyVisible || s.enemyDist >= 420.0f) {
      out.requestKnifeForBhop = true;
    }
    if (s.onGround) {
      out.overrideForward = true;
      out.overrideSide = true;
      out.forward = s.enemyVisible ? (-s.maxSpeed * 0.55f) : (s.maxSpeed * 0.85f);
      out.side = static_cast<float> (strafeDir_) * s.maxSpeed;
      // Allow up to 2 crisp escape hops only with Knife/Pistol (never AWP/Rifle in active duel)
      if (!s.forbidDuelJump && bhopConsecutiveHops_ < 2 &&
          (!s.enemyVisible || s.weaponClass == WeaponMoveClass::Knife)) {
        out.pressJump = true;
        ++bhopConsecutiveHops_;
        ++stats_.bhopChainHops;
      } else if (s.forbidDuelJump && s.enemyVisible) {
        out.clearJump = true;
      }
    } else {
      executeAirStrafe (s, out, false, false);
      if (s.heightAboveGround > 10.0f) out.clearJump = true;
    }
    out.activeTechnique = MoveTechnique::PostShotBhopEscape;
    return true;
  }

  // Respect strict weapon duel jump ban (AWP, AK-47, M4A1 never jump in active duel)
  if (s.enemyVisible && s.forbidDuelJump) {
    out.clearJump = true;
  }

  // Continue an active peek sequence if still within its time window
  if (isPeeking () && s.now < techEnd_) {
    executePeekSequence (s, out);
    if (s.enemyVisible && s.forbidDuelJump) out.clearJump = true;
    return true;
  }

  // Trigger scheduled Re-Peek after organic cover delay
  if (pendingRePeek_ && s.now >= rePeekAt_ && s.onGround && (s.nearCorner || s.enemySuspectedNear || s.enemyVisible)) {
    pendingRePeek_ = false;
    peekPhase_ = 0;
    const float expose = 0.16f + nextRand01 () * 0.10f;
    peekPhaseUntil_ = s.now + expose;
    ++stats_.peekSequences;
    startTechnique (MoveTechnique::RePeek, s.now, expose + 0.45f);
    executePeekSequence (s, out);
    return true;
  }

  // Initiate a Shoulder/Jiggle peek ONLY when a sniper is suspected right around the corner lip;
  // otherwise keep moving smoothly along the geometric pie-slicing arc!
  if (s.onGround && s.nearCorner && s.cornerCoverSide != 0 && s.now >= peekCooldownUntil_ &&
      s.enemySniperSuspected && s.approachingCombatCorner && s.distToCover < 88.0f) {
    peekSide_ = -s.cornerCoverSide;
    const MoveTechnique chosen = (nextRand01 () < 0.55f) ? MoveTechnique::ShoulderPeek : MoveTechnique::JigglePeek;
    peekPhase_ = 0;
    const float exposeDur = (chosen == MoveTechnique::ShoulderPeek)
      ? (0.09f + nextRand01 () * 0.03f)
      : (0.12f + nextRand01 () * 0.04f);
    peekPhaseUntil_ = s.now + exposeDur;
    peekCooldownUntil_ = s.now + 3.5f + nextRand01 () * 2.0f;
    ++stats_.peekSequences;
    startTechnique (chosen, s.now, exposeDur + 0.40f);
    executePeekSequence (s, out);
    if (s.enemyVisible && s.forbidDuelJump) out.clearJump = true;
    return true;
  }

  // Active open combat (enemy visible): authentic human Burst -> Evade-Strafe -> Counter-Strafe rhythm
  if (s.enemyVisible && s.onGround) {
    if (s.weaponClass == WeaponMoveClass::Knife) return false;

    const float accThresh = accurateSpeedThreshold (s.weaponClass);

    // Case A: Inter-Burst Pause or wide aim correction -> active lateral evade-strafe (never freeze at 0 u/s)
    if (s.inBurstPause || s.aimErrorDeg > 11.5f) {
      if (s.now >= strafeSwitchAt_) {
        if (s.nearCorner && s.cornerCoverSide != 0 && s.distToCover < 150.0f) {
          strafeDir_ = s.cornerCoverSide;
        } else {
          strafeDir_ = -strafeDir_;
        }
        strafeSwitchAt_ = s.now + 0.20f + nextRand01 () * 0.14f;
      }
      out.overrideForward = true;
      out.overrideSide = true;
      out.forward = 0.0f;
      out.side = static_cast<float> (strafeDir_) * s.maxSpeed;
      out.clearDuck = s.inBurstPause;
      if (s.forbidDuelJump) out.clearJump = true;
      if (active_ != MoveTechnique::DynamicDirChange) {
        startTechnique (MoveTechnique::DynamicDirChange, s.now, 0.24f);
      }
      out.activeTechnique = MoveTechnique::DynamicDirChange;
      return true;
    }

    // Case B: Ready to Fire -> crisp Counter-Strafe brake then hold accurate burst
    if (s.wantsToFire && spd > accThresh &&
        (s.weaponClass == WeaponMoveClass::Rifle ||
         s.weaponClass == WeaponMoveClass::Sniper ||
         s.weaponClass == WeaponMoveClass::Deagle)) {
      executeCounterStrafe (s, out);
      if (s.forbidDuelJump) out.clearJump = true;
      return true;
    }

    // 3. Advanced Crouch combat discipline (rifles/SMGs, never crab-walking)
    if (s.weaponClass != WeaponMoveClass::Sniper && s.enemyDist > 240.0f && s.enemyDist < 950.0f &&
        s.brainCrouchProb > 0.62f && s.wantsToFire && spd <= accThresh + 20.0f && s.now >= duckCooldownUntil_) {
      out.pressDuck = true;
      if (active_ != MoveTechnique::AdvancedCrouch) {
        startTechnique (MoveTechnique::AdvancedCrouch, s.now, 0.35f);
      }
      out.activeTechnique = MoveTechnique::AdvancedCrouch;
      if (s.forbidDuelJump) out.clearJump = true;
      return true;
    }

    if (!s.wantsToFire && s.ducking) {
      out.clearDuck = true;
    }

    if (!s.wantsToFire && std::fabs (s.brainStrafeBias) > 0.12f) {
      out.overrideSide = true;
      out.side = static_cast<float> (strafeDir_) * s.maxSpeed * clampf (0.65f + 0.25f * s.skillMastery, 0.55f, 0.95f);
      out.activeTechnique = MoveTechnique::DynamicDirChange;
      if (s.forbidDuelJump) out.clearJump = true;
      return true;
    }
  }

  return false;
}

// ---------------------------------------------------------------------------
// 4. Airborne Mechanics & Exact GoldSrc PM_AirAccelerate Air-Strafing
// ---------------------------------------------------------------------------
void ProMovementController::executeAirStrafe (const MovementSensor &s, MovementCommand &out,
                                              bool preferDirectionSwitch, bool tightLanding) noexcept {
  const float dt = clampf (s.dt, 0.004f, 0.05f);
  const float spd = horizontalSpeed (s.velocity);
  if (spd > stats_.peakAirSpeed) stats_.peakAirSpeed = spd;

  // Single continuous human air-strafe curve (no mid-drop left-right wiggle!)
  const float wishErr = angleDiff (s.wishYaw, s.viewYaw);
  int dir = strafeDir_;
  if (std::fabs (wishErr) > 8.0f) {
    dir = (wishErr >= 0.0f) ? -1 : 1; // GoldSrc: +yaw is left (A = -side), -yaw is right (D = +side)
    strafeDir_ = dir;
  } else if (preferDirectionSwitch && s.now >= strafeSwitchAt_ && !tightLanding) {
    strafeDir_ = -strafeDir_;
    dir = strafeDir_;
    strafeSwitchAt_ = s.now + 0.26f + nextRand01 () * 0.12f;
  }

  // Exact GoldSrc PM_AirAccelerate optimal lead & smooth human mouse sweep
  const float velYaw = (spd > 20.0f) ? yawFrom2D (s.velocity.x, s.velocity.y) : s.viewYaw;
  const float leadDeg = exactGoldSrcOptimalLeadDeg (spd, s.airAccelerate, s.maxSpeed, dt);
  const float optDegPerSec = clampf (optimalAirStrafeYawRateDeg (spd, s.airAccelerate, s.maxSpeed, dt), 140.0f, 285.0f);

  const float masteryScale = lerp (0.80f, 1.0f, s.skillMastery);
  float yawStep = 0.0f;
  if (tightLanding) {
    const float carveRate = clampf (optDegPerSec * 1.05f, 140.0f, 285.0f) * masteryScale;
    yawStep = clampf (wishErr * 0.40f, -carveRate * dt, carveRate * dt);
  } else {
    const float idealYaw = wrapAngle180 (velYaw + static_cast<float> (dir) * leadDeg);
    const float alignErr = angleDiff (idealYaw, s.viewYaw);
    const float arcStep = (dir > 0 ? -1.0f : 1.0f) * optDegPerSec * dt * masteryScale;
    yawStep = alignErr * 0.65f + arcStep * 0.35f;
    if (std::fabs (alignErr) < 3.5f) {
      yawStep = arcStep;
    }
  }

  out.overrideForward = true;
  out.overrideSide = true;
  out.forward = 0.0f; // Critical GoldSrc rule: release W during air strafe!
  out.side = static_cast<float> (dir) * s.maxSpeed;

  if (!s.enemyVisible) {
    out.applyYawDelta = true;
    out.yawDelta = clampf (yawStep, -14.0f, 14.0f);
  }

  // Exact GoldSrc sync quality: how closely current viewYaw matches the theoretical optimal lead angle
  const float signedOff = angleDiff (s.viewYaw, velYaw);
  const float idealOff = static_cast<float> (dir) * leadDeg;
  const float offErr = std::fabs (signedOff - idealOff);
  const float sync = clampf (1.0f - offErr / 32.0f, 0.40f, 1.0f);
  out.strafeSyncQuality = sync;
  ++stats_.airStrafeTicks;
  stats_.airStrafeSyncSum += sync;
}

bool ProMovementController::tryAirborneMovement (const MovementSensor &s, MovementCommand &out) noexcept {
  if (s.onGround || s.inWater || s.onLadder) return false;
  const float spd = horizontalSpeed (s.velocity);

  // Mid-Air AWP Pre-Draw: when bhopping/dropping with Knife toward a contested corner,
  // switch to AWP in late air so the deploy animation finishes right on touchdown!
  if (s.hasSniperInInventory && s.weaponClass == WeaponMoveClass::Knife &&
      (s.approachingCombatCorner || s.enemySuspectedNear || s.hearingEnemy) &&
      s.velocity.z < 60.0f && s.heightAboveGround <= 52.0f) {
    out.requestPrimaryPreDraw = true;
  }

  // 0. OBSTACLE / WINDOW CLIMB: keep full forward drive + IN_DUCK throughout the jump arc
  const bool climbingObstacle = (active_ == MoveTechnique::DuckJump) || s.baseDuck ||
                                (s.obstacleHeightAhead >= 18.0f) || (s.narrowSpace && spd < 175.0f);
  if (climbingObstacle && !s.enemyVisible) {
    out.overrideForward = true;
    out.overrideSide = true;
    out.forward = s.maxSpeed;
    out.side = 0.0f;
    out.pressDuck = true;
    out.clearDuck = false;
    out.activeTechnique = MoveTechnique::DuckJump;
    return true;
  }

  // A. WALL STRAFING: Airborne parallel to a close wall (< 36u)
  if (!s.enemyVisible && !s.narrowSpace && (s.leftWallDist < 36.0f || s.rightWallDist < 36.0f) && spd > 140.0f && s.skillMastery >= 0.45f) {
    const int towardWall = (s.rightWallDist < s.leftWallDist) ? 1 : -1;
    out.overrideForward = true;
    out.overrideSide = true;
    out.forward = s.maxSpeed * 0.25f;
    out.side = static_cast<float> (towardWall) * s.maxSpeed;
    const float dt = clampf (s.dt, 0.005f, 0.05f);
    out.applyYawDelta = true;
    out.yawDelta = -static_cast<float> (towardWall) * clampf (95.0f * dt, -5.0f, 5.0f);
    if (active_ != MoveTechnique::WallStrafe) {
      startTechnique (MoveTechnique::WallStrafe, s.now, 0.45f);
    }
    out.activeTechnique = MoveTechnique::WallStrafe;
    return true;
  }

  // B. PRECISION LANDING: Late-air micro-alignment when approaching a small platform/crate
  if (s.velocity.z < -40.0f && s.heightAboveGround > 2.0f && s.heightAboveGround <= 30.0f &&
      (s.narrowSpace || s.obstacleHeightAhead > 18.0f)) {
    executeAirStrafe (s, out, false, true);
    out.pressDuck = true;
    if (active_ != MoveTechnique::PrecisionLanding) {
      startTechnique (MoveTechnique::PrecisionLanding, s.now, 0.25f);
    }
    out.activeTechnique = MoveTechnique::PrecisionLanding;
    return true;
  }

  // C. BHOP DROP / WEIRD JUMP landing preparation (e.g. Inferno Balcony Drop -> zero-loss bhop landing!)
  if ((bhopDropArmed_ || weirdJumpArmed_) && !s.narrowSpace && !s.baseDuck && s.velocity.z < -60.0f && s.heightAboveGround <= 14.0f) {
    out.clearDuck = true;
    out.pressJump = true;
    const MoveTechnique tech = weirdJumpArmed_ ? MoveTechnique::WeirdJump : MoveTechnique::BhopDrop;
    if (active_ != tech) {
      startTechnique (tech, s.now, 0.30f);
    }
    recordTechnique (MoveTechnique::JumpTiming);
    // Chain directly into BhopChain upon balcony drop touchdown when rotating fast
    if (!weirdJumpArmed_ && s.bhopChainAllowed && s.skillMastery >= 0.55f) {
      bhopChainActive_ = true;
      bhopChainUntil_ = s.now + 2.2f;
    }
    out.activeTechnique = tech;
    return true;
  }

  // D. CONTINUOUS BHOP CHAIN IN AIR: release IN_JUMP mid-air so GoldSrc oldbuttons clears for exact 1-frame ground hop!
  if (bhopChainActive_ && s.now < bhopChainUntil_ && !s.enemyVisible && !s.narrowSpace) {
    const float wishErr = std::fabs (angleDiff (s.wishYaw, s.viewYaw));
    executeAirStrafe (s, out, wishErr <= 28.0f, wishErr > 28.0f);
    if (s.heightAboveGround > 8.0f) {
      out.clearJump = true; // Critical GoldSrc bhop rule: IN_JUMP must be 0 before touchdown!
    }
    if (s.hasSniperInInventory && !s.approachingCombatCorner && !s.enemySuspectedNear) {
      out.requestKnifeForBhop = true;
    }
    out.activeTechnique = MoveTechnique::BhopChain;
    return true;
  }

  // E. LONG JUMP / STRAFE JUMP / AIR CONTROL / AIR STRAFE
  const bool isLongJump = (active_ == MoveTechnique::LongJump);
  const bool isStrafeJump = (active_ == MoveTechnique::StrafeJump);
  const float wishErr = std::fabs (angleDiff (s.wishYaw, s.viewYaw));

  if ((isLongJump || active_ == MoveTechnique::DuckJump) && s.velocity.z < 40.0f && s.heightAboveGround < 46.0f) {
    out.pressDuck = true;
  }

  if ((wishErr > 10.0f || active_ == MoveTechnique::AirControl) && !s.enemyVisible) {
    executeAirStrafe (s, out, false, true);
    if (active_ != MoveTechnique::AirControl) {
      startTechnique (MoveTechnique::AirControl, s.now, 0.35f);
    }
    out.activeTechnique = MoveTechnique::AirControl;
  } else {
    const bool isDrop = (s.velocity.z < 0.0f && !prevOnGround_ && active_ != MoveTechnique::StrafeJump);
    executeAirStrafe (s, out, !isDrop && isStrafeJump, false);
    if (isLongJump) {
      out.activeTechnique = MoveTechnique::LongJump;
    } else if (isStrafeJump) {
      out.activeTechnique = MoveTechnique::StrafeJump;
    } else {
      if (active_ != MoveTechnique::AirStrafe) {
        startTechnique (MoveTechnique::AirStrafe, s.now, 0.40f);
      }
      out.activeTechnique = MoveTechnique::AirStrafe;
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// 5. Ground Mechanics: Continuous Bhop Chain, Stand-Up Ground Strafe (SGS),
//    Pre-Strafe, Edge Jump, Long Jump, Duck Jump, Double Duck, Duck Tap,
//    Bhop Drop, Weird Jump, Silent Walk/Drop
// ---------------------------------------------------------------------------
bool ProMovementController::tryGroundMechanics (const MovementSensor &s, MovementCommand &out) noexcept {
  if (!s.onGround || s.inWater || s.onLadder || s.hasProgressBar || s.hasBombTask || s.holdingSpot) {
    return false;
  }

  const float spd = horizontalSpeed (s.velocity);
  const float dt = clampf (s.dt, 0.005f, 0.05f);

  // Pre-Peek AWP Draw on ground when approaching a contested corner with Knife
  if (s.hasSniperInInventory && s.weaponClass == WeaponMoveClass::Knife &&
      (s.approachingCombatCorner || s.enemySuspectedNear || s.hearingEnemy)) {
    out.requestPrimaryPreDraw = true;
    bhopChainActive_ = false;
  }

  // Continue active Double Duck cadence (~45ms duck, ~70ms release, ~60ms duck)
  if (active_ == MoveTechnique::DoubleDuck && s.now < techEnd_) {
    const float elapsed = s.now - techStart_;
    if (elapsed < 0.055f || (elapsed >= 0.125f && elapsed < 0.190f)) {
      out.pressDuck = true;
    } else {
      out.clearDuck = true;
    }
    out.activeTechnique = MoveTechnique::DoubleDuck;
    return true;
  }

  // Continue active Duck Tap (~50ms brief pulse)
  if (active_ == MoveTechnique::DuckTap && s.now < techEnd_) {
    out.pressDuck = true;
    out.activeTechnique = MoveTechnique::DuckTap;
    return true;
  }

  // A. SILENT WALK: Authentic CS 1.6 quiet footstep threshold (<= 0.51 * maxSpeed ~ 127 u/s)
  if (s.stealthIntent > 0.58f && !s.enemyVisible && s.urgency < 0.72f) {
    if (s.distToLedgeAhead < 38.0f && s.dropHeightAhead >= 45.0f && s.dropHeightAhead <= 190.0f) {
      out.overrideForward = true;
      out.overrideSide = true;
      out.forward = clampf (s.baseForward, -s.maxSpeed * 0.44f, s.maxSpeed * 0.44f);
      out.side = clampf (s.baseSide, -s.maxSpeed * 0.44f, s.maxSpeed * 0.44f);
      out.pressDuck = true;
      if (active_ != MoveTechnique::SilentDrop) {
        startTechnique (MoveTechnique::SilentDrop, s.now, 0.45f);
      }
      out.activeTechnique = MoveTechnique::SilentDrop;
      return true;
    }

    if (s.skillMastery >= 0.45f && spd > 70.0f && !s.narrowSpace && s.now >= duckCooldownUntil_ &&
        s.brainDoubleDuckProb > 0.62f && !recentlyUsed (MoveTechnique::DoubleDuck)) {
      duckCooldownUntil_ = s.now + 4.5f + nextRand01 () * 4.0f;
      startTechnique (MoveTechnique::DoubleDuck, s.now, 0.20f);
      out.pressDuck = true;
      out.activeTechnique = MoveTechnique::DoubleDuck;
      return true;
    }

    out.overrideForward = true;
    out.overrideSide = true;
    const float walkCap = s.maxSpeed * 0.50f;
    out.forward = clampf (s.baseForward, -walkCap, walkCap);
    out.side = clampf (s.baseSide, -walkCap, walkCap);
    if (!s.baseJump) out.clearJump = true;
    if (active_ != MoveTechnique::SilentWalk) {
      recordTechnique (MoveTechnique::SilentWalk);
      active_ = MoveTechnique::SilentWalk;
    }
    ++stats_.silentWalkTicks;
    out.activeTechnique = MoveTechnique::SilentWalk;
    return true;
  }

  // B. LEDGE / GAP MECHANICS: Pre-Strafe -> Edge Jump -> Long Jump, or Bhop Drop / Weird Jump
  if (s.distToLedgeAhead < 110.0f && s.dropHeightAhead >= 42.0f && !s.enemyVisible && !s.narrowSpace && !s.baseDuck) {
    const bool isWeirdJumpDrop = (s.dropHeightAhead >= 48.0f && s.dropHeightAhead <= 110.0f &&
                                  s.distToLedgeAhead <= 32.0f && s.gapWidthAhead >= 50.0f &&
                                  s.gapWidthAhead <= 125.0f && spd >= 170.0f && s.skillMastery >= 0.50f);
    if (!isWeirdJumpDrop && s.gapWidthAhead >= 72.0f && s.now >= jumpCooldownUntil_) {
      if (s.distToLedgeAhead <= 18.0f) {
        out.pressJump = true;
        out.overrideForward = true;
        out.overrideSide = true;
        out.forward = 0.0f;
        out.side = static_cast<float> (preStrafeDir_) * s.maxSpeed;
        jumpCooldownUntil_ = s.now + 0.55f;
        preStrafeReady_ = false;
        recordTechnique (MoveTechnique::EdgeJump);
        startTechnique (MoveTechnique::LongJump, s.now, 0.72f);
        out.activeTechnique = MoveTechnique::LongJump;
        return true;
      } else if (s.distToLedgeAhead <= 95.0f && spd >= 140.0f) {
        if (!preStrafeReady_) {
          preStrafeReady_ = true;
          preStrafeDir_ = (s.leftWallDist > s.rightWallDist) ? -1 : 1;
        }
        out.overrideForward = true;
        out.overrideSide = true;
        out.forward = s.maxSpeed;
        out.side = static_cast<float> (preStrafeDir_) * s.maxSpeed;
        out.applyYawDelta = true;
        out.yawDelta = -static_cast<float> (preStrafeDir_) * clampf (95.0f * dt, -5.5f, 5.5f);
        if (active_ != MoveTechnique::PreStrafe) {
          startTechnique (MoveTechnique::PreStrafe, s.now, 0.42f);
        }
        out.activeTechnique = MoveTechnique::PreStrafe;
        return true;
      }
    }

    if (s.dropHeightAhead >= 48.0f && s.dropHeightAhead <= 160.0f && s.distToLedgeAhead <= 42.0f && spd >= 170.0f) {
      out.clearJump = true;
      if (s.hasSniperInInventory && !s.approachingCombatCorner) {
        out.requestKnifeForBhop = true; // Balcony drop with Knife for max air-strafe speed
      }
      if (s.gapWidthAhead >= 50.0f && s.skillMastery >= 0.50f) {
        weirdJumpArmed_ = true;
        bhopDropArmed_ = false;
        if (active_ != MoveTechnique::WeirdJump) startTechnique (MoveTechnique::WeirdJump, s.now, 0.80f);
        out.activeTechnique = MoveTechnique::WeirdJump;
      } else {
        bhopDropArmed_ = true;
        weirdJumpArmed_ = false;
        if (active_ != MoveTechnique::BhopDrop) startTechnique (MoveTechnique::BhopDrop, s.now, 0.75f);
        out.activeTechnique = MoveTechnique::BhopDrop;
      }
      return true;
    }
  }

  // C. OBSTACLE CLEARANCE: Duck Jump (38..64u crate/ledge) & Duck Tap (18..38u low step)
  if (s.obstacleHeightAhead >= 38.0f && s.obstacleHeightAhead <= 64.0f && s.now >= jumpCooldownUntil_) {
    out.pressJump = true;
    out.pressDuck = true;
    jumpCooldownUntil_ = s.now + 0.55f;
    startTechnique (MoveTechnique::DuckJump, s.now, 0.45f);
    out.activeTechnique = MoveTechnique::DuckJump;
    return true;
  }
  if (s.obstacleHeightAhead >= 18.0f && s.obstacleHeightAhead < 38.0f && spd > 120.0f && s.now >= duckCooldownUntil_) {
    duckCooldownUntil_ = s.now + 0.65f;
    startTechnique (MoveTechnique::DuckTap, s.now, 0.055f);
    out.pressDuck = true;
    out.activeTechnique = MoveTechnique::DuckTap;
    return true;
  }

  // D. Stairs are ascended cleanly at normal run/walk speed (zero 7.4Hz SGS duck-spam convulsions in FPV!)
  if (s.onStairs && !s.enemyVisible) {
    active_ = MoveTechnique::NormalRun;
    out.activeTechnique = MoveTechnique::NormalRun;
    return false;
  }

  // E. DISCIPLINED HUMAN LANDING HOP (max 1 spontaneous hop with Knife only; never auto-bhop scripts or rifle chains!)
  const bool openRotate = !s.enemyVisible && !s.enemySuspectedNear && !s.hearingEnemy &&
                          !s.narrowSpace && s.headClearance >= 96.0f &&
                          s.leftWallDist >= 44.0f && s.rightWallDist >= 44.0f;

  const bool knifeOnly = (s.weaponClass == WeaponMoveClass::Knife);
  const int maxHops = (active_ == MoveTechnique::PostShotBhopEscape) ? 2 : 1;

  // Continue an active single landing hop (or 2-hop post-shot AWP escape) without 1-frame SGS speedcap duck-taps
  if (bhopChainActive_ && s.now < bhopChainUntil_ && openRotate && !s.approachingCombatCorner &&
      knifeOnly && bhopConsecutiveHops_ < maxHops && s.skillMastery >= 0.55f) {
    out.pressJump = true;
    out.clearDuck = true;
    ++bhopConsecutiveHops_;
    ++stats_.bhopChainHops;
    bhopChainActive_ = (bhopConsecutiveHops_ < maxHops);
    jumpCooldownUntil_ = s.now + 5.5f + nextRand01 () * 4.5f;
    strafeSwitchAt_ = s.now + 0.22f;
    recordTechnique (MoveTechnique::JumpTiming);
    startTechnique (MoveTechnique::BhopChain, s.now, 0.72f);
    out.activeTechnique = MoveTechnique::BhopChain;
    return true;
  } else if (bhopChainActive_ && (s.now >= bhopChainUntil_ || !openRotate || s.approachingCombatCorner || !knifeOnly || bhopConsecutiveHops_ >= maxHops)) {
    bhopChainActive_ = false;
    bhopConsecutiveHops_ = 0;
  }

  // Occasional spontaneous single hop only with Knife on wide open safe rotations (long human cooldown)
  if (openRotate && s.bhopChainAllowed && knifeOnly && !s.approachingCombatCorner &&
      spd >= s.maxSpeed * 0.88f && s.skillMastery >= 0.55f && s.now >= jumpCooldownUntil_ && groundTime_ >= 1.4f) {
    bhopChainActive_ = false;
    bhopConsecutiveHops_ = 1;
    ++stats_.bhopChainHops;
    out.pressJump = true;
    out.clearDuck = true;
    jumpCooldownUntil_ = s.now + 5.5f + nextRand01 () * 4.5f;
    strafeSwitchAt_ = s.now + 0.22f;
    startTechnique (MoveTechnique::BhopChain, s.now, 0.72f);
    out.activeTechnique = MoveTechnique::BhopChain;
    return true;
  }

  // F. SPONTANEOUS STRAFE JUMP with Knife only on urgent open rotations (never spammed!)
  if (openRotate && knifeOnly && s.urgency >= 0.68f && spd >= s.maxSpeed * 0.90f &&
      s.skillMastery >= 0.50f && s.now >= jumpCooldownUntil_ && groundTime_ >= 1.4f) {
    if (std::fabs (angleDiff (s.wishYaw, s.viewYaw)) < 16.0f && nextRand01 () < 0.22f) {
      out.pressJump = true;
      jumpCooldownUntil_ = s.now + 6.0f + nextRand01 () * 5.0f;
      strafeSwitchAt_ = s.now + 0.22f;
      startTechnique (MoveTechnique::StrafeJump, s.now, 0.62f);
      out.activeTechnique = MoveTechnique::StrafeJump;
      return true;
    }
  }

  active_ = MoveTechnique::NormalRun;
  out.activeTechnique = MoveTechnique::NormalRun;
  return false;
}

// ---------------------------------------------------------------------------
// 6. Realistic Fluid Smoothing & Acceleration Transition Filter
// ---------------------------------------------------------------------------
void ProMovementController::applySmoothMomentum (const MovementSensor &s, MovementCommand &out) noexcept {
  const float dt = clampf (s.dt, 0.005f, 0.05f);
  const bool crisp = (out.activeTechnique != MoveTechnique::NormalRun &&
                      out.activeTechnique != MoveTechnique::NormalWalk &&
                      out.activeTechnique != MoveTechnique::SilentWalk &&
                      out.activeTechnique != MoveTechnique::SilentDrop);

  const float targetFwd = out.overrideForward ? out.forward : s.baseForward;
  const float targetSide = out.overrideSide ? out.side : s.baseSide;

  if (crisp) {
    smoothFwd_ = targetFwd;
    smoothSide_ = targetSide;
  } else {
    const float alpha = 1.0f - std::exp (-dt * 24.0f);
    smoothFwd_ = lerp (smoothFwd_, targetFwd, alpha);
    smoothSide_ = lerp (smoothSide_, targetSide, alpha);
    if (out.overrideForward) out.forward = clampf (smoothFwd_, -s.maxSpeed, s.maxSpeed);
    if (out.overrideSide) out.side = clampf (smoothSide_, -s.maxSpeed, s.maxSpeed);
  }

  if (out.applyYawDelta) {
    const float yawAlpha = 1.0f - std::exp (-dt * 32.0f);
    smoothYawDelta_ = lerp (smoothYawDelta_, out.yawDelta, yawAlpha);
    out.yawDelta = clampf (smoothYawDelta_, -14.0f, 14.0f);
  } else {
    smoothYawDelta_ *= 0.5f;
  }
}

// ---------------------------------------------------------------------------
// Main Tick Update
// ---------------------------------------------------------------------------
MovementCommand ProMovementController::update (const MovementSensor &s) noexcept {
  MovementCommand out {};
  ++stats_.totalTicks;

  const float dt = clampf (s.dt, 0.005f, 0.05f);
  const float spd = horizontalSpeed (s.velocity);

  if (s.onGround) {
    if (!prevOnGround_) {
      airTime_ = 0.0f;
      peakFallSpeed_ = 0.0f;
      bhopDropArmed_ = false;
      weirdJumpArmed_ = false;
      if (active_ == MoveTechnique::EdgeBug || active_ == MoveTechnique::JumpBug ||
          active_ == MoveTechnique::AirStrafe || active_ == MoveTechnique::AirControl ||
          active_ == MoveTechnique::WallStrafe || active_ == MoveTechnique::PrecisionLanding ||
          active_ == MoveTechnique::LongJump || active_ == MoveTechnique::StrafeJump) {
        finishTechnique (s.now, 0.10f);
      }
    }
    groundTime_ += dt;
  } else {
    if (prevOnGround_) {
      groundTime_ = 0.0f;
      strafeSwitchAt_ = s.now + 0.16f;
    }
    airTime_ += dt;
    if (-s.velocity.z > peakFallSpeed_) peakFallSpeed_ = -s.velocity.z;
  }

  // Priority-ordered autonomous evaluation:
  // 1. KZ Fall Survival (EdgeBug / JumpBug / SilentDrop)
  // 2. Ladder Mastery (LadderStrafe / LadderJump)
  // 3. Tactical Combat Movement (PostShotBhopEscape / CounterStrafe / all 9 Peeks / DynamicDirChange / AdvancedCrouch)
  // 4. Airborne Mechanics (WallStrafe / PrecisionLanding / BhopDrop / WeirdJump / BhopChain / AirControl / AirStrafe)
  // 5. Ground Mechanics (SilentWalk / PreStrafe / EdgeJump / LongJump / DuckJump / DoubleDuck / DuckTap / GroundStrafeSGS / BhopChain / StrafeJump / MomentumPreserve)
  if (!tryKzFallSurvival (s, out)) {
    if (!tryLadderMovement (s, out)) {
      if (!tryCombatMovement (s, out)) {
        if (!tryAirborneMovement (s, out)) {
          tryGroundMechanics (s, out);
        }
      }
    }
  }

  applySmoothMomentum (s, out);

  // Absolute safety guardrail: never jump during AWP/AK-47/M4A1 active duel
  if (s.enemyVisible && s.forbidDuelJump) {
    out.pressJump = false;
    out.clearJump = true;
  }

  prevOnGround_ = s.onGround;
  prevSpeed2d_ = spd;
  return out;
}

// ---------------------------------------------------------------------------
// ProMovementManager
// ---------------------------------------------------------------------------
void ProMovementManager::resetAll () noexcept {
  for (int i = 0; i < kMaxSlots; ++i) {
    slots_[static_cast<size_t> (i)].reset (static_cast<uint32_t> (i + 1));
  }
}

void ProMovementManager::resetSlot (int slot, uint32_t seed) noexcept {
  if (slot < 0 || slot >= kMaxSlots) return;
  slots_[static_cast<size_t> (slot)].reset (seed);
}

void ProMovementManager::onRoundStart () noexcept {
  for (auto &c : slots_) c.onRoundStart ();
}

MovementCommand ProMovementManager::update (int slot, const MovementSensor &s) noexcept {
  if (slot < 0 || slot >= kMaxSlots) return {};
  return slots_[static_cast<size_t> (slot)].update (s);
}

const ProMovementController *ProMovementManager::controller (int slot) const noexcept {
  if (slot < 0 || slot >= kMaxSlots) return nullptr;
  return &slots_[static_cast<size_t> (slot)];
}

MovementStats ProMovementManager::aggregateStats () const noexcept {
  MovementStats agg {};
  for (const auto &c : slots_) {
    const auto &st = c.stats ();
    agg.totalTicks += st.totalTicks;
    agg.airStrafeTicks += st.airStrafeTicks;
    agg.airStrafeSyncSum += st.airStrafeSyncSum;
    agg.edgeBugTriggers += st.edgeBugTriggers;
    agg.jumpBugTriggers += st.jumpBugTriggers;
    agg.counterStrafeStops += st.counterStrafeStops;
    agg.peekSequences += st.peekSequences;
    agg.silentWalkTicks += st.silentWalkTicks;
    agg.bhopChainHops += st.bhopChainHops;
    agg.sgsPulses += st.sgsPulses;
    agg.postShotEscapes += st.postShotEscapes;
    if (st.peakAirSpeed > agg.peakAirSpeed) agg.peakAirSpeed = st.peakAirSpeed;
    for (size_t i = 0; i < agg.techniqueCounts.size (); ++i) {
      agg.techniqueCounts[i] += st.techniqueCounts[i];
    }
  }
  return agg;
}

} // namespace rbcc::pro_move
