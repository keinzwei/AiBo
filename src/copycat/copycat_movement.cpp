// AiBo 5.5 — Complete Pro Movement System Implementation (GoldSrc / CS 1.6 Physics)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_movement.h"
#include <algorithm>
#include <cmath>

namespace rbcc::pro_move {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kGoldSrcAirWishCap = 30.0f; // Classic CS 1.6 sv_airaccelerate wishspeed cap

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
    case WeaponMoveClass::Sniper: return 24.0f;
    case WeaponMoveClass::Rifle: return 34.0f;
    case WeaponMoveClass::Deagle: return 46.0f;
    case WeaponMoveClass::Pistol: return 65.0f;
    case WeaponMoveClass::SmgShotgun: return 115.0f;
    case WeaponMoveClass::Knife:
    case WeaponMoveClass::Utility:
    default: return 250.0f;
  }
}

float ProMovementController::optimalAirStrafeYawRateDeg (float speed2d, float airAccel, float maxWish, float dt) noexcept {
  // GoldSrc PM_AirAccelerate optimal turn angle per tick:
  // wishspeed is capped at 30 u/s; optimal angle between wishdir and vel keeps
  // dot(vel, wishdir) <= (30 - airAccel * maxWish * dt), maximizing speed gain.
  const float v = std::max (speed2d, 120.0f);
  const float accelStep = clampf (airAccel * std::min (maxWish, 250.0f) * clampf (dt, 0.004f, 0.05f), 4.0f, 28.0f);
  const float optimalRad = std::atan2 (kGoldSrcAirWishCap - accelStep * 0.35f, v);
  // Convert to deg/s scaled smoothly for human mouse arcs (115..290 deg/s)
  const float degPerSec = (optimalRad * kRadToDeg) / std::max (dt, 0.008f) * 0.22f;
  return clampf (degPerSec, 95.0f, 275.0f);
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
// 1. KZ / HNS Fall Survival: Edge Bug, Jump Bug, Silent Drop
// ---------------------------------------------------------------------------
bool ProMovementController::tryKzFallSurvival (const MovementSensor &s, MovementCommand &out) noexcept {
  if (s.onGround || s.inWater || s.onLadder) return false;
  const float vz = s.velocity.z;
  if (vz > -320.0f) return false;

  // GoldSrc fall damage begins around vz <= -580 u/s (~220u drop).
  const bool lethalOrHighFall = (vz <= -430.0f || peakFallSpeed_ >= 450.0f);
  const float dt = clampf (s.dt, 0.005f, 0.05f);
  const float timeToImpact = (vz < -10.0f) ? (s.heightAboveGround / (-vz)) : 9.9f;

  // A. EDGE BUG: High-speed fall with a reachable lower ledge/edge lip.
  // Steer air-strafe smoothly onto the 4u edge lip and DO NOT hold duck on contact.
  if (lethalOrHighFall && s.hasEdgeBugLip && s.heightAboveGround > 4.0f && s.heightAboveGround <= 96.0f && s.skillMastery >= 0.45f) {
    const float dx = s.edgeBugTarget.x - s.origin.x;
    const float dy = s.edgeBugTarget.y - s.origin.y;
    const float targetYaw = yawFrom2D (dx, dy);
    const float diff = angleDiff (targetYaw, s.viewYaw);
    out.overrideForward = true;
    out.overrideSide = true;
    out.forward = 0.0f;
    out.side = (diff >= 0.0f ? -1.0f : 1.0f) * s.maxSpeed;
    if (!s.enemyVisible) {
      out.applyYawDelta = true;
      out.yawDelta = clampf (diff * 0.35f, -240.0f * dt, 240.0f * dt);
    }
    out.clearDuck = true;
    out.clearJump = true;
    if (active_ != MoveTechnique::EdgeBug) {
      ++stats_.edgeBugTriggers;
      startTechnique (MoveTechnique::EdgeBug, s.now, 0.45f);
    }
    out.activeTechnique = MoveTechnique::EdgeBug;
    return true;
  }

  // B. JUMP BUG: High-speed fall toward flat ground (no edge lip).
  // Hold IN_DUCK in late air, then release IN_DUCK + press IN_JUMP in the exact 2..16u pre-impact window.
  if (lethalOrHighFall && s.heightAboveGround <= 84.0f && s.skillMastery >= 0.40f) {
    if (active_ != MoveTechnique::JumpBug) {
      ++stats_.jumpBugTriggers;
      startTechnique (MoveTechnique::JumpBug, s.now, 0.50f);
    }
    if (s.heightAboveGround <= 18.0f || timeToImpact <= dt * 2.2f) {
      // Exact GoldSrc Jump Bug trigger frame: uncrouch + jump simultaneously
      out.clearDuck = true;
      out.pressJump = true;
    } else {
      // Prepare ducked hull in late fall
      out.pressDuck = true;
      out.clearJump = true;
    }
    out.activeTechnique = MoveTechnique::JumpBug;
    return true;
  }

  // C. SILENT DROP: Stealth active during medium drop (45..190u) — tuck crouch cleanly on landing
  // and trim excess horizontal velocity to reduce drop sound and keep precision landing.
  if (s.stealthIntent > 0.50f && s.heightAboveGround <= 56.0f && !lethalOrHighFall) {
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
    out.pressDuck = true; // Clean lip clearance onto upper platform
    jumpCooldownUntil_ = s.now + 0.45f;
    startTechnique (MoveTechnique::LadderJump, s.now, 0.35f);
    out.activeTechnique = MoveTechnique::LadderJump;
    return true;
  }

  // B. LADDER STRAFING: Diagonal W + A/D (~42 deg yaw offset) for ~1.41x GoldSrc climb speed.
  // Disabled when stealthIntent is high (silent ladder climb uses slow walk instead).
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
    // Slight upward pitch (~-32 deg in GoldSrc negative-up convention) maximizes vertical ladder vector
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
// 3. Professional Tactical Combat Movement
// ---------------------------------------------------------------------------
void ProMovementController::executeCounterStrafe (const MovementSensor &s, MovementCommand &out) noexcept {
  float fwdVel = 0.0f, sideVel = 0.0f;
  velocityToLocal (s.velocity, s.viewYaw, fwdVel, sideVel);
  const float spd = horizontalSpeed (s.velocity);
  const float accThresh = accurateSpeedThreshold (s.weaponClass);

  out.overrideForward = true;
  out.overrideSide = true;
  if (spd > accThresh) {
    // Crisp opposite-key braking proportional to velocity direction
    out.forward = (std::fabs (fwdVel) > 18.0f) ? (-signf (fwdVel) * s.maxSpeed) : 0.0f;
    out.side = (std::fabs (sideVel) > 18.0f) ? (-signf (sideVel) * s.maxSpeed) : 0.0f;
    out.holdFireForAccuracy = (s.weaponClass == WeaponMoveClass::Rifle ||
                               s.weaponClass == WeaponMoveClass::Sniper ||
                               s.weaponClass == WeaponMoveClass::Deagle);
    if (active_ != MoveTechnique::CounterStrafe) {
      ++stats_.counterStrafeStops;
      startTechnique (MoveTechnique::CounterStrafe, s.now, 0.14f);
    }
  } else {
    out.forward = 0.0f;
    out.side = 0.0f;
    out.holdFireForAccuracy = false;
  }
  out.activeTechnique = MoveTechnique::CounterStrafe;
}

MoveTechnique ProMovementController::chooseBestPeek (const MovementSensor &s) noexcept {
  // Contextual autonomous peek selection (never repetitive):
  // 1. Punish enemy miss/reload immediately -> CounterPeek
  if (s.enemyRecentlyMissedOrReload) return MoveTechnique::CounterPeek;

  // 2. Enemy flashed/vulnerable or close-range aggressive push -> WideSwing
  if (s.enemyFlashedOrVuln || (s.aggression > 0.65f && s.enemyDist < 620.0f && !recentlyUsed (MoveTechnique::WideSwing))) {
    return MoveTechnique::WideSwing;
  }

  // 3. Enemy sniper suspected holding angle -> bait with ShoulderPeek, JigglePeek, or JumpPeek
  if (s.enemySniperSuspected) {
    const float r = nextRand01 ();
    if (r < 0.42f && !recentlyUsed (MoveTechnique::ShoulderPeek)) return MoveTechnique::ShoulderPeek;
    if (r < 0.78f && !recentlyUsed (MoveTechnique::JigglePeek)) return MoveTechnique::JigglePeek;
    if (!s.forbidDuelJump && s.weaponClass != WeaponMoveClass::Sniper && !recentlyUsed (MoveTechnique::JumpPeek)) {
      return MoveTechnique::JumpPeek;
    }
    return MoveTechnique::ShoulderPeek;
  }

  // 4. Tactical info / multi-angle clearing at medium-long range
  if (s.caution > 0.58f && s.enemyDist > 520.0f) {
    if (!recentlyUsed (MoveTechnique::TightAnglePeek)) return MoveTechnique::TightAnglePeek;
    if (!recentlyUsed (MoveTechnique::JigglePeek)) return MoveTechnique::JigglePeek;
  }

  // 5. Mid-range rifle/SMG duel -> mix StrafePeek, CrouchPeek, WideSwing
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
  const float dir = static_cast<float> (peekSide_); // +1 right, -1 left
  out.overrideForward = true;
  out.overrideSide = true;
  out.activeTechnique = active_;

  if (active_ == MoveTechnique::JumpPeek) {
    // Info-gathering corner jump arc: jump out perpendicular, then air-strafe U-turn back into cover.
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
      // Mid-air U-turn back into cover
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

  // Grounded peek state machine:
  // Phase 0: Expose laterally past corner
  // Phase 1: Counter-strafe brake / brief accurate shot window (or instant retreat for Shoulder/Jiggle)
  // Phase 2: Retreat back to cover (optionally arming a RePeek)
  if (peekPhase_ == 0) {
    out.forward = 0.0f; // Pure lateral exit = fastest GoldSrc angle clear
    const float speedScale = (active_ == MoveTechnique::TightAnglePeek) ? 0.68f : 1.0f;
    out.side = dir * s.maxSpeed * speedScale;
    if (active_ == MoveTechnique::CrouchPeek && (peekPhaseUntil_ - s.now) < 0.09f) {
      out.pressDuck = true;
    }
    if (s.now >= peekPhaseUntil_) {
      peekPhase_ = 1;
      if (active_ == MoveTechnique::ShoulderPeek || active_ == MoveTechnique::JigglePeek) {
        peekPhaseUntil_ = s.now + 0.09f; // Instant counter-strafe retreat
      } else if (active_ == MoveTechnique::WideSwing || active_ == MoveTechnique::CounterPeek) {
        peekPhaseUntil_ = s.now + 0.22f; // Full commit & shoot
      } else {
        peekPhaseUntil_ = s.now + 0.16f;
      }
    }
  } else if (peekPhase_ == 1) {
    if (active_ == MoveTechnique::ShoulderPeek || active_ == MoveTechnique::JigglePeek) {
      // Snap back into cover immediately
      out.forward = 0.0f;
      out.side = -dir * s.maxSpeed;
      if (s.now >= peekPhaseUntil_) {
        peekPhase_ = 2;
        peekPhaseUntil_ = s.now + 0.12f;
      }
    } else {
      // Crisp counter-strafe stop to shoot accurately
      executeCounterStrafe (s, out);
      if (active_ == MoveTechnique::CrouchPeek) out.pressDuck = true;
      out.activeTechnique = active_;
      if (s.now >= peekPhaseUntil_) {
        peekPhase_ = 2;
        peekPhaseUntil_ = s.now + 0.18f;
      }
    }
  } else {
    // Phase 2: Retreat behind cover & optionally schedule a delayed RePeek
    out.forward = 0.0f;
    out.side = -dir * s.maxSpeed * 0.92f;
    out.clearDuck = true;
    if (s.now >= peekPhaseUntil_) {
      lastPeek_ = active_;
      if ((s.enemySuspectedNear || s.enemyVisible) && s.health > 35.0f &&
          active_ != MoveTechnique::RePeek && nextRand01 () < (0.45f + 0.25f * s.aggression)) {
        pendingRePeek_ = true;
        rePeekAt_ = s.now + 0.35f + nextRand01 () * 0.45f; // Organic anti-timing delay
      }
      peekCooldownUntil_ = s.now + 0.45f + nextRand01 () * 0.35f;
      finishTechnique (s.now, 0.20f);
    }
  }
}

bool ProMovementController::tryCombatMovement (const MovementSensor &s, MovementCommand &out) noexcept {
  if (s.hasProgressBar || s.hasBombTask || s.holdingSpot) return false;
  const float spd = horizontalSpeed (s.velocity);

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

  // Initiate a tactical corner peek when near a corner with enemy suspected/heard/visible
  if (s.onGround && s.nearCorner && s.cornerCoverSide != 0 && s.now >= peekCooldownUntil_ &&
      (s.enemySuspectedNear || s.hearingEnemy || (s.enemyVisible && s.distToCover < 140.0f))) {
    // Peek AWAY from the cover wall (-cornerCoverSide)
    peekSide_ = -s.cornerCoverSide;
    const MoveTechnique chosen = chooseBestPeek (s);
    peekPhase_ = 0;
    float exposeDur = 0.16f;
    switch (chosen) {
      case MoveTechnique::ShoulderPeek: exposeDur = 0.09f + nextRand01 () * 0.03f; break;
      case MoveTechnique::JigglePeek: exposeDur = 0.12f + nextRand01 () * 0.04f; break;
      case MoveTechnique::TightAnglePeek: exposeDur = 0.15f + nextRand01 () * 0.04f; break;
      case MoveTechnique::WideSwing: exposeDur = 0.28f + nextRand01 () * 0.10f; break;
      case MoveTechnique::CounterPeek: exposeDur = 0.20f + nextRand01 () * 0.06f; break;
      case MoveTechnique::CrouchPeek: exposeDur = 0.19f + nextRand01 () * 0.05f; break;
      case MoveTechnique::JumpPeek: exposeDur = 0.12f; break;
      default: exposeDur = 0.17f + nextRand01 () * 0.05f; break;
    }
    peekPhaseUntil_ = s.now + exposeDur;
    ++stats_.peekSequences;
    startTechnique (chosen, s.now, exposeDur + 0.50f);
    executePeekSequence (s, out);
    if (s.enemyVisible && s.forbidDuelJump) out.clearJump = true;
    return true;
  }

  // Active open combat (enemy visible)
  if (s.enemyVisible && s.onGround) {
    // Knife duel is handled cleanly by close-quarters weave in ApplyMotor
    if (s.weaponClass == WeaponMoveClass::Knife) return false;

    const float accThresh = accurateSpeedThreshold (s.weaponClass);

    // 1. Counter-Strafe when preparing to fire an accuracy-sensitive weapon while moving fast
    if (s.wantsToFire && spd > accThresh + 14.0f &&
        (s.weaponClass == WeaponMoveClass::Rifle ||
         s.weaponClass == WeaponMoveClass::Sniper ||
         s.weaponClass == WeaponMoveClass::Deagle)) {
      executeCounterStrafe (s, out);
      if (s.forbidDuelJump) out.clearJump = true;
      return true;
    }

    // 2. Dynamic Direction Changes & micro-strafe between bursts (anti-predictable)
    if (s.now >= strafeSwitchAt_) {
      // Switch strafe direction organically every 0.28..0.62s
      strafeDir_ = -strafeDir_;
      strafeSwitchAt_ = s.now + 0.28f + nextRand01 () * 0.34f;
      if (active_ != MoveTechnique::DynamicDirChange) {
        startTechnique (MoveTechnique::DynamicDirChange, s.now, 0.26f);
      }
    }

    // 3. Advanced Crouch combat discipline: brief crouch commit mid-spray on rifles/SMGs (not sniper),
    // and instant uncrouch when strafing/repositioning so the bot never crab-walks.
    if (s.weaponClass != WeaponMoveClass::Sniper && s.enemyDist > 240.0f && s.enemyDist < 950.0f &&
        s.brainCrouchProb > 0.62f && s.wantsToFire && spd <= accThresh + 30.0f && s.now >= duckCooldownUntil_) {
      out.pressDuck = true;
      if (active_ != MoveTechnique::AdvancedCrouch) {
        startTechnique (MoveTechnique::AdvancedCrouch, s.now, 0.35f);
      }
      out.activeTechnique = MoveTechnique::AdvancedCrouch;
      if (s.forbidDuelJump) out.clearJump = true;
      return true;
    }

    // Uncrouch cleanly when moving laterally between bursts
    if (!s.wantsToFire && s.ducking) {
      out.clearDuck = true;
    }

    // Smooth lateral duel strafe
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
// 4. Airborne Mechanics & KZ Air Control
// ---------------------------------------------------------------------------
void ProMovementController::executeAirStrafe (const MovementSensor &s, MovementCommand &out,
                                              bool preferDirectionSwitch, bool tightLanding) noexcept {
  const float dt = clampf (s.dt, 0.005f, 0.05f);
  const float spd = horizontalSpeed (s.velocity);

  // Switch strafe side smoothly every ~0.18..0.28s for multi-strafe momentum gain
  if (preferDirectionSwitch && s.now >= strafeSwitchAt_ && !tightLanding) {
    strafeDir_ = -strafeDir_;
    strafeSwitchAt_ = s.now + 0.18f + nextRand01 () * 0.10f;
  }

  // If steering toward a specific wishYaw (Air Control / Precision Landing), pick side toward wishYaw
  const float wishErr = angleDiff (s.wishYaw, s.viewYaw);
  int dir = strafeDir_;
  if (tightLanding || std::fabs (wishErr) > 22.0f) {
    dir = (wishErr >= 0.0f) ? -1 : 1; // GoldSrc: +yaw is left (A = -side), -yaw is right (D = +side)
  }

  // Compute GoldSrc optimal air-strafe turn rate
  const float optDegPerSec = optimalAirStrafeYawRateDeg (spd, s.airAccelerate, s.maxSpeed, dt);
  // Scale human smoothness by skillMastery
  const float turnRate = optDegPerSec * lerp (0.72f, 1.0f, s.skillMastery);
  const float yawStep = (dir > 0 ? -1.0f : 1.0f) * turnRate * dt;

  out.overrideForward = true;
  out.overrideSide = true;
  out.forward = 0.0f; // Critical GoldSrc rule: release W during air strafe!
  out.side = static_cast<float> (dir) * s.maxSpeed;

  if (!s.enemyVisible) {
    out.applyYawDelta = true;
    out.yawDelta = clampf (yawStep, -14.0f, 14.0f);
  }

  // Measure GoldSrc sync quality: wishdir perpendicularity to velocity + yaw sign match
  const float velYaw = (spd > 20.0f) ? yawFrom2D (s.velocity.x, s.velocity.y) : s.viewYaw;
  const float velOff = std::fabs (angleDiff (s.viewYaw, velYaw));
  const float sync = clampf (1.0f - std::fabs (velOff - 14.0f) / 45.0f, 0.35f, 1.0f);
  out.strafeSyncQuality = sync;
  ++stats_.airStrafeTicks;
  stats_.airStrafeSyncSum += sync;
}

bool ProMovementController::tryAirborneMovement (const MovementSensor &s, MovementCommand &out) noexcept {
  if (s.onGround || s.inWater || s.onLadder) return false;
  const float spd = horizontalSpeed (s.velocity);

  // 0. OBSTACLE / WINDOW CLIMB: keep full forward drive + IN_DUCK throughout the jump arc (never let AirStrafe zero forward)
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

  // A. WALL STRAFING: Airborne parallel to a close wall (< 36u) -> angle strafe along wall normal (skip in narrow passages/windows)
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
    out.pressDuck = true; // Tuck legs for clean edge clearance
    if (active_ != MoveTechnique::PrecisionLanding) {
      startTechnique (MoveTechnique::PrecisionLanding, s.now, 0.25f);
    }
    out.activeTechnique = MoveTechnique::PrecisionLanding;
    return true;
  }

  // C. BHOP DROP / WEIRD JUMP landing preparation: arm exact landing jump window (never stand up in narrow/crouch windows)
  if ((bhopDropArmed_ || weirdJumpArmed_) && !s.narrowSpace && !s.baseDuck && s.velocity.z < -60.0f && s.heightAboveGround <= 14.0f) {
    out.clearDuck = true;
    out.pressJump = true; // Frame-accurate Jump Timing on touchdown
    const MoveTechnique tech = weirdJumpArmed_ ? MoveTechnique::WeirdJump : MoveTechnique::BhopDrop;
    if (active_ != tech) {
      startTechnique (tech, s.now, 0.30f);
    }
    recordTechnique (MoveTechnique::JumpTiming);
    out.activeTechnique = tech;
    return true;
  }

  // D. LONG JUMP / STRAFE JUMP / AIR CONTROL / AIR STRAFE
  const bool isLongJump = (active_ == MoveTechnique::LongJump);
  const bool isStrafeJump = (active_ == MoveTechnique::StrafeJump);
  const float wishErr = std::fabs (angleDiff (s.wishYaw, s.viewYaw));

  // Duck tuck in late phase of LongJump or DuckJump for extra clearance & distance
  if ((isLongJump || active_ == MoveTechnique::DuckJump) && s.velocity.z < 40.0f && s.heightAboveGround < 46.0f) {
    out.pressDuck = true;
  }

  if (wishErr > 30.0f && !s.enemyVisible) {
    // Advanced Air Control: carve smoothly around a mid-air corner toward wishYaw
    executeAirStrafe (s, out, false, true);
    if (active_ != MoveTechnique::AirControl) {
      startTechnique (MoveTechnique::AirControl, s.now, 0.35f);
    }
    out.activeTechnique = MoveTechnique::AirControl;
  } else {
    executeAirStrafe (s, out, true, false);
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
// 5. Ground Mechanics: Pre-Strafe, Edge Jump, Long Jump, Strafe Jump,
//    Duck Jump, Double Duck, Duck Tap, Bhop Drop, Weird Jump, Silent Walk/Drop
// ---------------------------------------------------------------------------
bool ProMovementController::tryGroundMechanics (const MovementSensor &s, MovementCommand &out) noexcept {
  if (!s.onGround || s.inWater || s.onLadder || s.hasProgressBar || s.hasBombTask || s.holdingSpot) {
    return false;
  }

  const float spd = horizontalSpeed (s.velocity);
  const float dt = clampf (s.dt, 0.005f, 0.05f);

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
    // If approaching a drop edge while stealthing -> Silent Drop approach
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

    // Occasional Double Duck or Duck Tap while stealth-moving for silent micro-speed/vision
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

  // B. LEDGE / GAP MECHANICS: Pre-Strafe -> Edge Jump -> Long Jump, or Bhop Drop / Weird Jump (skip on narrow crates/crouch windows)
  if (s.distToLedgeAhead < 110.0f && s.dropHeightAhead >= 42.0f && !s.enemyVisible && !s.narrowSpace && !s.baseDuck) {
    // B1. Weird Jump (WJ): medium drop (48..110u) with post-drop gap at close edge -> step off first!
    const bool isWeirdJumpDrop = (s.dropHeightAhead >= 48.0f && s.dropHeightAhead <= 110.0f &&
                                  s.distToLedgeAhead <= 32.0f && s.gapWidthAhead >= 50.0f &&
                                  s.gapWidthAhead <= 125.0f && spd >= 170.0f && s.skillMastery >= 0.50f);
    // B2. Gap across ledge -> Pre-Strafe into Edge Jump + Long Jump
    if (!isWeirdJumpDrop && s.gapWidthAhead >= 72.0f && s.now >= jumpCooldownUntil_) {
      if (s.distToLedgeAhead <= 18.0f) {
        // Exact Edge Jump takeoff frame!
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
        // Pre-Strafe curve (W + A/D with smooth 35-deg yaw build up to ~274 u/s)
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

    // B2. Drop with post-drop momentum/gap -> arm Weird Jump or Bhop Drop (step off without jumping!)
    if (s.dropHeightAhead >= 48.0f && s.dropHeightAhead <= 160.0f && s.distToLedgeAhead <= 42.0f && spd >= 170.0f) {
      out.clearJump = true; // Step off cleanly without burning jump height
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

  // C. OBSTACLE CLEARANCE: Duck Jump (42..62u crate/ledge) & Duck Tap (18..34u low step)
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

  // D. MOMENTUM PRESERVATION & STRAFE JUMP on urgent open rotations (never spammed!)
  // Only when rotating urgently in open space (knife/pistol/rifle), zero enemy nearby, and cooldown ready.
  const bool openRotate = !s.enemyVisible && !s.enemySuspectedNear && !s.hearingEnemy &&
                          !s.narrowSpace && s.headClearance >= 96.0f &&
                          s.leftWallDist >= 52.0f && s.rightWallDist >= 52.0f;
  if (openRotate && s.urgency >= 0.68f && spd >= s.maxSpeed * 0.90f &&
      s.skillMastery >= 0.50f && s.now >= jumpCooldownUntil_ && groundTime_ >= 0.45f) {
    // Check if we just landed with high speed -> Momentum Preservation bhop link (at most 1-2 hops)
    if (prevSpeed2d_ >= s.maxSpeed * 1.03f && !recentlyUsed (MoveTechnique::MomentumPreserve)) {
      out.pressJump = true;
      jumpCooldownUntil_ = s.now + 0.85f;
      startTechnique (MoveTechnique::MomentumPreserve, s.now, 0.55f);
      out.activeTechnique = MoveTechnique::MomentumPreserve;
      return true;
    }
    // Purposeful single Strafe Jump on long straightaway
    if (std::fabs (angleDiff (s.wishYaw, s.viewYaw)) < 16.0f && nextRand01 () < 0.25f) {
      out.pressJump = true;
      jumpCooldownUntil_ = s.now + 2.2f + nextRand01 () * 1.8f; // Anti-spam cooldown!
      strafeSwitchAt_ = s.now + 0.16f;
      startTechnique (MoveTechnique::StrafeJump, s.now, 0.62f);
      out.activeTechnique = MoveTechnique::StrafeJump;
      return true;
    }
  }

  // Default: Normal running (authentic CS 1.6 — normal movement is often optimal!)
  active_ = MoveTechnique::NormalRun;
  out.activeTechnique = MoveTechnique::NormalRun;
  return false;
}

// ---------------------------------------------------------------------------
// 6. Realistic Fluid Smoothing & Acceleration Transition Filter
// ---------------------------------------------------------------------------
void ProMovementController::applySmoothMomentum (const MovementSensor &s, MovementCommand &out) noexcept {
  const float dt = clampf (s.dt, 0.005f, 0.05f);
  // Crisp instant response for CounterStrafe & Peeks; silky damped transitions for normal/air/prestrafe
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
    const float yawAlpha = 1.0f - std::exp (-dt * 28.0f);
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

  // Track ground/air transitions & peak fall velocity
  if (s.onGround) {
    if (!prevOnGround_) {
      // Just landed
      airTime_ = 0.0f;
      peakFallSpeed_ = 0.0f;
      bhopDropArmed_ = false;
      weirdJumpArmed_ = false;
      if (active_ == MoveTechnique::EdgeBug || active_ == MoveTechnique::JumpBug ||
          active_ == MoveTechnique::AirStrafe || active_ == MoveTechnique::AirControl ||
          active_ == MoveTechnique::WallStrafe || active_ == MoveTechnique::PrecisionLanding ||
          active_ == MoveTechnique::LongJump || active_ == MoveTechnique::StrafeJump) {
        finishTechnique (s.now, 0.12f);
      }
    }
    groundTime_ += dt;
  } else {
    if (prevOnGround_) {
      groundTime_ = 0.0f;
      strafeSwitchAt_ = s.now + 0.18f;
    }
    airTime_ += dt;
    if (-s.velocity.z > peakFallSpeed_) peakFallSpeed_ = -s.velocity.z;
  }

  // Priority-ordered autonomous evaluation:
  // 1. KZ Fall Survival (EdgeBug / JumpBug / SilentDrop) — highest safety priority
  // 2. Ladder Mastery (LadderStrafe / LadderJump)
  // 3. Tactical Combat Movement (CounterStrafe / all 9 Peeks / DynamicDirChange / AdvancedCrouch)
  // 4. Airborne Mechanics (WallStrafe / PrecisionLanding / BhopDrop / WeirdJump / AirControl / AirStrafe)
  // 5. Ground Mechanics (SilentWalk / PreStrafe / EdgeJump / LongJump / DuckJump / DoubleDuck / DuckTap / StrafeJump / MomentumPreserve)
  if (!tryKzFallSurvival (s, out)) {
    if (!tryLadderMovement (s, out)) {
      if (!tryCombatMovement (s, out)) {
        if (!tryAirborneMovement (s, out)) {
          tryGroundMechanics (s, out);
        }
      }
    }
  }

  // Smooth transitions & anti-robotic clamping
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
    for (size_t i = 0; i < agg.techniqueCounts.size (); ++i) {
      agg.techniqueCounts[i] += st.techniqueCounts[i];
    }
  }
  return agg;
}

} // namespace rbcc::pro_move
