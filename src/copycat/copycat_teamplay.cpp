// AiBo 6.0.0 — Legends Teamplay & Anti-Predictability Engine (v7)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_teamplay.h"

#include <algorithm>
#include <cmath>

namespace rbcc::teamplay {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

} // namespace

LegendsTeamplayCoordinator &LegendsTeamplayCoordinator::instance () noexcept {
  static LegendsTeamplayCoordinator inst {};
  return inst;
}

void LegendsTeamplayCoordinator::resetAll () noexcept {
  currentRound_ = 1u;
  compromisedSpots_ = {};
  compromisedCursor_ = 0u;
  executeRoles_.fill (ExecuteRole::None);
  executeActive_ = false;
  executeGoTime_ = -100.0f;
  postPlantRoles_.fill (PostPlantRole::None);
  postPlantActive_ = false;
  doubleSwingTriggered_ = false;
  stats_ = TeamplayStats {};
}

void LegendsTeamplayCoordinator::onNewRound (uint32_t roundNumber) noexcept {
  currentRound_ = (roundNumber > 0u) ? roundNumber : (currentRound_ + 1u);
  // Prune compromised spots older than 3 rounds
  for (auto &spot : compromisedSpots_) {
    if (spot.valid && currentRound_ > spot.roundRecorded &&
        (currentRound_ - spot.roundRecorded) > kAntiPrefireMemoryRounds) {
      spot.valid = false;
    }
  }
  executeRoles_.fill (ExecuteRole::None);
  executeActive_ = false;
  executeGoTime_ = -100.0f;
  postPlantRoles_.fill (PostPlantRole::None);
  postPlantActive_ = false;
  doubleSwingTriggered_ = false;
}

// ============================================================================
// #18: DYNAMIC OFF-ANGLE & ANTI-PREFIRE MEMORY (3 Rounds -> 65-115u Shift)
// ============================================================================
void LegendsTeamplayCoordinator::recordCompromisedSpot (uint8_t team, const Vec &origin) noexcept {
  CompromisedSpot s {};
  s.team = team;
  s.origin = origin;
  s.roundRecorded = currentRound_;
  s.valid = true;
  compromisedSpots_[compromisedCursor_ % kMaxCompromisedSpots] = s;
  ++compromisedCursor_;
}

OffAngleDecision LegendsTeamplayCoordinator::evaluateOffAngle (uint8_t team, const Vec &plannedHold, const Vec &lookTarget, uint32_t seed) noexcept {
  OffAngleDecision out {};
  out.adjustedHoldOrigin = plannedHold;

  bool compromised = false;
  for (const auto &spot : compromisedSpots_) {
    if (!spot.valid || spot.team != team) continue;
    if (currentRound_ > spot.roundRecorded && (currentRound_ - spot.roundRecorded) > kAntiPrefireMemoryRounds) continue;
    const float dx = plannedHold.x - spot.origin.x;
    const float dy = plannedHold.y - spot.origin.y;
    if (std::hypot (dx, dy) <= 95.0f) {
      compromised = true;
      break;
    }
  }
  if (!compromised) return out;

  // Compute lateral unit vector perpendicular to hold sightline
  float fx = lookTarget.x - plannedHold.x;
  float fy = lookTarget.y - plannedHold.y;
  const float len = std::hypot (fx, fy);
  if (len < 1.0f) {
    fx = 1.0f;
    fy = 0.0f;
  } else {
    fx /= len;
    fy /= len;
  }
  const float rx = -fy;
  const float ry =  fx;

  // Deterministic 65..115u lateral/diagonal off-angle shift based on round + bot seed
  const uint32_t h = (seed ^ (currentRound_ * 2654435761u)) * 2246822519u;
  const float u01 = static_cast<float> (h & 0xFFFFu) / 65535.0f;
  const float shiftDist = kMinOffAngleShift + u01 * (kMaxOffAngleShift - kMinOffAngleShift); // 65..115u
  const float sideSign = ((h >> 16u) & 1u) ? 1.0f : -1.0f;
  // Slight diagonal pullback (0.94 lateral, -0.34 back) keeps a strong unexpected off-angle
  const float dirX = rx * sideSign * 0.94f - fx * 0.34f;
  const float dirY = ry * sideSign * 0.94f - fy * 0.34f;
  const float dLen = std::max (std::hypot (dirX, dirY), 1e-4f);

  out.shifted = true;
  out.shiftDistance = shiftDist;
  out.adjustedHoldOrigin = Vec (
    plannedHold.x + (dirX / dLen) * shiftDist,
    plannedHold.y + (dirY / dLen) * shiftDist,
    plannedHold.z
  );
  ++stats_.offAngleShifts;
  return out;
}

// ============================================================================
// #19: SYNCHRONIZED 3-2-1 SITE EXECUTE & FAKE-SITE SPLIT + LATE LURKER
// ============================================================================
void LegendsTeamplayCoordinator::planSiteExecute (const std::vector<int> &aliveTerroristSlots, int targetSite, float executeAtTime, bool enableFakeSplit) noexcept {
  executeRoles_.fill (ExecuteRole::None);
  executeTargetSite_ = targetSite;
  executeGoTime_ = executeAtTime;
  executeActive_ = !aliveTerroristSlots.empty ();
  if (!executeActive_) return;

  const size_t n = aliveTerroristSlots.size ();
  for (size_t i = 0; i < n; ++i) {
    const int slot = aliveTerroristSlots[i];
    if (slot < 0 || static_cast<size_t> (slot) >= kMaxSlots) continue;
    ExecuteRole role = ExecuteRole::Trade;
    if (i == 0) {
      role = ExecuteRole::Entry;
    } else if (i == 1) {
      role = ExecuteRole::Support;
    } else if (i == 2) {
      role = ExecuteRole::Trade;
    } else if (i == n - 1 && n >= 4) {
      role = ExecuteRole::LateLurker;
    } else if (enableFakeSplit) {
      role = ExecuteRole::FakeSquad;
    } else {
      role = ExecuteRole::Trade;
    }
    executeRoles_[static_cast<size_t> (slot)] = role;
  }
  ++stats_.siteExecutesPlanned;
}

ExecuteOrder LegendsTeamplayCoordinator::getExecuteOrder (int botSlot, float now) const noexcept {
  ExecuteOrder out {};
  if (!executeActive_ || botSlot < 0 || static_cast<size_t> (botSlot) >= kMaxSlots) return out;

  const ExecuteRole role = executeRoles_[static_cast<size_t> (botSlot)];
  if (role == ExecuteRole::None) return out;

  out.role = role;
  out.targetSite = (role == ExecuteRole::FakeSquad) ? (1 - executeTargetSite_) : executeTargetSite_;
  out.countdownSec = executeGoTime_ - now;

  // 3-2-1 Site Execute timing:
  // T-2.8s..T-0.5s: FakeSquad creates opposite-site noise/distraction
  // T-2.2s..T-1.2s: Support throws site smoke
  // T-0.8s..T-0.15s: Support throws pop-flash
  // T=0.0s..T+2.5s: Entry & Trade synchronized swing!
  // LateLurker: silent walk throughout execute to cut rotating CTs!
  if (role == ExecuteRole::Support) {
    out.throwSmokeNow = (out.countdownSec <= 2.2f && out.countdownSec >= 1.2f);
    out.throwFlashNow = (out.countdownSec <= 0.8f && out.countdownSec >= 0.15f);
    out.swingNow = (out.countdownSec <= -0.25f && out.countdownSec >= -2.8f);
  } else if (role == ExecuteRole::Entry || role == ExecuteRole::Trade) {
    out.swingNow = (out.countdownSec <= 0.05f && out.countdownSec >= -2.8f);
  } else if (role == ExecuteRole::FakeSquad) {
    out.createFakeNoise = (out.countdownSec <= 3.0f && out.countdownSec >= 0.4f);
  } else if (role == ExecuteRole::LateLurker) {
    out.wantSilentWalk = true;
  }
  return out;
}

// ============================================================================
// #20: POST-PLANT 90-120 DEG CROSSFIRE & PLAY-OFF-CONTACT
// ============================================================================
void LegendsTeamplayCoordinator::assignPostPlantCrossfire (const std::vector<int> &aliveTerroristSlots, const Vec &bombPos, float baseAngleDeg) noexcept {
  postPlantRoles_.fill (PostPlantRole::None);
  postPlantActive_ = aliveTerroristSlots.size () >= 2u;
  doubleSwingTriggered_ = false;
  if (!postPlantActive_) return;

  const float radius = 260.0f;
  const float crossfireSep = 105.0f; // Center of 90..120 deg crossfire window!

  for (size_t i = 0; i < aliveTerroristSlots.size (); ++i) {
    const int slot = aliveTerroristSlots[i];
    if (slot < 0 || static_cast<size_t> (slot) >= kMaxSlots) continue;
    const bool isAnchor = (i % 2u == 0u);
    postPlantRoles_[static_cast<size_t> (slot)] = isAnchor ? PostPlantRole::ContactAnchor : PostPlantRole::CrossfireBaiter;
    const float angDeg = isAnchor ? baseAngleDeg : (baseAngleDeg + crossfireSep);
    const float angRad = angDeg * kDegToRad;
    postPlantPositions_[static_cast<size_t> (slot)] = Vec (
      bombPos.x + std::cos (angRad) * radius,
      bombPos.y + std::sin (angRad) * radius,
      bombPos.z
    );
    postPlantAngles_[static_cast<size_t> (slot)] = crossfireSep;
  }
}

PostPlantOrder LegendsTeamplayCoordinator::updatePostPlant (const PostPlantSensor &s) noexcept {
  PostPlantOrder out {};
  if (!postPlantActive_ || s.botSlot < 0 || static_cast<size_t> (s.botSlot) >= kMaxSlots) return out;

  const PostPlantRole role = postPlantRoles_[static_cast<size_t> (s.botSlot)];
  if (role == PostPlantRole::None) return out;

  out.role = role;
  out.crossfirePos = postPlantPositions_[static_cast<size_t> (s.botSlot)];
  out.crossfireAngleDeg = postPlantAngles_[static_cast<size_t> (s.botSlot)];

  // Trigger synchronized double-swing when partner makes contact, defuse is heard, or bomb <= 7s!
  const bool trigger = s.partnerInContact || s.defuseHeard || (s.bombTimeLeft <= kPostPlantForceSwingBombSec);
  if (trigger) {
    if (!doubleSwingTriggered_) {
      doubleSwingTriggered_ = true;
      ++stats_.crossfireDoubleSwings;
    }
    out.stayHidden = false;
    out.doubleSwingNow = true;
  } else {
    // ContactAnchor holds line; CrossfireBaiter stays hidden off-angle until trigger!
    out.stayHidden = (role == PostPlantRole::CrossfireBaiter);
    out.doubleSwingNow = false;
  }
  return out;
}

} // namespace rbcc::teamplay
