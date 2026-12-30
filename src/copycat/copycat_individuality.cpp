// AiBo 6.0.0 — Individual Bot Character Profiles & Self-Developing Skill Brain (v9)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_individuality.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace rbcc::individuality {
namespace {

inline float safeFinite (float v, float fallback) noexcept {
  return std::isfinite (v) ? v : fallback;
}

inline float softBound (float v, float lo, float hi) noexcept {
  if (!std::isfinite (v)) return 0.5f * (lo + hi);
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

uint32_t fnv1a32 (std::string_view s, uint32_t seed) noexcept {
  uint32_t h = 2166136261u ^ seed;
  for (const unsigned char c : s) {
    h ^= c;
    h *= 16777619u;
  }
  return h ? h : 0x9E3779B9u;
}

} // namespace

float BotCharacterBrain::softSkillCurve (float mastery) noexcept {
  // Smooth organic sigmoid-like mapping: mastery=0.0 -> ~0.35, 0.5 -> ~0.62, 1.5 -> ~0.86, 3.0 -> ~0.96
  // Never hits an artificial hard ceiling; every extra experience point still nudges mastery upward!
  const float m = std::max (0.0f, safeFinite (mastery, 0.5f));
  return 0.30f + 0.70f * (1.0f - std::exp (-0.82f * m));
}

float BotCharacterBrain::nextUnitRand (uint32_t &state) noexcept {
  uint32_t x = state ? state : 0x6C8E9CF5u;
  x ^= x << 13u;
  x ^= x >> 17u;
  x ^= x << 5u;
  state = x ? x : 0x6C8E9CF5u;
  return static_cast<float> (state & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

void BotCharacterBrain::initIndividual (int botSlot, std::string_view botName, int personalityHint, uint32_t extraEntropy) noexcept {
  botSlot_ = botSlot;
  const uint32_t seedBase = static_cast<uint32_t> ((botSlot + 1) * 2654435761u) ^ (extraEntropy * 2246822519u);
  dnaHash_ = fnv1a32 (botName, seedBase);
  uint32_t rng = dnaHash_;

  auto jitter = [&] (float center, float spread) noexcept {
    return center + (nextUnitRand (rng) * 2.0f - 1.0f) * spread;
  };

  // Draft distinct archetype per bot so teammates & opponents have genuinely diverse playstyles!
  // Combine slot rotation + name hash + personality hint so no two bots become identical clones.
  const uint32_t rawIdx = (static_cast<uint32_t> (std::max (0, botSlot)) + (dnaHash_ & 7u)) % static_cast<uint32_t> (PersonaArchetype::Count);
  archetype_ = static_cast<PersonaArchetype> (rawIdx);

  // Subtle alignment with engine personality hint while preserving diversity
  if (personalityHint == 1 && (nextUnitRand (rng) < 0.45f)) { // Rusher
    archetype_ = (nextUnitRand (rng) < 0.55f) ? PersonaArchetype::FerrariEntry : PersonaArchetype::KreedzProdigy;
  } else if (personalityHint == 2 && (nextUnitRand (rng) < 0.45f)) { // Careful
    archetype_ = (nextUnitRand (rng) < 0.50f) ? PersonaArchetype::SilentLurker : PersonaArchetype::DisciplinedAnchor;
  }

  // Initialize base per-weapon recoil mastery with individual variance
  for (size_t i = 0; i < spray_.weaponRecoilMastery.size (); ++i) {
    spray_.weaponRecoilMastery[i] = jitter (0.82f, 0.14f);
  }

  // Forge distinct BHOP, Spray, Peek, Aim & Tactical signatures per Archetype + personal micro-DNA
  switch (archetype_) {
  case PersonaArchetype::OneTapVirtuoso:
    {
      const float r = nextUnitRand (rng);
      bhopStyle_ = (r < 0.45f) ? BhopStyle::TacticalBurstHop
                 : ((r < 0.78f) ? BhopStyle::ParkourKnifeFlow : BhopStyle::SmoothWideArc);
    }
    sprayStyle_ = SprayStyle::OneTapHeadhunter;
    peekStyle_ = (nextUnitRand (rng) < 0.60f) ? PeekStyle::MicroShoulderBait : PeekStyle::MethodicalPieSlice;
    aim_.mastery = jitter (0.72f, 0.18f);
    aim_.precisionGain = jitter (1.16f, 0.10f);
    aim_.reactionMs = jitter (168.0f, 18.0f);
    aim_.turnRateGain = jitter (1.08f, 0.10f);
    aim_.headshotDrive = jitter (0.86f, 0.08f);
    spray_.sprayCommitDist = jitter (320.0f, 55.0f);
    spray_.tapDist = jitter (680.0f, 90.0f);
    spray_.sprayBulletScale = jitter (0.72f, 0.12f);
    spray_.burstBulletScale = jitter (0.80f, 0.12f);
    spray_.pauseScale = jitter (0.86f, 0.10f);
    spray_.crouchCommitProb = jitter (0.14f, 0.08f);
    spray_.crouchCommitDur = jitter (0.24f, 0.06f);
    spray_.strafeBeatSec = jitter (0.21f, 0.04f);
    bhop_.eagerness = jitter (0.58f, 0.15f);
    bhop_.strafeCadenceScale = jitter (0.94f, 0.10f);
    bhop_.preferredMaxChain = 3 + static_cast<int> (nextUnitRand (rng) * 3.0f);
    peek_.jiggleOutDur = jitter (0.088f, 0.014f);
    peek_.jiggleBackDur = jitter (0.118f, 0.016f);
    peek_.jiggleEagerness = jitter (0.68f, 0.14f);
    peek_.wideSwingEagerness = jitter (0.42f, 0.14f);
    tactical_.utilityCreativity = jitter (0.52f, 0.18f);
    break;

  case PersonaArchetype::SprayArtisan:
    bhopStyle_ = BhopStyle::SmoothWideArc;
    sprayStyle_ = SprayStyle::CrouchSprayCommit;
    peekStyle_ = (nextUnitRand (rng) < 0.55f) ? PeekStyle::CrouchPeekPop : PeekStyle::WideFerrariSwing;
    aim_.mastery = jitter (0.68f, 0.18f);
    aim_.precisionGain = jitter (1.04f, 0.09f);
    aim_.reactionMs = jitter (182.0f, 18.0f);
    aim_.turnRateGain = jitter (0.98f, 0.09f);
    aim_.headshotDrive = jitter (0.46f, 0.10f);
    spray_.sprayCommitDist = jitter (700.0f, 80.0f);
    spray_.tapDist = jitter (1120.0f, 100.0f);
    spray_.sprayBulletScale = jitter (1.32f, 0.16f);
    spray_.burstBulletScale = jitter (1.20f, 0.14f);
    spray_.recoilLimitScale = jitter (1.28f, 0.14f);
    spray_.crouchCommitProb = jitter (0.84f, 0.10f);
    spray_.crouchCommitDur = jitter (0.66f, 0.12f);
    spray_.strafeBeatSec = jitter (0.34f, 0.05f);
    for (unsigned w : { 22u, 28u }) spray_.weaponRecoilMastery[w] = jitter (1.06f, 0.08f);
    bhop_.eagerness = jitter (0.52f, 0.15f);
    bhop_.strafeCadenceScale = jitter (1.22f, 0.12f);
    bhop_.yawSweepScale = jitter (0.88f, 0.10f);
    bhop_.preferredMaxChain = 5 + static_cast<int> (nextUnitRand (rng) * 4.0f);
    peek_.crouchPeekChance = jitter (0.62f, 0.15f);
    peek_.wideSwingEagerness = jitter (0.58f, 0.14f);
    tactical_.refragUrgency = jitter (0.76f, 0.12f);
    break;

  case PersonaArchetype::FerrariEntry:
    {
      const float r = nextUnitRand (rng);
      bhopStyle_ = (r < 0.45f) ? BhopStyle::PhoonCurveCarve
                 : ((r < 0.75f) ? BhopStyle::RapidMultiStrafe : BhopStyle::AcrobaticChain);
    }
    sprayStyle_ = SprayStyle::AggressivePressure;
    peekStyle_ = PeekStyle::WideFerrariSwing;
    aim_.mastery = jitter (0.66f, 0.18f);
    aim_.precisionGain = jitter (1.06f, 0.10f);
    aim_.reactionMs = jitter (155.0f, 16.0f);
    aim_.turnRateGain = jitter (1.22f, 0.12f);
    aim_.headshotDrive = jitter (0.64f, 0.12f);
    spray_.sprayCommitDist = jitter (610.0f, 75.0f);
    spray_.tapDist = jitter (980.0f, 95.0f);
    spray_.sprayBulletScale = jitter (1.16f, 0.14f);
    spray_.pauseScale = jitter (0.82f, 0.10f);
    spray_.crouchCommitProb = jitter (0.48f, 0.14f);
    spray_.crouchCommitDur = jitter (0.36f, 0.09f);
    spray_.strafeBeatSec = jitter (0.20f, 0.04f);
    bhop_.mastery = jitter (0.70f, 0.16f);
    bhop_.eagerness = jitter (0.86f, 0.10f);
    bhop_.strafeCadenceScale = jitter (0.82f, 0.10f);
    bhop_.yawSweepScale = jitter (1.18f, 0.10f);
    bhop_.preStrafeScale = jitter (0.86f, 0.10f);
    bhop_.preferredMaxChain = 7 + static_cast<int> (nextUnitRand (rng) * 5.0f);
    bhop_.knifeOutTendency = jitter (0.85f, 0.10f);
    peek_.wideSwingDur = jitter (0.35f, 0.04f);
    peek_.wideSwingEagerness = jitter (0.86f, 0.10f);
    peek_.jiggleEagerness = jitter (0.38f, 0.12f);
    tactical_.refragUrgency = jitter (0.88f, 0.08f);
    tactical_.utilityCreativity = jitter (0.62f, 0.16f);
    break;

  case PersonaArchetype::AwpFlickMaster:
    bhopStyle_ = (nextUnitRand (rng) < 0.70f) ? BhopStyle::Minimalist : BhopStyle::TacticalBurstHop;
    sprayStyle_ = SprayStyle::OneTapHeadhunter;
    peekStyle_ = PeekStyle::MicroShoulderBait;
    aim_.mastery = jitter (0.74f, 0.16f);
    aim_.precisionGain = jitter (1.14f, 0.09f);
    aim_.reactionMs = jitter (152.0f, 15.0f);
    aim_.turnRateGain = jitter (1.26f, 0.12f);
    aim_.headshotDrive = jitter (0.62f, 0.12f);
    spray_.sprayCommitDist = jitter (380.0f, 60.0f);
    spray_.tapDist = jitter (760.0f, 80.0f);
    spray_.crouchCommitProb = jitter (0.22f, 0.10f);
    spray_.strafeBeatSec = jitter (0.26f, 0.05f);
    bhop_.eagerness = jitter (0.28f, 0.12f);
    bhop_.preferredMaxChain = 2 + static_cast<int> (nextUnitRand (rng) * 2.0f);
    peek_.jiggleOutDur = jitter (0.078f, 0.012f);
    peek_.jiggleBackDur = jitter (0.112f, 0.014f);
    peek_.jiggleEagerness = jitter (0.78f, 0.12f);
    peek_.wideSwingEagerness = jitter (0.32f, 0.12f);
    tactical_.clutchComposure = jitter (0.76f, 0.12f);
    break;

  case PersonaArchetype::SilentLurker:
    bhopStyle_ = BhopStyle::Minimalist;
    sprayStyle_ = SprayStyle::ControlledBurst;
    peekStyle_ = PeekStyle::DoubleJiggleFeint;
    aim_.mastery = jitter (0.64f, 0.16f);
    aim_.precisionGain = jitter (1.08f, 0.09f);
    aim_.reactionMs = jitter (178.0f, 18.0f);
    aim_.headshotDrive = jitter (0.68f, 0.10f);
    spray_.sprayCommitDist = jitter (480.0f, 65.0f);
    spray_.tapDist = jitter (900.0f, 85.0f);
    spray_.burstBulletScale = jitter (1.05f, 0.14f);
    spray_.crouchCommitProb = jitter (0.36f, 0.12f);
    spray_.strafeBeatSec = jitter (0.31f, 0.05f);
    bhop_.eagerness = jitter (0.22f, 0.10f);
    bhop_.preferredMaxChain = 2 + static_cast<int> (nextUnitRand (rng) * 2.0f);
    bhop_.knifeOutTendency = jitter (0.35f, 0.12f);
    peek_.jiggleOutDur = jitter (0.092f, 0.014f);
    peek_.jiggleBackDur = jitter (0.125f, 0.016f);
    peek_.jiggleEagerness = jitter (0.82f, 0.10f);
    peek_.doubleJiggleChance = jitter (0.72f, 0.14f);
    tactical_.flankDrive = jitter (0.88f, 0.08f);
    tactical_.utilityCreativity = jitter (0.78f, 0.14f);
    tactical_.clutchComposure = jitter (0.82f, 0.10f);
    break;

  case PersonaArchetype::DisciplinedAnchor:
    bhopStyle_ = BhopStyle::TacticalBurstHop;
    sprayStyle_ = SprayStyle::ControlledBurst;
    peekStyle_ = PeekStyle::MethodicalPieSlice;
    aim_.mastery = jitter (0.65f, 0.16f);
    aim_.precisionGain = jitter (1.06f, 0.08f);
    aim_.reactionMs = jitter (184.0f, 16.0f);
    aim_.headshotDrive = jitter (0.64f, 0.10f);
    spray_.sprayCommitDist = jitter (500.0f, 60.0f);
    spray_.tapDist = jitter (920.0f, 80.0f);
    spray_.burstBulletScale = jitter (1.12f, 0.12f);
    spray_.pauseScale = jitter (1.08f, 0.10f);
    spray_.crouchCommitProb = jitter (0.52f, 0.12f);
    spray_.crouchCommitDur = jitter (0.48f, 0.08f);
    spray_.strafeBeatSec = jitter (0.32f, 0.05f);
    bhop_.eagerness = jitter (0.45f, 0.14f);
    bhop_.strafeCadenceScale = jitter (1.08f, 0.10f);
    bhop_.preferredMaxChain = 3 + static_cast<int> (nextUnitRand (rng) * 2.0f);
    peek_.jiggleEagerness = jitter (0.44f, 0.12f);
    peek_.wideSwingEagerness = jitter (0.36f, 0.12f);
    tactical_.utilityCreativity = jitter (0.74f, 0.14f);
    tactical_.refragUrgency = jitter (0.72f, 0.12f);
    break;

  case PersonaArchetype::KreedzProdigy:
    {
      const float r = nextUnitRand (rng);
      bhopStyle_ = (r < 0.40f) ? BhopStyle::PhoonCurveCarve
                 : ((r < 0.75f) ? BhopStyle::ParkourKnifeFlow : BhopStyle::AcrobaticChain);
    }
    sprayStyle_ = SprayStyle::HybridAdaptive;
    peekStyle_ = (nextUnitRand (rng) < 0.50f) ? PeekStyle::WideFerrariSwing : PeekStyle::DoubleJiggleFeint;
    aim_.mastery = jitter (0.60f, 0.18f);
    aim_.turnRateGain = jitter (1.20f, 0.12f);
    aim_.reactionMs = jitter (172.0f, 18.0f);
    aim_.headshotDrive = jitter (0.58f, 0.12f);
    spray_.sprayCommitDist = jitter (540.0f, 70.0f);
    spray_.crouchCommitProb = jitter (0.32f, 0.12f);
    spray_.strafeBeatSec = jitter (0.19f, 0.04f);
    bhop_.mastery = jitter (0.88f, 0.16f);
    bhop_.eagerness = jitter (0.95f, 0.05f);
    bhop_.strafeCadenceScale = jitter (0.76f, 0.08f);
    bhop_.yawSweepScale = jitter (1.24f, 0.10f);
    bhop_.preStrafeScale = jitter (0.82f, 0.08f);
    bhop_.preferredMaxChain = 10 + static_cast<int> (nextUnitRand (rng) * 6.0f);
    bhop_.knifeOutTendency = jitter (0.92f, 0.06f);
    peek_.jiggleOutDur = jitter (0.095f, 0.014f);
    peek_.jiggleEagerness = jitter (0.72f, 0.12f);
    peek_.wideSwingEagerness = jitter (0.76f, 0.12f);
    peek_.doubleJiggleChance = jitter (0.48f, 0.14f);
    break;

  case PersonaArchetype::ClutchWildcard:
  default:
    bhopStyle_ = (nextUnitRand (rng) < 0.50f) ? BhopStyle::ParkourKnifeFlow : BhopStyle::SmoothWideArc;
    sprayStyle_ = SprayStyle::HybridAdaptive;
    peekStyle_ = (nextUnitRand (rng) < 0.50f) ? PeekStyle::DoubleJiggleFeint : PeekStyle::CrouchPeekPop;
    aim_.mastery = jitter (0.70f, 0.18f);
    aim_.precisionGain = jitter (1.10f, 0.10f);
    aim_.reactionMs = jitter (166.0f, 18.0f);
    aim_.headshotDrive = jitter (0.66f, 0.12f);
    spray_.sprayCommitDist = jitter (560.0f, 80.0f);
    spray_.tapDist = jitter (920.0f, 95.0f);
    spray_.crouchCommitProb = jitter (0.46f, 0.16f);
    spray_.crouchCommitDur = jitter (0.44f, 0.10f);
    spray_.strafeBeatSec = jitter (0.25f, 0.05f);
    bhop_.eagerness = jitter (0.64f, 0.16f);
    bhop_.strafeCadenceScale = jitter (1.02f, 0.12f);
    bhop_.preferredMaxChain = 5 + static_cast<int> (nextUnitRand (rng) * 4.0f);
    peek_.jiggleEagerness = jitter (0.66f, 0.14f);
    peek_.wideSwingEagerness = jitter (0.64f, 0.14f);
    peek_.doubleJiggleChance = jitter (0.50f, 0.16f);
    peek_.crouchPeekChance = jitter (0.42f, 0.16f);
    tactical_.clutchComposure = jitter (0.88f, 0.08f);
    tactical_.utilityCreativity = jitter (0.70f, 0.16f);
    break;
  }

  momentum_ = 0.0f;
  roundStreak_ = 0;
  initialized_ = true;
}

void BotCharacterBrain::onRoundStart () noexcept {
  // Smoothly decay emotional momentum toward baseline while keeping 100% of learned skills!
  momentum_ *= 0.65f;
}

void BotCharacterBrain::onAimFeedback (bool hit, bool headshot, float enemyDist, float reactionSec) noexcept {
  ++aim_.shotsTracked;
  if (hit) ++aim_.hitsTracked;
  if (headshot) ++aim_.headshotsTracked;

  // Organic reinforcement: hits & headshots grow mastery & refine precision/reaction smoothly (no static hard cap!)
  const float distBonus = (enemyDist > 550.0f) ? 1.35f : 1.0f;
  if (hit) {
    aim_.mastery += (headshot ? 0.022f : 0.010f) * distBonus;
    aim_.precisionGain += (headshot ? 0.008f : 0.003f);
    aim_.headshotDrive = softBound (aim_.headshotDrive + (headshot ? 0.012f : 0.002f), 0.15f, 0.99f);
    if (std::isfinite (reactionSec) && reactionSec > 0.05f && reactionSec < 0.80f) {
      aim_.reactionMs = aim_.reactionMs * 0.94f + (reactionSec * 1000.0f) * 0.06f;
    }
  } else {
    // Misses teach controlled micro-correction rather than reckless flicking
    aim_.mastery = std::max (0.12f, aim_.mastery - 0.0025f);
    aim_.trackingSmooth = softBound (aim_.trackingSmooth + 0.004f, 0.45f, 0.99f);
  }
  aim_.reactionMs = softBound (aim_.reactionMs, 75.0f, 340.0f);
  aim_.precisionGain = std::max (0.65f, safeFinite (aim_.precisionGain, 1.0f));
}

void BotCharacterBrain::onSprayFeedback (uint8_t weapon, float enemyDist, int shotsFired, bool gotKill, bool wasCrouched) noexcept {
  ++spray_.sprayEngagements;
  const size_t wi = (weapon < spray_.weaponRecoilMastery.size ()) ? static_cast<size_t> (weapon) : 0u;
  const float d = std::max (50.0f, safeFinite (enemyDist, 400.0f));

  if (gotKill) {
    ++spray_.sprayKills;
    // Reinforce per-weapon recoil control organically!
    spray_.weaponRecoilMastery[wi] += (shotsFired >= 4) ? 0.016f : 0.008f;
    if (shotsFired >= 5) {
      // Successful spray at distance d -> organically expand personal spray confidence toward d
      spray_.sprayCommitDist = spray_.sprayCommitDist * 0.90f + std::max (spray_.sprayCommitDist, d + 40.0f) * 0.10f;
      spray_.sprayBulletScale = softBound (spray_.sprayBulletScale + 0.012f, 0.55f, 1.85f);
      if (wasCrouched) {
        spray_.crouchCommitProb = softBound (spray_.crouchCommitProb + 0.018f, 0.05f, 0.96f);
        spray_.crouchCommitDur = softBound (spray_.crouchCommitDur + 0.012f, 0.18f, 0.95f);
      }
    } else if (shotsFired <= 2 && d > 420.0f) {
      // Successful tap/mini-burst -> sharpen tap preference & lower pause
      spray_.tapDist = spray_.tapDist * 0.92f + std::min (spray_.tapDist, d) * 0.08f;
      spray_.pauseScale = softBound (spray_.pauseScale - 0.008f, 0.68f, 1.35f);
    }
  } else {
    // Unsuccessful long spray -> adaptively pull back spray distance & tighten burst discipline
    if (shotsFired >= 6 && d > 380.0f) {
      spray_.sprayCommitDist = std::max (220.0f, spray_.sprayCommitDist * 0.96f);
      spray_.burstBulletScale = softBound (spray_.burstBulletScale - 0.010f, 0.65f, 1.50f);
    }
    if (wasCrouched && d > 480.0f) {
      spray_.crouchCommitProb = softBound (spray_.crouchCommitProb - 0.015f, 0.05f, 0.96f);
    }
  }
  spray_.sprayCommitDist = softBound (spray_.sprayCommitDist, 200.0f, 920.0f);
  spray_.tapDist = softBound (std::max (spray_.tapDist, spray_.sprayCommitDist + 140.0f), 450.0f, 1400.0f);
}

void BotCharacterBrain::onDuelResult (bool won, float enemyDist, int remainingHp) noexcept {
  if (won) {
    ++aim_.duelsWon;
    ++roundStreak_;
    momentum_ = softBound (momentum_ + 0.22f, -1.0f, 1.0f);
    aim_.mastery += 0.025f;
    aim_.turnRateGain += 0.006f;
    if (remainingHp <= 35) {
      tactical_.clutchComposure = softBound (tactical_.clutchComposure + 0.02f, 0.20f, 0.99f);
    }
  } else {
    ++aim_.duelsLost;
    roundStreak_ = 0;
    momentum_ = softBound (momentum_ - 0.18f, -1.0f, 1.0f);
    // Losing a duel teaches slightly quicker strafe-beat & tighter peek discipline
    spray_.strafeBeatSec = softBound (spray_.strafeBeatSec - 0.006f, 0.15f, 0.45f);
    if (enemyDist > 520.0f) {
      peek_.jiggleOutDur = softBound (peek_.jiggleOutDur - 0.003f, 0.060f, 0.165f);
    }
  }
}

void BotCharacterBrain::onBhopFeedback (float speedGain, float strafeSync, bool cleanHop, int chainLen, bool hitObstacle) noexcept {
  ++bhop_.hopsLearned;
  if (cleanHop) ++bhop_.cleanHops;

  const float sync = softBound (strafeSync, 0.0f, 1.0f);
  const float gain = safeFinite (speedGain, 0.0f);

  if (cleanHop && gain > 2.0f) {
    // Organic BHOP mastery growth from real speed gain & sync!
    bhop_.mastery += 0.012f + 0.015f * sync + (chainLen >= 3 ? 0.008f : 0.0f);
    bhop_.eagerness = softBound (bhop_.eagerness + 0.004f, 0.12f, 1.0f);
    // Slightly extend preferred chain as the bot gains confidence
    if (chainLen >= bhop_.preferredMaxChain && bhop_.preferredMaxChain < 18) {
      if ((bhop_.cleanHops % 6u) == 0u) ++bhop_.preferredMaxChain;
    }
    // Refine air-strafe lead toward higher sync
    if (sync < 0.85f) {
      bhop_.leadBiasDeg = softBound (bhop_.leadBiasDeg + ((bhop_.hopsLearned & 1u) ? 0.18f : -0.18f), -4.5f, 4.5f);
    }
  } else if (hitObstacle || gain < -12.0f) {
    // Hitting walls or losing speed teaches calmer cadence & better obstacle respect
    bhop_.strafeCadenceScale = softBound (bhop_.strafeCadenceScale + 0.012f, 0.65f, 1.45f);
    bhop_.yawSweepScale = softBound (bhop_.yawSweepScale * 0.992f, 0.72f, 1.45f);
  }
}

void BotCharacterBrain::onPeekFeedback (bool baitedShot, bool spottedEnemy, bool tookDamage, bool gotKill, bool enemyHadAwp) noexcept {
  ++peek_.peeksEvaluated;
  if (baitedShot) {
    ++peek_.baitsSucceeded;
    peek_.mastery += enemyHadAwp ? 0.032f : 0.018f;
    peek_.jiggleEagerness = softBound (peek_.jiggleEagerness + 0.015f, 0.10f, 0.98f);
    peek_.doubleJiggleChance = softBound (peek_.doubleJiggleChance + 0.010f, 0.05f, 0.90f);
  }
  if (spottedEnemy && !tookDamage) {
    peek_.mastery += 0.012f;
  }
  if (tookDamage) {
    // Took damage while peeking -> brain organically tightens shoulder flash & speeds snap-back!
    peek_.jiggleOutDur = softBound (peek_.jiggleOutDur - 0.005f, 0.060f, 0.165f);
    peek_.jiggleBackDur = softBound (peek_.jiggleBackDur - 0.004f, 0.090f, 0.185f);
    if (!gotKill) {
      peek_.wideSwingEagerness = softBound (peek_.wideSwingEagerness - 0.014f, 0.10f, 0.98f);
    }
  }
  if (gotKill) {
    peek_.mastery += 0.025f;
    peek_.wideSwingEagerness = softBound (peek_.wideSwingEagerness + 0.016f, 0.10f, 0.98f);
    peek_.wideSwingDur = softBound (peek_.wideSwingDur + 0.004f, 0.22f, 0.42f);
  }
}

void BotCharacterBrain::onUtilityFeedback (bool effectiveThrow, bool roundWon) noexcept {
  ++tactical_.grenadesEvaluated;
  if (effectiveThrow || roundWon) {
    tactical_.utilityCreativity = softBound (tactical_.utilityCreativity + 0.012f, 0.15f, 0.98f);
  } else {
    tactical_.utilityCreativity = softBound (tactical_.utilityCreativity - 0.005f, 0.15f, 0.98f);
  }
}

BhopPersonalProfile BotCharacterBrain::buildBhopProfile () const noexcept {
  BhopPersonalProfile out {};
  out.bhopStyle = static_cast<uint8_t> (bhopStyle_);
  // Organic skill from bot's own BHOP brain + momentum boost (no static hard cap!)
  const float baseSkill = softSkillCurve (bhop_.mastery);
  out.learnedSkill = softBound (baseSkill + momentum_ * 0.06f, 0.15f, 1.15f);
  out.eagerness = softBound (bhop_.eagerness + momentum_ * 0.08f, 0.10f, 1.0f);
  out.strafeCadenceScale = bhop_.strafeCadenceScale;
  out.yawSweepScale = bhop_.yawSweepScale * (1.0f + momentum_ * 0.05f);
  out.preStrafeScale = bhop_.preStrafeScale;
  out.leadBiasDeg = bhop_.leadBiasDeg;
  out.preferredMaxChain = bhop_.preferredMaxChain;
  out.knifeOutTendency = bhop_.knifeOutTendency;
  return out;
}

PeekPersonalProfile BotCharacterBrain::buildPeekProfile () const noexcept {
  PeekPersonalProfile out {};
  out.peekStyle = static_cast<uint8_t> (peekStyle_);
  out.learnedSkill = softBound (softSkillCurve (peek_.mastery) + momentum_ * 0.05f, 0.15f, 1.15f);
  out.jiggleOutDur = peek_.jiggleOutDur;
  out.jiggleBackDur = peek_.jiggleBackDur;
  out.wideSwingDur = peek_.wideSwingDur;
  out.jiggleEagerness = softBound (peek_.jiggleEagerness - momentum_ * 0.06f, 0.10f, 0.98f);
  out.wideSwingEagerness = softBound (peek_.wideSwingEagerness + momentum_ * 0.12f, 0.10f, 0.98f);
  out.doubleJiggleChance = peek_.doubleJiggleChance;
  out.crouchPeekChance = peek_.crouchPeekChance;
  return out;
}

AimSprayPersonalProfile BotCharacterBrain::buildAimSprayProfile (uint8_t weapon) const noexcept {
  AimSprayPersonalProfile out {};
  const size_t wi = (weapon < spray_.weaponRecoilMastery.size ()) ? static_cast<size_t> (weapon) : 0u;
  const float organicAim = softSkillCurve (aim_.mastery);

  out.sprayStyle = static_cast<uint8_t> (sprayStyle_);
  // Higher precisionGain & organicAim -> lower aimErrorScale (no hard floor freezing growth!)
  out.aimErrorScale = std::max (0.28f, (1.32f - 0.58f * organicAim) / std::max (0.65f, aim_.precisionGain) * (1.0f - momentum_ * 0.08f));
  out.reactionDeltaMs = (aim_.reactionMs - 190.0f) - momentum_ * 14.0f;
  out.turnRateScale = std::max (0.70f, aim_.turnRateGain * (0.86f + 0.28f * organicAim) * (1.0f + momentum_ * 0.06f));
  out.headshotBias = softBound (aim_.headshotDrive + momentum_ * 0.05f, 0.15f, 0.98f);
  out.weaponRecoilGain = std::max (0.45f, spray_.weaponRecoilMastery[wi] * (0.85f + 0.25f * organicAim));
  out.sprayCommitDist = spray_.sprayCommitDist * (1.0f + momentum_ * 0.08f);
  out.tapDist = spray_.tapDist;
  out.sprayBulletScale = spray_.sprayBulletScale;
  out.burstBulletScale = spray_.burstBulletScale;
  out.pauseScale = spray_.pauseScale;
  out.recoilLimitScale = spray_.recoilLimitScale;
  out.crouchCommitProb = spray_.crouchCommitProb;
  out.crouchCommitDur = spray_.crouchCommitDur;
  out.strafeBeatSec = spray_.strafeBeatSec;
  return out;
}

const char *BotCharacterBrain::archetypeName (PersonaArchetype a) noexcept {
  static constexpr const char *kNames[] = {
    "OneTapVirtuoso", "SprayArtisan", "FerrariEntry", "AwpFlickMaster",
    "SilentLurker", "DisciplinedAnchor", "KreedzProdigy", "ClutchWildcard"
  };
  const auto idx = static_cast<size_t> (a);
  return (idx < 8u) ? kNames[idx] : "ClutchWildcard";
}

const char *BotCharacterBrain::bhopStyleName (BhopStyle s) noexcept {
  switch (s) {
  case BhopStyle::Minimalist:       return "Minimalist";
  case BhopStyle::SmoothWideArc:    return "SmoothWideArc";
  case BhopStyle::RapidMultiStrafe: return "RapidMultiStrafe";
  case BhopStyle::TacticalBurstHop: return "TacticalBurstHop";
  case BhopStyle::AcrobaticChain:   return "AcrobaticChain";
  case BhopStyle::PhoonCurveCarve:  return "PhoonCurveCarve";
  case BhopStyle::ParkourKnifeFlow: return "ParkourKnifeFlow";
  default:                          return "SmoothWideArc";
  }
}

const char *BotCharacterBrain::sprayStyleName (SprayStyle s) noexcept {
  switch (s) {
  case SprayStyle::OneTapHeadhunter:   return "OneTapHeadhunter";
  case SprayStyle::ControlledBurst:    return "ControlledBurst";
  case SprayStyle::CrouchSprayCommit:  return "CrouchSprayCommit";
  case SprayStyle::HybridAdaptive:     return "HybridAdaptive";
  case SprayStyle::AggressivePressure: return "AggressivePressure";
  default:                             return "HybridAdaptive";
  }
}

const char *BotCharacterBrain::peekStyleName (PeekStyle s) noexcept {
  switch (s) {
  case PeekStyle::MicroShoulderBait:  return "MicroShoulderBait";
  case PeekStyle::DoubleJiggleFeint:  return "DoubleJiggleFeint";
  case PeekStyle::WideFerrariSwing:   return "WideFerrariSwing";
  case PeekStyle::CrouchPeekPop:      return "CrouchPeekPop";
  case PeekStyle::MethodicalPieSlice: return "MethodicalPieSlice";
  default:                            return "MicroShoulderBait";
  }
}


bool BotCharacterBrain::saveToFile (const std::string &path) const noexcept {
  if (!initialized_ || path.empty ()) return false;
    std::ofstream out (path, std::ios::out | std::ios::trunc);
    if (!out.is_open ()) return false;
    out << "AIBO_BRAIN_V1\n";
    out << "meta " << dnaHash_ << ' ' << botSlot_ << ' '
        << static_cast<unsigned> (archetype_) << ' '
        << static_cast<unsigned> (bhopStyle_) << ' '
        << static_cast<unsigned> (sprayStyle_) << ' '
        << static_cast<unsigned> (peekStyle_) << ' '
        << momentum_ << ' ' << roundStreak_ << '\n';
    out << "aim " << aim_.mastery << ' ' << aim_.precisionGain << ' ' << aim_.reactionMs << ' '
        << aim_.turnRateGain << ' ' << aim_.headshotDrive << ' ' << aim_.trackingSmooth << ' '
        << aim_.shotsTracked << ' ' << aim_.hitsTracked << ' ' << aim_.headshotsTracked << ' '
        << aim_.duelsWon << ' ' << aim_.duelsLost << '\n';
    out << "spray " << spray_.sprayCommitDist << ' ' << spray_.tapDist << ' '
        << spray_.sprayBulletScale << ' ' << spray_.burstBulletScale << ' '
        << spray_.pauseScale << ' ' << spray_.recoilLimitScale << ' '
        << spray_.crouchCommitProb << ' ' << spray_.crouchCommitDur << ' '
        << spray_.strafeBeatSec << ' ' << spray_.sprayEngagements << ' ' << spray_.sprayKills << '\n';
    out << "recoil";
    for (float r : spray_.weaponRecoilMastery) out << ' ' << r;
    out << '\n';
    out << "bhop " << bhop_.mastery << ' ' << bhop_.eagerness << ' ' << bhop_.strafeCadenceScale << ' '
        << bhop_.yawSweepScale << ' ' << bhop_.preStrafeScale << ' ' << bhop_.leadBiasDeg << ' '
        << bhop_.preferredMaxChain << ' ' << bhop_.knifeOutTendency << ' '
        << bhop_.hopsLearned << ' ' << bhop_.cleanHops << '\n';
    out << "peek " << peek_.mastery << ' ' << peek_.jiggleOutDur << ' ' << peek_.jiggleBackDur << ' '
        << peek_.wideSwingDur << ' ' << peek_.jiggleEagerness << ' ' << peek_.wideSwingEagerness << ' '
        << peek_.doubleJiggleChance << ' ' << peek_.crouchPeekChance << ' '
        << peek_.peeksEvaluated << ' ' << peek_.baitsSucceeded << '\n';
    out << "tactical " << tactical_.utilityCreativity << ' ' << tactical_.flankDrive << ' '
        << tactical_.refragUrgency << ' ' << tactical_.clutchComposure << ' '
        << tactical_.grenadesEvaluated << '\n';
    return out.good ();
}

bool BotCharacterBrain::loadFromFile (const std::string &path) noexcept {
  if (path.empty ()) return false;
    std::ifstream in (path);
    if (!in.is_open ()) return false;
    std::string header;
    if (!std::getline (in, header) || header.rfind ("AIBO_BRAIN_V1", 0) != 0) return false;
    std::string line;
    bool loaded_meta = false;
    while (std::getline (in, line)) {
      std::istringstream iss (line);
      std::string tag;
      if (!(iss >> tag)) continue;
      if (tag == "meta") {
        unsigned arch = 0u, bs = 2u, ss = 4u, ps = 1u;
        if (iss >> dnaHash_ >> botSlot_ >> arch >> bs >> ss >> ps >> momentum_ >> roundStreak_) {
          if (arch < static_cast<unsigned> (PersonaArchetype::Count)) archetype_ = static_cast<PersonaArchetype> (arch);
          if (bs >= 1u && bs <= 7u) bhopStyle_ = static_cast<BhopStyle> (bs);
          if (ss >= 1u && ss <= 5u) sprayStyle_ = static_cast<SprayStyle> (ss);
          if (ps >= 1u && ps <= 5u) peekStyle_ = static_cast<PeekStyle> (ps);
          loaded_meta = true;
        }
      } else if (tag == "aim") {
        iss >> aim_.mastery >> aim_.precisionGain >> aim_.reactionMs
            >> aim_.turnRateGain >> aim_.headshotDrive >> aim_.trackingSmooth
            >> aim_.shotsTracked >> aim_.hitsTracked >> aim_.headshotsTracked
            >> aim_.duelsWon >> aim_.duelsLost;
      } else if (tag == "spray") {
        iss >> spray_.sprayCommitDist >> spray_.tapDist
            >> spray_.sprayBulletScale >> spray_.burstBulletScale
            >> spray_.pauseScale >> spray_.recoilLimitScale
            >> spray_.crouchCommitProb >> spray_.crouchCommitDur
            >> spray_.strafeBeatSec >> spray_.sprayEngagements >> spray_.sprayKills;
      } else if (tag == "recoil") {
        for (size_t i = 0; i < spray_.weaponRecoilMastery.size (); ++i) {
          float v = 0.85f;
          if (iss >> v) spray_.weaponRecoilMastery[i] = v;
        }
      } else if (tag == "bhop") {
        iss >> bhop_.mastery >> bhop_.eagerness >> bhop_.strafeCadenceScale
            >> bhop_.yawSweepScale >> bhop_.preStrafeScale >> bhop_.leadBiasDeg
            >> bhop_.preferredMaxChain >> bhop_.knifeOutTendency
            >> bhop_.hopsLearned >> bhop_.cleanHops;
      } else if (tag == "peek") {
        iss >> peek_.mastery >> peek_.jiggleOutDur >> peek_.jiggleBackDur
            >> peek_.wideSwingDur >> peek_.jiggleEagerness >> peek_.wideSwingEagerness
            >> peek_.doubleJiggleChance >> peek_.crouchPeekChance
            >> peek_.peeksEvaluated >> peek_.baitsSucceeded;
      } else if (tag == "tactical") {
        iss >> tactical_.utilityCreativity >> tactical_.flankDrive
            >> tactical_.refragUrgency >> tactical_.clutchComposure
            >> tactical_.grenadesEvaluated;
      }
    }
    if (loaded_meta) initialized_ = true;
    return loaded_meta;
}

} // namespace rbcc::individuality
