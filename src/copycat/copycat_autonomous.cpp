// AiBo 5.0 — FULL AUTONOMOUS AI Core Implementation
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_autonomous.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#endif

namespace rbcc::aibo5 {

namespace {

inline uint32_t xorshift32 (uint32_t &s) {
  if (s == 0u) s = 0xA1B05000u;
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

inline float randUnit (uint32_t &s) {
  return static_cast<float> (xorshift32 (s) & 0x00FFFFFFu) / static_cast<float> (0x01000000u);
}

inline float randSigned (uint32_t &s) {
  return randUnit (s) * 2.0f - 1.0f;
}

inline float clampf (float v, float lo, float hi) {
  return std::max (lo, std::min (hi, v));
}

inline float sigmoidf (float x) {
  x = clampf (x, -12.0f, 12.0f);
  return 1.0f / (1.0f + std::exp (-x));
}

inline float tanhf_safe (float x) {
  return std::tanh (clampf (x, -8.0f, 8.0f));
}

inline uint32_t fnv1a32 (const uint8_t *data, size_t len) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; ++i) {
    h ^= data[i];
    h *= 16777619u;
  }
  return h;
}

template <typename T>
void appendPod (std::vector<uint8_t> &out, const T &val) {
  const auto *p = reinterpret_cast<const uint8_t *> (&val);
  out.insert (out.end (), p, p + sizeof (T));
}

template <typename T>
bool readPod (const uint8_t *data, size_t len, size_t &offset, T &val) {
  if (offset + sizeof (T) > len) return false;
  std::memcpy (&val, data + offset, sizeof (T));
  offset += sizeof (T);
  return true;
}

void appendString (std::vector<uint8_t> &out, const std::string &s) {
  const uint32_t n = static_cast<uint32_t> (std::min<size_t> (s.size (), 256u));
  appendPod (out, n);
  if (n > 0u) {
    const auto *p = reinterpret_cast<const uint8_t *> (s.data ());
    out.insert (out.end (), p, p + n);
  }
}

bool readString (const uint8_t *data, size_t len, size_t &offset, std::string &out, uint32_t maxLen = 256u) {
  uint32_t n = 0u;
  if (!readPod (data, len, offset, n) || n > maxLen || offset + n > len) return false;
  out.assign (reinterpret_cast<const char *> (data + offset), n);
  offset += n;
  return true;
}

bool sameNameCi (const std::string &a, const std::string &b) {
  if (a.size () != b.size ()) return false;
  for (size_t i = 0; i < a.size (); ++i) {
    unsigned char ca = static_cast<unsigned char> (a[i]);
    unsigned char cb = static_cast<unsigned char> (b[i]);
    if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char> (ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char> (cb - 'A' + 'a');
    if (ca != cb) return false;
  }
  return true;
}

inline float cosineSim (const std::array<float, kEpisodeSigDim> &a, const std::array<float, kEpisodeSigDim> &b) {
  float dot = 0.0f, na = 0.0f, nb = 0.0f;
  for (size_t i = 0; i < kEpisodeSigDim; ++i) {
    dot += a[i] * b[i];
    na += a[i] * a[i];
    nb += b[i] * b[i];
  }
  const float denom = std::sqrt (na * nb);
  return denom > 1e-5f ? clampf (dot / denom, -1.0f, 1.0f) : 0.0f;
}

inline float goalDistance (const GoalVec &a, const GoalVec &b) {
  float sum = 0.0f;
  for (size_t i = 0; i < kGoalDim; ++i) {
    const float d = a[i] - b[i];
    sum += d * d;
  }
  return std::sqrt (sum);
}

std::string describeGoalIntent (const GoalVec &g) {
  static constexpr const char *kAxes[kGoalDim] = {
    "Push", "Control", "Flank", "TempoShift", "UtilitySetup", "TradeSupport", "Anchor", "Preserve"
  };
  size_t bestA = 0, bestB = 1;
  for (size_t i = 0; i < kGoalDim; ++i) {
    if (g[i] > g[bestA]) {
      bestB = bestA;
      bestA = i;
    } else if (i != bestA && g[i] > g[bestB]) {
      bestB = i;
    }
  }
  return std::string (kAxes[bestA]) + "+" + kAxes[bestB];
}

} // namespace

const char *objectiveActionName (ObjectiveAction action) {
  switch (action) {
    case ObjectiveAction::Standard: return "Standard";
    case ObjectiveAction::CommitPlant: return "CommitPlant";
    case ObjectiveAction::FakePlant: return "FakePlant";
    case ObjectiveAction::CommitDefuse: return "CommitDefuse";
    case ObjectiveAction::FakeDefuse: return "FakeDefuse";
    case ObjectiveAction::SaveWeapon: return "SaveWeapon";
    case ObjectiveAction::DelayAmbush: return "DelayAmbush";
  }
  return "Standard";
}

const char *economyActionName (EconomyAction action) {
  switch (action) {
    case EconomyAction::FullBuy: return "FullBuy";
    case EconomyAction::ForceBuy: return "ForceBuy";
    case EconomyAction::HalfBuy: return "HalfBuy";
    case EconomyAction::EcoSave: return "EcoSave";
    case EconomyAction::SniperInvest: return "SniperInvest";
  }
  return "FullBuy";
}

// ============================================================================
// Pillar 1: Autonomous Decision & Goal Generation
// ============================================================================

AutonomousGoalGenerator::AutonomousGoalGenerator () {
  reset ();
}

void AutonomousGoalGenerator::reset () {
  strategies_.clear ();
  nextGoalId_ = 1u;
  nextStrategyId_ = 1u;
  activeStrategyIdx_ = 0u;
  activeTeamStrategyIdx_ = { 0u, 1u };
  goalsGenerated_ = 0u;

  // Bootstrap 4 distinct emergent strategy seeds (evolved autonomously over time)
  for (uint32_t i = 0; i < 4; ++i) {
    SynthesizedStrategy s {};
    s.strategyId = nextStrategyId_++;
    uint32_t seed = 0x51A70000u ^ (i * 2654435761u);
    for (size_t p = 0; p < 3; ++p) {
      for (size_t d = 0; d < kGoalDim; ++d) {
        s.phases[p][d] = clampf (0.25f + 0.55f * randUnit (seed), 0.05f, 0.95f);
      }
    }
    s.phaseSwitchTime = { 16.0f + 4.0f * static_cast<float> (i), 42.0f + 5.0f * static_cast<float> (i), 78.0f };
    strategies_.push_back (s);
  }
}

std::vector<AutonomousGoal> AutonomousGoalGenerator::generateCandidates (
  const WorldObservation &obs,
  const StateVec &state,
  const GoalVec &memoryCounterBias,
  float curiosityWeight,
  uint32_t &rng) const {
  std::vector<AutonomousGoal> candidates;
  candidates.reserve (6);

  const auto &strat = activeTeamStrategy (obs.team);
  const GoalVec &phasePrior = strat.phases[std::min<size_t> (strat.activePhase, 2u)];

  const float hpNorm = clampf (obs.health / 100.0f, 0.0f, 1.0f);
  const float numAdv = clampf ((static_cast<float> (obs.aliveAllies) - static_cast<float> (obs.aliveEnemies)) / 5.0f, -1.0f, 1.0f);
  const float timeUrgency = clampf (obs.roundElapsed / 90.0f, 0.0f, 1.0f);

  // Generate 6 dynamically synthesized goal hypotheses:
  // 0: Active Strategy Phase Hypothesis
  // 1: Memory-Adapted Counter-Opponent Hypothesis
  // 2: High-Tempo Pressure / Exploit Advantage Hypothesis
  // 3: Stealth Flank / Information Probe Hypothesis
  // 4: Tactical Anchor / Trade-Support Hypothesis
  // 5: Pure Exploratory / Novelty-Driven Emergent Hypothesis
  for (int k = 0; k < 6; ++k) {
    AutonomousGoal g {};
    g.id = nextGoalId_ + static_cast<uint32_t> (k);
    g.phaseCount = static_cast<uint8_t> (1 + (k % 3));
    g.horizonSec = 4.5f + 2.5f * static_cast<float> (k % 3);

    for (size_t d = 0; d < kGoalDim; ++d) {
      float v = phasePrior[d];
      if (k == 1) {
        v = 0.45f * v + 0.55f * memoryCounterBias[d];
      } else if (k == 2) {
        // Advantage exploitation / tempo push
        const float pushBoost = (d == 0 || d == 3) ? (0.35f + 0.25f * std::max (0.0f, numAdv)) : -0.10f;
        v = 0.50f * v + pushBoost + 0.15f * hpNorm;
      } else if (k == 3) {
        // Stealth flank / info probe
        const float flankBoost = (d == 2 || d == 1) ? 0.42f : (d == 0 ? -0.20f : 0.0f);
        v = 0.40f * v + flankBoost + 0.18f * (1.0f - state[12]);
      } else if (k == 4) {
        // Trade / anchor / resource preservation
        const float holdBoost = (d == 5 || d == 6 || d == 7) ? (0.38f + 0.22f * (1.0f - hpNorm)) : -0.15f;
        v = 0.45f * v + holdBoost;
      } else if (k == 5) {
        // Autonomous creative hypothesis (novelty-seeking synthesis)
        v = 0.35f * phasePrior[d] + 0.25f * memoryCounterBias[d] + 0.40f * randUnit (rng);
      }
      // Subtle stochastic exploration so goals never lock into static scripts
      v += randSigned (rng) * (0.04f + 0.08f * curiosityWeight);
      g.intent[d] = clampf (v, 0.0f, 1.0f);
    }

    // Objective / bomb pressure modulation
    if (obs.bombPlanted) {
      if (obs.team == 1) { // CT retake urgency
        g.intent[0] = clampf (g.intent[0] + 0.25f, 0.0f, 1.0f);
        g.intent[3] = clampf (g.intent[3] + 0.20f, 0.0f, 1.0f);
      } else { // T post-plant hold/crossfire
        g.intent[6] = clampf (g.intent[6] + 0.25f, 0.0f, 1.0f);
        g.intent[5] = clampf (g.intent[5] + 0.20f, 0.0f, 1.0f);
      }
    }

    // AiBo 5.2.1: Map-aware spatial target anchor — always progress toward real map objectivePos
    Vec dir = obs.objectivePos - obs.selfPos;
    const float dist = std::sqrt (dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (obs.hasValidObjective && dist > 90.0f) {
      const Vec unitDir (dir.x / dist, dir.y / dist, 0.0f);
      const Vec lateral (-unitDir.y, unitDir.x, 0.0f);
      // Progress 65%..100% toward the actual Bombsite/objective, with bounded tactical flank offset
      const float progress = clampf (0.65f + 0.35f * (g.intent[0] + 0.4f * g.intent[1]), 0.55f, 1.0f);
      const float flankScale = std::min (260.0f, dist * 0.22f);
      const float lateralReach = flankScale * (g.intent[2] - 0.5f) * ((k % 2 == 0) ? 1.0f : -1.0f);
      g.targetAnchor = Vec (
        obs.selfPos.x + dir.x * progress + lateral.x * lateralReach,
        obs.selfPos.y + dir.y * progress + lateral.y * lateralReach,
        obs.objectivePos.z);
    } else if (obs.hasValidObjective) {
      g.targetAnchor = obs.objectivePos;
    } else {
      Vec unitDir (1.0f, 0.0f, 0.0f);
      if (dist > 1.0f) unitDir = Vec (dir.x / dist, dir.y / dist, 0.0f);
      const Vec lateral (-unitDir.y, unitDir.x, 0.0f);
      const float forwardReach = 450.0f + 420.0f * (g.intent[0] + 0.5f * g.intent[1]);
      const float lateralReach = 240.0f * (g.intent[2] - 0.5f) * ((k % 2 == 0) ? 1.0f : -1.0f);
      g.targetAnchor = Vec (
        obs.selfPos.x + unitDir.x * forwardReach + lateral.x * lateralReach,
        obs.selfPos.y + unitDir.y * forwardReach + lateral.y * lateralReach,
        obs.selfPos.z);
    }
    g.targetSector = EpisodicSemanticMemory::sectorHashFor (g.targetAnchor);
    g.urgency = clampf (0.35f + 0.35f * timeUrgency + 0.30f * (obs.bombPlanted ? 1.0f : g.intent[0]), 0.1f, 1.0f);
    g.noveltyScore = clampf (goalDistance (g.intent, phasePrior) / 2.2f, 0.0f, 1.0f);
    g.emergentLabel = describeGoalIntent (g.intent);
    candidates.push_back (std::move (g));
  }

  return candidates;
}

const SynthesizedStrategy &AutonomousGoalGenerator::selectOrSynthesizeTeamStrategy (
  uint8_t team,
  uint32_t roundNumber,
  float teamWinRate,
  float opponentPredictability,
  uint32_t &rng) {
  if (strategies_.empty ()) reset ();
  const size_t t = (team == 1u) ? 1u : 0u;
  const size_t otherIdx = activeTeamStrategyIdx_[1u - t] % strategies_.size ();

  // If losing or becoming predictable, autonomously synthesize a new hybrid strategy via crossover + mutation
  const bool needNovelStrategy = (teamWinRate < 0.45f || opponentPredictability > 0.65f || (roundNumber > 0 && roundNumber % 4 == 0));
  if (needNovelStrategy) {
    size_t p1 = 0, p2 = std::min<size_t> (1u, strategies_.size () - 1u);
    for (size_t i = 0; i < strategies_.size (); ++i) {
      if (strategies_[i].fitness > strategies_[p1].fitness) {
        p2 = p1;
        p1 = i;
      } else if (i != p1 && strategies_[i].fitness > strategies_[p2].fitness) {
        p2 = i;
      }
    }
    SynthesizedStrategy child {};
    child.strategyId = nextStrategyId_++;
    for (size_t ph = 0; ph < 3; ++ph) {
      for (size_t d = 0; d < kGoalDim; ++d) {
        const float mix = randUnit (rng);
        float gene = mix * strategies_[p1].phases[ph][d] + (1.0f - mix) * strategies_[p2].phases[ph][d];
        gene += randSigned (rng) * 0.22f;
        child.phases[ph][d] = clampf (gene, 0.02f, 0.98f);
      }
      child.phaseSwitchTime[ph] = clampf (
        0.5f * (strategies_[p1].phaseSwitchTime[ph] + strategies_[p2].phaseSwitchTime[ph]) + randSigned (rng) * 6.0f,
        8.0f, 95.0f);
    }
    child.fitness = 0.55f;
    if (strategies_.size () < 32u) {
      strategies_.push_back (child);
      activeTeamStrategyIdx_[t] = static_cast<uint32_t> (strategies_.size () - 1u);
    } else {
      size_t victim = 0u;
      float weakest = 1e9f;
      for (size_t i = 4u; i < strategies_.size (); ++i) {
        if (i == otherIdx) continue;
        if (strategies_[i].fitness < weakest) {
          weakest = strategies_[i].fitness;
          victim = i;
        }
      }
      if (victim >= 4u) {
        strategies_[victim] = child;
        activeTeamStrategyIdx_[t] = static_cast<uint32_t> (victim);
      }
    }
  } else {
    // UCB1 selection among synthesized strategies (preferring independent index from opposing team)
    float bestUcb = -1e9f;
    size_t bestIdx = 0;
    const float totalRounds = static_cast<float> (std::max<uint32_t> (roundNumber, 1u));
    for (size_t i = 0; i < strategies_.size (); ++i) {
      const float n = static_cast<float> (strategies_[i].roundsUsed + 1u);
      float ucb = strategies_[i].fitness + 0.35f * std::sqrt (std::log (totalRounds + 1.0f) / n) + 0.05f * randUnit (rng);
      if (strategies_.size () >= 2u && i == otherIdx) ucb -= 0.25f;
      if (ucb > bestUcb) {
        bestUcb = ucb;
        bestIdx = i;
      }
    }
    activeTeamStrategyIdx_[t] = static_cast<uint32_t> (bestIdx);
  }

  if (t == 0u) activeStrategyIdx_ = activeTeamStrategyIdx_[0];
  auto &s = strategies_[activeTeamStrategyIdx_[t] % strategies_.size ()];
  s.activePhase = 0;
  s.roundsUsed++;
  return s;
}

const SynthesizedStrategy &AutonomousGoalGenerator::selectOrSynthesizeStrategy (
  uint32_t roundNumber,
  float teamWinRate,
  float opponentPredictability,
  uint32_t &rng) {
  const auto &s = selectOrSynthesizeTeamStrategy (0u, roundNumber, teamWinRate, opponentPredictability, rng);
  activeStrategyIdx_ = activeTeamStrategyIdx_[0];
  return s;
}

void AutonomousGoalGenerator::recordTeamStrategyOutcome (uint8_t team, float reward) {
  if (strategies_.empty ()) return;
  const size_t t = (team == 1u) ? 1u : 0u;
  auto &s = strategies_[activeTeamStrategyIdx_[t] % strategies_.size ()];
  const float norm = clampf (0.5f + 0.5f * reward, 0.0f, 1.0f);
  s.emaWinRate = 0.78f * s.emaWinRate + 0.22f * norm;
  s.fitness = clampf (0.75f * s.fitness + 0.25f * norm, 0.05f, 0.99f);
}

void AutonomousGoalGenerator::recordStrategyOutcome (float reward) {
  if (strategies_.empty ()) return;
  auto &s = strategies_[activeStrategyIdx_ % strategies_.size ()];
  const float norm = clampf (0.5f + 0.5f * reward, 0.0f, 1.0f);
  s.emaWinRate = 0.78f * s.emaWinRate + 0.22f * norm;
  s.fitness = clampf (0.75f * s.fitness + 0.25f * norm, 0.05f, 0.99f);
}

void AutonomousGoalGenerator::advanceTeamPhase (uint8_t team, float roundElapsed) {
  if (strategies_.empty ()) return;
  const size_t t = (team == 1u) ? 1u : 0u;
  auto &s = strategies_[activeTeamStrategyIdx_[t] % strategies_.size ()];
  if (roundElapsed >= s.phaseSwitchTime[1]) s.activePhase = 2;
  else if (roundElapsed >= s.phaseSwitchTime[0]) s.activePhase = 1;
  else s.activePhase = 0;
}

void AutonomousGoalGenerator::advancePhase (float roundElapsed) {
  if (strategies_.empty ()) return;
  advanceTeamPhase (0u, roundElapsed);
  advanceTeamPhase (1u, roundElapsed);
  auto &s = strategies_[activeStrategyIdx_ % strategies_.size ()];
  if (roundElapsed >= s.phaseSwitchTime[1]) s.activePhase = 2;
  else if (roundElapsed >= s.phaseSwitchTime[0]) s.activePhase = 1;
  else s.activePhase = 0;
}

const SynthesizedStrategy &AutonomousGoalGenerator::activeTeamStrategy (uint8_t team) const {
  const size_t t = (team == 1u) ? 1u : 0u;
  return strategies_[activeTeamStrategyIdx_[t] % strategies_.size ()];
}

const SynthesizedStrategy &AutonomousGoalGenerator::activeStrategy () const {
  return strategies_[activeStrategyIdx_ % strategies_.size ()];
}

void AutonomousGoalGenerator::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, nextGoalId_);
  appendPod (out, nextStrategyId_);
  appendPod (out, activeStrategyIdx_);
  appendPod (out, activeTeamStrategyIdx_);
  appendPod (out, goalsGenerated_);
  const uint32_t count = static_cast<uint32_t> (strategies_.size ());
  appendPod (out, count);
  for (const auto &s : strategies_) appendPod (out, s);
}

bool AutonomousGoalGenerator::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  uint32_t count = 0u;
  if (!readPod (data, len, offset, nextGoalId_) ||
      !readPod (data, len, offset, nextStrategyId_) ||
      !readPod (data, len, offset, activeStrategyIdx_) ||
      !readPod (data, len, offset, activeTeamStrategyIdx_) ||
      !readPod (data, len, offset, goalsGenerated_) ||
      !readPod (data, len, offset, count) ||
      count == 0u || count > 64u) {
    return false;
  }
  std::vector<SynthesizedStrategy> loaded (count);
  for (uint32_t i = 0; i < count; ++i) {
    if (!readPod (data, len, offset, loaded[i])) return false;
  }
  strategies_ = std::move (loaded);
  activeStrategyIdx_ %= static_cast<uint32_t> (strategies_.size ());
  activeTeamStrategyIdx_[0] %= static_cast<uint32_t> (strategies_.size ());
  activeTeamStrategyIdx_[1] %= static_cast<uint32_t> (strategies_.size ());
  return true;
}

// ============================================================================
// Pillar 2: Advanced World Model & Predictive Planning
// ============================================================================

Vec EnemyBelief::predictPos (float now) const {
  const float dt = clampf (now - lastSeenTime, 0.0f, 3.0f);
  // Damped kinematic extrapolation (enemies slow/turn after ~1.5s)
  const float damp = 1.0f / (1.0f + 0.65f * dt);
  return Vec (
    lastPos.x + lastVel.x * dt * damp,
    lastPos.y + lastVel.y * dt * damp,
    lastPos.z);
}

PredictiveWorldModel::PredictiveWorldModel () {
  reset ();
}

void PredictiveWorldModel::reset (uint32_t seed) {
  beliefs_.clear ();
  trainSteps_ = 0u;
  rollouts_ = 0u;
  emaPredictionError_ = 0.35f;
  emaRewardMse_ = 0.25f;

  for (size_t h = 0; h < kWorldHiddenDim; ++h) {
    for (size_t i = 0; i < kInputDim; ++i) {
      w1_[h][i] = randSigned (seed) * 0.14f;
    }
    b1_[h] = 0.0f;
    wReward_[h] = randSigned (seed) * 0.16f;
    wRewardAlt_[h] = randSigned (seed) * 0.16f;
    wRisk_[h] = randSigned (seed) * 0.14f;
  }
  for (size_t o = 0; o < kStateDim; ++o) {
    for (size_t h = 0; h < kWorldHiddenDim; ++h) {
      wState_[o][h] = randSigned (seed) * 0.10f;
    }
    bState_[o] = 0.0f;
  }
  bReward_ = 0.0f;
  bRewardAlt_ = 0.0f;
  bRisk_ = 0.0f;
}

void PredictiveWorldModel::updateBelief (const WorldObservation &obs) {
  if (obs.opponentToken == 0u) return;
  auto &b = beliefs_[obs.opponentToken];
  b.token = obs.opponentToken;
  if (obs.enemyVisible) {
    b.lastPos = obs.enemyPos;
    b.lastVel = obs.enemyVel;
    b.lastSeenTime = obs.now;
    b.confidence = 1.0f;
    b.uncertaintyRadius = 32.0f;
  } else if (obs.heardEnemy) {
    b.lastPos = obs.enemyPos;
    b.lastSeenTime = obs.now;
    b.confidence = std::max (b.confidence, 0.65f);
    b.uncertaintyRadius = 180.0f;
  }
  if (beliefs_.size () > kMaxOpponents) {
    auto oldest = beliefs_.begin ();
    for (auto it = beliefs_.begin (); it != beliefs_.end (); ++it) {
      if (it->second.lastSeenTime < oldest->second.lastSeenTime) oldest = it;
    }
    beliefs_.erase (oldest);
  }
}

void PredictiveWorldModel::decayBeliefs (float now) {
  for (auto it = beliefs_.begin (); it != beliefs_.end ();) {
    const float age = now - it->second.lastSeenTime;
    if (age > 18.0f) {
      it = beliefs_.erase (it);
    } else {
      it->second.confidence = clampf (std::exp (-0.18f * std::max (0.0f, age)), 0.05f, 1.0f);
      it->second.uncertaintyRadius = clampf (32.0f + age * 110.0f, 32.0f, 1400.0f);
      ++it;
    }
  }
}

bool PredictiveWorldModel::getEnemyBelief (uint32_t token, EnemyBelief &out) const {
  const auto it = beliefs_.find (token);
  if (it == beliefs_.end ()) return false;
  out = it->second;
  return true;
}

float PredictiveWorldModel::nearestThreatDistance (const Vec &pos, float now) const {
  float best = 4096.0f;
  for (const auto &kv : beliefs_) {
    if (kv.second.confidence < 0.20f) continue;
    const Vec pred = kv.second.predictPos (now);
    const float d = distance (pos, pred);
    if (d < best) best = d;
  }
  return best;
}

TransitionPrediction PredictiveWorldModel::predict (const StateVec &state, uint32_t actionIdx) const {
  TransitionPrediction out {};
  std::array<float, kInputDim> x {};
  for (size_t i = 0; i < kStateDim; ++i) x[i] = state[i];
  x[kStateDim + (actionIdx % kActionDim)] = 1.0f;

  std::array<float, kWorldHiddenDim> h {};
  for (size_t j = 0; j < kWorldHiddenDim; ++j) {
    float acc = b1_[j];
    for (size_t i = 0; i < kInputDim; ++i) acc += w1_[j][i] * x[i];
    h[j] = tanhf_safe (acc);
  }

  // Residual state prediction: nextState = clamp(state + delta)
  for (size_t o = 0; o < kStateDim; ++o) {
    float delta = bState_[o];
    for (size_t j = 0; j < kWorldHiddenDim; ++j) delta += wState_[o][j] * h[j];
    out.nextState[o] = clampf (state[o] + 0.35f * tanhf_safe (delta), -1.0f, 1.0f);
  }

  float r1 = bReward_, r2 = bRewardAlt_, rk = bRisk_;
  for (size_t j = 0; j < kWorldHiddenDim; ++j) {
    r1 += wReward_[j] * h[j];
    r2 += wRewardAlt_[j] * h[j];
    rk += wRisk_[j] * h[j];
  }
  out.predictedReward = 0.5f * (tanhf_safe (r1) + tanhf_safe (r2)) * 2.0f;
  out.predictedRisk = sigmoidf (rk);
  out.uncertainty = clampf (std::fabs (tanhf_safe (r1) - tanhf_safe (r2)) + 0.15f * emaPredictionError_, 0.02f, 1.0f);
  return out;
}

float PredictiveWorldModel::train (
  const StateVec &state,
  uint32_t actionIdx,
  const StateVec &nextState,
  float actualReward,
  float actualRisk,
  float lr) {
  std::array<float, kInputDim> x {};
  for (size_t i = 0; i < kStateDim; ++i) x[i] = state[i];
  x[kStateDim + (actionIdx % kActionDim)] = 1.0f;

  std::array<float, kWorldHiddenDim> h {};
  for (size_t j = 0; j < kWorldHiddenDim; ++j) {
    float acc = b1_[j];
    for (size_t i = 0; i < kInputDim; ++i) acc += w1_[j][i] * x[i];
    h[j] = tanhf_safe (acc);
  }

  // Forward outputs
  float r1Raw = bReward_, r2Raw = bRewardAlt_, rkRaw = bRisk_;
  for (size_t j = 0; j < kWorldHiddenDim; ++j) {
    r1Raw += wReward_[j] * h[j];
    r2Raw += wRewardAlt_[j] * h[j];
    rkRaw += wRisk_[j] * h[j];
  }
  const float r1Pred = tanhf_safe (r1Raw) * 2.0f;
  const float r2Pred = tanhf_safe (r2Raw) * 2.0f;
  const float rkPred = sigmoidf (rkRaw);

  const float clampedTargetR = clampf (actualReward, -2.0f, 2.0f);
  const float errR1 = clampedTargetR - r1Pred;
  const float errR2 = clampedTargetR - r2Pred;
  const float errRk = clampf (actualRisk, 0.0f, 1.0f) - rkPred;

  std::array<float, kWorldHiddenDim> gradH {};
  float stateErrSum = 0.0f;

  for (size_t o = 0; o < kStateDim; ++o) {
    float deltaRaw = bState_[o];
    for (size_t j = 0; j < kWorldHiddenDim; ++j) deltaRaw += wState_[o][j] * h[j];
    const float pred = clampf (state[o] + 0.35f * tanhf_safe (deltaRaw), -1.0f, 1.0f);
    const float e = clampf (nextState[o] - pred, -1.0f, 1.0f);
    stateErrSum += e * e;
    const float gOut = e * 0.35f * (1.0f - tanhf_safe (deltaRaw) * tanhf_safe (deltaRaw));
    bState_[o] = clampf (bState_[o] + lr * gOut, -2.0f, 2.0f);
    const float regS = 1.0f - 0.0015f * lr * std::fabs (e);
    for (size_t j = 0; j < kWorldHiddenDim; ++j) {
      gradH[j] += gOut * wState_[o][j];
      wState_[o][j] = clampf (wState_[o][j] * regS + lr * gOut * h[j], -2.0f, 2.0f);
    }
  }

  const float gR1 = clampf (errR1, -1.5f, 1.5f) * 0.5f;
  const float gR2 = clampf (errR2, -1.5f, 1.5f) * 0.5f;
  const float gRk = clampf (errRk, -1.0f, 1.0f);
  // Bootstrap step asymmetry keeps ensemble heads diverse on novel states while both converge on data
  const float lrR1 = lr * (((trainSteps_ % 3u) == 1u) ? 0.65f : 1.08f);
  const float lrR2 = lr * (((trainSteps_ % 3u) == 2u) ? 0.60f : 1.04f);
  const float regR = 1.0f - 0.0015f * lr * std::min (1.0f, std::fabs (errR1) + std::fabs (errRk));

  bReward_ = clampf (bReward_ + lrR1 * gR1, -2.5f, 2.5f);
  bRewardAlt_ = clampf (bRewardAlt_ + lrR2 * gR2, -2.5f, 2.5f);
  bRisk_ = clampf (bRisk_ + lr * gRk, -2.5f, 2.5f);

  for (size_t j = 0; j < kWorldHiddenDim; ++j) {
    gradH[j] += 0.55f * gR1 * wReward_[j] + 0.45f * gR2 * wRewardAlt_[j] + gRk * wRisk_[j];
    wReward_[j] = clampf (wReward_[j] * regR + lrR1 * gR1 * h[j], -2.5f, 2.5f);
    wRewardAlt_[j] = clampf (wRewardAlt_[j] * regR + lrR2 * gR2 * h[j], -2.5f, 2.5f);
    wRisk_[j] = clampf (wRisk_[j] * regR + lr * gRk * h[j], -2.5f, 2.5f);
  }

  // Backprop into hidden layer
  for (size_t j = 0; j < kWorldHiddenDim; ++j) {
    const float gh = clampf (gradH[j] * (1.0f - h[j] * h[j]), -1.0f, 1.0f);
    b1_[j] = clampf (b1_[j] + lr * gh, -2.5f, 2.5f);
    const float regH = 1.0f - 0.0015f * lr * std::fabs (gh);
    for (size_t i = 0; i < kInputDim; ++i) {
      w1_[j][i] = clampf (w1_[j][i] * regH + lr * gh * x[i], -2.5f, 2.5f);
    }
  }

  const float stateRmse = std::sqrt (stateErrSum / static_cast<float> (kStateDim));
  const float rewardSqErr = 0.5f * (errR1 * errR1 + errR2 * errR2);
  emaPredictionError_ = 0.94f * emaPredictionError_ + 0.06f * stateRmse;
  emaRewardMse_ = 0.94f * emaRewardMse_ + 0.06f * rewardSqErr;
  ++trainSteps_;
  return stateRmse;
}

RolloutPlan PredictiveWorldModel::plan (
  const StateVec &rootState,
  const std::vector<AutonomousGoal> &candidates,
  const std::array<float, kActionDim> &policyPriors,
  float riskAversion,
  float curiosityWeight,
  uint32_t horizon) {
  RolloutPlan best {};
  best.riskAdjustedValue = -1e9f;
  const uint32_t clampedH = std::max<uint32_t> (1u, std::min<uint32_t> (horizon, 6u));
  const size_t numCand = std::max<size_t> (1u, candidates.size ());

  for (size_t c = 0; c < numCand; ++c) {
    // Map goal dominant intent axis to primary action head
    uint32_t firstAction = static_cast<uint32_t> (c % kActionDim);
    if (c < candidates.size ()) {
      float bestAxis = -1.0f;
      for (size_t d = 0; d < kGoalDim; ++d) {
        if (candidates[c].intent[d] > bestAxis) {
          bestAxis = candidates[c].intent[d];
          firstAction = static_cast<uint32_t> (d);
        }
      }
    }

    StateVec simState = rootState;
    float discount = 1.0f;
    float totalReturn = 0.0f;
    float totalRisk = 0.0f;
    float totalUncertainty = 0.0f;
    uint32_t action = firstAction;

    for (uint32_t step = 0; step < clampedH; ++step) {
      const auto pred = predict (simState, action);
      totalReturn += discount * pred.predictedReward;
      totalRisk += discount * pred.predictedRisk;
      totalUncertainty += discount * pred.uncertainty;
      simState = pred.nextState;
      discount *= 0.88f;

      // Pick highest prior follow-up action for subsequent rollout steps
      uint32_t nextAct = action;
      float bestP = -1.0f;
      for (size_t a = 0; a < kActionDim; ++a) {
        const float score = policyPriors[a] + 0.15f * simState[a % kStateDim];
        if (score > bestP) {
          bestP = score;
          nextAct = static_cast<uint32_t> (a);
        }
      }
      action = nextAct;
    }

    const float avgRisk = totalRisk / static_cast<float> (clampedH);
    const float noveltyBonus = (c < candidates.size () ? candidates[c].noveltyScore : 0.0f) * curiosityWeight * 0.45f;
    const float infoBonus = (totalUncertainty / static_cast<float> (clampedH)) * curiosityWeight * 0.55f;
    const float priorBonus = policyPriors[firstAction % kActionDim] * 0.65f;
    const float riskAdjusted = totalReturn + priorBonus + infoBonus + noveltyBonus - riskAversion * avgRisk;

    ++rollouts_;
    if (riskAdjusted > best.riskAdjustedValue) {
      best.chosenGoalIndex = static_cast<uint32_t> (c);
      best.chosenActionIndex = firstAction;
      best.expectedReturn = totalReturn;
      best.riskAdjustedValue = riskAdjusted;
      best.epistemicBonus = infoBonus + noveltyBonus;
      best.predictedRisk = avgRisk;
      best.simulatedSteps = clampedH;
    }
  }

  return best;
}

void PredictiveWorldModel::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, w1_);
  appendPod (out, b1_);
  appendPod (out, wState_);
  appendPod (out, bState_);
  appendPod (out, wReward_);
  appendPod (out, bReward_);
  appendPod (out, wRisk_);
  appendPod (out, bRisk_);
  appendPod (out, wRewardAlt_);
  appendPod (out, bRewardAlt_);
  appendPod (out, trainSteps_);
  appendPod (out, rollouts_);
  appendPod (out, emaPredictionError_);
  appendPod (out, emaRewardMse_);
}

bool PredictiveWorldModel::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  return readPod (data, len, offset, w1_) &&
         readPod (data, len, offset, b1_) &&
         readPod (data, len, offset, wState_) &&
         readPod (data, len, offset, bState_) &&
         readPod (data, len, offset, wReward_) &&
         readPod (data, len, offset, bReward_) &&
         readPod (data, len, offset, wRisk_) &&
         readPod (data, len, offset, bRisk_) &&
         readPod (data, len, offset, wRewardAlt_) &&
         readPod (data, len, offset, bRewardAlt_) &&
         readPod (data, len, offset, trainSteps_) &&
         readPod (data, len, offset, rollouts_) &&
         readPod (data, len, offset, emaPredictionError_) &&
         readPod (data, len, offset, emaRewardMse_);
}

// ============================================================================
// Pillar 3: Open-Ended Skill Discovery (MAP-Elites + Compositional Synthesis)
// ============================================================================

OpenEndedSkillEngine::OpenEndedSkillEngine () {
  reset ();
}

size_t OpenEndedSkillEngine::descriptorToCell (const std::array<float, 3> &desc) const {
  const auto bin = [] (float v) -> size_t {
    const int idx = static_cast<int> (clampf (v, 0.0f, 0.999f) * static_cast<float> (kMapElitesBins));
    return static_cast<size_t> (std::max (0, std::min (static_cast<int> (kMapElitesBins) - 1, idx)));
  };
  return (bin (desc[0]) * kMapElitesBins + bin (desc[1])) * kMapElitesBins + bin (desc[2]);
}

std::array<float, 3> OpenEndedSkillEngine::computeDescriptor (const DiscoveredSkill &skill) const {
  float aggr = 0.0f, mob = 0.0f, range = 0.0f;
  const uint8_t n = std::max<uint8_t> (1u, std::min<uint8_t> (skill.stepCount, static_cast<uint8_t> (kMaxPrimitivesPerSkill)));
  for (uint8_t i = 0; i < n; ++i) {
    const auto &p = skill.steps[i];
    aggr += 0.5f * (p.forwardDrive + 1.0f);
    mob += clampf (std::fabs (p.strafeArc) * 0.7f + (1.0f - p.walkStealth) * 0.3f, 0.0f, 1.0f);
    range += clampf (p.burstRatio * 0.65f + (p.counterStrafe ? 0.35f : 0.0f), 0.0f, 1.0f);
  }
  const float inv = 1.0f / static_cast<float> (n);
  return { clampf (aggr * inv, 0.0f, 1.0f), clampf (mob * inv, 0.0f, 1.0f), clampf (range * inv, 0.0f, 1.0f) };
}

void OpenEndedSkillEngine::reset (uint32_t seed) {
  for (auto &cell : archive_) cell = DiscoveredSkill {};
  nextSkillId_ = 1u;
  totalDiscoveries_ = 0u;
  totalMutations_ = 0u;
  totalCrossovers_ = 0u;
  totalPruned_ = 0u;

  // Seed 8 diverse initial composite skills across the behavioral space
  for (int i = 0; i < 8; ++i) {
    GoalVec g {};
    for (size_t d = 0; d < kGoalDim; ++d) g[d] = randUnit (seed);
    synthesizeSkill (g, seed);
  }
}

uint32_t OpenEndedSkillEngine::synthesizeSkill (const GoalVec &contextGoal, uint32_t &rng) {
  // Collect occupied parent skills for crossover / mutation
  std::vector<size_t> occupiedIdx;
  occupiedIdx.reserve (kMapElitesCells);
  for (size_t i = 0; i < kMapElitesCells; ++i) {
    if (archive_[i].occupied) occupiedIdx.push_back (i);
  }

  DiscoveredSkill candidate {};
  candidate.id = nextSkillId_++;
  candidate.conditionCentroid = contextGoal;
  candidate.occupied = true;
  candidate.fitness = 0.50f;

  if (occupiedIdx.size () >= 2 && randUnit (rng) < 0.65f) {
    // Compositional crossover between two existing skills
    const size_t ia = occupiedIdx[xorshift32 (rng) % occupiedIdx.size ()];
    const size_t ib = occupiedIdx[xorshift32 (rng) % occupiedIdx.size ()];
    const auto &pa = archive_[ia];
    const auto &pb = archive_[ib];
    candidate.parentA = pa.id;
    candidate.parentB = pb.id;
    candidate.generation = std::max (pa.generation, pb.generation) + 1u;
    candidate.stepCount = static_cast<uint8_t> (2u + (xorshift32 (rng) % 3u)); // 2..4 steps

    for (uint8_t s = 0; s < candidate.stepCount; ++s) {
      const auto &src = (s % 2 == 0) ? pa.steps[s % pa.stepCount] : pb.steps[s % pb.stepCount];
      auto &dst = candidate.steps[s];
      dst = src;
      // Continuous parameter mutation
      dst.strafeArc = clampf (dst.strafeArc + randSigned (rng) * 0.35f, -1.0f, 1.0f);
      dst.forwardDrive = clampf (dst.forwardDrive + randSigned (rng) * 0.35f, -1.0f, 1.0f);
      dst.crouchCadence = clampf (dst.crouchCadence + randSigned (rng) * 0.25f, 0.0f, 1.0f);
      dst.walkStealth = clampf (dst.walkStealth + randSigned (rng) * 0.25f, 0.0f, 1.0f);
      dst.preaimLead = clampf (dst.preaimLead + randSigned (rng) * 4.0f, -15.0f, 15.0f);
      dst.burstRatio = clampf (dst.burstRatio + randSigned (rng) * 0.25f, 0.05f, 0.98f);
      dst.durationSec = clampf (dst.durationSec + randSigned (rng) * 0.20f, 0.15f, 1.50f);
      if (randUnit (rng) < 0.20f) dst.counterStrafe = !dst.counterStrafe;
      if (randUnit (rng) < 0.15f) dst.utilityCue = !dst.utilityCue;
    }
    ++totalCrossovers_;
  } else {
    // De-novo primitive synthesis conditioned on autonomous goal intent
    candidate.generation = 1u;
    candidate.stepCount = static_cast<uint8_t> (2u + (xorshift32 (rng) % 3u));
    for (uint8_t s = 0; s < candidate.stepCount; ++s) {
      auto &p = candidate.steps[s];
      p.strafeArc = clampf (randSigned (rng) * (0.4f + 0.6f * contextGoal[2]), -1.0f, 1.0f);
      p.forwardDrive = clampf ((contextGoal[0] - contextGoal[7]) + randSigned (rng) * 0.45f, -1.0f, 1.0f);
      p.crouchCadence = clampf (0.2f + 0.6f * randUnit (rng), 0.0f, 1.0f);
      p.walkStealth = clampf (contextGoal[2] * 0.7f + 0.3f * randUnit (rng), 0.0f, 1.0f);
      p.preaimLead = clampf (randSigned (rng) * 10.0f, -15.0f, 15.0f);
      p.burstRatio = clampf (0.3f + 0.65f * randUnit (rng), 0.05f, 0.98f);
      p.durationSec = clampf (0.25f + 0.75f * randUnit (rng), 0.15f, 1.50f);
      p.counterStrafe = (randUnit (rng) < 0.55f);
      p.utilityCue = (contextGoal[4] > 0.55f && randUnit (rng) < 0.35f);
    }
  }

  candidate.descriptor = computeDescriptor (candidate);
  const size_t cell = descriptorToCell (candidate.descriptor);

  // MAP-Elites insertion: fill empty niche or replace weaker occupant
  if (!archive_[cell].occupied || candidate.fitness >= archive_[cell].fitness - 0.04f) {
    if (archive_[cell].occupied) ++totalPruned_;
    archive_[cell] = candidate;
    ++totalDiscoveries_;
    return candidate.id;
  }
  return archive_[cell].id;
}

const DiscoveredSkill &OpenEndedSkillEngine::selectSkill (
  const GoalVec &goalIntent,
  float explorationTemp,
  uint32_t &rng) const {
  size_t bestCell = 0;
  float bestScore = -1e9f;
  bool found = false;

  for (size_t i = 0; i < kMapElitesCells; ++i) {
    const auto &sk = archive_[i];
    if (!sk.occupied) continue;
    const float contextMatch = 1.0f / (1.0f + goalDistance (sk.conditionCentroid, goalIntent));
    const float ucb = explorationTemp * std::sqrt (1.0f / static_cast<float> (sk.uses + 1u));
    const float promoBonus = sk.promoted ? 0.12f : 0.0f;
    const float score = sk.fitness * 0.65f + contextMatch * 0.45f + ucb + promoBonus + randUnit (rng) * 0.04f * explorationTemp;
    if (!found || score > bestScore) {
      bestScore = score;
      bestCell = i;
      found = true;
    }
  }
  return archive_[bestCell];
}

MotorModulation OpenEndedSkillEngine::evaluateSkill (const DiscoveredSkill &skill, float elapsedInSkill, bool unshackled) const {
  MotorModulation m {};
  if (!skill.occupied || skill.stepCount == 0u) return m;

  float totalDur = 0.0f;
  for (uint8_t i = 0; i < skill.stepCount; ++i) totalDur += std::max (0.1f, skill.steps[i].durationSec);
  const float t = (totalDur > 0.01f) ? std::fmod (std::max (0.0f, elapsedInSkill), totalDur) : 0.0f;

  float acc = 0.0f;
  const MicroPrimitive *active = &skill.steps[0];
  for (uint8_t i = 0; i < skill.stepCount; ++i) {
    acc += std::max (0.1f, skill.steps[i].durationSec);
    if (t <= acc) {
      active = &skill.steps[i];
      break;
    }
  }

  m.forwardBias = active->forwardDrive;
  m.strafeBias = active->strafeArc;
  m.crouchProb = active->crouchCadence;
  // AiBo 5.2.1: Autonomous double-duck (silent-run / duck-peek) & crouch-jump evolved from SkillGenome
  m.doubleDuckProb = clampf (0.55f * active->crouchCadence + 0.45f * active->walkStealth, 0.0f, 1.0f);
  m.crouchJumpProb = clampf (0.45f * active->crouchCadence + 0.35f * std::fabs (active->strafeArc) + 0.20f * std::max (0.0f, active->forwardDrive), 0.0f, 1.0f);
  m.walkProb = active->walkStealth;
  m.preaimYawOffset = active->preaimLead;
  m.burstDiscipline = active->burstRatio;
  m.aggressionScale = clampf (0.75f + 0.50f * (0.5f * (active->forwardDrive + 1.0f)), 0.5f, 1.4f);
  m.jumpProb = (unshackled && std::fabs (active->strafeArc) > 0.72f && active->forwardDrive > 0.35f) ? 0.35f : 0.0f;
  m.authorityWeight = unshackled ? 1.0f : 0.35f;
  m.requestCounterStrafe = active->counterStrafe;
  m.requestUtility = active->utilityCue;
  m.allowOffGraphSteer = unshackled;
  m.overrideLegacyFsm = unshackled;
  return m;
}

void OpenEndedSkillEngine::recordOutcome (uint32_t skillId, float reward, bool success, uint32_t &rng) {
  for (auto &sk : archive_) {
    if (!sk.occupied || sk.id != skillId) continue;
    sk.uses++;
    if (success) sk.successes++;
    const float alpha = 1.0f / static_cast<float> (std::min<uint32_t> (sk.uses, 16u));
    sk.avgReward = (1.0f - alpha) * sk.avgReward + alpha * reward;
    const float winRatio = static_cast<float> (sk.successes) / static_cast<float> (std::max<uint32_t> (sk.uses, 1u));
    sk.fitness = clampf (0.55f * (0.5f + 0.5f * tanhf_safe (sk.avgReward)) + 0.45f * winRatio, 0.05f, 0.99f);
    if (sk.uses >= 4u && sk.fitness >= 0.62f) {
      sk.promoted = true;
    } else if (sk.uses >= 6u && sk.fitness < 0.35f) {
      // Autonomous mutation of underperforming skill
      mutateSkillById (sk.id, rng);
    }
    return;
  }
}

uint32_t OpenEndedSkillEngine::mutateSkillById (uint32_t skillId, uint32_t &rng) {
  for (size_t i = 0; i < kMapElitesCells; ++i) {
    if (!archive_[i].occupied || archive_[i].id != skillId) continue;
    DiscoveredSkill mutant = archive_[i];
    mutant.id = nextSkillId_++;
    mutant.parentA = skillId;
    mutant.parentB = 0u;
    mutant.generation++;
    mutant.uses = 0u;
    mutant.successes = 0u;
    mutant.promoted = false;
    mutant.fitness = 0.52f;
    for (uint8_t s = 0; s < mutant.stepCount; ++s) {
      auto &p = mutant.steps[s];
      p.strafeArc = clampf (p.strafeArc + randSigned (rng) * 0.42f, -1.0f, 1.0f);
      p.forwardDrive = clampf (p.forwardDrive + randSigned (rng) * 0.42f, -1.0f, 1.0f);
      p.crouchCadence = clampf (p.crouchCadence + randSigned (rng) * 0.30f, 0.0f, 1.0f);
      p.burstRatio = clampf (p.burstRatio + randSigned (rng) * 0.25f, 0.05f, 0.98f);
      p.preaimLead = clampf (p.preaimLead + randSigned (rng) * 5.0f, -15.0f, 15.0f);
    }
    mutant.descriptor = computeDescriptor (mutant);
    const size_t newCell = descriptorToCell (mutant.descriptor);
    archive_[newCell] = mutant;
    ++totalMutations_;
    ++totalDiscoveries_;
    return mutant.id;
  }
  return 0u;
}

size_t OpenEndedSkillEngine::occupiedCells () const {
  size_t c = 0;
  for (const auto &sk : archive_) if (sk.occupied) ++c;
  return c;
}

size_t OpenEndedSkillEngine::promotedCount () const {
  size_t c = 0;
  for (const auto &sk : archive_) if (sk.occupied && sk.promoted) ++c;
  return c;
}

const DiscoveredSkill *OpenEndedSkillEngine::findById (uint32_t id) const {
  for (const auto &sk : archive_) {
    if (sk.occupied && sk.id == id) return &sk;
  }
  return nullptr;
}

void OpenEndedSkillEngine::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, archive_);
  appendPod (out, nextSkillId_);
  appendPod (out, totalDiscoveries_);
  appendPod (out, totalMutations_);
  appendPod (out, totalCrossovers_);
  appendPod (out, totalPruned_);
}

bool OpenEndedSkillEngine::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  return readPod (data, len, offset, archive_) &&
         readPod (data, len, offset, nextSkillId_) &&
         readPod (data, len, offset, totalDiscoveries_) &&
         readPod (data, len, offset, totalMutations_) &&
         readPod (data, len, offset, totalCrossovers_) &&
         readPod (data, len, offset, totalPruned_);
}

// ============================================================================
// Pillar 4: Reinforcement Learning & Meta-Learning (Actor-Critic + PER + MAML)
// ============================================================================

ActorCriticMetaLearner::ActorCriticMetaLearner () {
  reset ();
}

void ActorCriticMetaLearner::reset (uint32_t seed) {
  for (size_t a = 0; a < kActionDim; ++a) {
    for (size_t s = 0; s < kStateDim; ++s) {
      metaActorW_[a][s] = randSigned (seed) * 0.08f;
      fastActorW_[a][s] = metaActorW_[a][s];
      actorTrace_[a][s] = 0.0f;
    }
    metaActorB_[a] = 0.0f;
    fastActorB_[a] = 0.0f;
  }
  for (size_t s = 0; s < kStateDim; ++s) {
    metaCriticW_[s] = randSigned (seed) * 0.08f;
    fastCriticW_[s] = metaCriticW_[s];
    criticTrace_[s] = 0.0f;
  }
  metaCriticB_ = 0.0f;
  fastCriticB_ = 0.0f;

  for (auto &t : replay_) t = ReplayTransition {};
  replayCursor_ = 0u;
  replayCount_ = 0u;
  hyper_ = MetaHyperparams {};
  emaReturn_ = 0.0f;
  prevEmaReturn_ = 0.0f;
  rlUpdates_ = 0u;
  metaUpdates_ = 0u;
}

void ActorCriticMetaLearner::clearTraces () {
  for (auto &row : actorTrace_) row.fill (0.0f);
  criticTrace_.fill (0.0f);
}

std::array<float, kActionDim> ActorCriticMetaLearner::policyProbs (const StateVec &state) const {
  std::array<float, kActionDim> logits {};
  const float invTemp = 1.0f / clampf (hyper_.explorationTemp, 0.08f, 2.0f);
  float maxLogit = -1e9f;
  for (size_t a = 0; a < kActionDim; ++a) {
    float z = fastActorB_[a];
    for (size_t s = 0; s < kStateDim; ++s) z += fastActorW_[a][s] * state[s];
    logits[a] = clampf (z * invTemp, -10.0f, 10.0f);
    if (logits[a] > maxLogit) maxLogit = logits[a];
  }
  float sum = 0.0f;
  std::array<float, kActionDim> probs {};
  for (size_t a = 0; a < kActionDim; ++a) {
    probs[a] = std::exp (logits[a] - maxLogit);
    sum += probs[a];
  }
  if (sum <= 1e-6f) {
    probs.fill (1.0f / static_cast<float> (kActionDim));
  } else {
    for (size_t a = 0; a < kActionDim; ++a) probs[a] /= sum;
  }
  return probs;
}

float ActorCriticMetaLearner::estimateValue (const StateVec &state) const {
  float v = fastCriticB_;
  for (size_t s = 0; s < kStateDim; ++s) v += fastCriticW_[s] * state[s];
  return clampf (v, -4.0f, 4.0f);
}

float ActorCriticMetaLearner::learnOnline (
  const StateVec &state,
  uint32_t action,
  float reward,
  const StateVec &nextState,
  bool terminal,
  ActorCriticTraces *extTraces) {
  const uint32_t act = action % static_cast<uint32_t> (kActionDim);
  const float vNow = estimateValue (state);
  const float vNext = terminal ? 0.0f : estimateValue (nextState);
  const float tdError = clampf (reward + hyper_.discountGamma * vNext - vNow, -2.5f, 2.5f);

  const auto probs = policyProbs (state);
  const float decay = hyper_.discountGamma * hyper_.traceLambda;
  auto &aTr = extTraces ? extTraces->actor : actorTrace_;
  auto &cTr = extTraces ? extTraces->critic : criticTrace_;
  const float reg = 1.0f - clampf (0.002f * hyper_.learningRate * std::fabs (tdError), 0.0f, 0.0004f);

  // Update Critic eligibility traces & weights (isolated per-bot when extTraces is supplied)
  for (size_t s = 0; s < kStateDim; ++s) {
    cTr[s] = clampf (decay * cTr[s] + state[s], -4.0f, 4.0f);
    fastCriticW_[s] = clampf (fastCriticW_[s] * reg + hyper_.learningRate * tdError * cTr[s], -3.0f, 3.0f);
  }
  fastCriticB_ = clampf (fastCriticB_ + hyper_.learningRate * 0.5f * tdError, -3.0f, 3.0f);

  // Update Actor eligibility traces & PPO-style clipped advantage policy gradient
  const float clippedAdv = clampf (tdError, -1.2f, 1.2f);
  for (size_t a = 0; a < kActionDim; ++a) {
    const float gradLogPi = (a == act ? 1.0f : 0.0f) - probs[a];
    fastActorB_[a] = clampf (fastActorB_[a] + hyper_.learningRate * 0.5f * clippedAdv * gradLogPi, -3.0f, 3.0f);
    for (size_t s = 0; s < kStateDim; ++s) {
      aTr[a][s] = clampf (decay * aTr[a][s] + gradLogPi * state[s], -4.0f, 4.0f);
      fastActorW_[a][s] = clampf (fastActorW_[a][s] * reg + hyper_.learningRate * clippedAdv * aTr[a][s], -3.0f, 3.0f);
    }
  }

  // Insert into Prioritized Experience Replay buffer
  ReplayTransition tr {};
  tr.state = state;
  tr.nextState = nextState;
  tr.action = act;
  tr.reward = reward;
  tr.priority = std::fabs (tdError) + 0.05f;
  tr.terminal = terminal;
  tr.valid = true;
  replay_[replayCursor_] = tr;
  replayCursor_ = (replayCursor_ + 1u) % kReplayCapacity;
  if (replayCount_ < kReplayCapacity) ++replayCount_;

  emaReturn_ = 0.95f * emaReturn_ + 0.05f * reward;
  ++rlUpdates_;
  if (terminal) {
    if (extTraces) extTraces->clear ();
    else clearTraces ();
  }
  return tdError;
}

void ActorCriticMetaLearner::consolidateAndMetaAdapt (uint32_t &rng, size_t batchSize) {
  if (replayCount_ == 0u) return;

  // 1. Prioritized mini-batch replay consolidation on fast weights
  const size_t steps = std::min (batchSize, replayCount_);
  const float replayLr = hyper_.learningRate * 0.45f;
  for (size_t k = 0; k < steps; ++k) {
    // Tournament sampling by priority (O(1), deterministic-friendly)
    size_t bestIdx = xorshift32 (rng) % replayCount_;
    for (int t = 0; t < 3; ++t) {
      const size_t cand = xorshift32 (rng) % replayCount_;
      if (replay_[cand].valid && replay_[cand].priority > replay_[bestIdx].priority) bestIdx = cand;
    }
    auto &tr = replay_[bestIdx];
    if (!tr.valid) continue;
    const float vNow = estimateValue (tr.state);
    const float vNext = tr.terminal ? 0.0f : estimateValue (tr.nextState);
    const float td = clampf (tr.reward + hyper_.discountGamma * vNext - vNow, -2.0f, 2.0f);
    tr.priority = std::fabs (td) + 0.05f;

    const auto probs = policyProbs (tr.state);
    for (size_t s = 0; s < kStateDim; ++s) {
      fastCriticW_[s] = clampf (fastCriticW_[s] + replayLr * td * tr.state[s], -3.0f, 3.0f);
    }
    for (size_t a = 0; a < kActionDim; ++a) {
      const float g = (a == tr.action ? 1.0f : 0.0f) - probs[a];
      for (size_t s = 0; s < kStateDim; ++s) {
        fastActorW_[a][s] = clampf (fastActorW_[a][s] + replayLr * clampf (td, -1.0f, 1.0f) * g * tr.state[s], -3.0f, 3.0f);
      }
    }
  }

  // 2. Reptile / First-Order MAML outer-loop meta-weight update:
  // Pull meta-prior weights toward successful fast-adapted weights
  const float metaStep = (emaReturn_ >= prevEmaReturn_) ? 0.14f : 0.04f;
  for (size_t a = 0; a < kActionDim; ++a) {
    metaActorB_[a] += metaStep * (fastActorB_[a] - metaActorB_[a]);
    for (size_t s = 0; s < kStateDim; ++s) {
      metaActorW_[a][s] += metaStep * (fastActorW_[a][s] - metaActorW_[a][s]);
    }
  }
  metaCriticB_ += metaStep * (fastCriticB_ - metaCriticB_);
  for (size_t s = 0; s < kStateDim; ++s) {
    metaCriticW_[s] += metaStep * (fastCriticW_[s] - metaCriticW_[s]);
  }

  // 3. Autonomous Meta-Hyperparameter Self-Tuning
  const float deltaReturn = emaReturn_ - prevEmaReturn_;
  if (deltaReturn < -0.02f) {
    // Performance dipping: widen exploration & curiosity, modestly raise LR
    hyper_.explorationTemp = clampf (hyper_.explorationTemp + 0.03f, 0.12f, 0.90f);
    hyper_.curiosityWeight = clampf (hyper_.curiosityWeight + 0.02f, 0.08f, 0.65f);
    hyper_.learningRate = clampf (hyper_.learningRate * 1.04f, 0.010f, 0.080f);
  } else if (deltaReturn > 0.02f) {
    // Performance improving: sharpen exploitation & stabilize LR
    hyper_.explorationTemp = clampf (hyper_.explorationTemp - 0.02f, 0.12f, 0.90f);
    hyper_.curiosityWeight = clampf (hyper_.curiosityWeight - 0.01f, 0.08f, 0.65f);
    hyper_.learningRate = clampf (hyper_.learningRate * 0.98f, 0.010f, 0.080f);
  }
  prevEmaReturn_ = emaReturn_;
  ++metaUpdates_;
}

void ActorCriticMetaLearner::fastAdaptToNewMap () {
  // Initialize fast weights directly from cross-map meta-learned initialization (few-shot transfer)
  fastActorW_ = metaActorW_;
  fastActorB_ = metaActorB_;
  fastCriticW_ = metaCriticW_;
  fastCriticB_ = metaCriticB_;
  clearTraces ();
  // Temporarily elevate exploration for rapid novel-map discovery
  hyper_.explorationTemp = clampf (std::max (hyper_.explorationTemp, 0.45f), 0.12f, 0.90f);
  hyper_.curiosityWeight = clampf (std::max (hyper_.curiosityWeight, 0.32f), 0.08f, 0.65f);
}

void ActorCriticMetaLearner::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, metaActorW_);
  appendPod (out, metaActorB_);
  appendPod (out, metaCriticW_);
  appendPod (out, metaCriticB_);
  appendPod (out, fastActorW_);
  appendPod (out, fastActorB_);
  appendPod (out, fastCriticW_);
  appendPod (out, fastCriticB_);
  appendPod (out, hyper_);
  appendPod (out, emaReturn_);
  appendPod (out, prevEmaReturn_);
  appendPod (out, rlUpdates_);
  appendPod (out, metaUpdates_);
}

bool ActorCriticMetaLearner::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  return readPod (data, len, offset, metaActorW_) &&
         readPod (data, len, offset, metaActorB_) &&
         readPod (data, len, offset, metaCriticW_) &&
         readPod (data, len, offset, metaCriticB_) &&
         readPod (data, len, offset, fastActorW_) &&
         readPod (data, len, offset, fastActorB_) &&
         readPod (data, len, offset, fastCriticW_) &&
         readPod (data, len, offset, fastCriticB_) &&
         readPod (data, len, offset, hyper_) &&
         readPod (data, len, offset, emaReturn_) &&
         readPod (data, len, offset, prevEmaReturn_) &&
         readPod (data, len, offset, rlUpdates_) &&
         readPod (data, len, offset, metaUpdates_);
}

// ============================================================================
// Pillar 5: Long-Term Memory & Adaptive Intelligence
// ============================================================================

GoalVec OpponentFingerprint::computeCounterBias () const {
  GoalVec b {};
  b.fill (0.5f);
  // Counter aggressive rusher with anchor/crossfire/utility; counter passive camper with flank/tempo-shift
  b[6] = clampf (0.35f + 0.55f * aggression, 0.05f, 0.95f);       // AnchorHold
  b[4] = clampf (0.30f + 0.50f * aggression, 0.05f, 0.95f);       // UtilitySetup
  b[2] = clampf (0.30f + 0.55f * (1.0f - aggression), 0.05f, 0.95f); // StealthFlank
  b[3] = clampf (0.35f + 0.45f * predictability, 0.05f, 0.95f);   // TempoShift
  b[5] = clampf (0.35f + 0.50f * aimLethality, 0.05f, 0.95f);     // TradeSupport against lethal aimers
  b[0] = clampf (0.40f + 0.40f * (1.0f - aimLethality), 0.05f, 0.95f); // Direct Push
  b[1] = clampf (0.45f + 0.35f * flankTendency, 0.05f, 0.95f);    // MapControl
  b[7] = clampf (0.25f + 0.40f * aimLethality, 0.05f, 0.95f);     // Preserve
  return b;
}

EpisodicSemanticMemory::EpisodicSemanticMemory () {
  reset ();
}

void EpisodicSemanticMemory::reset () {
  for (auto &e : episodes_) e = EpisodeRecord {};
  epCursor_ = 0u;
  epCount_ = 0u;
  clock_ = 0u;
  opponents_.clear ();
  mapKnowledge_.clear ();
  nodeKnowledge_.clear ();
  mapTeamNodeVisits_.clear ();
  currentMapHash_ = 0u;
  universalPrior_.fill (0.5f);
}

uint32_t EpisodicSemanticMemory::hashString (const std::string &s) {
  return fnv1a32 (reinterpret_cast<const uint8_t *> (s.data ()), s.size ());
}

uint32_t EpisodicSemanticMemory::sectorHashFor (const Vec &pos) {
  const int gx = static_cast<int> (std::floor (pos.x / 256.0f));
  const int gy = static_cast<int> (std::floor (pos.y / 256.0f));
  const int gz = static_cast<int> (std::floor (pos.z / 128.0f));
  uint32_t h = 2166136261u;
  h = (h ^ static_cast<uint32_t> (gx)) * 16777619u;
  h = (h ^ static_cast<uint32_t> (gy)) * 16777619u;
  h = (h ^ static_cast<uint32_t> (gz)) * 16777619u;
  return h;
}

std::array<float, kEpisodeSigDim> EpisodicSemanticMemory::makeSignature (const StateVec &state) {
  std::array<float, kEpisodeSigDim> sig {};
  for (size_t i = 0; i < kEpisodeSigDim; ++i) sig[i] = state[i];
  return sig;
}

void EpisodicSemanticMemory::setMap (const std::string &mapName) {
  currentMapHash_ = hashString (mapName);
}

void EpisodicSemanticMemory::storeEpisode (
  const StateVec &state,
  uint8_t roundPhase,
  const GoalVec &goalIntent,
  uint32_t skillId,
  uint32_t opponentToken,
  float reward,
  float surprise) {
  EpisodeRecord rec {};
  rec.mapHash = currentMapHash_;
  rec.roundPhase = roundPhase;
  rec.signature = makeSignature (state);
  rec.goalIntent = goalIntent;
  rec.skillId = skillId;
  rec.opponentToken = opponentToken;
  rec.reward = clampf (reward, -3.0f, 3.0f);
  rec.surprise = clampf (surprise, 0.0f, 2.0f);
  rec.timestamp = ++clock_;
  rec.valid = true;

  episodes_[epCursor_] = rec;
  epCursor_ = (epCursor_ + 1u) % kMaxEpisodes;
  if (epCount_ < kMaxEpisodes) ++epCount_;

  // Update universal semantic transfer prior from positive-outcome episodes
  if (reward > 0.15f) {
    const float w = clampf (reward * 0.04f, 0.01f, 0.08f);
    for (size_t d = 0; d < kGoalDim; ++d) {
      universalPrior_[d] = clampf ((1.0f - w) * universalPrior_[d] + w * goalIntent[d], 0.05f, 0.95f);
    }
  }
}

GoalVec EpisodicSemanticMemory::recallGoalBias (const StateVec &state, uint32_t opponentToken, float *outConfidence) const {
  GoalVec acc = universalPrior_;
  if (epCount_ == 0u) {
    if (outConfidence) *outConfidence = 0.0f;
    return acc;
  }

  const auto query = makeSignature (state);
  GoalVec weightedSum {};
  float totalWeight = 0.0f;

  for (size_t i = 0; i < epCount_; ++i) {
    const auto &ep = episodes_[i];
    if (!ep.valid) continue;
    const float sim = cosineSim (query, ep.signature);
    if (sim < 0.30f) continue;

    float w = sim * sim;
    if (ep.mapHash == currentMapHash_) w *= 1.45f;
    else w *= 0.70f; // Cross-map semantic transfer!
    if (opponentToken != 0u && ep.opponentToken == opponentToken) w *= 1.50f;
    w *= (1.0f + 0.35f * ep.surprise);

    // Positive episodes attract toward that goal; negative episodes repel toward its complement
    for (size_t d = 0; d < kGoalDim; ++d) {
      const float target = (ep.reward >= 0.0f) ? ep.goalIntent[d] : (1.0f - ep.goalIntent[d]);
      weightedSum[d] += w * std::fabs (ep.reward + 0.15f) * target;
    }
    totalWeight += w * std::fabs (ep.reward + 0.15f);
  }

  if (totalWeight > 1e-4f) {
    const float conf = clampf (totalWeight / (totalWeight + 3.0f), 0.0f, 0.95f);
    for (size_t d = 0; d < kGoalDim; ++d) {
      const float recalled = clampf (weightedSum[d] / totalWeight, 0.0f, 1.0f);
      acc[d] = clampf ((1.0f - conf) * universalPrior_[d] + conf * recalled, 0.0f, 1.0f);
    }
    if (outConfidence) *outConfidence = conf;
  } else {
    if (outConfidence) *outConfidence = 0.0f;
  }
  return acc;
}

void EpisodicSemanticMemory::observeOpponent (uint32_t token, const WorldObservation &obs, bool botWonDuel, bool duelEnded) {
  if (token == 0u) return;
  auto &op = opponents_[token];
  op.token = token;
  op.encounters++;

  const float enemySpeed = std::sqrt (obs.enemyVel.x * obs.enemyVel.x + obs.enemyVel.y * obs.enemyVel.y);
  const float speedNorm = clampf (enemySpeed / 250.0f, 0.0f, 1.0f);
  const float closeNorm = clampf (1.0f - obs.enemyDistance / 1600.0f, 0.0f, 1.0f);

  op.aggression = 0.85f * op.aggression + 0.15f * clampf (0.55f * speedNorm + 0.45f * closeNorm, 0.0f, 1.0f);
  op.peekTendency = 0.85f * op.peekTendency + 0.15f * speedNorm;
  if (std::fabs (obs.enemyYawDelta) > 65.0f) {
    op.flankTendency = clampf (0.82f * op.flankTendency + 0.18f * 1.0f, 0.0f, 1.0f);
  } else {
    op.flankTendency = clampf (0.94f * op.flankTendency, 0.0f, 1.0f);
  }

  // Track sector repetition to measure opponent predictability
  const uint32_t sec = sectorHashFor (obs.enemyPos);
  int matches = 0;
  for (auto prev : op.recentSectors) if (prev != 0u && prev == sec) ++matches;
  op.recentSectors[op.sectorCursor % 4u] = sec;
  op.sectorCursor++;
  const float repeatSignal = clampf (static_cast<float> (matches) / 3.0f, 0.0f, 1.0f);
  op.predictability = 0.82f * op.predictability + 0.18f * repeatSignal;

  if (duelEnded) {
    if (botWonDuel) {
      op.winsAgainst++;
      op.aimLethality = clampf (0.88f * op.aimLethality + 0.12f * 0.25f, 0.1f, 0.95f);
    } else {
      op.lossesAgainst++;
      op.aimLethality = clampf (0.85f * op.aimLethality + 0.15f * 0.90f, 0.1f, 0.95f);
    }
  }

  if (opponents_.size () > kMaxOpponents) {
    auto least = opponents_.begin ();
    for (auto it = opponents_.begin (); it != opponents_.end (); ++it) {
      if (it->second.encounters < least->second.encounters) least = it;
    }
    opponents_.erase (least);
  }
}

GoalVec EpisodicSemanticMemory::opponentCounterBias (uint32_t token) const {
  const auto it = opponents_.find (token);
  if (it == opponents_.end ()) return universalPrior_;
  return it->second.computeCounterBias ();
}

float EpisodicSemanticMemory::averageOpponentPredictability () const {
  if (opponents_.empty ()) return 0.35f;
  float sum = 0.0f;
  for (const auto &kv : opponents_) sum += kv.second.predictability;
  return sum / static_cast<float> (opponents_.size ());
}

void EpisodicSemanticMemory::updateMapSector (const Vec &pos, float dangerDelta, float controlDelta, float ambushReward) {
  auto &sectors = mapKnowledge_[currentMapHash_];
  const uint32_t h = sectorHashFor (pos);
  for (auto &s : sectors) {
    if (s.sectorHash == h) {
      s.danger = clampf (s.danger + dangerDelta, 0.02f, 0.98f);
      s.controlValue = clampf (s.controlValue + controlDelta, 0.02f, 0.98f);
      if (ambushReward != 0.0f) {
        s.ambushSuccess = clampf (0.82f * s.ambushSuccess + 0.18f * clampf (0.5f + 0.5f * ambushReward, 0.0f, 1.0f), 0.02f, 0.98f);
      }
      s.visits++;
      return;
    }
  }
  if (sectors.size () < kMaxMapSectors) {
    MapSectorKnowledge ns {};
    ns.sectorHash = h;
    ns.center = pos;
    ns.danger = clampf (0.30f + dangerDelta, 0.02f, 0.98f);
    ns.controlValue = clampf (0.50f + controlDelta, 0.02f, 0.98f);
    ns.ambushSuccess = clampf (0.50f + 0.25f * ambushReward, 0.02f, 0.98f);
    ns.visits = 1u;
    sectors.push_back (ns);
  }
}

float EpisodicSemanticMemory::sectorDanger (const Vec &pos) const {
  const auto it = mapKnowledge_.find (currentMapHash_);
  if (it == mapKnowledge_.end ()) return 0.30f;
  const uint32_t h = sectorHashFor (pos);
  for (const auto &s : it->second) {
    if (s.sectorHash == h) return s.danger;
  }
  return 0.30f;
}

float EpisodicSemanticMemory::sectorOpportunity (const Vec &pos) const {
  const auto it = mapKnowledge_.find (currentMapHash_);
  if (it == mapKnowledge_.end ()) return 0.50f;
  const uint32_t h = sectorHashFor (pos);
  for (const auto &s : it->second) {
    if (s.sectorHash == h) return 0.55f * s.controlValue + 0.45f * s.ambushSuccess;
  }
  return 0.50f;
}

bool EpisodicSemanticMemory::findSafestSector (const Vec &avoidPos, Vec &outSafePos) const {
  const auto it = mapKnowledge_.find (currentMapHash_);
  if (it == mapKnowledge_.end () || it->second.empty ()) return false;
  float bestScore = -1e9f;
  bool found = false;
  for (const auto &s : it->second) {
    const float dist = distance (s.center, avoidPos);
    const float score = (1.0f - s.danger) * 1.4f + clampf (dist / 1600.0f, 0.0f, 1.2f);
    if (!found || score > bestScore) {
      bestScore = score;
      outSafePos = s.center;
      found = true;
    }
  }
  return found;
}

bool EpisodicSemanticMemory::isNovelMap () const {
  const auto it = mapKnowledge_.find (currentMapHash_);
  const auto nit = nodeKnowledge_.find (currentMapHash_);
  const size_t secN = (it == mapKnowledge_.end ()) ? 0u : it->second.size ();
  const size_t nodeN = (nit == nodeKnowledge_.end ()) ? 0u : nit->second.size ();
  return secN < 4u && nodeN < 8u;
}

size_t EpisodicSemanticMemory::currentMapSectors () const {
  const auto it = mapKnowledge_.find (currentMapHash_);
  return it == mapKnowledge_.end () ? 0u : it->second.size ();
}

void EpisodicSemanticMemory::recordNodeVisit (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, uint8_t phase) {
  if (nodeIndex < 0 || nodeIndex >= 8192 || currentMapHash_ == 0u) return;
  const size_t t = (team == 1u) ? 1u : 0u;
  const size_t ph = std::min<size_t> (phase, 3u);
  auto &table = nodeKnowledge_[currentMapHash_];
  auto it = table.find (nodeIndex);
  if (it == table.end ()) {
    if (table.size () >= kMaxLearnedNodesPerMap) {
      auto weakest = table.begin ();
      uint32_t lowestScore = 0xFFFFFFFFu;
      for (auto cand = table.begin (); cand != table.end (); ++cand) {
        const uint32_t v = cand->second.visits[0] + cand->second.visits[1] +
          static_cast<uint32_t> ((cand->second.watchConfidence[0] + cand->second.watchConfidence[1]) * 20.0f);
        if (v < lowestScore) {
          lowestScore = v;
          weakest = cand;
        }
      }
      table.erase (weakest);
    }
    NodeTacticalKnowledge nk {};
    nk.nodeIndex = nodeIndex;
    nk.origin = nodeOrigin;
    it = table.emplace (nodeIndex, nk).first;
  } else {
    it->second.origin = nodeOrigin;
  }
  if (it->second.visits[t] < 100000000u) it->second.visits[t]++;
  auto &tot = mapTeamNodeVisits_[currentMapHash_][t];
  if (tot < 1000000000u) ++tot;
  // Gentle decay toward 0 when visited repeatedly without events so unrewarding camp spots naturally lose appeal
  it->second.qValue[t][ph] *= 0.992f;
}

void EpisodicSemanticMemory::reinforceNodeOutcome (
  int32_t nodeIndex,
  const Vec &nodeOrigin,
  uint8_t team,
  uint8_t phase,
  float reward,
  float dangerDelta) {
  if (nodeIndex < 0 || nodeIndex >= 8192 || currentMapHash_ == 0u) return;
  const size_t t = (team == 1u) ? 1u : 0u;
  const size_t ph = std::min<size_t> (phase, 3u);
  auto &table = nodeKnowledge_[currentMapHash_];
  auto it = table.find (nodeIndex);
  if (it == table.end ()) {
    recordNodeVisit (nodeIndex, nodeOrigin, team, phase);
    it = table.find (nodeIndex);
    if (it == table.end ()) return;
  }
  auto &nk = it->second;
  nk.origin = nodeOrigin;
  const float alpha = clampf (0.28f / std::sqrt (1.0f + 0.10f * static_cast<float> (nk.visits[t])), 0.05f, 0.28f);
  const float clampedR = clampf (reward, -1.50f, 1.50f);
  nk.qValue[t][ph] = clampf (nk.qValue[t][ph] + alpha * (clampedR - nk.qValue[t][ph]), -1.25f, 1.50f);
  // Generalize 30% of tactical lesson across other round phases on this node
  for (size_t p = 0; p < 4u; ++p) {
    if (p == ph) continue;
    nk.qValue[t][p] = clampf (nk.qValue[t][p] + 0.30f * alpha * (clampedR - nk.qValue[t][p]), -1.25f, 1.50f);
  }
  nk.danger[t] = clampf (nk.danger[t] + dangerDelta, 0.02f, 0.98f);
}

void EpisodicSemanticMemory::observeNodeSightline (
  int32_t nodeIndex,
  const Vec &nodeOrigin,
  uint8_t team,
  const Vec &enemyPos,
  float weight) {
  if (nodeIndex < 0 || nodeIndex >= 8192 || currentMapHash_ == 0u) return;
  const Vec diff = enemyPos - nodeOrigin;
  const float dist = diff.length ();
  if (!std::isfinite (dist) || dist < 48.0f || dist > 8192.0f) return;

  const size_t t = (team == 1u) ? 1u : 0u;
  auto &table = nodeKnowledge_[currentMapHash_];
  auto it = table.find (nodeIndex);
  if (it == table.end ()) {
    recordNodeVisit (nodeIndex, nodeOrigin, team, 1u);
    it = table.find (nodeIndex);
    if (it == table.end ()) return;
  }
  auto &nk = it->second;
  nk.origin = nodeOrigin;
  const Vec unit (diff.x / dist, diff.y / dist, diff.z / dist);
  const float w = clampf (weight, 0.10f, 2.0f);
  if (nk.watchConfidence[t] < 0.05f) {
    nk.watchDir[t] = unit;
    nk.watchConfidence[t] = clampf (0.28f * w, 0.12f, 0.95f);
  } else {
    const float blend = clampf (0.22f * w, 0.05f, 0.45f);
    const Vec mixed (
      nk.watchDir[t].x * (1.0f - blend) + unit.x * blend,
      nk.watchDir[t].y * (1.0f - blend) + unit.y * blend,
      nk.watchDir[t].z * (1.0f - blend) + unit.z * blend);
    const float len = mixed.length ();
    if (len > 0.05f) {
      nk.watchDir[t] = Vec (mixed.x / len, mixed.y / len, mixed.z / len);
      nk.watchConfidence[t] = clampf (0.86f * nk.watchConfidence[t] + 0.20f * len * std::min (1.2f, w), 0.08f, 0.98f);
    }
  }
}

float EpisodicSemanticMemory::evaluateNodeUtility (
  int32_t nodeIndex,
  uint8_t team,
  uint8_t phase,
  const GoalVec &intent,
  float explorationWeight) const {
  if (nodeIndex < 0 || currentMapHash_ == 0u) return 0.0f;
  const size_t t = (team == 1u) ? 1u : 0u;
  const size_t ph = std::min<size_t> (phase, 3u);
  const auto mapIt = nodeKnowledge_.find (currentMapHash_);
  if (mapIt == nodeKnowledge_.end ()) {
    return 0.36f * explorationWeight;
  }
  uint32_t totalVisits = 1u;
  const auto tvIt = mapTeamNodeVisits_.find (currentMapHash_);
  if (tvIt != mapTeamNodeVisits_.end ()) totalVisits = std::max<uint32_t> (1u, tvIt->second[t]);

  const auto it = mapIt->second.find (nodeIndex);
  if (it == mapIt->second.end () || it->second.visits[t] == 0u) {
    // Unexplored node gets UCB1 novelty bonus so bots discover the whole map organically
    return clampf (0.34f * explorationWeight * std::sqrt (std::log (static_cast<float> (totalVisits + 2u))), 0.10f, 0.95f);
  }

  const auto &nk = it->second;
  const float q = nk.qValue[t][ph];
  const float ucb = explorationWeight * 0.36f *
    std::sqrt (std::log (static_cast<float> (totalVisits + 2u)) / static_cast<float> (nk.visits[t] + 1u));
  // Align danger & learned sightlines with bot's autonomous GoalVec intent
  const float caution = clampf (0.5f * (intent[6] + intent[7]) - 0.35f * intent[0], -0.4f, 0.8f);
  const float riskTerm = -caution * (nk.danger[t] - 0.30f) * 0.65f;
  const float sightlineBonus = nk.watchConfidence[t] * (0.14f + 0.18f * intent[6] + 0.10f * intent[1]);
  return q + ucb + riskTerm + sightlineBonus;
}

bool EpisodicSemanticMemory::queryLearnedThreatPoint (
  int32_t nodeIndex,
  const Vec &selfPos,
  uint8_t team,
  Vec &outThreatPoint,
  float &outConfidence) const {
  outConfidence = 0.0f;
  if (currentMapHash_ == 0u) return false;
  const auto mapIt = nodeKnowledge_.find (currentMapHash_);
  if (mapIt == nodeKnowledge_.end () || mapIt->second.empty ()) return false;
  const size_t t = (team == 1u) ? 1u : 0u;

  if (nodeIndex >= 0) {
    const auto it = mapIt->second.find (nodeIndex);
    if (it != mapIt->second.end () && it->second.watchConfidence[t] >= 0.14f) {
      const auto &nk = it->second;
      outThreatPoint = Vec (
        nk.origin.x + nk.watchDir[t].x * 620.0f,
        nk.origin.y + nk.watchDir[t].y * 620.0f,
        nk.origin.z + nk.watchDir[t].z * 620.0f);
      outConfidence = nk.watchConfidence[t];
      return true;
    }
  }

  // Parallax-corrected spatial transfer from nearby learned nodes on the same elevation
  const NodeTacticalKnowledge *bestNeighbor = nullptr;
  float bestScore = 0.0f;
  for (const auto &kv : mapIt->second) {
    const auto &nk = kv.second;
    if (nk.watchConfidence[t] < 0.22f) continue;
    if (std::fabs (nk.origin.z - selfPos.z) > 88.0f) continue;
    const float dx = nk.origin.x - selfPos.x;
    const float dy = nk.origin.y - selfPos.y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > 280.0f * 280.0f) continue;
    const float prox = 1.0f - std::sqrt (d2) / 300.0f;
    const float s = nk.watchConfidence[t] * (0.55f + 0.45f * prox);
    if (s > bestScore) {
      bestScore = s;
      bestNeighbor = &nk;
    }
  }
  if (bestNeighbor) {
    outThreatPoint = Vec (
      bestNeighbor->origin.x + bestNeighbor->watchDir[t].x * 620.0f,
      bestNeighbor->origin.y + bestNeighbor->watchDir[t].y * 620.0f,
      bestNeighbor->origin.z + bestNeighbor->watchDir[t].z * 620.0f);
    outConfidence = bestScore * 0.85f;
    return true;
  }
  return false;
}

size_t EpisodicSemanticMemory::currentMapLearnedNodes () const {
  const auto it = nodeKnowledge_.find (currentMapHash_);
  return it == nodeKnowledge_.end () ? 0u : it->second.size ();
}

size_t EpisodicSemanticMemory::currentMapLearnedSightlines () const {
  const auto it = nodeKnowledge_.find (currentMapHash_);
  if (it == nodeKnowledge_.end ()) return 0u;
  size_t c = 0u;
  for (const auto &kv : it->second) {
    if (kv.second.watchConfidence[0] >= 0.15f || kv.second.watchConfidence[1] >= 0.15f) ++c;
  }
  return c;
}

void EpisodicSemanticMemory::serializeNodeKnowledge (std::vector<uint8_t> &out) const {
  const uint32_t mCount = static_cast<uint32_t> (std::min<size_t> (nodeKnowledge_.size (), 32u));
  appendPod (out, mCount);
  uint32_t writtenMaps = 0u;
  for (const auto &mkv : nodeKnowledge_) {
    if (writtenMaps >= mCount) break;
    ++writtenMaps;
    appendPod (out, mkv.first);
    std::array<uint32_t, 2> tv { 0u, 0u };
    const auto tvIt = mapTeamNodeVisits_.find (mkv.first);
    if (tvIt != mapTeamNodeVisits_.end ()) tv = tvIt->second;
    appendPod (out, tv);
    const uint32_t nCount = static_cast<uint32_t> (std::min<size_t> (mkv.second.size (), kMaxLearnedNodesPerMap));
    appendPod (out, nCount);
    uint32_t writtenNodes = 0u;
    for (const auto &nkv : mkv.second) {
      if (writtenNodes >= nCount) break;
      ++writtenNodes;
      appendPod (out, nkv.second);
    }
  }
}

bool EpisodicSemanticMemory::deserializeNodeKnowledge (const uint8_t *data, size_t len, size_t &offset) {
  uint32_t mCount = 0u;
  if (!readPod (data, len, offset, mCount) || mCount > 64u) return false;
  nodeKnowledge_.clear ();
  mapTeamNodeVisits_.clear ();
  for (uint32_t m = 0u; m < mCount; ++m) {
    uint32_t mh = 0u, nCount = 0u;
    std::array<uint32_t, 2> tv {};
    if (!readPod (data, len, offset, mh) ||
        !readPod (data, len, offset, tv) ||
        !readPod (data, len, offset, nCount) ||
        nCount > kMaxLearnedNodesPerMap * 2u) {
      return false;
    }
    mapTeamNodeVisits_[mh] = tv;
    auto &tbl = nodeKnowledge_[mh];
    for (uint32_t i = 0u; i < nCount; ++i) {
      NodeTacticalKnowledge nk {};
      if (!readPod (data, len, offset, nk)) return false;
      if (nk.nodeIndex >= 0 && nk.nodeIndex < 8192 && tbl.size () < kMaxLearnedNodesPerMap) {
        tbl[nk.nodeIndex] = nk;
      }
    }
  }
  return true;
}

void EpisodicSemanticMemory::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, epCursor_);
  appendPod (out, epCount_);
  appendPod (out, clock_);
  appendPod (out, universalPrior_);
  appendPod (out, episodes_);

  const uint32_t oppCount = static_cast<uint32_t> (opponents_.size ());
  appendPod (out, oppCount);
  for (const auto &kv : opponents_) appendPod (out, kv.second);

  const uint32_t mapCount = static_cast<uint32_t> (mapKnowledge_.size ());
  appendPod (out, mapCount);
  for (const auto &kv : mapKnowledge_) {
    appendPod (out, kv.first);
    const uint32_t secCount = static_cast<uint32_t> (kv.second.size ());
    appendPod (out, secCount);
    for (const auto &sec : kv.second) appendPod (out, sec);
  }
}

bool EpisodicSemanticMemory::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  if (!readPod (data, len, offset, epCursor_) ||
      !readPod (data, len, offset, epCount_) ||
      !readPod (data, len, offset, clock_) ||
      !readPod (data, len, offset, universalPrior_) ||
      !readPod (data, len, offset, episodes_)) {
    return false;
  }
  epCursor_ %= kMaxEpisodes;
  if (epCount_ > kMaxEpisodes) epCount_ = kMaxEpisodes;

  uint32_t oppCount = 0u;
  if (!readPod (data, len, offset, oppCount) || oppCount > kMaxOpponents * 2u) return false;
  opponents_.clear ();
  for (uint32_t i = 0; i < oppCount; ++i) {
    OpponentFingerprint op {};
    if (!readPod (data, len, offset, op)) return false;
    opponents_[op.token] = op;
  }

  uint32_t mapCount = 0u;
  if (!readPod (data, len, offset, mapCount) || mapCount > 256u) return false;
  mapKnowledge_.clear ();
  for (uint32_t m = 0; m < mapCount; ++m) {
    uint32_t mh = 0u, sc = 0u;
    if (!readPod (data, len, offset, mh) || !readPod (data, len, offset, sc) || sc > kMaxMapSectors * 2u) return false;
    auto &vec = mapKnowledge_[mh];
    vec.resize (sc);
    for (uint32_t s = 0; s < sc; ++s) {
      if (!readPod (data, len, offset, vec[s])) return false;
    }
  }
  return true;
}

// ============================================================================
// Pillar 6: Autonomous Self-Evaluation
// ============================================================================

const char *failureCauseName (FailureCause cause) {
  switch (cause) {
    case FailureCause::None: return "None";
    case FailureCause::AimExecution: return "AimExecution";
    case FailureCause::Overexposure: return "Overexposure";
    case FailureCause::BadTiming: return "BadTiming";
    case FailureCause::PredictablePattern: return "PredictablePattern";
    case FailureCause::WorldModelError: return "WorldModelError";
    case FailureCause::WrongGoal: return "WrongGoal";
    case FailureCause::SkillMismatch: return "SkillMismatch";
    case FailureCause::LowResource: return "LowResource";
  }
  return "Unknown";
}

void SelfEvaluationEngine::reset () {
  causeCounts_.fill (0u);
  evaluations_ = 0u;
  correctionsApplied_ = 0u;
  emaRegret_ = 0.0f;
  emaCalibrationError_ = 0.25f;
  emaAutonomyEfficiency_ = 0.50f;
  lastCause_ = FailureCause::None;
}

SelfCorrectionDirective SelfEvaluationEngine::evaluateDecision (
  const DecisionTrace &trace,
  float bestAlternativePredictedReturn,
  float opponentPredictability) {
  SelfCorrectionDirective dir {};
  ++evaluations_;

  const float predErr = std::fabs (trace.predictedReward - trace.actualReward);
  const float regret = std::max (0.0f, bestAlternativePredictedReturn - trace.actualReward);

  emaCalibrationError_ = 0.92f * emaCalibrationError_ + 0.08f * predErr;
  emaRegret_ = 0.92f * emaRegret_ + 0.08f * regret;
  const float effSample = clampf (0.5f + 0.35f * trace.actualReward - 0.15f * regret, 0.0f, 1.0f);
  emaAutonomyEfficiency_ = 0.92f * emaAutonomyEfficiency_ + 0.08f * effSample;

  dir.regret = regret;

  if (trace.actualReward >= 0.05f && regret < 0.30f) {
    dir.primaryCause = FailureCause::None;
    causeCounts_[static_cast<size_t> (FailureCause::None)]++;
    return dir;
  }

  // Causal Failure Attribution Tree
  FailureCause cause = FailureCause::WrongGoal;
  if (predErr > 0.65f) {
    cause = FailureCause::WorldModelError;
    dir.boostWorldModelTraining = true;
  } else if (trace.healthAtDecision < 32.0f && trace.goalIntent[0] > 0.60f) {
    cause = FailureCause::LowResource;
    dir.riskAversionDelta = +0.04f;
  } else if (trace.predictedRisk > 0.65f && trace.goalIntent[0] > 0.55f) {
    cause = FailureCause::Overexposure;
    dir.riskAversionDelta = +0.05f;
  } else if (opponentPredictability > 0.60f) {
    cause = FailureCause::PredictablePattern;
    dir.increasePatternEntropy = true;
    dir.explorationTempDelta = +0.04f;
  } else if (trace.enemyVisible && trace.actualReward < -0.45f) {
    cause = FailureCause::SkillMismatch;
    dir.mutateCurrentSkill = true;
    dir.skillToMutate = trace.skillId;
  } else if (regret > 0.55f) {
    cause = FailureCause::WrongGoal;
    dir.explorationTempDelta = +0.03f;
  } else if (!trace.enemyVisible) {
    cause = FailureCause::BadTiming;
    dir.riskAversionDelta = +0.02f;
  } else {
    cause = FailureCause::AimExecution;
  }

  dir.primaryCause = cause;
  lastCause_ = cause;
  causeCounts_[static_cast<size_t> (cause)]++;
  ++correctionsApplied_;
  return dir;
}

void SelfEvaluationEngine::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, causeCounts_);
  appendPod (out, evaluations_);
  appendPod (out, correctionsApplied_);
  appendPod (out, emaRegret_);
  appendPod (out, emaCalibrationError_);
  appendPod (out, emaAutonomyEfficiency_);
  appendPod (out, lastCause_);
}

bool SelfEvaluationEngine::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  return readPod (data, len, offset, causeCounts_) &&
         readPod (data, len, offset, evaluations_) &&
         readPod (data, len, offset, correctionsApplied_) &&
         readPod (data, len, offset, emaRegret_) &&
         readPod (data, len, offset, emaCalibrationError_) &&
         readPod (data, len, offset, emaAutonomyEfficiency_) &&
         readPod (data, len, offset, lastCause_);
}


// ============================================================================
// AiBo 5.2: Autonomous Identity, Expressive Chat & Full CS 1.6 Affordances
// ============================================================================

const char *affordanceName (CS16Affordance a) {
  switch (a) {
    case CS16Affordance::None: return "None";
    case CS16Affordance::Spraypaint: return "Spraypaint";
    case CS16Affordance::FlashlightToggle: return "FlashlightToggle";
    case CS16Affordance::QuickSwitch: return "QuickSwitch";
    case CS16Affordance::CrouchCelebrate: return "CrouchCelebrate";
    case CS16Affordance::RadioCallout: return "RadioCallout";
    case CS16Affordance::DropWeaponForAlly: return "DropWeaponForAlly";
  }
  return "None";
}

void AutonomousIdentityEngine::reset () {
  observedHumanFragments_.clear ();
  activeNames_.clear ();
  namesGenerated_ = 0u;
}

void AutonomousIdentityEngine::observeHumanName (const std::string &name) {
  std::string clean;
  clean.reserve (name.size ());
  for (char ch : name) {
    const unsigned char u = static_cast<unsigned char> (ch);
    if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9')) {
      clean.push_back (ch);
    }
  }
  if (clean.size () < 3u) return;
  if (clean.size () > 7u) clean.resize (7u);
  if (observedHumanFragments_.size () < 48u) {
    for (const auto &ex : observedHumanFragments_) if (ex == clean) return;
    observedHumanFragments_.push_back (clean);
  }
}

BotIdentity AutonomousIdentityEngine::synthesizeIdentity (uint32_t &rng, const std::vector<std::string> &disallowNames) {
  static constexpr const char *kOnsets[] = {
    "k", "v", "z", "r", "n", "s", "t", "m", "d", "x", "f", "l", "dr", "kr", "sh", "tr", "sk", "vx"
  };
  static constexpr const char *kNuclei[] = {
    "a", "e", "i", "o", "u", "ai", "ei", "ou", "ae", "io"
  };
  static constexpr const char *kCodas[] = {
    "x", "n", "r", "k", "s", "z", "v", "th", "rk", "st", "nd", "lt", ""
  };
  static constexpr const char *kTags[] = {
    "", "", "", "[AI]", "x.", "pro.", "cs.", "-=", ""
  };

  BotIdentity id {};
  id.aggressionTrait = randUnit (rng);
  id.expressiveTrait = clampf (0.35f + 0.65f * randUnit (rng), 0.25f, 0.98f);
  id.tacticalTrait = randUnit (rng);

  auto isDuplicate = [&] (const std::string &cand) -> bool {
    for (const auto &used : activeNames_) {
      if (sameNameCi (used, cand)) return true;
    }
    for (const auto &dis : disallowNames) {
      if (sameNameCi (dis, cand)) return true;
    }
    return false;
  };

  std::string candidate;
  for (int attempt = 0; attempt < 24; ++attempt) {
    candidate.clear ();
    if (!observedHumanFragments_.empty () && randUnit (rng) < 0.35f) {
      // Morph a fragment learned from real human players on the server
      const auto &frag = observedHumanFragments_[xorshift32 (rng) % observedHumanFragments_.size ()];
      candidate = frag;
      candidate += kNuclei[xorshift32 (rng) % (sizeof (kNuclei) / sizeof (kNuclei[0]))];
      candidate += kCodas[xorshift32 (rng) % (sizeof (kCodas) / sizeof (kCodas[0]))];
    } else {
      const int syllables = 2 + static_cast<int> (xorshift32 (rng) % 2u);
      for (int s = 0; s < syllables; ++s) {
        candidate += kOnsets[xorshift32 (rng) % (sizeof (kOnsets) / sizeof (kOnsets[0]))];
        candidate += kNuclei[xorshift32 (rng) % (sizeof (kNuclei) / sizeof (kNuclei[0]))];
        if (s == syllables - 1 || randUnit (rng) < 0.45f) {
          candidate += kCodas[xorshift32 (rng) % (sizeof (kCodas) / sizeof (kCodas[0]))];
        }
      }
    }
    if (!candidate.empty () && candidate[0] >= 'a' && candidate[0] <= 'z') {
      candidate[0] = static_cast<char> (candidate[0] - 'a' + 'A');
    }
    if (randUnit (rng) < 0.28f || attempt >= 16) {
      candidate += std::to_string (1 + (xorshift32 (rng) % 99u));
    }
    const char *tag = kTags[xorshift32 (rng) % (sizeof (kTags) / sizeof (kTags[0]))];
    if (tag[0] != '\0') candidate = std::string (tag) + candidate;
    if (candidate.size () > 18u) candidate.resize (18u);

    if (!isDuplicate (candidate)) break;
  }
  if (isDuplicate (candidate)) {
    candidate = candidate.substr (0, 14) + std::to_string (10 + (namesGenerated_ % 89u));
  }

  id.chosenName = candidate;
  if (activeNames_.size () >= 64u) activeNames_.erase (activeNames_.begin ());
  activeNames_.push_back (candidate);
  ++namesGenerated_;
  return id;
}

void AutonomousIdentityEngine::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, namesGenerated_);
  const uint32_t n = static_cast<uint32_t> (std::min<size_t> (observedHumanFragments_.size (), 64u));
  appendPod (out, n);
  for (uint32_t i = 0u; i < n; ++i) appendString (out, observedHumanFragments_[i]);
}

bool AutonomousIdentityEngine::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  uint32_t n = 0u;
  if (!readPod (data, len, offset, namesGenerated_) || !readPod (data, len, offset, n) || n > 128u) return false;
  observedHumanFragments_.clear ();
  for (uint32_t i = 0u; i < n; ++i) {
    std::string s;
    if (!readString (data, len, offset, s, 32u)) return false;
    if (s.size () >= 3u) observedHumanFragments_.push_back (std::move (s));
  }
  return true;
}

CS16AffordancePolicy::CS16AffordancePolicy () {
  reset ();
}

void CS16AffordancePolicy::reset (uint32_t seed) {
  for (size_t a = 0; a < kAffordanceCount; ++a) {
    for (size_t f = 0; f < kAffordanceFeatDim; ++f) {
      weights_[a][f] = randSigned (seed) * 0.08f;
    }
    bias_[a] = (a == 0u) ? 1.15f : (a == static_cast<size_t> (CS16Affordance::FlashlightToggle) ? -0.45f : 0.0f);
    actionCounts_[a] = 0u;
  }
  updates_ = 0u;
  sprayCount_ = 0u;
  emaIntrinsicReward_ = 0.0f;
}

std::array<float, kAffordanceFeatDim> CS16AffordancePolicy::extractFeatures (
  uint32_t roundKills,
  bool enemyVisible,
  float nearestThreatDist,
  bool roundWon,
  float health,
  float money,
  bool allyBroke,
  float arousal,
  float dominance,
  float expressiveTrait) {
  std::array<float, kAffordanceFeatDim> f {};
  f[0] = clampf (static_cast<float> (roundKills) / 5.0f, 0.0f, 1.0f);
  f[1] = (roundKills >= 2u) ? 1.0f : 0.0f;
  f[2] = (roundKills >= 5u) ? 1.0f : 0.0f;
  f[3] = (!enemyVisible && nearestThreatDist > 420.0f) ? 1.0f : -1.0f;
  f[4] = roundWon ? 1.0f : 0.0f;
  f[5] = clampf (health / 100.0f, 0.0f, 1.0f);
  f[6] = clampf ((money - 5500.0f) / 6000.0f, 0.0f, 1.0f);
  f[7] = allyBroke ? 1.0f : 0.0f;
  f[8] = clampf (arousal, 0.0f, 1.0f);
  f[9] = clampf (0.5f * dominance + 0.5f * expressiveTrait, 0.0f, 1.0f);
  return f;
}

CS16Affordance CS16AffordancePolicy::selectAffordance (
  const std::array<float, kAffordanceFeatDim> &feat,
  float explorationTemp,
  uint32_t &rng) const {
  std::array<float, kAffordanceCount> logits {};
  const float invT = 1.0f / clampf (explorationTemp, 0.12f, 1.5f);
  float maxL = -1e9f;
  for (size_t a = 0; a < kAffordanceCount; ++a) {
    float z = bias_[a];
    for (size_t i = 0; i < kAffordanceFeatDim; ++i) z += weights_[a][i] * feat[i];
    logits[a] = clampf (z * invT, -8.0f, 8.0f);
    if (logits[a] > maxL) maxL = logits[a];
  }
  float sum = 0.0f;
  std::array<float, kAffordanceCount> probs {};
  for (size_t a = 0; a < kAffordanceCount; ++a) {
    probs[a] = std::exp (logits[a] - maxL);
    sum += probs[a];
  }
  float pick = randUnit (rng) * sum;
  for (size_t a = 0; a < kAffordanceCount; ++a) {
    pick -= probs[a];
    if (pick <= 0.0f) return static_cast<CS16Affordance> (a);
  }
  return CS16Affordance::None;
}

void CS16AffordancePolicy::reinforce (
  const std::array<float, kAffordanceFeatDim> &feat,
  CS16Affordance action,
  float reward,
  float lr) {
  const size_t act = static_cast<size_t> (action) % kAffordanceCount;
  // Softmax probabilities
  std::array<float, kAffordanceCount> probs {};
  float maxL = -1e9f;
  for (size_t a = 0; a < kAffordanceCount; ++a) {
    float z = bias_[a];
    for (size_t i = 0; i < kAffordanceFeatDim; ++i) z += weights_[a][i] * feat[i];
    probs[a] = clampf (z, -8.0f, 8.0f);
    if (probs[a] > maxL) maxL = probs[a];
  }
  float sum = 0.0f;
  for (size_t a = 0; a < kAffordanceCount; ++a) {
    probs[a] = std::exp (probs[a] - maxL);
    sum += probs[a];
  }
  for (size_t a = 0; a < kAffordanceCount; ++a) probs[a] /= std::max (sum, 1e-6f);

  const float adv = clampf (reward - emaIntrinsicReward_, -2.0f, 2.0f);
  for (size_t a = 0; a < kAffordanceCount; ++a) {
    const float g = (a == act ? 1.0f : 0.0f) - probs[a];
    bias_[a] = clampf (bias_[a] + lr * 0.5f * adv * g, -3.0f, 3.0f);
    for (size_t i = 0; i < kAffordanceFeatDim; ++i) {
      weights_[a][i] = clampf (weights_[a][i] * 0.9995f + lr * adv * g * feat[i], -3.0f, 3.0f);
    }
  }
  emaIntrinsicReward_ = 0.92f * emaIntrinsicReward_ + 0.08f * reward;
  ++updates_;
}

void CS16AffordancePolicy::noteExecuted (CS16Affordance action) {
  const size_t idx = static_cast<size_t> (action) % kAffordanceCount;
  actionCounts_[idx]++;
  if (action == CS16Affordance::Spraypaint) ++sprayCount_;
}

void CS16AffordancePolicy::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, weights_);
  appendPod (out, bias_);
  appendPod (out, actionCounts_);
  appendPod (out, updates_);
  appendPod (out, sprayCount_);
  appendPod (out, emaIntrinsicReward_);
}

bool CS16AffordancePolicy::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  return readPod (data, len, offset, weights_) &&
         readPod (data, len, offset, bias_) &&
         readPod (data, len, offset, actionCounts_) &&
         readPod (data, len, offset, updates_) &&
         readPod (data, len, offset, sprayCount_) &&
         readPod (data, len, offset, emaIntrinsicReward_);
}


// ============================================================================
// AiBo 5.2.1 Autonomous Weapon Selection Policy (Contextual RL)
// ============================================================================

const char *weaponChoiceName (AutonomousWeaponChoice c) {
  switch (c) {
    case AutonomousWeaponChoice::KeepCurrent: return "KeepCurrent";
    case AutonomousWeaponChoice::Primary:     return "Primary";
    case AutonomousWeaponChoice::Secondary:   return "Secondary";
    case AutonomousWeaponChoice::Knife:       return "Knife";
  }
  return "KeepCurrent";
}

AutonomousWeaponPolicy::AutonomousWeaponPolicy () {
  reset ();
}

void AutonomousWeaponPolicy::reset (uint32_t seed) {
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    for (size_t i = 0; i < kWeaponFeatDim; ++i) {
      weights_[a][i] = randSigned (seed) * 0.06f;
    }
    bias_[a] = 0.0f;
  }
  bias_[static_cast<size_t> (AutonomousWeaponChoice::KeepCurrent)] = 0.35f;
  bias_[static_cast<size_t> (AutonomousWeaponChoice::Primary)] = 0.30f;
  bias_[static_cast<size_t> (AutonomousWeaponChoice::Secondary)] = 0.05f;
  bias_[static_cast<size_t> (AutonomousWeaponChoice::Knife)] = -0.35f;
  weights_[static_cast<size_t> (AutonomousWeaponChoice::Primary)][4] = 0.55f;
  weights_[static_cast<size_t> (AutonomousWeaponChoice::Primary)][3] = 0.45f;
  weights_[static_cast<size_t> (AutonomousWeaponChoice::Secondary)][3] = -0.60f;
  weights_[static_cast<size_t> (AutonomousWeaponChoice::Secondary)][5] = 0.45f;
  weights_[static_cast<size_t> (AutonomousWeaponChoice::Knife)][1] = 0.45f;
  weights_[static_cast<size_t> (AutonomousWeaponChoice::Knife)][0] = -0.50f;
  updates_ = 0u;
  emaReward_ = 0.0f;
}

std::array<float, kWeaponFeatDim> AutonomousWeaponPolicy::extractFeatures (
  bool enemyVisible,
  float enemyDistance,
  float ammoRatio,
  bool hasPrimary,
  bool hasSecondary,
  bool isSniper,
  float health,
  bool heardEnemy) {
  std::array<float, kWeaponFeatDim> f {};
  f[0] = enemyVisible ? 1.0f : 0.0f;
  f[1] = (enemyVisible && enemyDistance < 140.0f) ? 1.0f : 0.0f;
  f[2] = clampf (enemyDistance / 1600.0f, 0.0f, 1.0f);
  f[3] = clampf (ammoRatio, 0.0f, 1.0f);
  f[4] = hasPrimary ? 1.0f : 0.0f;
  f[5] = hasSecondary ? 1.0f : 0.0f;
  f[6] = isSniper ? 1.0f : 0.0f;
  f[7] = (heardEnemy || health < 40.0f) ? 1.0f : 0.0f;
  return f;
}

AutonomousWeaponChoice AutonomousWeaponPolicy::selectWeapon (
  const std::array<float, kWeaponFeatDim> &feat,
  float explorationTemp,
  uint32_t &rng) const {
  std::array<float, kWeaponChoiceCount> logits {};
  const float invT = 1.0f / clampf (explorationTemp, 0.15f, 1.2f);
  float maxL = -1e9f;
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    float z = bias_[a];
    for (size_t i = 0; i < kWeaponFeatDim; ++i) z += weights_[a][i] * feat[i];
    if (a == static_cast<size_t> (AutonomousWeaponChoice::Primary) && feat[4] < 0.5f) z = -6.0f;
    if (a == static_cast<size_t> (AutonomousWeaponChoice::Secondary) && feat[5] < 0.5f) z = -6.0f;
    logits[a] = z * invT;
    if (logits[a] > maxL) maxL = logits[a];
  }
  float sum = 0.0f;
  std::array<float, kWeaponChoiceCount> probs {};
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    probs[a] = std::exp (clampf (logits[a] - maxL, -20.0f, 0.0f));
    sum += probs[a];
  }
  float pick = randUnit (rng) * sum;
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    pick -= probs[a];
    if (pick <= 0.0f) return static_cast<AutonomousWeaponChoice> (a);
  }
  return AutonomousWeaponChoice::KeepCurrent;
}

void AutonomousWeaponPolicy::reinforce (
  const std::array<float, kWeaponFeatDim> &feat,
  AutonomousWeaponChoice choice,
  float reward,
  float lr) {
  const size_t act = static_cast<size_t> (choice) % kWeaponChoiceCount;
  std::array<float, kWeaponChoiceCount> probs {};
  float maxL = -1e9f;
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    float z = bias_[a];
    for (size_t i = 0; i < kWeaponFeatDim; ++i) z += weights_[a][i] * feat[i];
    probs[a] = clampf (z, -8.0f, 8.0f);
    if (probs[a] > maxL) maxL = probs[a];
  }
  float sum = 0.0f;
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    probs[a] = std::exp (probs[a] - maxL);
    sum += probs[a];
  }
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) probs[a] /= std::max (sum, 1e-6f);

  const float adv = clampf (reward - emaReward_, -2.0f, 2.0f);
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    const float g = (a == act ? 1.0f : 0.0f) - probs[a];
    bias_[a] = clampf (bias_[a] + lr * 0.5f * adv * g, -3.0f, 3.0f);
    for (size_t i = 0; i < kWeaponFeatDim; ++i) {
      weights_[a][i] = clampf (weights_[a][i] * 0.9995f + lr * adv * g * feat[i], -3.0f, 3.0f);
    }
  }
  emaReward_ = 0.92f * emaReward_ + 0.08f * reward;
  ++updates_;
}

void AutonomousWeaponPolicy::serialize (std::vector<uint8_t> &out) const {
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    for (size_t i = 0; i < kWeaponFeatDim; ++i) appendPod (out, weights_[a][i]);
    appendPod (out, bias_[a]);
  }
  appendPod (out, updates_);
  appendPod (out, emaReward_);
}

bool AutonomousWeaponPolicy::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  for (size_t a = 0; a < kWeaponChoiceCount; ++a) {
    for (size_t i = 0; i < kWeaponFeatDim; ++i) {
      if (!readPod (data, len, offset, weights_[a][i])) return false;
    }
    if (!readPod (data, len, offset, bias_[a])) return false;
  }
  return readPod (data, len, offset, updates_) && readPod (data, len, offset, emaReward_);
}

AutonomousChatEngine::AutonomousChatEngine () {
  reset ();
}

void AutonomousChatEngine::seedVocabulary () {
  static constexpr const char *kSeeds[] = {
    "nice round team keep it up",
    "clean shots let us hold angles",
    "ace baby what a round",
    "triple kill that felt smooth",
    "double down watching flank now",
    "good game nice try everyone",
    "watch mid they love rushing",
    "drop me if you got extra",
    "ez clutch never doubted it",
    "unlucky timing next round ours",
    "respect nice shot bro",
    "rotate fast bomb is down"
  };
  for (const char *s : kSeeds) observeHumanChat (s);
  humanSamplesLearned_ = 0u; // Only count live human chat beyond seeds
}

void AutonomousChatEngine::reset () {
  bigramNext_.clear ();
  humanLearnedLines_.clear ();
  for (auto &s : recentSent_) s.clear ();
  recentCursor_ = 0u;
  messagesGenerated_ = 0u;
  humanSamplesLearned_ = 0u;
  seedVocabulary ();
}

void AutonomousChatEngine::observeHumanChat (const std::string &text) {
  if (text.empty () || text.size () > 120u) return;
  std::vector<std::string> tokens;
  std::string cur;
  for (char ch : text) {
    const unsigned char u = static_cast<unsigned char> (ch);
    if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || ch == '\'') {
      cur.push_back (static_cast<char> ((u >= 'A' && u <= 'Z') ? (ch - 'A' + 'a') : ch));
    } else if (!cur.empty ()) {
      tokens.push_back (cur);
      cur.clear ();
    }
  }
  if (!cur.empty ()) tokens.push_back (cur);
  if (tokens.size () < 2u || tokens.size () > 18u) return;

  for (size_t i = 0; i + 1 < tokens.size (); ++i) {
    auto &vec = bigramNext_[tokens[i]];
    if (vec.size () < 16u) vec.push_back (tokens[i + 1]);
  }
  if (humanLearnedLines_.size () < 64u) {
    humanLearnedLines_.push_back (text);
  } else {
    humanLearnedLines_[humanSamplesLearned_ % 64u] = text;
  }
  ++humanSamplesLearned_;
}

bool AutonomousChatEngine::isRecentDuplicate (const std::string &msg) const {
  for (const auto &r : recentSent_) {
    if (!r.empty () && r == msg) return true;
  }
  return false;
}

bool AutonomousChatEngine::maybeCompose (
  ChatMood mood,
  uint32_t roundKills,
  bool isAce,
  bool roundWon,
  float expressiveTrait,
  uint32_t &rng,
  std::string &outMessage,
  bool &outTeamOnly) {
  const float baseProb = isAce ? 0.92f : (roundKills >= 3u ? 0.72f : (roundKills == 2u ? 0.45f : (roundWon ? 0.35f : 0.18f)));
  if (randUnit (rng) > clampf (baseProb * (0.65f + 0.50f * expressiveTrait), 0.05f, 0.96f)) {
    return false;
  }

  outTeamOnly = (mood == ChatMood::Focused);
  std::string startWord = "nice";
  if (isAce) startWord = "ace";
  else if (roundKills >= 3u) startWord = "triple";
  else if (roundKills == 2u) startWord = "double";
  else if (mood == ChatMood::Focused) startWord = "watch";
  else if (mood == ChatMood::Respect) startWord = "good";
  else if (mood == ChatMood::Frustrated) startWord = "unlucky";
  else if (mood == ChatMood::Taunt) startWord = "ez";

  // 40% chance to synthesize via learned Markov bigram walk; 60% chance contextual remix
  std::string msg;
  if (!bigramNext_.empty () && bigramNext_.count (startWord)) {
    std::string cur = startWord;
    msg = cur;
    const int maxLen = 4 + static_cast<int> (xorshift32 (rng) % 5u);
    for (int i = 0; i < maxLen; ++i) {
      const auto it = bigramNext_.find (cur);
      if (it == bigramNext_.end () || it->second.empty ()) break;
      cur = it->second[xorshift32 (rng) % it->second.size ()];
      msg += " " + cur;
    }
  } else if (!humanLearnedLines_.empty ()) {
    msg = humanLearnedLines_[xorshift32 (rng) % humanLearnedLines_.size ()];
  } else {
    msg = isAce ? "ace baby!!" : "nice round";
  }

  if (isRecentDuplicate (msg)) return false;
  recentSent_[recentCursor_ % recentSent_.size ()] = msg;
  recentCursor_++;
  outMessage = msg;
  ++messagesGenerated_;
  return true;
}

void AutonomousChatEngine::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, messagesGenerated_);
  appendPod (out, humanSamplesLearned_);
  const uint32_t n = static_cast<uint32_t> (std::min<size_t> (humanLearnedLines_.size (), 64u));
  appendPod (out, n);
  for (uint32_t i = 0u; i < n; ++i) appendString (out, humanLearnedLines_[i]);
}

bool AutonomousChatEngine::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  uint32_t savedMsgCount = 0u, savedLearnedCount = 0u, n = 0u;
  if (!readPod (data, len, offset, savedMsgCount) ||
      !readPod (data, len, offset, savedLearnedCount) ||
      !readPod (data, len, offset, n) || n > 128u) {
    return false;
  }
  reset ();
  for (uint32_t i = 0u; i < n; ++i) {
    std::string line;
    if (!readString (data, len, offset, line, 160u)) return false;
    observeHumanChat (line);
  }
  messagesGenerated_ = savedMsgCount;
  humanSamplesLearned_ = savedLearnedCount;
  return true;
}

// ============================================================================
// AiBo 5.5 Lifelong Human Skill Mastery Implementation
// ============================================================================

void LifelongMasteryProfile::reset () {
  *this = LifelongMasteryProfile {};
}

float LifelongMasteryProfile::overallMastery () const {
  return clampf (
    0.28f * aimMastery +
    0.20f * recoilMastery +
    0.20f * reactionMastery +
    0.14f * movementMastery +
    0.18f * tacticalMastery,
    0.35f, 0.98f);
}

void LifelongMasteryProfile::recordShot (bool hit, bool headshot, float distance, bool rifleSpray) {
  auto advance = [] (float &skill, float gain) {
    skill = clampf (skill + gain * (0.98f - skill), 0.35f, 0.98f);
  };
  combatXp += hit ? (headshot ? 1.8f : 0.7f) : 0.12f;
  if (hit) {
    const float distFactor = clampf (distance / 900.0f, 0.4f, 1.6f);
    advance (aimMastery, (headshot ? 0.0016f : 0.00065f) * distFactor);
    if (headshot && headshots < 1000000000u) ++headshots;
    if (rifleSpray) advance (recoilMastery, 0.00095f * distFactor);
    advance (movementMastery, 0.00045f);
  } else {
    // Even missed shots slightly calibrate recoil/aim muscle memory like real human practice
    if (rifleSpray) advance (recoilMastery, 0.00018f);
    advance (aimMastery, 0.00010f);
  }
}

void LifelongMasteryProfile::recordDamage (float dealt, float taken, float distance) {
  auto advance = [] (float &skill, float gain) {
    skill = clampf (skill + gain * (0.98f - skill), 0.35f, 0.98f);
  };
  if (dealt > 0.0f) {
    totalDamageDealt += dealt;
    combatXp += dealt * 0.04f;
    const float scale = clampf (dealt / 100.0f, 0.05f, 1.2f);
    const float rangeBonus = distance > 750.0f ? 1.25f : 1.0f;
    advance (aimMastery, 0.0012f * scale * rangeBonus);
    advance (recoilMastery, 0.0011f * scale);
    advance (reactionMastery, 0.0008f * scale);
  }
  if (taken > 0.0f) {
    // Taking damage sharpens spatial caution, movement evasion, and reaction readiness
    const float scale = clampf (taken / 100.0f, 0.05f, 1.0f);
    advance (tacticalMastery, 0.00055f * scale);
    advance (movementMastery, 0.00050f * scale);
  }
}

void LifelongMasteryProfile::recordDuelOutcome (bool won, bool headshot, bool outnumbered, float distance) {
  auto advance = [] (float &skill, float gain) {
    skill = clampf (skill + gain * (0.98f - skill), 0.35f, 0.98f);
  };
  if (duelsFought < 1000000000u) ++duelsFought;
  if (won) {
    if (duelsWon < 1000000000u) ++duelsWon;
    if (headshot && headshots < 1000000000u) ++headshots;
    const float clutchMult = outnumbered ? 1.45f : 1.0f;
    const float distMult = distance > 850.0f ? 1.25f : 1.0f;
    combatXp += 5.0f * clutchMult;
    advance (aimMastery, (headshot ? 0.0028f : 0.0018f) * distMult);
    advance (recoilMastery, 0.0016f);
    advance (reactionMastery, 0.0018f * clutchMult);
    advance (movementMastery, 0.0015f * clutchMult);
    advance (tacticalMastery, 0.0018f * clutchMult);
  } else {
    // Losing a duel teaches real humans positioning, pre-aim timing, and reaction lessons
    combatXp += 1.5f;
    advance (tacticalMastery, 0.0011f);
    advance (reactionMastery, 0.0007f);
    advance (movementMastery, 0.0006f);
  }
}

void LifelongMasteryProfile::recordObjectivePlay (bool success, bool tacticalFakeOrClutch) {
  auto advance = [] (float &skill, float gain) {
    skill = clampf (skill + gain * (0.98f - skill), 0.35f, 0.98f);
  };
  const float mult = tacticalFakeOrClutch ? 1.6f : 1.0f;
  combatXp += (success ? 6.5f : 2.0f) * mult;
  advance (tacticalMastery, (success ? 0.0032f : 0.0010f) * mult);
  if (tacticalFakeOrClutch && success) {
    advance (reactionMastery, 0.0016f);
    advance (movementMastery, 0.0014f);
  }
}

void LifelongMasteryProfile::recordRoundComplete (bool teamWon, bool survived) {
  auto advance = [] (float &skill, float gain) {
    skill = clampf (skill + gain * (0.98f - skill), 0.35f, 0.98f);
  };
  if (roundsPlayed < 1000000000u) ++roundsPlayed;
  combatXp += teamWon ? 8.0f : 3.5f;
  advance (tacticalMastery, teamWon ? 0.0035f : 0.0018f);
  if (survived) advance (movementMastery, 0.0018f);
}

void LifelongMasteryProfile::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, roundsPlayed);
  appendPod (out, duelsFought);
  appendPod (out, duelsWon);
  appendPod (out, headshots);
  appendPod (out, totalDamageDealt);
  appendPod (out, combatXp);
  appendPod (out, aimMastery);
  appendPod (out, recoilMastery);
  appendPod (out, reactionMastery);
  appendPod (out, movementMastery);
  appendPod (out, tacticalMastery);
}

bool LifelongMasteryProfile::deserialize (const uint8_t *data, size_t len, size_t &offset) {
  if (!readPod (data, len, offset, roundsPlayed) ||
      !readPod (data, len, offset, duelsFought) ||
      !readPod (data, len, offset, duelsWon) ||
      !readPod (data, len, offset, headshots) ||
      !readPod (data, len, offset, totalDamageDealt) ||
      !readPod (data, len, offset, combatXp) ||
      !readPod (data, len, offset, aimMastery) ||
      !readPod (data, len, offset, recoilMastery) ||
      !readPod (data, len, offset, reactionMastery) ||
      !readPod (data, len, offset, movementMastery) ||
      !readPod (data, len, offset, tacticalMastery)) {
    return false;
  }
  aimMastery = clampf (aimMastery, 0.35f, 0.98f);
  recoilMastery = clampf (recoilMastery, 0.35f, 0.98f);
  reactionMastery = clampf (reactionMastery, 0.35f, 0.98f);
  movementMastery = clampf (movementMastery, 0.35f, 0.98f);
  tacticalMastery = clampf (tacticalMastery, 0.35f, 0.98f);
  return true;
}

// ============================================================================
// Unified Orchestrator: AiBo 5.0 Full Autonomous Brain
// ============================================================================

// ============================================================================
// AiBo 6.0.4 Autonomous Self-Tuning Policy Engine Implementation
// ============================================================================
SelfTuningPolicy SelfTuningPolicyEngine::decode (const std::array<float, kNumGenes> &g) {
  auto lerp = [] (float t, float lo, float hi) {
    return lo + clampf (t, 0.0f, 1.0f) * (hi - lo);
  };
  SelfTuningPolicy p {};
  p.awpSettleSec         = lerp (g[0],  0.095f, 0.145f);
  p.awpFlickResponse     = lerp (g[1],  18.0f,  36.0f);
  p.awpVelocityLead      = lerp (g[2],  0.000f, 0.065f);
  p.awpDeagleSwitchDist  = lerp (g[3],  260.0f, 420.0f);
  p.awpQuickSwitchDelay  = lerp (g[4],  0.085f, 0.115f);
  p.awpMaxFireSpeed      = lerp (g[5],  8.0f,   22.0f);
  p.rifleSprayDist       = lerp (g[6],  320.0f, 680.0f);
  p.rifleTapDist         = lerp (g[7],  750.0f, 1150.0f);
  p.crouchCommitDist     = lerp (g[8],  380.0f, 720.0f);
  p.headshotBias         = lerp (g[9],  0.10f,  0.38f);
  p.explorationCuriosity = lerp (g[10], 0.10f,  0.85f);
  p.flankAggression      = lerp (g[11], 0.15f,  0.90f);
  p.holdAnglePatience    = lerp (g[12], 0.20f,  0.95f);
  p.retakeSyncBias       = lerp (g[13], 0.25f,  0.95f);
  p.ecoSaveDiscipline    = lerp (g[14], 0.25f,  0.95f);
  p.combatStrafeSpeed    = lerp (g[15], 1.00f,  1.35f);
  return p;
}

void SelfTuningPolicyEngine::reset () {
  // Clean fundamental "blank-slate" starting point; bots evolve freely from here
  mean_ = {
    0.60f, 0.22f, 0.23f, 0.62f, 0.66f, 0.28f,
    0.44f, 0.38f, 0.41f, 0.22f,
    0.47f, 0.40f, 0.40f, 0.43f, 0.36f, 0.14f
  };
  bestMean_ = mean_;
  sigma_ = 0.16f;
  bestFitness_ = -1e6f;
  emaFitness_ = 0.0f;
  generations_ = 0u;
  totalEvaluations_ = 0u;
  for (size_t i = 0u; i < kMaxBots; ++i) {
    candidates_[i] = mean_;
    fitness_[i] = 0.0f;
    samples_[i] = 0u;
    active_[i] = false;
  }
}

void SelfTuningPolicyEngine::sampleRoundCandidates (uint32_t &rng) {
  for (size_t i = 0u; i < kMaxBots; ++i) {
    fitness_[i] = 0.0f;
    samples_[i] = 0u;
    active_[i] = false;
    if (i == 0u) {
      // Slot 0 acts as pure exploit anchor on current learned mean
      candidates_[i] = mean_;
      continue;
    }
    for (size_t k = 0u; k < kNumGenes; ++k) {
      // Approximate Gaussian via sum of 3 uniforms in [-1, 1]
      const float z = ((randUnit (rng) + randUnit (rng) + randUnit (rng)) * 2.0f - 3.0f) * 0.57735f;
      candidates_[i][k] = clampf (mean_[k] + z * sigma_, 0.0f, 1.0f);
    }
  }
}

void SelfTuningPolicyEngine::recordFeedback (int slot, float reward) {
  if (slot < 0 || static_cast<size_t> (slot) >= kMaxBots || !std::isfinite (reward)) return;
  const size_t u = static_cast<size_t> (slot);
  fitness_[u] += reward;
  samples_[u] += 1u;
  active_[u] = true;
}

void SelfTuningPolicyEngine::evolveGeneration () {
  float sumFit = 0.0f;
  int count = 0;
  for (size_t i = 0u; i < kMaxBots; ++i) {
    if (!active_[i] || samples_[i] == 0u) continue;
    sumFit += fitness_[i];
    ++count;
  }
  if (count < 2) return;

  const float avgFit = sumFit / static_cast<float> (count);
  float varSum = 0.0f;
  for (size_t i = 0u; i < kMaxBots; ++i) {
    if (!active_[i] || samples_[i] == 0u) continue;
    const float d = fitness_[i] - avgFit;
    varSum += d * d;
  }
  const float stdFit = std::sqrt (varSum / static_cast<float> (count)) + 0.25f;

  // Natural Evolution Strategies (NES) update: shift mean_ toward higher-fitness bots
  const float lr = std::max (0.025f, 0.085f / (1.0f + 0.008f * static_cast<float> (generations_)));
  std::array<float, kNumGenes> grad {};
  for (size_t i = 0u; i < kMaxBots; ++i) {
    if (!active_[i] || samples_[i] == 0u) continue;
    const float adv = clampf ((fitness_[i] - avgFit) / stdFit, -2.0f, 2.0f);
    for (size_t k = 0u; k < kNumGenes; ++k) {
      grad[k] += adv * (candidates_[i][k] - mean_[k]);
    }
  }
  const float invN = 1.0f / static_cast<float> (count);
  for (size_t k = 0u; k < kNumGenes; ++k) {
    mean_[k] = clampf (mean_[k] + lr * grad[k] * invN, 0.0f, 1.0f);
  }

  emaFitness_ = (generations_ == 0u) ? avgFit : (0.85f * emaFitness_ + 0.15f * avgFit);
  if (emaFitness_ > bestFitness_) {
    bestFitness_ = emaFitness_;
    bestMean_ = mean_;
  } else if (emaFitness_ < bestFitness_ - 0.65f) {
    // Gentle elitist pull back toward best discovered policy if exploration drifts poorly
    for (size_t k = 0u; k < kNumGenes; ++k) {
      mean_[k] = clampf (0.85f * mean_[k] + 0.15f * bestMean_[k], 0.0f, 1.0f);
    }
  }
  // Anneal exploration sigma smoothly while keeping a 0.06 floor for lifelong adaptability
  sigma_ = std::max (0.06f, sigma_ * 0.994f);
  ++generations_;
  totalEvaluations_ += static_cast<uint32_t> (count);
}

SelfTuningPolicy SelfTuningPolicyEngine::policyForSlot (int slot) const {
  if (slot >= 0 && static_cast<size_t> (slot) < kMaxBots) {
    return decode (candidates_[static_cast<size_t> (slot)]);
  }
  return decode (mean_);
}

void SelfTuningPolicyEngine::serialize (std::vector<uint8_t> &out) const {
  appendPod (out, mean_);
  appendPod (out, bestMean_);
  appendPod (out, sigma_);
  appendPod (out, bestFitness_);
  appendPod (out, emaFitness_);
  appendPod (out, generations_);
  appendPod (out, totalEvaluations_);
}

bool SelfTuningPolicyEngine::deserialize (const uint8_t *data, size_t len, size_t &off) {
  if (!readPod (data, len, off, mean_) ||
      !readPod (data, len, off, bestMean_) ||
      !readPod (data, len, off, sigma_) ||
      !readPod (data, len, off, bestFitness_) ||
      !readPod (data, len, off, emaFitness_) ||
      !readPod (data, len, off, generations_) ||
      !readPod (data, len, off, totalEvaluations_)) {
    return false;
  }
  for (size_t k = 0u; k < kNumGenes; ++k) {
    mean_[k] = std::isfinite (mean_[k]) ? clampf (mean_[k], 0.0f, 1.0f) : 0.5f;
    bestMean_[k] = std::isfinite (bestMean_[k]) ? clampf (bestMean_[k], 0.0f, 1.0f) : mean_[k];
  }
  sigma_ = std::isfinite (sigma_) ? clampf (sigma_, 0.05f, 0.25f) : 0.14f;
  for (size_t i = 0u; i < kMaxBots; ++i) {
    candidates_[i] = mean_;
    fitness_[i] = 0.0f;
    samples_[i] = 0u;
    active_[i] = false;
  }
  return true;
}

AutonomousBrain::AutonomousBrain () {
  reset ();
}

void AutonomousBrain::reset (uint32_t seed) {
  rng_ = seed;
  goalGen_.reset ();
  worldModel_.reset (seed ^ 0x1111u);
  skillEngine_.reset (seed ^ 0x2222u);
  metaLearner_.reset (seed ^ 0x3333u);
  memory_.reset ();
  selfEval_.reset ();
  identityEngine_.reset ();
  affordancePolicy_.reset (seed ^ 0x5200u);
  weaponPolicy_.reset (seed ^ 0x5210AA01u);
  chatEngine_.reset ();
  mastery_.reset ();
  selfPolicy_.reset ();
  for (auto &b : bots_) b = BotRuntime {};
  roundNumber_ = 0u;
  teamWinRateEma_ = 0.5f;
  teamWinRateEmaByTeam_ = { 0.5f, 0.5f };
  fakeObjectives_ = 0u;
  saveDecisions_ = 0u;
  ecoPlans_ = 0u;
  legacyPreemptions_ = 0u;
  dirty_ = false;
}

void AutonomousBrain::startMap (const std::string &mapName, uint32_t envHash) {
  currentMap_ = mapName;
  envHash_ = envHash;
  memory_.setMap (mapName);
  if (memory_.isNovelMap ()) {
    // MAML fast-adaptation transfer when entering a brand-new map
    metaLearner_.fastAdaptToNewMap ();
  }
  for (auto &b : bots_) b = BotRuntime {};
}

void AutonomousBrain::newRound (uint32_t roundNumber) {
  roundNumber_ = roundNumber;
  metaLearner_.clearTraces ();
  selfPolicy_.sampleRoundCandidates (rng_);
  const float oppPred = memory_.averageOpponentPredictability ();
  goalGen_.selectOrSynthesizeTeamStrategy (0u, roundNumber, teamWinRateEmaByTeam_[0], oppPred, rng_);
  goalGen_.selectOrSynthesizeTeamStrategy (1u, roundNumber, teamWinRateEmaByTeam_[1], oppPred, rng_);
  for (auto &b : bots_) {
    b.lastTrace.active = false;
    b.lastTrace.hasNextState = false;
    b.hasPrevState = false;
    b.rlTraces.clear ();
    b.lastLearnTime = -99.0f;
    b.lastNodeIndex = -1;
    b.accumulatedReward = 0.0f;
    b.lastPlanTime = -99.0f;
    b.identity.roundKills = 0u;
    b.arousal = 0.15f;
    b.lastAffordance = CS16Affordance::None;
  }
}

void AutonomousBrain::resetBot (int slot) {
  if (slot < 0 || static_cast<size_t> (slot) >= kMaxBots) return;
  bots_[static_cast<size_t> (slot)] = BotRuntime {};
}

StateVec AutonomousBrain::encodeState (
  const WorldObservation &obs,
  const EpisodicSemanticMemory &mem,
  const PredictiveWorldModel &wm) {
  StateVec s {};
  s[0] = clampf (obs.health / 100.0f, 0.0f, 1.0f);
  s[1] = clampf (obs.armor / 100.0f, 0.0f, 1.0f);
  s[2] = clampf (obs.money / 16000.0f, 0.0f, 1.0f);
  s[3] = clampf (obs.ammoRatio, 0.0f, 1.0f);
  s[4] = obs.hasPrimary ? 1.0f : 0.0f;
  s[5] = obs.isSniper ? 1.0f : 0.0f;
  s[6] = obs.hasUtility ? 1.0f : 0.0f;
  s[7] = obs.hasBomb ? 1.0f : 0.0f;
  s[8] = obs.bombPlanted ? 1.0f : 0.0f;
  s[9] = obs.team == 1 ? 1.0f : -1.0f;
  s[10] = clampf ((static_cast<float> (obs.aliveAllies) - static_cast<float> (obs.aliveEnemies)) / 5.0f, -1.0f, 1.0f);
  s[11] = clampf (obs.roundElapsed / 120.0f, 0.0f, 1.0f);
  s[12] = obs.enemyVisible ? 1.0f : (obs.heardEnemy ? 0.5f : 0.0f);
  s[13] = clampf (1.0f - obs.enemyDistance / 2048.0f, 0.0f, 1.0f);
  s[14] = clampf (obs.enemyYawDelta / 180.0f, -1.0f, 1.0f);
  s[15] = clampf (std::exp (-0.25f * obs.timeSinceContact), 0.0f, 1.0f);
  s[16] = mem.sectorDanger (obs.selfPos);
  s[17] = mem.sectorOpportunity (obs.selfPos);

  EnemyBelief bel {};
  if (obs.opponentToken != 0u && wm.getEnemyBelief (obs.opponentToken, bel)) {
    s[18] = bel.confidence;
  } else {
    s[18] = 0.0f;
  }
  const float speed = std::sqrt (obs.selfVel.x * obs.selfVel.x + obs.selfVel.y * obs.selfVel.y);
  s[19] = clampf (speed / 260.0f, 0.0f, 1.0f);
  return s;
}

void AutonomousBrain::applySelfCorrection (const SelfCorrectionDirective &dir, const DecisionTrace &trace) {
  auto &hp = metaLearner_.hyperparams ();
  hp.riskAversion = clampf (hp.riskAversion + dir.riskAversionDelta, 0.08f, 0.85f);
  hp.explorationTemp = clampf (hp.explorationTemp + dir.explorationTempDelta, 0.12f, 0.90f);

  if (dir.boostWorldModelTraining) {
    // Extra gradient refinement on surprising transition using actual observed post-state
    const StateVec &postState = trace.hasNextState ? trace.nextState : trace.state;
    worldModel_.train (trace.state, trace.actionIdx, postState, trace.actualReward, trace.actualReward < 0.0f ? 0.9f : 0.2f, 0.030f);
  }
  if (dir.mutateCurrentSkill && dir.skillToMutate != 0u) {
    skillEngine_.mutateSkillById (dir.skillToMutate, rng_);
  }
  if (dir.increasePatternEntropy) {
    hp.curiosityWeight = clampf (hp.curiosityWeight + 0.04f, 0.08f, 0.65f);
    skillEngine_.synthesizeSkill (trace.goalIntent, rng_);
  }
}

ObjectiveAction AutonomousBrain::decideObjectiveAction (
  const WorldObservation &obs,
  const AutonomousGoal &goal,
  const RolloutPlan &plan,
  float &outBaitSec) {
  outBaitSec = 0.45f;
  const int deficit = static_cast<int> (obs.aliveEnemies) - static_cast<int> (obs.aliveAllies);
  const float nearestThreat = std::min (obs.enemyDistance, worldModel_.nearestThreatDistance (obs.selfPos, obs.now));
  const bool threatNearby = obs.enemyVisible || obs.heardEnemy || nearestThreat < 720.0f;

  // 1. Autonomous Save Weapon decision when heavily outnumbered with valuable primary & poor odds
  // v9.2: Never save weapon if carrying C4 before plant!
  if (obs.hasPrimary && !obs.hasBomb && deficit >= 2 && (obs.health < 55.0f || plan.predictedRisk > 0.62f || goal.intent[7] > 0.58f)) {
    if ((obs.team == 1u && obs.bombPlanted && obs.bombElapsed > 22.0f) || (obs.team == 0u && !obs.bombPlanted && obs.roundElapsed > 75.0f)) {
      ++saveDecisions_;
      return ObjectiveAction::SaveWeapon;
    }
  }

  // 2. CT Post-Plant: Autonomous Fake Defuse vs Commit Defuse
  if (obs.team == 1u && obs.bombPlanted) {
    const bool timeCritical = obs.bombElapsed > 26.0f;
    if (!timeCritical && obs.aliveEnemies > 0u && (threatNearby || goal.intent[2] > 0.55f || goal.intent[3] > 0.60f)) {
      if (obs.enemyVisible && obs.enemyDistance < 650.0f) return ObjectiveAction::DelayAmbush;
      outBaitSec = 0.35f + 0.30f * randUnit (rng_);
      ++fakeObjectives_;
      return ObjectiveAction::FakeDefuse;
    }
    return ObjectiveAction::CommitDefuse;
  }

  // 3. T C4 Carrier: Autonomous Fake Plant / Delay Ambush vs Commit Plant
  if (obs.team == 0u && obs.hasBomb && !obs.bombPlanted && obs.inBombZone) {
    if (obs.aliveEnemies > 0u && threatNearby && obs.roundElapsed < 85.0f && (goal.intent[2] > 0.50f || goal.intent[3] > 0.55f)) {
      outBaitSec = 0.40f + 0.35f * randUnit (rng_);
      ++fakeObjectives_;
      return ObjectiveAction::FakePlant;
    }
    return ObjectiveAction::CommitPlant;
  }

  return ObjectiveAction::Standard;
}

EconomyPlan AutonomousBrain::planEconomy (int slot, const WorldObservation &obs) {
  EconomyPlan ep {};
  ++ecoPlans_;
  const size_t teamIdx = (obs.team == 1u) ? 1u : 0u;
  const float teamEma = teamWinRateEmaByTeam_[teamIdx];
  const StateVec state = encodeState (obs, memory_, worldModel_);
  const float valEst = metaLearner_.estimateValue (state);
  const auto &strat = goalGen_.activeTeamStrategy (obs.team);
  const GoalVec &phaseG = strat.phases[std::min<size_t> (strat.activePhase, 2u)];
  const float preserveDrive = clampf (phaseG[7] + (slot >= 0 && static_cast<size_t> (slot) < kMaxBots ? (1.0f - teamEma) * 0.25f : 0.0f), 0.0f, 1.0f);
  const float aggrDrive = clampf (phaseG[0] + 0.20f * clampf (valEst, -1.0f, 1.0f), 0.0f, 1.0f);

  ep.utilityBudgetRatio = clampf (0.15f + 0.35f * phaseG[4], 0.10f, 0.50f);
  float rawSniperDesire = clampf (
    (0.18f + 0.52f * phaseG[6] + 0.25f * clampf ((obs.money - 4750.0f) / 3000.0f, 0.0f, 1.0f)) *
    (0.78f + 0.32f * mastery_.aimMastery),
    0.0f, 1.0f);
  // Self-regulated team sniper equilibrium: organically limit excessive AWPs without developer scripts
  const int naturalSniperCap = std::max (1, (static_cast<int> (obs.aliveAllies) + 1) / 3);
  if (static_cast<int> (obs.teamSniperCount) >= naturalSniperCap) {
    rawSniperDesire *= 0.20f;
  }
  ep.sniperDesire = rawSniperDesire;

  // Pistol round ($800 start): invest in armor / upgraded pistol / utility instead of uselessly eco-saving $800
  if (obs.isPistolRound) {
    ep.action = EconomyAction::ForceBuy;
    ep.allowForceBuy = true;
    ep.saveForNextRound = false;
    ep.utilityBudgetRatio = clampf (0.25f + 0.25f * phaseG[4], 0.20f, 0.50f);
    return ep;
  }

  if (obs.money >= 5400.0f && ep.sniperDesire > 0.60f && !obs.hasPrimary) {
    ep.action = EconomyAction::SniperInvest;
  } else if (obs.money >= 3900.0f) {
    ep.action = EconomyAction::FullBuy;
  } else if (obs.money < 2100.0f && obs.teamAvgMoney < 2900.0f && preserveDrive > 0.42f) {
    ep.action = EconomyAction::EcoSave;
    ep.saveForNextRound = true;
  } else if (obs.money >= 2100.0f && (aggrDrive > 0.55f || teamEma < 0.40f)) {
    ep.action = EconomyAction::ForceBuy;
    ep.allowForceBuy = true;
  } else if (obs.money >= 2400.0f) {
    ep.action = EconomyAction::HalfBuy;
  } else {
    ep.action = EconomyAction::EcoSave;
    ep.saveForNextRound = true;
  }
  return ep;
}

AutonomousDecision AutonomousBrain::think (int slot, const WorldObservation &obs, bool unshackled) {
  if (slot < 0 || static_cast<size_t> (slot) >= kMaxBots) return AutonomousDecision {};
  auto &rt = bots_[static_cast<size_t> (slot)];
  if (!rt.hasIdentity) {
    rt.identity = identityEngine_.synthesizeIdentity (rng_);
    rt.hasIdentity = true;
  }
  const float safeDt = clampf (obs.dt, 0.001f, 0.25f);
  rt.arousal = clampf (0.08f + (rt.arousal - 0.08f) * std::exp (-safeDt * 0.42f), 0.08f, 1.0f);
  rt.cachedDecision.affordance = CS16Affordance::None;
  rt.cachedDecision.autonomousChat.clear ();

  // Pillar 2: Update belief state & decay stale enemy beliefs
  worldModel_.updateBelief (obs);
  worldModel_.decayBeliefs (obs.now);
  goalGen_.advanceTeamPhase (obs.team, obs.roundElapsed);

  // Pillar 5 (AiBo 5.5): Online spatial waypoint visit & enemy sightline learning
  if (obs.currentNodeIndex >= 0) {
    if (rt.lastNodeIndex != obs.currentNodeIndex) {
      memory_.recordNodeVisit (obs.currentNodeIndex, obs.selfPos, obs.team, obs.roundPhase);
      rt.lastNodeIndex = obs.currentNodeIndex;
      rt.lastNodeOrigin = obs.selfPos;
      dirty_ = true;
    }
    if (obs.enemyVisible || obs.heardEnemy) {
      memory_.observeNodeSightline (
        obs.currentNodeIndex, obs.selfPos, obs.team, obs.enemyPos, obs.enemyVisible ? 1.0f : 0.40f);
      dirty_ = true;
    }
  }
  rt.lastTeam = obs.team;
  rt.lastPhase = obs.roundPhase;

  const StateVec state = encodeState (obs, memory_, worldModel_);

  // Pillar 2 & 4: Time-gated online transition learning (isolated per-bot eligibility traces, FPS-invariant)
  if (rt.hasPrevState && rt.lastTrace.active) {
    rt.lastTrace.nextState = state;
    rt.lastTrace.hasNextState = true;
    const bool learnDue = (obs.now - rt.lastLearnTime >= 0.18f) || (std::fabs (rt.accumulatedReward) > 1e-4f) || (obs.now < rt.lastLearnTime);
    if (learnDue) {
      const float stepReward = rt.accumulatedReward;
      rt.accumulatedReward = 0.0f;
      const float observedRisk = obs.enemyVisible ? clampf (1.0f - obs.health / 100.0f, 0.1f, 0.95f) : memory_.sectorDanger (obs.selfPos);
      worldModel_.train (rt.prevState, rt.lastTrace.actionIdx, state, stepReward, observedRisk);
      metaLearner_.learnOnline (rt.prevState, rt.lastTrace.actionIdx, stepReward, state, false, &rt.rlTraces);
      rt.prevState = state;
      rt.lastLearnTime = obs.now;
      dirty_ = true;
    }
  }

  // Re-plan every 0.35s or immediately upon new enemy contact / fresh round
  const bool needReplan = (obs.now - rt.lastPlanTime >= 0.35f) || !rt.lastTrace.active || (obs.enemyVisible && !rt.lastTrace.enemyVisible);
  if (needReplan) {
    // Pillar 5: Recall episodic + opponent counter-adaptation biases
    float memConf = 0.0f;
    const GoalVec epBias = memory_.recallGoalBias (state, obs.opponentToken, &memConf);
    const GoalVec oppBias = memory_.opponentCounterBias (obs.opponentToken);
    GoalVec combinedMemoryBias {};
    for (size_t d = 0; d < kGoalDim; ++d) {
      combinedMemoryBias[d] = clampf (0.55f * epBias[d] + 0.45f * oppBias[d], 0.0f, 1.0f);
    }

    // Pillar 1: Autonomously generate candidate goals
    const auto &hp = metaLearner_.hyperparams ();
    const auto candidates = goalGen_.generateCandidates (obs, state, combinedMemoryBias, hp.curiosityWeight, rng_);
    goalGen_.noteGoalChosen ();

    // Pillar 4 + Pillar 2: Actor policy priors guide multi-step World Model rollout planning
    const auto priors = metaLearner_.policyProbs (state);
    const auto plan = worldModel_.plan (state, candidates, priors, hp.riskAversion, hp.curiosityWeight, 4u);

    const auto &chosenGoal = candidates[plan.chosenGoalIndex % candidates.size ()];

    // Pillar 3: Open-Ended Skill Discovery & Selection
    if (randUnit (rng_) < hp.curiosityWeight * 0.25f) {
      skillEngine_.synthesizeSkill (chosenGoal.intent, rng_);
    }
    const auto &skill = skillEngine_.selectSkill (chosenGoal.intent, hp.explorationTemp, rng_);

    if (rt.activeSkillId != skill.id) {
      rt.activeSkillId = skill.id;
      rt.skillStartTime = obs.now;
    }

    rt.cachedDecision.goal = chosenGoal;
    rt.cachedDecision.plan = plan;
    rt.cachedDecision.skillId = skill.id;
    rt.cachedDecision.memoryConfidence = memConf;
    rt.cachedDecision.autonomyScore = clampf ((unshackled ? 0.985f : 0.94f) + 0.014f * (1.0f - worldModel_.avgPredictionError ()), 0.90f, 0.9995f);
    if (unshackled) {
      float baitSec = 0.45f;
      rt.cachedDecision.objectiveAction = decideObjectiveAction (obs, chosenGoal, plan, baitSec);
      rt.cachedDecision.fakeBaitDuration = baitSec;
      if (rt.cachedDecision.objectiveAction == ObjectiveAction::SaveWeapon) {
        Vec safeAnchor {};
        if (memory_.findSafestSector (obs.objectivePos, safeAnchor)) {
          rt.cachedDecision.goal.targetAnchor = safeAnchor;
        } else {
          Vec away = obs.selfPos - obs.objectivePos;
          const float d = std::max (1.0f, std::sqrt (away.x * away.x + away.y * away.y));
          rt.cachedDecision.goal.targetAnchor = Vec (obs.selfPos.x + (away.x / d) * 650.0f, obs.selfPos.y + (away.y / d) * 650.0f, obs.selfPos.z);
        }
      }
      const bool activeBombDuty = (obs.hasBomb && !obs.bombPlanted) || (obs.team == 1u && obs.bombPlanted);
      rt.cachedDecision.preemptLegacyTask = (!activeBombDuty || rt.cachedDecision.objectiveAction == ObjectiveAction::SaveWeapon) &&
        (chosenGoal.urgency >= 0.62f || rt.cachedDecision.objectiveAction != ObjectiveAction::Standard || plan.epistemicBonus > 0.14f);
      if (rt.cachedDecision.preemptLegacyTask) ++legacyPreemptions_;

      // AiBo 5.2.2: Autonomous tactical hiding & ambush (cover/post-plant/low-HP/stealth ambush)
      const bool hideCandidate = !obs.enemyVisible && !activeBombDuty && (
        rt.cachedDecision.objectiveAction == ObjectiveAction::DelayAmbush ||
        rt.cachedDecision.objectiveAction == ObjectiveAction::SaveWeapon ||
        (obs.team == 0u && obs.bombPlanted && chosenGoal.intent[6] > 0.45f) ||
        (obs.health < 50.0f && obs.timeSinceContact < 7.5f) ||
        (chosenGoal.intent[6] > 0.58f && (chosenGoal.intent[2] > 0.45f || obs.heardEnemy || obs.roundElapsed > 18.0f)));
      rt.cachedDecision.shouldHide = hideCandidate;
      rt.cachedDecision.hideDuration = hideCandidate ? clampf (3.5f + 3.0f * chosenGoal.intent[6], 3.5f, 6.5f) : 0.0f;
    } else {
      rt.cachedDecision.objectiveAction = ObjectiveAction::Standard;
      rt.cachedDecision.preemptLegacyTask = false;
      rt.cachedDecision.shouldHide = false;
      rt.cachedDecision.hideDuration = 0.0f;
    }

    rt.lastTrace.state = state;
    rt.lastTrace.nextState = state;
    rt.lastTrace.hasNextState = false;
    rt.lastTrace.goalIntent = chosenGoal.intent;
    rt.lastTrace.goalId = chosenGoal.id;
    rt.lastTrace.skillId = skill.id;
    rt.lastTrace.actionIdx = plan.chosenActionIndex;
    rt.lastTrace.opponentToken = obs.opponentToken;
    rt.lastTrace.predictedReward = plan.expectedReturn;
    rt.lastTrace.predictedRisk = plan.predictedRisk;
    rt.lastTrace.actualReward = 0.0f;
    rt.lastTrace.enemyVisible = obs.enemyVisible;
    rt.lastTrace.healthAtDecision = obs.health;
    rt.lastTrace.active = true;
    rt.lastPlanTime = obs.now;
  }

  // Evaluate continuous motor output from active discovered skill (full authority in 5.1 unshackled mode)
  const auto *activeSkill = skillEngine_.findById (rt.activeSkillId);
  if (activeSkill) {
    rt.cachedDecision.motor = skillEngine_.evaluateSkill (*activeSkill, obs.now - rt.skillStartTime, unshackled);
  }

  // AiBo 5.2: Emergent CS 1.6 Affordance Selection (Spraypaint, Flashlight, QuickSwitch, Drop, etc.)
  // Zero hardcoded if(triple_kill) rules: policy selects & learns purely from intrinsic + survival rewards!
  if (unshackled && (obs.now - rt.lastAffordanceTime >= 2.2f)) {
    const float nearestThreat = std::min (obs.enemyDistance, worldModel_.nearestThreatDistance (obs.selfPos, obs.now));
    const auto afeat = CS16AffordancePolicy::extractFeatures (
      rt.identity.roundKills, obs.enemyVisible, nearestThreat, obs.roundWon,
      obs.health, obs.money, obs.allyNeedsWeapon, rt.arousal, rt.dominance, rt.identity.expressiveTrait);
    const auto chosenAff = affordancePolicy_.selectAffordance (afeat, metaLearner_.hyperparams ().explorationTemp, rng_);
    if (chosenAff != CS16Affordance::None) {
      const bool safe = (!obs.enemyVisible && nearestThreat > 420.0f);
      float intrinsicR = 0.0f;
      bool allowExecute = true;

      if (chosenAff == CS16Affordance::Spraypaint || chosenAff == CS16Affordance::CrouchCelebrate) {
        intrinsicR = safe ? (rt.identity.roundKills >= 5u ? 1.35f : (rt.identity.roundKills >= 2u ? 0.85f : (obs.roundWon ? 0.55f : -0.25f))) : -1.10f;
      } else if (chosenAff == CS16Affordance::DropWeaponForAlly) {
        intrinsicR = (obs.allyNeedsWeapon && obs.money >= 5500.0f && safe) ? 0.90f : -0.45f;
      } else if (chosenAff == CS16Affordance::FlashlightToggle) {
        // AiBo 5.2.1: Strictly darkness-aware & anti-spam flashlight RL
        const bool flCooldownOk = (obs.now - rt.lastFlashlightTime) >= 8.0f;
        if (obs.isDarkArea && !obs.flashlightOn && flCooldownOk) {
          intrinsicR = 0.55f;
          rt.lastFlashlightTime = obs.now;
        } else if (!obs.isDarkArea && obs.flashlightOn) {
          intrinsicR = 0.50f;
          rt.lastFlashlightTime = obs.now;
        } else {
          intrinsicR = -1.25f;
          allowExecute = false;
        }
      } else if (chosenAff == CS16Affordance::QuickSwitch) {
        intrinsicR = (safe && rt.arousal > 0.45f) ? 0.12f : -0.20f;
      } else if (chosenAff == CS16Affordance::RadioCallout) {
        intrinsicR = obs.enemyVisible ? 0.35f : -0.05f;
      }

      affordancePolicy_.reinforce (afeat, chosenAff, intrinsicR);
      if (allowExecute) {
        rt.cachedDecision.affordance = chosenAff;
        rt.lastAffordance = chosenAff;
        rt.lastAffordanceFeat = afeat;
        rt.lastAffordanceTime = obs.now;
        affordancePolicy_.noteExecuted (chosenAff);
      }
      dirty_ = true;
    }
  }


  // AiBo 5.2.1: Autonomous Weapon Selection RL
  if (unshackled) {
    const auto wfeat = AutonomousWeaponPolicy::extractFeatures (
      obs.enemyVisible, obs.enemyDistance, obs.ammoRatio,
      obs.hasPrimary, obs.hasSecondary, obs.isSniper, obs.health, obs.heardEnemy);
    const auto wchoice = weaponPolicy_.selectWeapon (wfeat, metaLearner_.hyperparams ().explorationTemp * 0.85f, rng_);
    rt.cachedDecision.weaponChoice = wchoice;
    rt.lastWeaponChoice = wchoice;
    rt.lastWeaponFeat = wfeat;
    rt.hasWeaponTrace = true;
  } else {
    rt.cachedDecision.weaponChoice = AutonomousWeaponChoice::KeepCurrent;
  }

  // AiBo 5.2: Autonomous Expressive Chat (rate-limited, mood-driven)
  if (unshackled && !obs.enemyVisible && (obs.now - rt.lastChatTime >= 9.0f) && (rt.identity.roundKills >= 2u || obs.roundWon)) {
    const bool isAce = rt.identity.roundKills >= 5u;
    const ChatMood mood = (isAce || rt.identity.roundKills >= 2u) ? ChatMood::Hyped : ChatMood::Respect;
    std::string msg;
    bool teamOnly = false;
    if (chatEngine_.maybeCompose (mood, rt.identity.roundKills, isAce, obs.roundWon, rt.identity.expressiveTrait, rng_, msg, teamOnly)) {
      rt.cachedDecision.autonomousChat = std::move (msg);
      rt.cachedDecision.autonomousChatTeamOnly = teamOnly;
      rt.lastChatTime = obs.now;
    }
  }

  if (!rt.hasPrevState) {
    rt.prevState = state;
    rt.hasPrevState = true;
    rt.lastLearnTime = obs.now;
  }
  return rt.cachedDecision;
}

void AutonomousBrain::observeDamage (int slot, uint32_t opponentToken, float dealt, float taken, const WorldObservation *obs) {
  if (slot < 0 || static_cast<size_t> (slot) >= kMaxBots) return;
  auto &rt = bots_[static_cast<size_t> (slot)];
  const float r = clampf (dealt * 0.015f - taken * 0.014f, -1.5f, 1.5f);
  rt.accumulatedReward += r;
  rt.lastTrace.actualReward += r;
  mastery_.recordDamage (dealt, taken, obs ? obs->enemyDistance : 500.0f);
  if (obs) {
    memory_.observeOpponent (opponentToken, *obs, dealt > taken, false);
    if (taken > 15.0f) memory_.updateMapSector (obs->selfPos, +0.08f, -0.04f, -0.25f);
    if (dealt > 15.0f) memory_.updateMapSector (obs->selfPos, -0.02f, +0.06f, +0.35f);
    const int32_t nIdx = (obs->currentNodeIndex >= 0) ? obs->currentNodeIndex : rt.lastNodeIndex;
    if (nIdx >= 0) {
      memory_.reinforceNodeOutcome (nIdx, obs->selfPos, obs->team, obs->roundPhase, r, taken > 15.0f ? +0.08f : -0.02f);
      if (obs->enemyVisible || obs->heardEnemy || obs->enemyDistance < 2000.0f) {
        memory_.observeNodeSightline (nIdx, obs->selfPos, obs->team, obs->enemyPos, dealt > taken ? 1.25f : 1.0f);
      }
    }
  }
  if (rt.hasWeaponTrace) {
    weaponPolicy_.reinforce (rt.lastWeaponFeat, rt.lastWeaponChoice, clampf (r * 0.65f, -1.0f, 1.0f), 0.04f);
  }
  dirty_ = true;
}

void AutonomousBrain::observeKillOrDeath (int slot, uint32_t opponentToken, bool botSurvivedAndKilled, const WorldObservation *obs) {
  if (slot < 0 || static_cast<size_t> (slot) >= kMaxBots) return;
  auto &rt = bots_[static_cast<size_t> (slot)];
  const float r = botSurvivedAndKilled ? 1.25f : -1.25f;
  rt.accumulatedReward += r;
  selfPolicy_.recordFeedback (slot, botSurvivedAndKilled ? 1.25f : -0.95f);
  rt.lastTrace.actualReward += r;
  mastery_.recordDuelOutcome (
    botSurvivedAndKilled,
    false,
    obs ? (obs->aliveEnemies > obs->aliveAllies) : false,
    obs ? obs->enemyDistance : 550.0f);
  if (!rt.hasIdentity) {
    rt.identity = identityEngine_.synthesizeIdentity (rng_);
    rt.hasIdentity = true;
  }
  if (botSurvivedAndKilled) {
    rt.identity.roundKills++;
    rt.identity.lifetimeKills++;
    if (rt.identity.roundKills == 2u) rt.identity.doubleKills++;
    else if (rt.identity.roundKills == 3u) rt.identity.tripleKills++;
    else if (rt.identity.roundKills >= 5u) rt.identity.aces++;
    rt.arousal = clampf (rt.arousal + 0.30f + 0.12f * static_cast<float> (rt.identity.roundKills), 0.1f, 1.0f);
    rt.dominance = clampf (rt.dominance + 0.14f, 0.1f, 1.0f);
  } else {
    rt.dominance = clampf (rt.dominance - 0.18f, 0.05f, 1.0f);
    // Self-Evaluation Punishment: if bot died shortly after performing an expressive affordance, heavily penalize it!
    if (obs && rt.lastAffordance != CS16Affordance::None && (obs->now - rt.lastAffordanceTime) <= 2.8f) {
      affordancePolicy_.reinforce (rt.lastAffordanceFeat, rt.lastAffordance, -1.60f, 0.08f);
    }
  }

  if (rt.hasWeaponTrace) {
    weaponPolicy_.reinforce (rt.lastWeaponFeat, rt.lastWeaponChoice, botSurvivedAndKilled ? 1.10f : -0.95f, 0.06f);
  }
  if (obs) {
    memory_.observeOpponent (opponentToken, *obs, botSurvivedAndKilled, true);
    memory_.updateMapSector (obs->selfPos, botSurvivedAndKilled ? -0.04f : +0.16f, botSurvivedAndKilled ? +0.12f : -0.10f, r);
    const int32_t nIdx = (obs->currentNodeIndex >= 0) ? obs->currentNodeIndex : rt.lastNodeIndex;
    if (nIdx >= 0) {
      memory_.reinforceNodeOutcome (
        nIdx, obs->selfPos, obs->team, obs->roundPhase,
        botSurvivedAndKilled ? 1.15f : -1.05f,
        botSurvivedAndKilled ? -0.04f : +0.16f);
      if (obs->enemyDistance < 2500.0f) {
        memory_.observeNodeSightline (nIdx, obs->selfPos, obs->team, obs->enemyPos, 1.4f);
      }
    }
    const StateVec postState = encodeState (*obs, memory_, worldModel_);
    rt.lastTrace.nextState = postState;
    rt.lastTrace.hasNextState = true;
    rt.prevState = postState;
    rt.hasPrevState = true;
  }

  if (rt.lastTrace.active) {
    // Consume accumulatedReward here so next think() never double-counts this duel outcome
    const float consumedReward = rt.accumulatedReward;
    rt.accumulatedReward = 0.0f;
    const float surprise = std::fabs (rt.lastTrace.predictedReward - rt.lastTrace.actualReward);
    const StateVec &postState = rt.lastTrace.hasNextState ? rt.lastTrace.nextState : rt.prevState;
    // Pillar 4: Per-bot trace RL update
    metaLearner_.learnOnline (rt.lastTrace.state, rt.lastTrace.actionIdx, consumedReward, postState, !botSurvivedAndKilled, &rt.rlTraces);

    // Pillar 3: Update discovered skill fitness
    skillEngine_.recordOutcome (rt.lastTrace.skillId, rt.lastTrace.actualReward, botSurvivedAndKilled, rng_);

    // Pillar 5: Store rich episodic memory
    memory_.storeEpisode (
      rt.lastTrace.state,
      obs ? obs->roundPhase : 1u,
      rt.lastTrace.goalIntent,
      rt.lastTrace.skillId,
      opponentToken,
      rt.lastTrace.actualReward,
      surprise);

    // Pillar 6: Autonomous Self-Evaluation & Closed-Loop Self-Correction
    const float bestAlt = std::max (rt.lastTrace.predictedReward + 0.25f, 0.45f);
    const auto directive = selfEval_.evaluateDecision (
      rt.lastTrace,
      bestAlt,
      memory_.averageOpponentPredictability ());
    applySelfCorrection (directive, rt.lastTrace);

    if (!botSurvivedAndKilled) rt.lastTrace.active = false;
  }
  dirty_ = true;
}

void AutonomousBrain::observeRoundEnd (
  uint8_t winningTeam,
  const std::array<uint8_t, kMaxBots> &botTeams,
  const std::array<bool, kMaxBots> &botActive) {
  int teamWins = 0, total = 0;
  std::array<int, 2> activePerTeam { 0, 0 };
  bool anySurvivedWin = false;
  for (size_t i = 0; i < kMaxBots; ++i) {
    if (!botActive[i]) continue;
    const uint8_t bt = (botTeams[i] == 1u) ? 1u : 0u;
    activePerTeam[bt]++;
    const bool won = (bt == winningTeam);
    ++total;
    if (won) ++teamWins;
    auto &rt = bots_[i];
    const float r = won ? 0.65f : -0.65f;
    selfPolicy_.recordFeedback (static_cast<int> (i), won ? 0.75f : -0.55f);
    const float totalTerminalR = rt.accumulatedReward + r;
    rt.accumulatedReward = 0.0f;
    if (rt.lastNodeIndex >= 0) {
      memory_.reinforceNodeOutcome (rt.lastNodeIndex, rt.lastNodeOrigin, bt, rt.lastPhase, won ? 0.45f : -0.35f, 0.0f);
    }
    if (rt.lastTrace.active) {
      if (won) anySurvivedWin = true;
      rt.lastTrace.actualReward += r;
      const StateVec &postState = rt.lastTrace.hasNextState ? rt.lastTrace.nextState : rt.prevState;
      metaLearner_.learnOnline (rt.lastTrace.state, rt.lastTrace.actionIdx, totalTerminalR, postState, true, &rt.rlTraces);
      skillEngine_.recordOutcome (rt.lastTrace.skillId, rt.lastTrace.actualReward, won, rng_);
      rt.lastTrace.active = false;
    } else {
      rt.rlTraces.clear ();
    }
  }

  // Dual-team competitive co-evolution: reward winning team's strategy (+1) and penalize losing team's strategy (-1)
  for (uint8_t t = 0u; t < 2u; ++t) {
    if (activePerTeam[t] > 0) {
      const float winVal = (winningTeam == t) ? 1.0f : 0.0f;
      teamWinRateEmaByTeam_[t] = 0.80f * teamWinRateEmaByTeam_[t] + 0.20f * winVal;
      goalGen_.recordTeamStrategyOutcome (t, winVal * 2.0f - 1.0f);
    }
  }
  if (activePerTeam[0] > 0 && activePerTeam[1] == 0) {
    teamWinRateEma_ = teamWinRateEmaByTeam_[0];
    goalGen_.recordStrategyOutcome ((winningTeam == 0u) ? 1.0f : -1.0f);
  } else if (activePerTeam[1] > 0 && activePerTeam[0] == 0) {
    teamWinRateEma_ = teamWinRateEmaByTeam_[1];
    goalGen_.recordStrategyOutcome ((winningTeam == 1u) ? 1.0f : -1.0f);
  } else if (total > 0) {
    teamWinRateEma_ = 0.5f * (teamWinRateEmaByTeam_[0] + teamWinRateEmaByTeam_[1]);
  }
  mastery_.recordRoundComplete (teamWins > 0, anySurvivedWin);

  // Pillar 4: Between-round Prioritized Replay Consolidation + MAML Outer-Loop Meta-Adaptation
  metaLearner_.consolidateAndMetaAdapt (rng_, 16u);
  selfPolicy_.evolveGeneration ();
  dirty_ = true;
}

std::string AutonomousBrain::generateSelfChosenName (const std::vector<std::string> &disallowNames) {
  return identityEngine_.synthesizeIdentity (rng_, disallowNames).chosenName;
}

float AutonomousBrain::evaluateTacticalNode (int32_t nodeIndex, uint8_t team, uint8_t phase, const GoalVec &intent) const {
  const float curiosity = 0.5f * (metaLearner_.hyperparams ().curiosityWeight + 0.25f) + 0.5f * selfPolicy_.meanPolicy ().explorationCuriosity;
  return memory_.evaluateNodeUtility (nodeIndex, team, phase, intent, curiosity);
}

bool AutonomousBrain::queryLearnedThreatPoint (int32_t nodeIndex, const Vec &selfPos, uint8_t team, Vec &outThreatPoint, float &outConfidence) const {
  return memory_.queryLearnedThreatPoint (nodeIndex, selfPos, team, outThreatPoint, outConfidence);
}

void AutonomousBrain::reinforceTacticalNode (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, uint8_t phase, float reward, float dangerDelta) {
  memory_.reinforceNodeOutcome (nodeIndex, nodeOrigin, team, phase, reward, dangerDelta);
  dirty_ = true;
}

void AutonomousBrain::observeNodeSightline (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, const Vec &enemyPos, float weight) {
  memory_.observeNodeSightline (nodeIndex, nodeOrigin, team, enemyPos, weight);
  dirty_ = true;
}

void AutonomousBrain::observeCombatShot (int slot, bool hit, bool headshot, float distance, bool rifleSpray) {
  mastery_.recordShot (hit, headshot, distance, rifleSpray);
  selfPolicy_.recordFeedback (slot, hit ? (headshot ? 0.55f : 0.35f) : -0.10f);
  dirty_ = true;
}

void AutonomousBrain::observeObjectiveOutcome (int slot, bool success, bool tacticalFakeOrClutch, const WorldObservation *obs) {
  mastery_.recordObjectivePlay (success, tacticalFakeOrClutch);
  if (slot >= 0 && static_cast<size_t> (slot) < kMaxBots) {
    auto &rt = bots_[static_cast<size_t> (slot)];
    const float r = success ? (tacticalFakeOrClutch ? 1.35f : 0.85f) : -0.45f;
    rt.accumulatedReward += r;
    selfPolicy_.recordFeedback (slot, r);
    rt.lastTrace.actualReward += r;
    const int32_t nIdx = (obs && obs->currentNodeIndex >= 0) ? obs->currentNodeIndex : rt.lastNodeIndex;
    if (nIdx >= 0) {
      const Vec pos = obs ? obs->selfPos : rt.lastNodeOrigin;
      const uint8_t tm = obs ? obs->team : rt.lastTeam;
      const uint8_t ph = obs ? obs->roundPhase : rt.lastPhase;
      memory_.reinforceNodeOutcome (nIdx, pos, tm, ph, r, 0.0f);
    }
  }
  dirty_ = true;
}

void AutonomousBrain::observeHumanName (const std::string &name) {
  identityEngine_.observeHumanName (name);
}

void AutonomousBrain::observeHumanChat (const std::string &text) {
  chatEngine_.observeHumanChat (text);
}

const BotIdentity &AutonomousBrain::botIdentity (int slot) const {
  static const BotIdentity kEmpty {};
  if (slot < 0 || static_cast<size_t> (slot) >= kMaxBots) return kEmpty;
  return bots_[static_cast<size_t> (slot)].identity;
}

bool AutonomousBrain::save (const std::string &path, std::string &error) {
  std::vector<uint8_t> payload;
  payload.reserve (98304);

  appendPod (payload, kFormatMagic);
  appendPod (payload, kFormatVersion);
  appendPod (payload, envHash_);
  appendPod (payload, roundNumber_);
  appendPod (payload, teamWinRateEma_);

  worldModel_.serialize (payload);
  skillEngine_.serialize (payload);
  metaLearner_.serialize (payload);
  memory_.serialize (payload);
  selfEval_.serialize (payload);
  affordancePolicy_.serialize (payload);
  weaponPolicy_.serialize (payload);

  // AiBo 5.5 Lifelong Learning, Dual-Team Strategies, Spatial Node Q-Table & Learned Chat/Identity
  appendPod (payload, teamWinRateEmaByTeam_);
  goalGen_.serialize (payload);
  mastery_.serialize (payload);
  memory_.serializeNodeKnowledge (payload);
  identityEngine_.serialize (payload);
  chatEngine_.serialize (payload);
  selfPolicy_.serialize (payload);

  const uint32_t checksum = fnv1a32 (payload.data (), payload.size ());
  appendPod (payload, checksum);

  const std::string tmpPath = path + ".tmp";
  FILE *fp = std::fopen (tmpPath.c_str (), "wb");
  if (!fp) {
    error = "Unable to open autonomous brain temp file for writing: " + tmpPath;
    return false;
  }
  bool ok = std::fwrite (payload.data (), 1, payload.size (), fp) == payload.size ();
  if (std::fflush (fp) != 0) ok = false;
  if (std::fclose (fp) != 0) ok = false;
  if (!ok) {
    std::remove (tmpPath.c_str ());
    error = "Failed writing autonomous brain payload: " + tmpPath;
    return false;
  }
#ifdef _WIN32
  ok = MoveFileExA (tmpPath.c_str (), path.c_str (), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  ok = std::rename (tmpPath.c_str (), path.c_str ()) == 0;
#endif
  if (!ok) {
    std::remove (tmpPath.c_str ());
    error = "Failed atomically replacing autonomous brain file: " + path;
    return false;
  }
  dirty_ = false;
  return true;
}

bool AutonomousBrain::load (const std::string &path, std::string &error) {
  std::ifstream in (path, std::ios::binary | std::ios::ate);
  if (!in) {
    error = "Autonomous brain file not found: " + path;
    return false;
  }
  const auto sz = in.tellg ();
  if (sz < static_cast<std::streamoff> (sizeof (uint32_t) * 4) || sz > static_cast<std::streamoff> (16 * 1024 * 1024)) {
    error = "Autonomous brain file truncated or oversized";
    return false;
  }
  std::vector<uint8_t> buf (static_cast<size_t> (sz));
  in.seekg (0);
  in.read (reinterpret_cast<char *> (buf.data ()), sz);
  if (!in.good ()) {
    error = "Failed reading autonomous brain file";
    return false;
  }

  const size_t bodyLen = buf.size () - sizeof (uint32_t);
  uint32_t storedCsum = 0u;
  std::memcpy (&storedCsum, buf.data () + bodyLen, sizeof (uint32_t));
  if (fnv1a32 (buf.data (), bodyLen) != storedCsum) {
    error = "Autonomous brain checksum mismatch";
    return false;
  }

  size_t off = 0u;
  uint32_t magic = 0u, ver = 0u, fileEnv = 0u;
  if (!readPod (buf.data (), bodyLen, off, magic) || magic != kFormatMagic ||
      !readPod (buf.data (), bodyLen, off, ver) ||
      (ver != kFormatVersion && ver != 550u && ver != 521u && ver != 520u && ver != 510u && ver != 500u) ||
      !readPod (buf.data (), bodyLen, off, fileEnv) ||
      !readPod (buf.data (), bodyLen, off, roundNumber_) ||
      !readPod (buf.data (), bodyLen, off, teamWinRateEma_)) {
    error = "Invalid autonomous brain header";
    return false;
  }

  if (!worldModel_.deserialize (buf.data (), bodyLen, off) ||
      !skillEngine_.deserialize (buf.data (), bodyLen, off) ||
      !metaLearner_.deserialize (buf.data (), bodyLen, off) ||
      !memory_.deserialize (buf.data (), bodyLen, off) ||
      !selfEval_.deserialize (buf.data (), bodyLen, off)) {
    error = "Corrupt autonomous brain body";
    return false;
  }
  if (ver >= 520u && !affordancePolicy_.deserialize (buf.data (), bodyLen, off)) {
    error = "Corrupt autonomous affordance policy";
    return false;
  }
  if (ver >= 521u && !weaponPolicy_.deserialize (buf.data (), bodyLen, off)) {
    error = "Corrupt autonomous weapon policy";
    return false;
  }
  if (ver >= 550u) {
    if (!readPod (buf.data (), bodyLen, off, teamWinRateEmaByTeam_) ||
        !goalGen_.deserialize (buf.data (), bodyLen, off) ||
        !mastery_.deserialize (buf.data (), bodyLen, off) ||
        !memory_.deserializeNodeKnowledge (buf.data (), bodyLen, off) ||
        !identityEngine_.deserialize (buf.data (), bodyLen, off) ||
        !chatEngine_.deserialize (buf.data (), bodyLen, off)) {
      error = "Corrupt AiBo 5.5 lifelong brain extensions";
      return false;
    }
  } else {
    teamWinRateEmaByTeam_ = { teamWinRateEma_, teamWinRateEma_ };
  }
  if (ver >= 604u) {
    if (!selfPolicy_.deserialize (buf.data (), bodyLen, off)) {
      error = "Corrupt AiBo 6.0.4 self-tuning policy layer";
      return false;
    }
  } else {
    selfPolicy_.reset ();
  }

  dirty_ = false;
  return true;
}

AutonomousTelemetry AutonomousBrain::telemetry () const {
  AutonomousTelemetry t {};
  t.goalsGenerated = goalGen_.goalsGenerated ();
  t.synthesizedStrategies = goalGen_.strategyCount ();
  t.worldModelSteps = worldModel_.trainSteps ();
  t.worldRollouts = worldModel_.rollouts ();
  t.worldPredError = worldModel_.avgPredictionError ();
  t.discoveredSkills = skillEngine_.occupiedCells ();
  t.promotedSkills = skillEngine_.promotedCount ();
  t.skillMutations = skillEngine_.totalMutations ();
  t.rlUpdates = metaLearner_.rlUpdates ();
  t.metaUpdates = metaLearner_.metaUpdates ();
  t.metaLearningRate = metaLearner_.hyperparams ().learningRate;
  t.metaExplorationTemp = metaLearner_.hyperparams ().explorationTemp;
  t.episodicMemories = memory_.episodeCount ();
  t.trackedOpponents = memory_.opponentCount ();
  t.knownMaps = memory_.mapCount ();
  t.selfEvaluations = selfEval_.evaluations ();
  t.selfCorrections = selfEval_.correctionsApplied ();
  t.avgRegret = selfEval_.avgRegret ();
  t.calibrationError = selfEval_.calibrationError ();
  t.lastFailureCause = selfEval_.lastCause ();
  t.fakeObjectives = fakeObjectives_;
  t.saveDecisions = saveDecisions_;
  t.ecoPlans = ecoPlans_;
  t.legacyPreemptions = legacyPreemptions_;
  t.selfChosenNames = identityEngine_.namesGenerated ();
  t.autonomousChats = chatEngine_.messagesGenerated ();
  t.humanChatsLearned = chatEngine_.humanSamplesLearned ();
  t.affordanceUpdates = affordancePolicy_.updates ();
  t.autonomousSprays = affordancePolicy_.sprayCount ();
  t.weaponUpdates = weaponPolicy_.updates ();
  t.overallMastery = mastery_.overallMastery ();
  t.aimMastery = mastery_.aimMastery;
  t.recoilMastery = mastery_.recoilMastery;
  t.reactionMastery = mastery_.reactionMastery;
  t.movementMastery = mastery_.movementMastery;
  t.tacticalMastery = mastery_.tacticalMastery;
  t.combatXp = mastery_.combatXp;
  t.roundsMastered = mastery_.roundsPlayed;
  t.learnedMapNodes = memory_.currentMapLearnedNodes ();
  t.learnedSightlines = memory_.currentMapLearnedSightlines ();
  t.tWinRateEma = teamWinRateEmaByTeam_[0];
  t.ctWinRateEma = teamWinRateEmaByTeam_[1];
  return t;
}

} // namespace rbcc::aibo5
