// AiBo 6.0.0 — Legends Pro Movement Tech Engine (v4)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_pro_tech.h"

#include <algorithm>
#include <cmath>

namespace rbcc::pro_tech {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;

inline float clampf (float v, float lo, float hi) noexcept {
  return std::isfinite (v) ? (v < lo ? lo : (v > hi ? hi : v)) : lo;
}

} // namespace

float LegendsProTechController::wrapAngle180 (float deg) noexcept {
  if (!std::isfinite (deg)) return 0.0f;
  float a = std::fmod (deg, 360.0f);
  if (a > 180.0f) a -= 360.0f;
  if (a < -180.0f) a += 360.0f;
  return a;
}

float LegendsProTechController::angleDiff (float target, float current) noexcept {
  return wrapAngle180 (target - current);
}

void LegendsProTechController::reset (uint32_t seed) noexcept {
  rng_ = seed ? (seed * 2654435761u ^ 0xA5A5A5A5u) : 0xA5A5A5A5u;
  onRoundStart ();
  stats_ = ProTechStats {};
}

void LegendsProTechController::onRoundStart () noexcept {
  mode_ = TechMode::None;
  jiggleStart_ = -10.0f;
  jiggleCooldownUntil_ = 0.0f;
  ladderBoostUntil_ = -10.0f;
  ladderStrafeSign_ = (rng_ & 1u) ? 1.0f : -1.0f;
  wideSwingStart_ = -10.0f;
  wideSwingEnd_ = -10.0f;
  wideSwingCooldownUntil_ = 0.0f;
  duckTuckUntil_ = -10.0f;
  jbArmed_ = false;
  jbTriggeredThisFall_ = false;
  silentDropActive_ = false;
  ljUseCountJump_ = false;
  ljCountDuckDone_ = false;
  ljLaunched_ = false;
  ljStart_ = -10.0f;
  ljStrafeSwitchAt_ = 0.0f;
  ljCooldownUntil_ = 0.0f;
}

ProTechCommand LegendsProTechController::update (const ProTechSensor &s) noexcept {
  ProTechCommand out {};
  const float maxSpd = clampf (s.maxSpeed, 150.0f, 400.0f);
  const float speed2d = std::hypot (s.velX, s.velY);
  const float skill = clampf (s.skill, 0.0f, 1.0f);

  if (s.onGround) {
    jbArmed_ = false;
    jbTriggeredThisFall_ = false;
    silentDropActive_ = false;
    if (ljLaunched_ && (s.now - ljStart_) > 0.22f) {
      ljLaunched_ = false;
      mode_ = TechMode::None;
      ljCooldownUntil_ = s.now + 0.55f;
    }
  }

  // =========================================================================
  // #3: FAST LADDER CLIMB (W+A / W+D diagonal 1.41x) & TOP EXIT BOOST
  // =========================================================================
  if (s.onLadder) {
    mode_ = TechMode::FastLadder;
    out.active = true;
    out.overrideMove = true;
    out.overrideYaw = true;
    out.overridePitch = true;

    const float sideSign = (s.cornerPeekDir >= 0.0f) ? 1.0f : -1.0f;
    ladderStrafeSign_ = sideSign;

    // GoldSrc fast-ladder physics: face ~42 deg away from ladder normal, look up -52 deg (or down +52 deg),
    // and hold W + A/D simultaneously to combine forward & lateral climb vectors (~1.41x climb speed).
    const float intoLadderYaw = wrapAngle180 (s.ladderNormalYaw + 180.0f);
    out.targetYaw = wrapAngle180 (intoLadderYaw + sideSign * 42.0f);
    out.targetPitch = s.ladderGoingUp ? -52.0f : 52.0f;
    out.forward = maxSpd;
    out.side = -sideSign * maxSpd; // W+A (side=-maxSpd) when angled +42 deg, W+D when angled -42 deg

    // Top Exit Boost: within 22u of ladder top while climbing up -> pop jump + forward momentum burst
    if (s.ladderGoingUp && s.ladderDistToTop <= 22.0f) {
      out.pressJump = true;
      out.mode = TechMode::LadderExitBoost;
      mode_ = TechMode::LadderExitBoost;
      ladderBoostUntil_ = s.now + 0.26f;
      ++stats_.ladderExitBoosts;
    } else {
      out.mode = TechMode::FastLadder;
      ++stats_.fastLadderTicks;
    }
    return out;
  }

  if (s.now < ladderBoostUntil_ && !s.onGround) {
    out.active = true;
    out.overrideMove = true;
    out.forward = maxSpd;
    out.side = ladderStrafeSign_ * maxSpd * 0.45f;
    out.clearJump = true;
    out.mode = TechMode::LadderExitBoost;
    mode_ = TechMode::LadderExitBoost;
    return out;
  }

  // =========================================================================
  // #5: JUMPBUG (JB) & SILENT DROP (Zero Fall Damage & Zero Landing Noise)
  // =========================================================================
  if (!s.onGround && s.velZ < -140.0f) {
    // Lethal / damaging fall height (> 185u or velZ <= -510 u/s) -> Jumpbug!
    const bool lethalFall = (s.dropHeight >= 185.0f || s.velZ <= -510.0f);
    if (lethalFall && !jbTriggeredThisFall_) {
      jbArmed_ = true;
    }
    if (jbArmed_ && !jbTriggeredThisFall_) {
      out.active = true;
      out.mode = TechMode::Jumpbug;
      mode_ = TechMode::Jumpbug;
      // Exact GoldSrc Jumpbug window: hold duck while descending, then at 1.5..5.5u above ground
      // simultaneously release IN_DUCK + press IN_JUMP to reset vertical velocity without fall damage!
      if (s.heightAboveGround <= 5.5f && s.heightAboveGround >= 0.5f && !s.oldJumpHeld) {
        out.clearDuck = true;
        out.pressDuck = false;
        out.pressJump = true;
        out.clearJump = false;
        jbTriggeredThisFall_ = true;
        ++stats_.jumpbugsTriggered;
      } else {
        out.pressDuck = true;
        out.clearDuck = false;
        out.clearJump = true;
      }
      return out;
    }

    // Non-lethal silent drop (64..185u): crouch-tuck right before touchdown then release to silence landing
    const bool mediumDrop = (s.dropHeight >= 64.0f && s.dropHeight < 185.0f && s.velZ <= -220.0f);
    if (mediumDrop && !s.enemyVisible) {
      out.active = true;
      out.mode = TechMode::SilentDrop;
      mode_ = TechMode::SilentDrop;
      if (!silentDropActive_) {
        silentDropActive_ = true;
        ++stats_.silentDropsTriggered;
      }
      if (s.heightAboveGround <= 18.0f && s.heightAboveGround > 3.5f) {
        out.pressDuck = true;
        out.clearDuck = false;
      } else if (s.heightAboveGround <= 3.5f) {
        out.clearDuck = true;
        out.pressDuck = false;
      }
      return out;
    }
  }

  // =========================================================================
  // #6: LONGJUMP (LJ) / COUNTJUMP (CJ) FOR WIDE GAPS (140..245u)
  // =========================================================================
  const bool validGap = (s.gapWidthAhead >= 140.0f && s.gapWidthAhead <= 245.0f && s.gapLandingOk && !s.enemyVisible);
  if (ljLaunched_ || mode_ == TechMode::LongJump || mode_ == TechMode::CountJump) {
    const float elapsed = s.now - ljStart_;
    if (elapsed > 1.15f) {
      ljLaunched_ = false;
      mode_ = TechMode::None;
      ljCooldownUntil_ = s.now + 0.50f;
    } else if (!ljLaunched_) {
      // Ground pre-strafe + optional CountJump duck-tap before takeoff
      out.active = true;
      out.overrideMove = true;
      out.mode = ljUseCountJump_ ? TechMode::CountJump : TechMode::LongJump;
      if (ljUseCountJump_ && !ljCountDuckDone_ && elapsed >= 0.06f && elapsed < 0.11f) {
        out.pressDuck = true;
        out.forward = maxSpd;
        out.side = static_cast<float> (ljStrafeDir_) * maxSpd;
        ljCountDuckDone_ = true;
        return out;
      }
      const bool readyTakeoff = (speed2d >= maxSpd * 1.06f && elapsed >= 0.08f) || elapsed >= 0.15f;
      if (readyTakeoff && s.onGround && !s.oldJumpHeld) {
        out.pressJump = true;
        out.clearDuck = true;
        out.forward = 0.0f;
        out.side = static_cast<float> (ljStrafeDir_) * maxSpd;
        ljLaunched_ = true;
        ljStrafeSwitchAt_ = s.now + 0.14f;
        return out;
      }
      out.forward = maxSpd;
      out.side = static_cast<float> (ljStrafeDir_) * maxSpd;
      out.clearJump = true;
      return out;
    } else if (!s.onGround) {
      // Airborne multi-strafe across wide gap + landing duck-tuck
      if (s.now >= ljStrafeSwitchAt_) {
        ljStrafeDir_ = -ljStrafeDir_;
        ljStrafeSwitchAt_ = s.now + 0.135f;
      }
      const float velYaw = (speed2d > 25.0f) ? (std::atan2 (s.velY, s.velX) * kRadToDeg) : s.wishYaw;
      out.active = true;
      out.overrideMove = true;
      out.overrideYaw = true;
      out.forward = 0.0f;
      out.side = static_cast<float> (ljStrafeDir_) * maxSpd;
      out.targetYaw = wrapAngle180 (velYaw + static_cast<float> (ljStrafeDir_) * 14.0f);
      out.clearJump = true;
      if (s.velZ < -60.0f && s.heightAboveGround < 34.0f) {
        out.pressDuck = true; // Landing duck-tuck extends reach by ~16u
      }
      out.mode = ljUseCountJump_ ? TechMode::CountJump : TechMode::LongJump;
      return out;
    }
  } else if (validGap && s.onGround && s.now >= ljCooldownUntil_ && speed2d >= maxSpd * 0.72f) {
    ljUseCountJump_ = (s.gapWidthAhead >= 195.0f); // Use CountJump for extra-wide gaps >= 195u
    ljCountDuckDone_ = false;
    ljLaunched_ = false;
    ljStart_ = s.now;
    ljStrafeDir_ = ((s.botSeed & 1u) != 0u) ? 1 : -1;
    mode_ = ljUseCountJump_ ? TechMode::CountJump : TechMode::LongJump;
    if (ljUseCountJump_) ++stats_.countJumpsStarted;
    else ++stats_.longJumpsStarted;

    out.active = true;
    out.overrideMove = true;
    out.forward = maxSpd;
    out.side = static_cast<float> (ljStrafeDir_) * maxSpd;
    out.clearJump = true;
    out.mode = mode_;
    return out;
  }

  // =========================================================================
  // #4B: MID-AIR CROSSING DUCK-TUCK (Shrink/lift hitbox across fire lines)
  // =========================================================================
  if (!s.onGround && s.crossingFireLine && s.heightAboveGround > 10.0f) {
    if (s.now >= duckTuckUntil_) {
      duckTuckUntil_ = s.now + 0.14f;
      ++stats_.midAirDuckTucks;
    }
    out.active = true;
    out.pressDuck = true;
    out.clearDuck = false;
    out.mode = TechMode::MidAirDuckTuck;
    mode_ = TechMode::MidAirDuckTuck;
    return out;
  }

  // =========================================================================
  // #2: SELF-LEARNED & PERSONALIZED JIGGLE / SHOULDER PEEK (Supports Double-Jiggle & Crouch-Peek)
  // =========================================================================
  if (mode_ == TechMode::JigglePeek) {
    const float elapsed = s.now - jiggleStart_;
    const float totalDur = jiggleOutDur_ + jiggleBackDur_;
    if (!s.onGround) {
      mode_ = TechMode::None;
      jiggleCooldownUntil_ = s.now + 0.55f;
    } else if (elapsed >= totalDur) {
      if (jiggleBeatsLeft_ > 1) {
        // Double-Jiggle Feint: launch 2nd crisp shoulder flash!
        --jiggleBeatsLeft_;
        jiggleStart_ = s.now;
        out.active = true;
        out.overrideMove = true;
        out.forward = 0.0f;
        out.side = jiggleDir_ * maxSpd;
        out.holdFire = true;
        out.mode = TechMode::JigglePeek;
        return out;
      }
      mode_ = TechMode::None;
      jiggleCooldownUntil_ = s.now + (s.peekStyle == 5u ? 1.10f : 0.65f);
    } else {
      out.active = true;
      out.overrideMove = true;
      out.forward = 0.0f;
      // Outward quick shoulder flash (learned per bot!), then instant counter-strafe snap back into cover
      out.side = (elapsed < jiggleOutDur_) ? (jiggleDir_ * maxSpd) : (-jiggleDir_ * maxSpd);
      if (jiggleCrouchPop_ && elapsed < jiggleOutDur_) {
        out.pressDuck = true;
      }
      out.holdFire = true; // Bait shot & gather info; don't commit mid-jiggle
      out.mode = TechMode::JigglePeek;
      return out;
    }
  } else if (s.onGround && !s.enemyVisible && s.enemySuspected && s.nearCover &&
             s.distToCorner <= 84.0f && s.now >= jiggleCooldownUntil_ &&
             (s.enemyHasAwp || (s.jiggleEagerness >= 0.30f && (skill >= 0.25f || s.learnedJiggleOutDur > 0.0f)))) {
    mode_ = TechMode::JigglePeek;
    jiggleStart_ = s.now;
    const float baseOut = (s.learnedJiggleOutDur > 0.02f) ? s.learnedJiggleOutDur : (s.enemyHasAwp ? 0.095f : 0.115f);
    const float baseBack = (s.learnedJiggleBackDur > 0.02f) ? s.learnedJiggleBackDur : 0.135f;
    jiggleOutDur_ = clampf (s.enemyHasAwp ? (baseOut * 0.88f) : baseOut, 0.055f, 0.165f);
    jiggleBackDur_ = clampf (baseBack, 0.085f, 0.185f);
    jiggleDir_ = (s.cornerPeekDir >= 0.0f) ? 1.0f : -1.0f;
    rng_ ^= rng_ << 13u; rng_ ^= rng_ >> 17u; rng_ ^= rng_ << 5u;
    const float u01 = static_cast<float> (rng_ & 0xFFFFu) / 65535.0f;
    jiggleBeatsLeft_ = (s.peekStyle == 2u || u01 < s.doubleJiggleChance) ? 2 : 1;
    jiggleCrouchPop_ = (s.peekStyle == 4u || (u01 * 1.15f < s.crouchPeekChance));
    ++stats_.jigglePeeks;

    out.active = true;
    out.overrideMove = true;
    out.forward = 0.0f;
    out.side = jiggleDir_ * maxSpd;
    if (jiggleCrouchPop_) out.pressDuck = true;
    out.holdFire = true;
    out.mode = TechMode::JigglePeek;
    return out;
  }

  // =========================================================================
  // #4A: SELF-LEARNED & PERSONALIZED WIDE-SWING / FERRARI PEEK
  // =========================================================================
  if (mode_ == TechMode::WideSwing) {
    if (s.now >= wideSwingEnd_ || !s.onGround) {
      mode_ = TechMode::None;
      wideSwingCooldownUntil_ = s.now + (s.peekStyle == 3u ? 1.05f : 1.40f);
    } else {
      const float rem = wideSwingEnd_ - s.now;
      out.active = true;
      out.overrideMove = true;
      out.forward = maxSpd * 0.22f;
      // Last 55ms: crisp opposite-key counter-strafe brake to zero velocity for instant headshot
      if (rem <= 0.055f) {
        out.side = -wideSwingDir_ * maxSpd;
        out.forward = 0.0f;
        out.holdFire = true;
      } else {
        out.side = wideSwingDir_ * maxSpd;
        out.holdFire = false;
      }
      out.mode = TechMode::WideSwing;
      return out;
    }
  } else if (s.onGround && s.enemyVisible && !s.enemyHasAwp && s.distToCorner <= 96.0f &&
             s.now >= wideSwingCooldownUntil_ &&
             (s.wideSwingEagerness >= 0.35f && (skill >= 0.25f || s.learnedWideSwingDur > 0.0f))) {
    mode_ = TechMode::WideSwing;
    wideSwingStart_ = s.now;
    const float swingDur = (s.learnedWideSwingDur > 0.10f) ? clampf (s.learnedWideSwingDur, 0.20f, 0.44f) : 0.31f;
    wideSwingEnd_ = s.now + swingDur;
    wideSwingDir_ = (s.cornerPeekDir >= 0.0f) ? 1.0f : -1.0f;
    ++stats_.wideSwings;

    out.active = true;
    out.overrideMove = true;
    out.forward = maxSpd * 0.22f;
    out.side = wideSwingDir_ * maxSpd;
    out.mode = TechMode::WideSwing;
    return out;
  }

  mode_ = TechMode::None;
  return out;
}

} // namespace rbcc::pro_tech
