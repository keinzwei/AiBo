#pragma once
// AiBo 6.0.0 — Individual Bot Character Profiles & Self-Developing Skill Brain (v9)
// Eliminates uniform "clone-brain" bot behavior by giving every individual bot:
//   1. Unique Character DNA (Archetype + BHOP Style + Spray/Aim Style + Peek Style + Utility Personality)
//   2. Organic Self-Developing Skill Brain (NO static hard limits — continuous reinforcement learning):
//      - Aim quality evolution (precision, reaction, turn speed, headshot bias, tracking smoothness)
//      - Per-weapon Spray pattern & recoil mastery evolution (pull-down, burst/spray distance, crouch commit)
//      - BHOP motor & rhythm evolution (pre-strafe, strafe cadence, lead refinement, chain mastery)
//      - Jiggle / Wide-Swing / Crouch-Peek evolution (shoulder flash duration, double-jiggle, punish timing)
//      - Tactical & Utility creativity evolution (lineup discovery vs execution, flank/refrag tempo)
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace rbcc::individuality {

enum class PersonaArchetype : uint8_t {
  OneTapVirtuoso = 0,   // Crisp 1-2 shot head-taps, agile micro-strafes, tactical burst hops
  SprayArtisan,         // Deep controlled crouch-sprays & multi-target transfers, smooth wide-arc BHOP
  FerrariEntry,         // Aggressive wide-swing peeks, eager pre-strafe BHOP rollouts, fast flicks
  AwpFlickMaster,       // High-speed sniper flicks, tight shoulder jiggle-baiting, conservative BHOP
  SilentLurker,         // Double-jiggle info peeks, silent-walk timing, creative utility, rare BHOP
  DisciplinedAnchor,    // Controlled 3-5 bullet bursts, methodical pie-slicing, anchor utility discipline
  KreedzProdigy,        // Rapid multi-strafe KZ BHOP chains, eager LJ/CJ & low-obstacle hops, evasive movement
  ClutchWildcard,       // Adaptive tap/burst/spray hybrid, fake-jiggle into wide-swing punish, ice-cold clutch
  Count
};

enum class BhopStyle : uint8_t {
  Minimalist = 1,       // Mostly runs/walks cleanly; only BHOPs during urgent rotates or bomb escape
  SmoothWideArc = 2,    // Long, calm sweeping 2-strafe arcs with high coast stability
  RapidMultiStrafe = 3, // Fast 3-4 strafe snappy KZ-style wrist switches per jump
  TacticalBurstHop = 4, // Short 2-3 hop bursts across lanes/chokes, then immediately guns-up
  AcrobaticChain = 5,   // Long continuous chains, eager low-obstacle hops & knife-out rollouts
  PhoonCurveCarve = 6,  // v9.1 (nohat1337/Phoon): Wide rhythmic arcs, tight corner-wrap curve carving & choke entry hops
  ParkourKnifeFlow = 7  // v9.1 (failure/Phoon): Knife-out speed-build -> instant gun switch, head-level crosshair lock & parapet hops
};

enum class SprayStyle : uint8_t {
  OneTapHeadhunter = 1, // Prefers 1-2 bullet head-taps even at mid-range, minimal crouch-spray
  ControlledBurst = 2,  // Disciplined 3-5 round bursts + crisp inter-burst lateral evade-strafes
  CrouchSprayCommit = 3,// Commits early to deep controlled crouch-spray & spray transfers
  HybridAdaptive = 4,   // Taps far, bursts mid, sprays close, dynamically shifts with momentum
  AggressivePressure = 5// High-tempo close/mid strafe-spraying & relentless duel pressure
};

enum class PeekStyle : uint8_t {
  MicroShoulderBait = 1,// Ultra-short shoulder flash to bait AWP/rifle shots
  DoubleJiggleFeint = 2,// Two rapid shoulder flashes before swinging or falling back
  WideFerrariSwing = 3, // Wide lateral swing past enemy crosshair with late counter-strafe brake
  CrouchPeekPop = 4,    // Brief crouch-duck pop around corners to dodge head-level crosshairs
  MethodicalPieSlice = 5// Deliberate angle-by-angle clearing with low jiggle spam
};

struct AimEvolutionState {
  float mastery { 0.50f };           // Organic unbounded growth score [0.10 .. +inf) -> soft-mapped
  float precisionGain { 1.0f };      // Multiplier lowering aimError as bot improves
  float reactionMs { 200.0f };       // Self-developed reaction time (adapts organically)
  float turnRateGain { 1.0f };       // Personal wrist flick speed multiplier
  float headshotDrive { 0.55f };     // Personal head-aim preference [0.20 .. 0.98]
  float trackingSmooth { 0.78f };    // Moving-target tracking smoothness
  uint32_t shotsTracked { 0u };
  uint32_t hitsTracked { 0u };
  uint32_t headshotsTracked { 0u };
  uint32_t duelsWon { 0u };
  uint32_t duelsLost { 0u };
};

struct SprayEvolutionState {
  std::array<float, 32> weaponRecoilMastery {}; // Per-weapon learned recoil compensation [0.45 .. 1.35+]
  float sprayCommitDist { 520.0f };             // Learned personal distance threshold to commit spray
  float tapDist { 920.0f };                     // Learned personal distance threshold to switch to tap
  float sprayBulletScale { 1.0f };              // Personal spray length multiplier
  float burstBulletScale { 1.0f };              // Personal burst length multiplier
  float pauseScale { 1.0f };                    // Personal inter-burst reset pause multiplier
  float recoilLimitScale { 1.0f };              // Personal recoil tolerance before resetting
  float crouchCommitProb { 0.45f };             // Personal probability to crouch during rifle spray
  float crouchCommitDur { 0.42f };              // Personal crouch-spray hold duration (sec)
  float strafeBeatSec { 0.28f };                // Personal inter-burst evade-strafe rhythm (sec)
  uint32_t sprayEngagements { 0u };
  uint32_t sprayKills { 0u };
};

struct BhopEvolutionState {
  float mastery { 0.50f };           // Organic BHOP skill developed through actual hops
  float eagerness { 0.65f };         // How often this bot initiates BHOP
  float strafeCadenceScale { 1.0f }; // <1.0 = faster switches (KZ), >1.0 = wider smooth arcs
  float yawSweepScale { 1.0f };      // Personal air-strafe wrist turn speed multiplier
  float preStrafeScale { 1.0f };     // Personal pre-strafe takeoff duration multiplier
  float leadBiasDeg { 0.0f };        // Self-learned air-strafe lead angle refinement (deg)
  int preferredMaxChain { 6 };       // Personal preferred hop chain length before resetting
  float knifeOutTendency { 0.60f };  // Tendency to pull knife during urgent BHOP rotates
  uint32_t hopsLearned { 0u };
  uint32_t cleanHops { 0u };
};

struct PeekEvolutionState {
  float mastery { 0.50f };           // Organic corner-peek intelligence
  float jiggleOutDur { 0.105f };     // Learned shoulder exposure duration (sec)
  float jiggleBackDur { 0.130f };    // Learned snap-back cover duration (sec)
  float wideSwingDur { 0.30f };      // Learned wide-swing commit duration (sec)
  float jiggleEagerness { 0.55f };   // Propensity to jiggle-peek suspected corners
  float wideSwingEagerness { 0.50f };// Propensity to Ferrari wide-swing
  float doubleJiggleChance { 0.25f };// Probability of 2-beat double-jiggle feint
  float crouchPeekChance { 0.20f };  // Probability of brief crouch-peek pop
  uint32_t peeksEvaluated { 0u };
  uint32_t baitsSucceeded { 0u };
};

struct TacticalUtilityState {
  float utilityCreativity { 0.50f }; // Propensity to discover/test new grenade angles vs proven ones
  float flankDrive { 0.45f };        // Tendency to take wide flanks / lurk timing
  float refragUrgency { 0.65f };     // Willingness to immediately swing for teammate trade
  float clutchComposure { 0.60f };   // Stress resistance in 1vX clutches
  uint32_t grenadesEvaluated { 0u };
};

// Exported lightweight profiles for subsystems
struct BhopPersonalProfile {
  uint8_t bhopStyle { 0u };
  float learnedSkill { 0.50f };
  float eagerness { 0.65f };
  float strafeCadenceScale { 1.0f };
  float yawSweepScale { 1.0f };
  float preStrafeScale { 1.0f };
  float leadBiasDeg { 0.0f };
  int preferredMaxChain { 6 };
  float knifeOutTendency { 0.60f };
};

struct PeekPersonalProfile {
  uint8_t peekStyle { 0u };
  float learnedSkill { 0.50f };
  float jiggleOutDur { 0.105f };
  float jiggleBackDur { 0.130f };
  float wideSwingDur { 0.30f };
  float jiggleEagerness { 0.55f };
  float wideSwingEagerness { 0.50f };
  float doubleJiggleChance { 0.25f };
  float crouchPeekChance { 0.20f };
};

struct AimSprayPersonalProfile {
  uint8_t sprayStyle { 0u };
  float aimErrorScale { 1.0f };
  float reactionDeltaMs { 0.0f };
  float turnRateScale { 1.0f };
  float headshotBias { 0.55f };
  float weaponRecoilGain { 0.90f };
  float sprayCommitDist { 520.0f };
  float tapDist { 920.0f };
  float sprayBulletScale { 1.0f };
  float burstBulletScale { 1.0f };
  float pauseScale { 1.0f };
  float recoilLimitScale { 1.0f };
  float crouchCommitProb { 0.45f };
  float crouchCommitDur { 0.42f };
  float strafeBeatSec { 0.28f };
};

// Per-individual Bot Character & Self-Developing Skill Brain
class BotCharacterBrain {
public:
  BotCharacterBrain () = default;

  // Deterministically forge a unique individual character from bot identity (never twin clones!)
  // personalityHint: 0=Normal, 1=Rusher, 2=Careful (or any engine personality int)
  void initIndividual (int botSlot, std::string_view botName, int personalityHint = 0, uint32_t extraEntropy = 0u) noexcept;

  // Preserves all learned skills across rounds; only resets intra-round momentum counters.
  void onRoundStart () noexcept;

  // v9.3 Persistent disk save/load so self-developed skills survive server restarts
  bool saveToFile (const std::string &path) const noexcept;
  bool loadFromFile (const std::string &path) noexcept;

  // Organic reinforcement learning callbacks (NO static hard caps!)
  void onAimFeedback (bool hit, bool headshot, float enemyDist, float reactionSec) noexcept;
  void onSprayFeedback (uint8_t weapon, float enemyDist, int shotsFired, bool gotKill, bool wasCrouched) noexcept;
  void onDuelResult (bool won, float enemyDist, int remainingHp) noexcept;
  void onBhopFeedback (float speedGain, float strafeSync, bool cleanHop, int chainLen, bool hitObstacle) noexcept;
  void onPeekFeedback (bool baitedShot, bool spottedEnemy, bool tookDamage, bool gotKill, bool enemyHadAwp) noexcept;
  void onUtilityFeedback (bool effectiveThrow, bool roundWon) noexcept;

  // Export current self-developed individual profiles for each motor/combat subsystem
  BhopPersonalProfile buildBhopProfile () const noexcept;
  PeekPersonalProfile buildPeekProfile () const noexcept;
  AimSprayPersonalProfile buildAimSprayProfile (uint8_t weapon) const noexcept;

  // Accessors
  bool isInitialized () const noexcept { return initialized_; }
  uint32_t dnaHash () const noexcept { return dnaHash_; }
  PersonaArchetype archetype () const noexcept { return archetype_; }
  BhopStyle bhopStyle () const noexcept { return bhopStyle_; }
  SprayStyle sprayStyle () const noexcept { return sprayStyle_; }
  PeekStyle peekStyle () const noexcept { return peekStyle_; }
  float momentum () const noexcept { return momentum_; }
  const AimEvolutionState &aimState () const noexcept { return aim_; }
  const SprayEvolutionState &sprayState () const noexcept { return spray_; }
  const BhopEvolutionState &bhopState () const noexcept { return bhop_; }
  const PeekEvolutionState &peekState () const noexcept { return peek_; }
  const TacticalUtilityState &tacticalState () const noexcept { return tactical_; }

  static const char *archetypeName (PersonaArchetype a) noexcept;
  static const char *bhopStyleName (BhopStyle s) noexcept;
  static const char *sprayStyleName (SprayStyle s) noexcept;
  static const char *peekStyleName (PeekStyle s) noexcept;

private:
  // Soft unbounded-to-(0,1) organic skill curve: never hits a hard wall, keeps improving smoothly!
  static float softSkillCurve (float mastery) noexcept;
  float nextUnitRand (uint32_t &state) noexcept;

  bool initialized_ { false };
  uint32_t dnaHash_ { 0u };
  int botSlot_ { 0 };

  PersonaArchetype archetype_ { PersonaArchetype::ClutchWildcard };
  BhopStyle bhopStyle_ { BhopStyle::SmoothWideArc };
  SprayStyle sprayStyle_ { SprayStyle::HybridAdaptive };
  PeekStyle peekStyle_ { PeekStyle::MicroShoulderBait };

  // Dynamic intra-match confidence/momentum [-1.0 cold .. +1.0 on-fire]
  float momentum_ { 0.0f };
  int roundStreak_ { 0 };

  AimEvolutionState aim_ {};
  SprayEvolutionState spray_ {};
  BhopEvolutionState bhop_ {};
  PeekEvolutionState peek_ {};
  TacticalUtilityState tactical_ {};

};

} // namespace rbcc::individuality
