// AiBo 6.0.0 — APEX OMNISCIENCE Grandmaster Intelligence Engine (v9 — Self-Evolving Utility & Tactical Formations)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_omniscience.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <cstring>

namespace rbcc::omniscience {
namespace {

struct SeedLineupSpec {
  const char *mapName;
  const char *label;
  uint8_t team;
  uint8_t grenadeType;
  Vec standPos;
  float aimPitch;
  float aimYaw;
  bool jumpThrow;
};

// Initial mutable seed hypotheses across 7 classic maps.
// Unlike static databases, these evolve in pitch/yaw/confidence from real combat outcomes
// and are augmented or replaced by brand-new lineups discovered live by bots on ANY map!
const SeedLineupSpec kInitialSeedLineups[] = {
  // de_dust2
  { "de_dust2", "Dust2 T Xbox Smoke",        0u, 9u,  Vec (-480.0f, -760.0f, 128.0f), -22.5f,  78.0f, false },
  { "de_dust2", "Dust2 T Long A Pop-Flash",  0u, 25u, Vec ( 740.0f,  260.0f,   2.0f), -18.0f,  52.0f, false },
  { "de_dust2", "Dust2 T CT-Cross Smoke",    0u, 9u,  Vec (1180.0f, 1220.0f,   4.0f), -14.0f, 118.0f, false },
  { "de_dust2", "Dust2 CT Long Counter-Pop", 1u, 25u, Vec (1250.0f, 1780.0f,   4.0f), -16.0f, -96.0f, false },
  { "de_dust2", "Dust2 CT B-Tunnel Smoke",   1u, 9u,  Vec (-1460.0f, 2240.0f,  6.0f), -12.0f, -88.0f, false },
  // de_inferno
  { "de_inferno", "Inferno T Banana Car Smoke", 0u, 9u,  Vec ( 420.0f, 1480.0f, 130.0f), -20.0f,  92.0f, false },
  { "de_inferno", "Inferno T Arch Smoke",       0u, 9u,  Vec (1120.0f,  460.0f, 132.0f), -18.5f,  14.0f, false },
  { "de_inferno", "Inferno CT Banana Pop",      1u, 25u, Vec ( 520.0f, 2420.0f, 160.0f), -15.0f, -94.0f, false },
  // de_nuke
  { "de_nuke", "Nuke T Yard Wall Smoke",        0u, 9u,  Vec (-620.0f, -1120.0f, -412.0f), -24.0f, 12.0f, true  },
  { "de_nuke", "Nuke T Ramp Pop-Flash",         0u, 25u, Vec ( 420.0f,  -420.0f, -412.0f), -16.0f, -38.0f, false },
  // de_train
  { "de_train", "Train T Ivy Smoke",            0u, 9u,  Vec (-420.0f,  860.0f, -156.0f), -19.0f,  4.0f, false },
  { "de_train", "Train T A-Main Pop-Flash",     0u, 25u, Vec (-180.0f,  220.0f, -156.0f), -15.0f, -12.0f, false },
  // de_mirage
  { "de_mirage", "Mirage T Stairs Smoke",       0u, 9u,  Vec (-480.0f, -1540.0f, -168.0f), -26.0f, 132.0f, true  },
  { "de_mirage", "Mirage T Jungle Smoke",       0u, 9u,  Vec (-620.0f, -1420.0f, -168.0f), -28.0f, 145.0f, true  },
  // de_cbble / de_tuscan
  { "de_cbble",  "Cbble T B-Plat Pop-Flash",    0u, 25u, Vec (-920.0f,  640.0f,  128.0f), -17.0f,  84.0f, false },
  { "de_tuscan", "Tuscan T Mid Smoke",          0u, 9u,  Vec (-220.0f, -480.0f,   64.0f), -21.0f,  88.0f, false }
};

bool mapNameMatches (const char *liveMap, const std::string &lineupMap) noexcept {
  if (!liveMap || !liveMap[0] || lineupMap.empty ()) return false;
  return std::strstr (liveMap, lineupMap.c_str ()) != nullptr ||
         std::strstr (lineupMap.c_str (), liveMap) != nullptr;
}

float dist3d (const Vec &a, const Vec &b) noexcept {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  const float dz = a.z - b.z;
  return std::sqrt (dx * dx + dy * dy + dz * dz);
}

} // namespace

float ApexOmniscienceBrain::wrapAngle180 (float deg) noexcept {
  if (!std::isfinite (deg)) return 0.0f;
  float a = std::fmod (deg, 360.0f);
  if (a > 180.0f) a -= 360.0f;
  if (a < -180.0f) a += 360.0f;
  return a;
}

void ApexOmniscienceBrain::seedEvolvableLineups () noexcept {
  lineups_.clear ();
  lineups_.reserve (64u);
  nextLineupId_ = 1u;
  for (const auto &s : kInitialSeedLineups) {
    LearnedLineup lu {};
    lu.id = nextLineupId_++;
    lu.mapName = s.mapName;
    lu.label = s.label;
    lu.team = s.team;
    lu.grenadeType = s.grenadeType;
    lu.standPos = s.standPos;
    lu.aimPitch = s.aimPitch;
    lu.aimYaw = s.aimYaw;
    lu.jumpThrow = s.jumpThrow;
    lu.avgReward = 0.55f;
    lu.confidence = 0.55f;
    lu.uses = 1u;
    lu.botDiscovered = false;
    lineups_.push_back (lu);
  }
}

ApexOmniscienceBrain &ApexOmniscienceBrain::instance () noexcept {
  static ApexOmniscienceBrain inst {};
  return inst;
}

void ApexOmniscienceBrain::resetMatch () noexcept {
  currentRound_ = 1u;
  currentMap_.clear ();
  callouts_ = {};
  calloutCursor_ = 0u;
  tendencies_ = OpponentTendencies {};
  activeCtFormation_ = CtFormation::Default_2_1_2;
  activeTStrategy_ = TStrategy::DefaultSlowPick;
  activeDefuserSlot_ = -1;
  ctFormationQ_ = { 0.52f, 0.50f, 0.50f, 0.50f };
  ctFormationUses_ = { 1u, 0u, 0u, 0u };
  tStrategyQ_ = { 0.52f, 0.50f, 0.50f, 0.50f, 0.55f };
  tStrategyUses_ = { 1u, 0u, 0u, 0u, 0u };
  learnedCtAggression_ = 0.45f;
  learnedTTempo_ = 0.55f;
  learnedUtilityCommit_ = 0.55f;
  seedEvolvableLineups ();
  stats_ = OmniscienceStats {};
}

void ApexOmniscienceBrain::onNewRound (uint32_t roundNumber, const char *mapName) noexcept {
  currentRound_ = (roundNumber > 0u) ? roundNumber : (currentRound_ + 1u);
  if (mapName && mapName[0]) {
    currentMap_ = mapName;
  }
  callouts_ = {};
  calloutCursor_ = 0u;
  activeDefuserSlot_ = -1;
}

// ============================================================================
// v8.1: SHARED TACTICAL BLACKBOARD (Human Comms Delay 0.35-0.65s)
// ============================================================================
void ApexOmniscienceBrain::postCallout (uint8_t team, int reporterSlot, uint32_t enemyToken, const Vec &enemyPos,
                                        MapZone zone, bool hasC4, bool hasAwp, float now) noexcept {
  for (auto &c : callouts_) {
    if (c.valid && c.team == team && c.enemyToken == enemyToken && (now - c.reportedAt) <= kCalloutFreshSec) {
      c.enemyPos = enemyPos;
      c.zone = zone;
      c.hasC4 = c.hasC4 || hasC4;
      c.hasAwp = c.hasAwp || hasAwp;
      c.reportedAt = now;
      return;
    }
  }
  TeamCallout c {};
  c.team = team;
  c.reporterSlot = reporterSlot;
  c.enemyToken = enemyToken;
  c.enemyPos = enemyPos;
  c.zone = zone;
  c.hasC4 = hasC4;
  c.hasAwp = hasAwp;
  c.reportedAt = now;
  const float u01 = static_cast<float> ((enemyToken ^ static_cast<uint32_t> (reporterSlot * 31)) % 100u) * 0.01f;
  c.commsReadyAt = now + kMinCommsDelaySec + u01 * (kMaxCommsDelaySec - kMinCommsDelaySec);
  c.valid = true;
  callouts_[calloutCursor_ % kMaxCallouts] = c;
  ++calloutCursor_;
  ++stats_.calloutsPosted;
}

BlackboardSummary ApexOmniscienceBrain::queryBlackboard (uint8_t team, float now) const noexcept {
  BlackboardSummary out {};
  for (const auto &c : callouts_) {
    if (!c.valid || c.team != team) continue;
    if (now < c.commsReadyAt) continue;
    if ((now - c.reportedAt) > kCalloutFreshSec) continue;

    if (c.zone == MapZone::SiteA) ++out.enemiesAtA;
    else if (c.zone == MapZone::SiteB) ++out.enemiesAtB;
    else if (c.zone == MapZone::Mid) ++out.enemiesAtMid;

    if (c.hasC4) {
      out.c4Spotted = true;
      out.c4Zone = c.zone;
      out.c4Pos = c.enemyPos;
    }
    if (c.hasAwp && c.zone == MapZone::Mid) {
      out.awpSpottedMid = true;
    }
  }

  out.triggerFastRotateA = (out.enemiesAtA >= 3) || (out.c4Spotted && out.c4Zone == MapZone::SiteA);
  out.triggerFastRotateB = (out.enemiesAtB >= 3) || (out.c4Spotted && out.c4Zone == MapZone::SiteB);
  return out;
}

// ============================================================================
// v9.2: SELF-EVOLVING CROSS-ROUND TACTICAL FORMATION BRAIN (Contextual RL)
// ============================================================================
void ApexOmniscienceBrain::recordRoundOutcome (MapZone enemyAttackZone, bool enemyUsedMidAwp, bool enemyRushedEarly) noexcept {
  ++tendencies_.roundsObserved;
  const float alpha = 0.34f;
  if (enemyAttackZone == MapZone::SiteA) {
    tendencies_.siteARushRate = tendencies_.siteARushRate * (1.0f - alpha) + 1.0f * alpha;
    tendencies_.siteBRushRate = tendencies_.siteBRushRate * (1.0f - alpha);
  } else if (enemyAttackZone == MapZone::SiteB) {
    tendencies_.siteBRushRate = tendencies_.siteBRushRate * (1.0f - alpha) + 1.0f * alpha;
    tendencies_.siteARushRate = tendencies_.siteARushRate * (1.0f - alpha);
  }
  tendencies_.awpMidRate = tendencies_.awpMidRate * (1.0f - alpha) + (enemyUsedMidAwp ? 1.0f : 0.0f) * alpha;
  tendencies_.aggressionScore = tendencies_.aggressionScore * (1.0f - alpha) + (enemyRushedEarly ? 1.0f : 0.0f) * alpha;
}

void ApexOmniscienceBrain::reinforceFormationOutcome (uint8_t team, bool won, float reward,
                                                      MapZone enemyAttackZone, bool enemyUsedMidAwp, bool enemyRushedEarly) noexcept {
  recordRoundOutcome (enemyAttackZone, enemyUsedMidAwp, enemyRushedEarly);
  const float r = std::isfinite (reward) ? std::clamp (reward, -1.0f, 1.5f) : (won ? 1.0f : 0.0f);
  const float lr = 0.25f;

  if (team == 1u) {
    const size_t idx = static_cast<size_t> (activeCtFormation_);
    if (idx < ctFormationQ_.size ()) {
      ctFormationQ_[idx] = ctFormationQ_[idx] * (1.0f - lr) + r * lr;
      ++ctFormationUses_[idx];
    }
    learnedCtAggression_ = std::clamp (learnedCtAggression_ + (won ? 0.03f : -0.04f), 0.15f, 0.90f);
  } else {
    const size_t idx = static_cast<size_t> (activeTStrategy_);
    if (idx < tStrategyQ_.size ()) {
      tStrategyQ_[idx] = tStrategyQ_[idx] * (1.0f - lr) + r * lr;
      ++tStrategyUses_[idx];
    }
    learnedTTempo_ = std::clamp (learnedTTempo_ + (won ? 0.04f : -0.03f), 0.15f, 0.92f);
  }
  learnedUtilityCommit_ = std::clamp (learnedUtilityCommit_ + (won ? 0.02f : -0.01f), 0.25f, 0.95f);
  ++stats_.formationsReinforced;
}

CtFormation ApexOmniscienceBrain::selectCtFormation () noexcept {
  // Contextual RL scoring: combines learned Q-value + live opponent tendency context (no rigid hard walls!)
  const float obsWeight = std::min (1.0f, static_cast<float> (tendencies_.roundsObserved) * 0.45f);
  std::array<float, 4> scores {};
  scores[0] = ctFormationQ_[0] + 0.12f * (1.0f - std::fabs (tendencies_.siteARushRate - tendencies_.siteBRushRate));
  scores[1] = ctFormationQ_[1] + obsWeight * (tendencies_.siteARushRate - 0.42f) * 0.95f;
  scores[2] = ctFormationQ_[2] + obsWeight * (tendencies_.siteBRushRate - 0.42f) * 0.95f;
  scores[3] = ctFormationQ_[3] + obsWeight * (tendencies_.awpMidRate - 0.35f) * 0.85f;

  size_t bestIdx = 0u;
  for (size_t i = 1u; i < scores.size (); ++i) {
    if (scores[i] > scores[bestIdx]) bestIdx = i;
  }
  const auto chosen = static_cast<CtFormation> (bestIdx);
  if (chosen != CtFormation::Default_2_1_2) {
    ++stats_.counterStratsAdapted;
  }
  activeCtFormation_ = chosen;
  return activeCtFormation_;
}

TStrategy ApexOmniscienceBrain::selectTStrategy (bool enemyOnEco) noexcept {
  if (enemyOnEco) {
    activeTStrategy_ = TStrategy::AntiEcoTradePack;
    ++stats_.counterStratsAdapted;
    return activeTStrategy_;
  }
  const float obsWeight = std::min (1.0f, static_cast<float> (tendencies_.roundsObserved) * 0.45f);
  std::array<float, 4> scores {}; // SlowPick, FastA, FastB, FakeSplit
  scores[0] = tStrategyQ_[0] + obsWeight * (tendencies_.aggressionScore - 0.45f) * 0.90f;
  scores[1] = tStrategyQ_[1] + obsWeight * (0.60f - tendencies_.siteARushRate) * 0.55f + ((currentRound_ & 1u) == 0u ? 0.04f : 0.0f);
  scores[2] = tStrategyQ_[2] + obsWeight * (0.60f - tendencies_.siteBRushRate) * 0.55f + ((currentRound_ & 1u) == 1u ? 0.04f : 0.0f);
  scores[3] = tStrategyQ_[3] + obsWeight * (std::max (tendencies_.siteARushRate, tendencies_.siteBRushRate) - 0.50f) * 0.95f;

  size_t bestIdx = 0u;
  for (size_t i = 1u; i < scores.size (); ++i) {
    if (scores[i] > scores[bestIdx]) bestIdx = i;
  }
  activeTStrategy_ = static_cast<TStrategy> (bestIdx);
  if (tendencies_.roundsObserved >= 2u) {
    ++stats_.counterStratsAdapted;
  }
  return activeTStrategy_;
}

DynamicTacticalPlan ApexOmniscienceBrain::synthesizeDynamicPlan (uint8_t team, bool enemyOnEco) noexcept {
  DynamicTacticalPlan plan {};
  plan.primaryCt = selectCtFormation ();
  plan.primaryT = selectTStrategy (enemyOnEco);

  // Synthesize continuous site allocation weights from learned opponent model & formation Q-values
  const float rawA = (team == 1u) ? (0.28f + 0.52f * tendencies_.siteARushRate) : (0.58f - 0.34f * tendencies_.siteARushRate);
  const float rawB = (team == 1u) ? (0.28f + 0.52f * tendencies_.siteBRushRate) : (0.58f - 0.34f * tendencies_.siteBRushRate);
  const float rawM = 0.16f + 0.24f * tendencies_.awpMidRate;
  const float sum = std::max (0.01f, rawA + rawB + rawM);
  plan.allocSiteA = rawA / sum;
  plan.allocSiteB = rawB / sum;
  plan.allocMid = rawM / sum;
  plan.aggressionTempo = (team == 1u) ? learnedCtAggression_ : learnedTTempo_;
  plan.utilityCommitRate = learnedUtilityCommit_;
  plan.fakeProbability = std::clamp (0.15f + 0.55f * std::fabs (tendencies_.siteARushRate - tendencies_.siteBRushRate), 0.10f, 0.80f);
  return plan;
}

// ============================================================================
// v9.3: SELF-LEARNING DYNAMIC UTILITY LINEUP ENGINE (7 Maps + Any Custom Map)
// ============================================================================
LineupMatch ApexOmniscienceBrain::findProLineup (const char *mapName, uint8_t team, const Vec &selfOrigin,
                                                 bool hasSmoke, bool hasFlash, bool hasHe,
                                                 float botCreativity) noexcept {
  LineupMatch out {};
  const char *m = (mapName && mapName[0]) ? mapName : currentMap_.c_str ();
  float bestScore = -1e9f;
  const LearnedLineup *bestLu = nullptr;

  for (const auto &lu : lineups_) {
    if (lu.team != team || !mapNameMatches (m, lu.mapName)) continue;
    if (lu.grenadeType == 9u && !hasSmoke) continue;
    if (lu.grenadeType == 25u && !hasFlash) continue;
    if (lu.grenadeType == 4u && !hasHe) continue;
    if (lu.confidence < 0.12f) continue; // Organically pruned low-performing lineup

    const float d = dist3d (selfOrigin, lu.standPos);
    if (d >= 120.0f) continue;

    // UCB-style score: prefers close, high-reward learned lineups while letting creative bots explore!
    const float proxScore = (120.0f - d) / 120.0f;
    const float exploreBonus = (botCreativity > 0.0f)
      ? (botCreativity * 0.22f / std::sqrt (static_cast<float> (lu.uses + 1u)))
      : 0.0f;
    const float score = proxScore * 0.55f + lu.avgReward * 0.45f + exploreBonus;
    if (score > bestScore) {
      bestScore = score;
      bestLu = &lu;
    }
  }

  if (bestLu) {
    out.found = true;
    out.lineupId = bestLu->id;
    out.grenadeType = bestLu->grenadeType;
    // Creative bots apply tiny organic micro-variation to explore better throw angles!
    const float microVar = (botCreativity > 0.35f) ? ((static_cast<float> ((currentRound_ + bestLu->uses) % 5u) - 2.0f) * 0.45f * botCreativity) : 0.0f;
    out.aimPitch = std::clamp (bestLu->aimPitch + microVar * 0.5f, -85.0f, 85.0f);
    out.aimYaw = wrapAngle180 (bestLu->aimYaw + microVar);
    out.jumpThrow = bestLu->jumpThrow;
    out.botDiscovered = bestLu->botDiscovered;
    out.label = bestLu->label.c_str ();
    ++stats_.lineupsMatched;
  }
  return out;
}

uint32_t ApexOmniscienceBrain::recordThrownLineup (const char *mapName, uint8_t team, uint8_t grenadeType,
                                                   const Vec &standPos, float aimPitch, float aimYaw,
                                                   bool jumpThrow, int botSlot) noexcept {
  const char *m = (mapName && mapName[0]) ? mapName : currentMap_.c_str ();
  if (!m || !m[0]) return 0u;
  if (grenadeType != 4u && grenadeType != 9u && grenadeType != 25u) return 0u;

  // Cluster with existing nearby lineup of same map/team/grenadeType if within 72u & 18 deg
  for (auto &lu : lineups_) {
    if (lu.team == team && lu.grenadeType == grenadeType && mapNameMatches (m, lu.mapName)) {
      if (dist3d (standPos, lu.standPos) < 72.0f &&
          std::fabs (wrapAngle180 (aimYaw - lu.aimYaw)) < 18.0f &&
          std::fabs (aimPitch - lu.aimPitch) < 14.0f) {
        ++lu.uses;
        return lu.id;
      }
    }
  }

  // Otherwise discover and store a brand-new bot-invented lineup! (Cap memory gently by replacing worst low-confidence entry if > 256)
  if (lineups_.size () >= 256u) {
    auto worstIt = std::min_element (lineups_.begin (), lineups_.end (), [] (const LearnedLineup &a, const LearnedLineup &b) {
      return a.avgReward * a.confidence < b.avgReward * b.confidence;
    });
    if (worstIt != lineups_.end ()) {
      lineups_.erase (worstIt);
    }
  }

  LearnedLineup lu {};
  lu.id = nextLineupId_++;
  lu.mapName = m;
  lu.label = std::string ("BotLearned_") + m + "_slot" + std::to_string (botSlot);
  lu.team = team;
  lu.grenadeType = grenadeType;
  lu.standPos = standPos;
  lu.aimPitch = std::clamp (aimPitch, -85.0f, 85.0f);
  lu.aimYaw = wrapAngle180 (aimYaw);
  lu.jumpThrow = jumpThrow;
  lu.avgReward = 0.50f;
  lu.confidence = 0.45f;
  lu.uses = 1u;
  lu.botDiscovered = true;
  lineups_.push_back (lu);
  ++stats_.lineupsDiscovered;
  return lu.id;
}

void ApexOmniscienceBrain::reinforceLineup (uint32_t lineupId, float reward, float pitchNudge, float yawNudge) noexcept {
  if (lineupId == 0u) return;
  const float r = std::isfinite (reward) ? std::clamp (reward, 0.0f, 1.5f) : 0.5f;
  for (auto &lu : lineups_) {
    if (lu.id != lineupId) continue;
    ++lu.uses;
    const float alpha = 0.25f;
    lu.avgReward = lu.avgReward * (1.0f - alpha) + r * alpha;
    lu.confidence = std::clamp (lu.confidence + (r >= 0.50f ? 0.08f : -0.10f), 0.05f, 1.0f);
    // Hill-climb micro-refinement of pitch & yaw when feedback is positive
    if (r >= 0.55f) {
      if (std::isfinite (pitchNudge)) lu.aimPitch = std::clamp (lu.aimPitch + std::clamp (pitchNudge, -2.5f, 2.5f), -85.0f, 85.0f);
      if (std::isfinite (yawNudge)) lu.aimYaw = wrapAngle180 (lu.aimYaw + std::clamp (yawNudge, -3.5f, 3.5f));
    }
    ++stats_.lineupsReinforced;
    return;
  }
}

size_t ApexOmniscienceBrain::discoveredLineupCount () const noexcept {
  size_t c = 0u;
  for (const auto &lu : lineups_) {
    if (lu.botDiscovered) ++c;
  }
  return c;
}

// ============================================================================
// v8.4: 3D GEOMETRIC ANGLE-CLEARING ("SLICING THE PIE") PRE-AIM SCANNER
// ============================================================================
PieSliceOutput ApexOmniscienceBrain::computePieSlicePreAim (const PieSliceInput &in) noexcept {
  static constexpr std::array<float, 5> kRayOffsets { -55.0f, -28.0f, 0.0f, 28.0f, 55.0f };
  PieSliceOutput out {};
  float bestScore = -1.0f;
  int bestIdx = 2;

  for (int i = 0; i < 5; ++i) {
    const float d = std::max (0.0f, in.rayDistances[static_cast<size_t> (i)]);
    if (d < 96.0f) continue;
    const float unclearedBonus = in.rayCleared[static_cast<size_t> (i)] ? 0.55f : 1.0f;
    const float forwardBias = (i == 2) ? 1.08f : ((i == 1 || i == 3) ? 1.04f : 0.96f);
    const float score = std::min (d, 1200.0f) * unclearedBonus * forwardBias;
    if (score > bestScore) {
      bestScore = score;
      bestIdx = i;
    }
  }

  if (bestScore > 0.0f) {
    out.hasPriorityAngle = true;
    out.chosenRayIndex = bestIdx;
    out.preAimYaw = wrapAngle180 (in.baseYaw + kRayOffsets[static_cast<size_t> (bestIdx)]);
    ++stats_.pieSlicesComputed;
  }
  return out;
}

// ============================================================================
// v8.5: COORDINATED CT DEFUSER & ESCORT COVER ASSIGNMENT
// ============================================================================
int ApexOmniscienceBrain::assignPrimaryDefuser (const std::vector<DefuseRoleInput> &candidates) noexcept {
  if (candidates.empty ()) {
    activeDefuserSlot_ = -1;
    return -1;
  }
  int bestSlot = candidates[0].botSlot;
  float bestScore = -1e9f;
  for (const auto &c : candidates) {
    const float score = (c.hasDefuseKit ? 500.0f : 0.0f) - c.distToBomb + static_cast<float> (c.health) * 1.5f;
    if (score > bestScore) {
      bestScore = score;
      bestSlot = c.botSlot;
    }
  }
  activeDefuserSlot_ = bestSlot;
  ++stats_.defuserAssignments;
  return bestSlot;
}

// ============================================================================
// v8.6: DYNAMIC MACRO RISK-REWARD BRAIN (Win-Prob, Exit-Frag Hunt, Smart Save)
// ============================================================================
float ApexOmniscienceBrain::estimateWinProbability (int aliveFriends, int aliveEnemies, bool bombPlanted, uint8_t team, float bombTimeLeft) noexcept {
  const float f = static_cast<float> (std::max (0, aliveFriends) + 1);
  const float e = static_cast<float> (std::max (0, aliveEnemies));
  if (e <= 0.0f) return 1.0f;
  float prob = f / (f + e);
  if (bombPlanted) {
    if (team == 1u) {
      if (bombTimeLeft < 5.2f) prob *= 0.10f;
      else if (bombTimeLeft < 10.5f) prob *= 0.55f;
    } else {
      if (bombTimeLeft < 10.5f) prob = std::min (0.96f, prob + 0.25f);
    }
  }
  return std::clamp (prob, 0.02f, 0.99f);
}

MacroCall ApexOmniscienceBrain::evaluateMacro (const MacroSensor &s) noexcept {
  if (s.roundOver) {
    if (s.aliveEnemies > 0 && (s.enemyVisible || s.aliveFriends >= s.aliveEnemies || s.health >= 45)) {
      ++stats_.exitFragHunts;
      return MacroCall::HuntExitFrag;
    }
    return MacroCall::PlayNormal;
  }

  if (s.team == 1u && s.bombPlanted) {
    const float needed = s.hasDefuseKit ? 5.25f : 10.25f;
    if (s.aliveFriends == 0 && s.aliveEnemies >= 3 && s.hasValuableWeapon && s.bombTimeLeft < needed + 3.0f && s.distToBomb > 260.0f) {
      ++stats_.smartSaves;
      return MacroCall::SmartSave;
    }
    if (s.bombTimeLeft >= needed && s.distToBomb <= 260.0f) {
      if (activeDefuserSlot_ == -1 || activeDefuserSlot_ == s.botSlot || s.aliveFriends == 0) {
        return MacroCall::CommitDefuse;
      }
      return MacroCall::EscortDefuser;
    }
  }

  if (s.team == 1u && !s.bombPlanted) {
    const auto bb = queryBlackboard (s.team, s.now);
    if (bb.triggerFastRotateA) {
      ++stats_.fastRotatesTriggered;
      return MacroCall::FastRotateSiteA;
    }
    if (bb.triggerFastRotateB) {
      ++stats_.fastRotatesTriggered;
      return MacroCall::FastRotateSiteB;
    }
  }

  return MacroCall::PlayNormal;
}


bool ApexOmniscienceBrain::saveToFile (const std::string &path) const noexcept {
  if (path.empty ()) return false;
    std::ofstream out (path, std::ios::out | std::ios::trunc);
    if (!out.is_open ()) return false;
    out << "AIBO_OMNI_V1\n";
    out << "tend " << tendencies_.siteARushRate << ' ' << tendencies_.siteBRushRate << ' '
        << tendencies_.awpMidRate << ' ' << tendencies_.aggressionScore << ' '
        << tendencies_.roundsObserved << '\n';
    out << "ctq " << ctFormationQ_[0] << ' ' << ctFormationQ_[1] << ' '
        << ctFormationQ_[2] << ' ' << ctFormationQ_[3] << ' '
        << ctFormationUses_[0] << ' ' << ctFormationUses_[1] << ' '
        << ctFormationUses_[2] << ' ' << ctFormationUses_[3] << '\n';
    out << "tq " << tStrategyQ_[0] << ' ' << tStrategyQ_[1] << ' '
        << tStrategyQ_[2] << ' ' << tStrategyQ_[3] << ' ' << tStrategyQ_[4] << ' '
        << tStrategyUses_[0] << ' ' << tStrategyUses_[1] << ' '
        << tStrategyUses_[2] << ' ' << tStrategyUses_[3] << ' ' << tStrategyUses_[4] << '\n';
    out << "tempo " << learnedCtAggression_ << ' ' << learnedTTempo_ << ' '
        << learnedUtilityCommit_ << ' ' << nextLineupId_ << '\n';
    for (const auto &lu : lineups_) {
      // Save evolved/reinforced or bot-discovered lineups
      if (!lu.botDiscovered && lu.uses == 0u) continue;
      std::string safe_map = lu.mapName;
      for (char &c : safe_map) if (c == ' ' || c == '\t' || c == '\n' || c == '\r') c = '_';
      std::string safe_label = lu.label;
      for (char &c : safe_label) if (c == ' ' || c == '\t' || c == '\n' || c == '\r') c = '_';
      if (safe_map.empty ()) safe_map = "unknown";
      if (safe_label.empty ()) safe_label = "lineup";
      out << "lu " << lu.id << ' ' << safe_map << ' ' << safe_label << ' '
          << static_cast<unsigned> (lu.team) << ' ' << static_cast<unsigned> (lu.grenadeType) << ' '
          << lu.standPos.x << ' ' << lu.standPos.y << ' ' << lu.standPos.z << ' '
          << lu.aimPitch << ' ' << lu.aimYaw << ' ' << (lu.jumpThrow ? 1 : 0) << ' '
          << lu.avgReward << ' ' << lu.confidence << ' ' << lu.uses << ' '
          << (lu.botDiscovered ? 1 : 0) << '\n';
    }
    return out.good ();
}

bool ApexOmniscienceBrain::loadFromFile (const std::string &path) noexcept {
  if (path.empty ()) return false;
    std::ifstream in (path);
    if (!in.is_open ()) return false;
    std::string header;
    if (!std::getline (in, header) || header.rfind ("AIBO_OMNI_V1", 0) != 0) return false;
    std::string line;
    bool loaded_any = false;
    while (std::getline (in, line)) {
      std::istringstream iss (line);
      std::string tag;
      if (!(iss >> tag)) continue;
      if (tag == "tend") {
        iss >> tendencies_.siteARushRate >> tendencies_.siteBRushRate
            >> tendencies_.awpMidRate >> tendencies_.aggressionScore >> tendencies_.roundsObserved;
        loaded_any = true;
      } else if (tag == "ctq") {
        iss >> ctFormationQ_[0] >> ctFormationQ_[1] >> ctFormationQ_[2] >> ctFormationQ_[3]
            >> ctFormationUses_[0] >> ctFormationUses_[1] >> ctFormationUses_[2] >> ctFormationUses_[3];
        loaded_any = true;
      } else if (tag == "tq") {
        iss >> tStrategyQ_[0] >> tStrategyQ_[1] >> tStrategyQ_[2] >> tStrategyQ_[3] >> tStrategyQ_[4]
            >> tStrategyUses_[0] >> tStrategyUses_[1] >> tStrategyUses_[2] >> tStrategyUses_[3] >> tStrategyUses_[4];
        loaded_any = true;
      } else if (tag == "tempo") {
        uint32_t savedNextId = nextLineupId_;
        iss >> learnedCtAggression_ >> learnedTTempo_ >> learnedUtilityCommit_ >> savedNextId;
        if (savedNextId > nextLineupId_) nextLineupId_ = savedNextId;
        loaded_any = true;
      } else if (tag == "lu") {
        LearnedLineup lu {};
        unsigned teamU = 0u, grenU = 9u;
        int jt = 0, disc = 0;
        if (iss >> lu.id >> lu.mapName >> lu.label >> teamU >> grenU
                >> lu.standPos.x >> lu.standPos.y >> lu.standPos.z
                >> lu.aimPitch >> lu.aimYaw >> jt
                >> lu.avgReward >> lu.confidence >> lu.uses >> disc) {
          lu.team = static_cast<uint8_t> (teamU);
          lu.grenadeType = static_cast<uint8_t> (grenU);
          lu.jumpThrow = (jt != 0);
          lu.botDiscovered = (disc != 0);
          bool updated = false;
          for (auto &ex : lineups_) {
            if (ex.id == lu.id && ex.mapName == lu.mapName) {
              ex.aimPitch = lu.aimPitch;
              ex.aimYaw = lu.aimYaw;
              ex.avgReward = lu.avgReward;
              ex.confidence = lu.confidence;
              ex.uses = lu.uses;
              updated = true;
              break;
            }
          }
          if (!updated && lineups_.size () < 512u) {
            if (lu.id >= nextLineupId_) nextLineupId_ = lu.id + 1u;
            lineups_.push_back (std::move (lu));
          }
          loaded_any = true;
        }
      }
    }
    return loaded_any;
}

} // namespace rbcc::omniscience
