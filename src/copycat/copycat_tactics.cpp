// AiBo 6.0.0 — Legends Game Sense & Micro-Tactics Engine (v6.1)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_tactics.h"
#include "copycat_aim.h"

#include <algorithm>
#include <cmath>

namespace rbcc::tactics {

std::array<RefragEvent, 8> LegendsTacticsController::s_recentDeaths_ {};
size_t LegendsTacticsController::s_deathCursor_ { 0u };

float LegendsTacticsController::wrapAngle180 (float deg) noexcept {
  if (!std::isfinite (deg)) return 0.0f;
  float a = std::fmod (deg, 360.0f);
  if (a > 180.0f) a -= 360.0f;
  if (a < -180.0f) a += 360.0f;
  return a;
}

float LegendsTacticsController::angleDiff (float target, float current) noexcept {
  return wrapAngle180 (target - current);
}

void LegendsTacticsController::reset () noexcept {
  onRoundStart ();
  stats_ = TacticsStats {};
}

void LegendsTacticsController::onRoundStart () noexcept {
  flashState_ = FlashTurnState::Idle;
  lastFlashToken_ = 0u;
  flashSavedYaw_ = 0.0f;
  flashSavedPitch_ = 0.0f;
  flashAwayYaw_ = 0.0f;
  flashHoldUntil_ = -10.0f;
  flashCooldownUntil_ = 0.0f;
  popFlashSwingAt_ = -10.0f;
  popFlashSwingUntil_ = -10.0f;
  utilityCooldownUntil_ = 0.0f;
  isolateRepositionUntil_ = -10.0f;
  defusePhase_ = ClutchDefusePhase::None;
  defusePhaseStart_ = -10.0f;
  fakeDefuseDone_ = false;
}

void LegendsTacticsController::resetTeamDeaths () noexcept {
  s_recentDeaths_ = {};
  s_deathCursor_ = 0u;
}

void LegendsTacticsController::recordTeammateDeath (uint8_t team, const Vec &deathPos, const Vec &killerPos, float now) noexcept {
  RefragEvent ev {};
  ev.team = team;
  ev.deathPos = deathPos;
  ev.killerPos = killerPos;
  ev.timestamp = now;
  ev.valid = true;
  s_recentDeaths_[s_deathCursor_ % s_recentDeaths_.size ()] = ev;
  ++s_deathCursor_;
}

// ============================================================================
// #12: ANTI-FLASH TURN-AWAY (162 deg ballistic flick @ ~1350 deg/s + snap-back)
// ============================================================================
AntiFlashCommand LegendsTacticsController::updateAntiFlash (const AntiFlashSensor &s) noexcept {
  AntiFlashCommand out {};
  const float dt = std::clamp (std::isfinite (s.dt) ? s.dt : 0.01f, 0.004f, 0.05f);
  const float maxStep = kAntiFlashTurnRateDegPerSec * dt;

  if (flashState_ == FlashTurnState::Idle) {
    if (s.flashVisible && s.flashDist <= 560.0f && s.now >= flashCooldownUntil_) {
      flashState_ = FlashTurnState::TurningAway;
      lastFlashToken_ = s.flashToken;
      flashSavedYaw_ = s.currentYaw;
      flashSavedPitch_ = std::clamp (s.currentPitch, -25.0f, 25.0f);
      // Choose shortest 162 deg turn direction away from flashYaw
      const float rel = angleDiff (s.flashYaw, s.currentYaw);
      const float dir = (rel >= 0.0f) ? -1.0f : 1.0f;
      flashAwayYaw_ = wrapAngle180 (s.flashYaw + dir * kAntiFlashTurnDeg);
      flashHoldUntil_ = s.now + 0.30f;
      ++stats_.antiFlashFlicks;
    } else {
      return out;
    }
  }

  if (flashState_ == FlashTurnState::TurningAway) {
    const float diff = angleDiff (flashAwayYaw_, s.currentYaw);
    const float step = std::clamp (diff, -maxStep, maxStep);
    out.active = true;
    out.targetYaw = wrapAngle180 (s.currentYaw + step);
    out.targetPitch = std::clamp (s.currentPitch, -8.0f, 8.0f);
    out.suppressFire = true;
    out.state = FlashTurnState::TurningAway;
    if (std::fabs (diff) <= std::max (maxStep, 4.0f)) {
      out.targetYaw = flashAwayYaw_;
      flashState_ = FlashTurnState::HoldingAway;
      flashHoldUntil_ = s.now + 0.22f;
    }
    return out;
  }

  if (flashState_ == FlashTurnState::HoldingAway) {
    out.active = true;
    out.targetYaw = flashAwayYaw_;
    out.targetPitch = std::clamp (s.currentPitch, -8.0f, 8.0f);
    out.suppressFire = true;
    out.state = FlashTurnState::HoldingAway;
    if (s.now >= flashHoldUntil_ || !s.flashVisible) {
      flashState_ = FlashTurnState::SnappingBack;
      ++stats_.antiFlashSnapBacks;
    }
    return out;
  }

  if (flashState_ == FlashTurnState::SnappingBack) {
    const float diff = angleDiff (flashSavedYaw_, s.currentYaw);
    const float step = std::clamp (diff, -maxStep, maxStep);
    out.active = true;
    out.targetYaw = wrapAngle180 (s.currentYaw + step);
    out.targetPitch = flashSavedPitch_;
    out.suppressFire = (std::fabs (diff) > 12.0f);
    out.state = FlashTurnState::SnappingBack;
    if (std::fabs (diff) <= std::max (maxStep, 3.0f)) {
      out.targetYaw = flashSavedYaw_;
      flashState_ = FlashTurnState::Idle;
      flashCooldownUntil_ = s.now + 0.45f;
    }
    return out;
  }

  return out;
}

// ============================================================================
// #13: CS 1.6 WALLBANG FOLLOW-UP & SOUND-SPAM
// ============================================================================
WallbangCommand LegendsTacticsController::evaluateWallbang (const WallbangSensor &s) noexcept {
  WallbangCommand out {};
  if (s.enemyVisible) return out;

  // Priority 1: Follow-up wallbang continuation right after enemy ducks behind thin cover
  const float sinceSeen = s.now - s.lastEnemySeenAt;
  if (sinceSeen >= 0.02f && sinceSeen <= 1.15f && s.coverPenetrable) {
    const float dist = distance (s.selfEyes, s.lastEnemyPos);
    if (dist <= 1400.0f && plausibleWall (s.weapon, s.coverMaterial, s.coverThickness, dist)) {
      out.shouldSpam = true;
      out.isSoundSpam = false;
      out.aimPoint = s.lastEnemyPos;
      ++stats_.wallbangContinuations;
      return out;
    }
  }

  // Priority 2: Directional sound-spam through thin wall toward recent enemy sound origin
  const float sinceSound = s.now - s.soundHeardAt;
  if (s.soundHeard && sinceSound >= 0.0f && sinceSound <= 0.75f && s.soundWallPenetrable) {
    const float dist = distance (s.selfEyes, s.soundOrigin);
    if (dist >= 64.0f && dist <= 780.0f && plausibleWall (s.weapon, s.coverMaterial, s.coverThickness, dist)) {
      out.shouldSpam = true;
      out.isSoundSpam = true;
      out.aimPoint = Vec (s.soundOrigin.x, s.soundOrigin.y, s.soundOrigin.z + 14.0f);
      ++stats_.soundSpams;
      return out;
    }
  }

  return out;
}

// ============================================================================
// #14: PRO POP-FLASH (ANTI-RUSH & BOUNCE + SWING) & HE FINISHER
// ============================================================================
UtilityCommand LegendsTacticsController::evaluateUtility (const UtilitySensor &s) noexcept {
  UtilityCommand out {};

  // Active post-pop-flash coordinated swing window
  if (s.now >= popFlashSwingAt_ && s.now <= popFlashSwingUntil_) {
    out.action = UtilityAction::PopFlashSwing;
    out.swingNow = true;
    return out;
  }

  if (s.enemyVisible || s.now < utilityCooldownUntil_) return out;

  // 1. Anti-Rush Counter-Flash when >= 2 enemies rush a choke
  if (s.hasFlash && s.enemyRushCount >= 2) {
    out.action = UtilityAction::AntiRushCounterFlash;
    out.throwTarget = s.chokePos;
    utilityCooldownUntil_ = s.now + 3.5f;
    ++stats_.popFlashes;
    return out;
  }

  // 2. HE Finisher on wounded/low-HP opponent tucked behind cover
  const float sinceSeen = s.now - s.lastEnemySeenAt;
  if (s.hasHe && s.lastEnemyHp > 0 && s.lastEnemyHp <= 45 && sinceSeen >= 0.15f && sinceSeen <= 3.5f) {
    const float dist = distance (s.selfEyes, s.lastEnemyCoverPos);
    if (dist >= 160.0f && dist <= 880.0f) {
      out.action = UtilityAction::HeFinisher;
      out.throwTarget = s.lastEnemyCoverPos;
      utilityCooldownUntil_ = s.now + 4.0f;
      ++stats_.heFinishers;
      return out;
    }
  }

  // 3. Bounce Pop-Flash followed immediately by coordinated swing
  if (s.hasFlash && s.nearCornerWithBounceWall && sinceSeen >= 0.20f && sinceSeen <= 4.0f) {
    out.action = UtilityAction::BouncePopFlash;
    out.throwTarget = s.bouncePoint;
    popFlashSwingAt_ = s.now + 0.55f;
    popFlashSwingUntil_ = s.now + 1.45f;
    utilityCooldownUntil_ = s.now + 4.5f;
    ++stats_.popFlashes;
    return out;
  }

  return out;
}

// ============================================================================
// #15: INSTANT REFRAG SYNC (< 0.6s Trade-Kill Response)
// ============================================================================
RefragDecision LegendsTacticsController::evaluateRefrag (uint8_t team, const Vec &selfPos, float now) noexcept {
  RefragDecision best {};
  float bestElapsed = 999.0f;
  for (const auto &ev : s_recentDeaths_) {
    if (!ev.valid || ev.team != team) continue;
    const float elapsed = now - ev.timestamp;
    if (elapsed < 0.0f || elapsed > kRefragWindowSec) continue;
    const float d = distance (selfPos, ev.deathPos);
    if (d <= kRefragMaxDist && elapsed < bestElapsed) {
      bestElapsed = elapsed;
      best.active = true;
      best.tradeTargetPos = ev.killerPos;
      best.elapsedSinceDeath = elapsed;
    }
  }
  if (best.active) {
    ++stats_.refragsTriggered;
  }
  return best;
}

// ============================================================================
// #16: 1vX CLUTCH BRAIN & FAKE-DEFUSE TAP (0.25s) -> BAIT (2.2s) + SMOKE-STICK
// ============================================================================
void LegendsTacticsController::onClutchKill (float now) noexcept {
  isolateRepositionUntil_ = now + 1.15f;
}

ClutchCommand LegendsTacticsController::updateClutch (const ClutchSensor &s) noexcept {
  ClutchCommand out {};
  const bool isClutch = (s.aliveFriends == 0 && s.aliveEnemies >= 1);
  out.isClutch = isClutch;
  if (!isClutch) {
    defusePhase_ = ClutchDefusePhase::None;
    return out;
  }

  // Ice-in-Veins aim steadiness during 1vX clutch
  out.iceInVeins = true;

  // Sound discipline: silent walk when approaching enemy/site in 1vX unless urgent defuse
  const float defuseNeeded = s.hasDefuseKit ? 5.2f : 10.2f;
  const bool urgentBomb = s.bombPlanted && s.team == 1u && (s.bombTimeLeft <= defuseNeeded + 3.5f);
  out.wantSilentWalk = !s.enemyVisible && !urgentBomb && (s.distToNearestEnemy <= 1100.0f);

  // Post-kill 1v1 isolation reposition when more enemies remain
  out.isolateReposition = (s.now < isolateRepositionUntil_) && !s.enemyVisible && (s.aliveEnemies >= 1);

  // CT Defuse Intelligence (Smoke-Stick vs Fake-Defuse Tap 0.25s -> Bait 2.2s)
  if (s.team == 1u && s.bombPlanted && s.atBomb) {
    // 1. Smoke-Stick: if smoke covers the bomb, stick the full defuse immediately!
    if (s.smokeOnBomb) {
      if (defusePhase_ != ClutchDefusePhase::SmokeStick) {
        defusePhase_ = ClutchDefusePhase::SmokeStick;
        defusePhaseStart_ = s.now;
        ++stats_.smokeStickDefuses;
      }
      out.defusePhase = ClutchDefusePhase::SmokeStick;
      out.pressUseDefuse = true;
      out.freeFromObjectiveLock = false;
      return out;
    }

    // 2. Fake-Defuse Tap (0.25s) -> Bait (2.2s, freed from objective lock to aim & shoot!)
    const bool hasTimeForFake = (s.bombTimeLeft >= defuseNeeded + kFakeDefuseTapSec + kFakeDefuseBaitSec + 1.0f);
    if (!fakeDefuseDone_ && !s.enemyVisible && hasTimeForFake && defusePhase_ == ClutchDefusePhase::None) {
      defusePhase_ = ClutchDefusePhase::FakeTap;
      defusePhaseStart_ = s.now;
      ++stats_.fakeDefuseTaps;
    }

    if (defusePhase_ == ClutchDefusePhase::FakeTap) {
      const float elapsed = s.now - defusePhaseStart_;
      if (elapsed < kFakeDefuseTapSec) {
        out.defusePhase = ClutchDefusePhase::FakeTap;
        out.pressUseDefuse = true;
        out.freeFromObjectiveLock = false;
        return out;
      }
      // Transition from 0.25s Tap -> 2.2s Bait!
      defusePhase_ = ClutchDefusePhase::BaitHold;
      defusePhaseStart_ = s.now;
      fakeDefuseDone_ = true;
    }

    if (defusePhase_ == ClutchDefusePhase::BaitHold) {
      const float elapsed = s.now - defusePhaseStart_;
      if (elapsed < kFakeDefuseBaitSec && (s.bombTimeLeft > defuseNeeded + 0.6f)) {
        out.defusePhase = ClutchDefusePhase::BaitHold;
        out.pressUseDefuse = false;
        out.freeFromObjectiveLock = true; // Freed from objective lock -> bot can immediately aim & shoot!
        return out;
      }
      defusePhase_ = ClutchDefusePhase::RealDefuse;
      defusePhaseStart_ = s.now;
    }

    // 3. Real committed defuse
    out.defusePhase = ClutchDefusePhase::RealDefuse;
    out.pressUseDefuse = !s.enemyVisible;
    out.freeFromObjectiveLock = s.enemyVisible;
  } else if (defusePhase_ == ClutchDefusePhase::BaitHold) {
    const float elapsed = s.now - defusePhaseStart_;
    if (elapsed < kFakeDefuseBaitSec) {
      out.defusePhase = ClutchDefusePhase::BaitHold;
      out.pressUseDefuse = false;
      out.freeFromObjectiveLock = true;
    } else {
      defusePhase_ = ClutchDefusePhase::None;
    }
  }

  return out;
}

} // namespace rbcc::tactics
