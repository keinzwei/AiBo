#pragma once
// AiBo 5.1 — UNSHACKLED FULL AUTONOMOUS AI Core Engine (Portable C++20, Zero External Dependencies)
// Implements all 6 autonomous pillars + 5.1 Unshackled Primary Authority:
//   1. Autonomous Decision & Goal Generation (Primary Authority over Legacy FSM/Arena)
//   2. Advanced World Model & Predictive Planning (Belief Extrapolation + Multi-Step Rollouts)
//   3. Open-Ended Skill Discovery (MAP-Elites + Full-Authority Motor Execution & Off-Graph Steering)
//   4. Reinforcement Learning & Meta-Learning (Actor-Critic + PER + MAML Fast Adaptation)
//   5. Long-Term Memory & Adaptive Intelligence (Episodic, Opponent Fingerprints, Map Transfer)
//   6. Autonomous Self-Evaluation (Causal Failure Attribution, Regret & Closed-Loop Correction)
//   7. Unshackled Tactical Objective Decisions (Fake Plant, Fake Defuse, Save Weapon, Delay Ambush)
//   8. Unshackled Economy & Loadout Planning (FullBuy, ForceBuy, EcoSave, SniperInvest)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_core.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace rbcc::aibo5 {

inline constexpr uint32_t kFormatMagic = 0x354F4241u; // "ABO5"
inline constexpr uint32_t kFormatVersion = 604u;      // AiBo 6.0.4 Autonomous Self-Tuning Policy Layer + Lifelong Mastery

inline constexpr size_t kStateDim = 20;
inline constexpr size_t kGoalDim = 8;
inline constexpr size_t kActionDim = 8;
inline constexpr size_t kWorldHiddenDim = 16;
inline constexpr size_t kEpisodeSigDim = 12;
inline constexpr size_t kMaxPrimitivesPerSkill = 4;
inline constexpr size_t kMapElitesBins = 4;
inline constexpr size_t kMapElitesCells = kMapElitesBins * kMapElitesBins * kMapElitesBins; // 64
inline constexpr size_t kReplayCapacity = 256;
inline constexpr size_t kMaxEpisodes = 512;
inline constexpr size_t kMaxMapSectors = 128;
inline constexpr size_t kMaxLearnedNodesPerMap = 1024;
inline constexpr size_t kMaxOpponents = 64;
inline constexpr size_t kMaxBots = 33;

using StateVec = std::array<float, kStateDim>;
using GoalVec = std::array<float, kGoalDim>;

// ============================================================================
// AiBo 5.1 Unshackled Tactical Objective & Economy Decisions
// ============================================================================

enum class ObjectiveAction : uint8_t {
  Standard = 0,
  CommitPlant,
  FakePlant,
  CommitDefuse,
  FakeDefuse,
  SaveWeapon,
  DelayAmbush
};

const char *objectiveActionName (ObjectiveAction action);

enum class EconomyAction : uint8_t {
  FullBuy = 0,
  ForceBuy,
  HalfBuy,
  EcoSave,
  SniperInvest
};

const char *economyActionName (EconomyAction action);

struct EconomyPlan {
  EconomyAction action { EconomyAction::FullBuy };
  float sniperDesire { 0.0f };    // [0, 1]
  float utilityBudgetRatio { 0.25f };
  bool allowForceBuy { false };
  bool saveForNextRound { false };
};


// ============================================================================
// AiBo 5.2 Autonomous Identity, Expressive Chat & CS 1.6 Affordance Space
// ============================================================================

inline constexpr size_t kAffordanceCount = 7;
inline constexpr size_t kAffordanceFeatDim = 10;

enum class CS16Affordance : uint8_t {
  None = 0,
  Spraypaint,        // impulse 201 (paint spray on ground/wall)
  FlashlightToggle,  // impulse 100
  QuickSwitch,       // weapon/knife quick-switch rhythm
  CrouchCelebrate,   // brief expressive crouch-tap when safe
  RadioCallout,      // tactical CS 1.6 radio
  DropWeaponForAlly  // autonomous drop for broke teammate
};

const char *affordanceName (CS16Affordance a);

enum class ChatMood : uint8_t {
  Neutral = 0,
  Hyped,       // Double/Triple/Quad/Ace/Clutch
  Focused,     // Tactical callout / team info
  Respect,     // Nice shot / GG
  Taunt,       // Playful banter after outplay/revenge
  Frustrated   // Close loss / unlucky
};

struct BotIdentity {
  std::string chosenName {};
  float aggressionTrait { 0.5f };
  float expressiveTrait { 0.5f };
  float tacticalTrait { 0.5f };
  uint32_t roundKills { 0 };
  uint32_t lifetimeKills { 0 };
  uint32_t doubleKills { 0 };
  uint32_t tripleKills { 0 };
  uint32_t aces { 0 };
};

class AutonomousIdentityEngine final {
  std::vector<std::string> observedHumanFragments_ {};
  std::vector<std::string> activeNames_ {};
  uint32_t namesGenerated_ { 0 };

public:
  void reset ();
  void observeHumanName (const std::string &name);
  BotIdentity synthesizeIdentity (uint32_t &rng, const std::vector<std::string> &disallowNames = {});
  uint32_t namesGenerated () const { return namesGenerated_; }
  size_t learnedFragments () const { return observedHumanFragments_.size (); }
  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

class CS16AffordancePolicy final {
  // Contextual linear-softmax RL policy over all CS 1.6 affordances (no hardcoded triggers!)
  std::array<std::array<float, kAffordanceFeatDim>, kAffordanceCount> weights_ {};
  std::array<float, kAffordanceCount> bias_ {};
  std::array<uint32_t, kAffordanceCount> actionCounts_ {};
  uint32_t updates_ { 0 };
  uint32_t sprayCount_ { 0 };
  float emaIntrinsicReward_ { 0.0f };

public:
  CS16AffordancePolicy ();
  void reset (uint32_t seed = 0x52AF0001u);

  static std::array<float, kAffordanceFeatDim> extractFeatures (
    uint32_t roundKills,
    bool enemyVisible,
    float nearestThreatDist,
    bool roundWon,
    float health,
    float money,
    bool allyBroke,
    float arousal,
    float dominance,
    float expressiveTrait);

  CS16Affordance selectAffordance (
    const std::array<float, kAffordanceFeatDim> &feat,
    float explorationTemp,
    uint32_t &rng) const;

  void reinforce (
    const std::array<float, kAffordanceFeatDim> &feat,
    CS16Affordance action,
    float reward,
    float lr = 0.045f);

  void noteExecuted (CS16Affordance action);
  uint32_t updates () const { return updates_; }
  uint32_t sprayCount () const { return sprayCount_; }
  uint32_t countOf (CS16Affordance a) const { return actionCounts_[static_cast<size_t> (a)]; }
  float avgIntrinsicReward () const { return emaIntrinsicReward_; }

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};


// ============================================================================
// AiBo 5.2.1 Autonomous Weapon Selection Policy (Contextual RL)
// ============================================================================

inline constexpr size_t kWeaponChoiceCount = 4;
inline constexpr size_t kWeaponFeatDim = 8;

enum class AutonomousWeaponChoice : uint8_t {
  KeepCurrent = 0,
  Primary,
  Secondary,
  Knife
};

const char *weaponChoiceName (AutonomousWeaponChoice c);

class AutonomousWeaponPolicy final {
  std::array<std::array<float, kWeaponFeatDim>, kWeaponChoiceCount> weights_ {};
  std::array<float, kWeaponChoiceCount> bias_ {};
  uint32_t updates_ { 0 };
  float emaReward_ { 0.0f };

public:
  AutonomousWeaponPolicy ();
  void reset (uint32_t seed = 0x5210AA01u);

  static std::array<float, kWeaponFeatDim> extractFeatures (
    bool enemyVisible,
    float enemyDistance,
    float ammoRatio,
    bool hasPrimary,
    bool hasSecondary,
    bool isSniper,
    float health,
    bool heardEnemy);

  AutonomousWeaponChoice selectWeapon (
    const std::array<float, kWeaponFeatDim> &feat,
    float explorationTemp,
    uint32_t &rng) const;

  void reinforce (
    const std::array<float, kWeaponFeatDim> &feat,
    AutonomousWeaponChoice choice,
    float reward,
    float lr = 0.05f);

  uint32_t updates () const { return updates_; }
  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

class AutonomousChatEngine final {
  std::map<std::string, std::vector<std::string>> bigramNext_ {};
  std::vector<std::string> humanLearnedLines_ {};
  std::array<std::string, 12> recentSent_ {};
  size_t recentCursor_ { 0 };
  uint32_t messagesGenerated_ { 0 };
  uint32_t humanSamplesLearned_ { 0 };

  void seedVocabulary ();
  bool isRecentDuplicate (const std::string &msg) const;

public:
  AutonomousChatEngine ();
  void reset ();

  // Online learning from live human players in chat
  void observeHumanChat (const std::string &text);

  // Autonomously decides whether to speak and composes an emergent message
  bool maybeCompose (
    ChatMood mood,
    uint32_t roundKills,
    bool isAce,
    bool roundWon,
    float expressiveTrait,
    uint32_t &rng,
    std::string &outMessage,
    bool &outTeamOnly);

  uint32_t messagesGenerated () const { return messagesGenerated_; }
  uint32_t humanSamplesLearned () const { return humanSamplesLearned_; }
  size_t vocabSize () const { return bigramNext_.size (); }
  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// AiBo 5.5 Lifelong Human Skill Mastery Progression
// ============================================================================

struct LifelongMasteryProfile {
  uint32_t roundsPlayed { 0 };
  uint32_t duelsFought { 0 };
  uint32_t duelsWon { 0 };
  uint32_t headshots { 0 };
  float totalDamageDealt { 0.0f };
  float combatXp { 0.0f };

  // Human-like continuous skill acquisition [0.35 .. 0.98]:
  // Bots start like intermediate human learners (~44%) and steadily master
  // mechanics, spray control, reaction speed, movement, and map tactics over time.
  float aimMastery { 0.45f };
  float recoilMastery { 0.44f };
  float reactionMastery { 0.45f };
  float movementMastery { 0.43f };
  float tacticalMastery { 0.42f };

  void reset ();
  float overallMastery () const;
  void recordShot (bool hit, bool headshot, float distance, bool rifleSpray);
  void recordDamage (float dealt, float taken, float distance);
  void recordDuelOutcome (bool won, bool headshot, bool outnumbered, float distance);
  void recordObjectivePlay (bool success, bool tacticalFakeOrClutch);
  void recordRoundComplete (bool teamWon, bool survived);

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// Common World Observation & Autonomous Plan Outputs
// ============================================================================

struct WorldObservation {
  float now { 0.0f };
  float dt { 0.016f };
  uint8_t team { 0 };           // 0 = T, 1 = CT
  uint8_t roundPhase { 0 };     // 0 = early, 1 = mid, 2 = late, 3 = post-plant
  uint8_t aliveAllies { 5 };
  uint8_t aliveEnemies { 5 };
  float health { 100.0f };
  float armor { 0.0f };
  float money { 800.0f };
  float teamAvgMoney { 2400.0f };
  float ammoRatio { 1.0f };
  bool hasPrimary { false };
  bool hasSecondary { true };
  bool isSniper { false };
  bool hasUtility { false };
  bool hasBomb { false };
  bool bombPlanted { false };
  float bombElapsed { 0.0f };
  bool inBombZone { false };
  bool roundWon { false };
  bool allyNeedsWeapon { false };
  bool enemyVisible { false };
  bool heardEnemy { false };
  float enemyDistance { 2048.0f };
  float enemyYawDelta { 0.0f };
  float timeSinceContact { 10.0f };
  float roundElapsed { 0.0f };
  uint32_t opponentToken { 0 };
  Vec selfPos {};
  Vec selfVel {};
  Vec enemyPos {};
  Vec enemyVel {};
  Vec objectivePos {};
  bool hasValidObjective { false };
  bool isDarkArea { false };
  bool flashlightOn { false };
  bool isPistolRound { false };
  uint8_t teamSniperCount { 0 };
  int32_t currentNodeIndex { -1 };
};

struct MotorModulation {
  float forwardBias { 0.0f };   // [-1, 1]
  float strafeBias { 0.0f };    // [-1, 1]
  float crouchProb { 0.0f };    // [0, 1]
  float doubleDuckProb { 0.0f }; // [0, 1] AiBo 5.2.1 autonomous double-duck
  float crouchJumpProb { 0.0f }; // [0, 1] AiBo 5.2.1 autonomous crouch-jump
  float jumpProb { 0.0f };      // [0, 1]
  float walkProb { 0.0f };      // [0, 1]
  float preaimYawOffset { 0.0f };
  float burstDiscipline { 0.5f };
  float aggressionScale { 1.0f };
  float authorityWeight { 1.0f }; // 5.1 full motor authority weight [0.35..1.0]
  bool requestUtility { false };
  bool requestCounterStrafe { false };
  bool allowOffGraphSteer { false };
  bool overrideLegacyFsm { false };
};

// ============================================================================
// Pillar 1: Autonomous Decision & Goal Generation
// ============================================================================

struct AutonomousGoal {
  uint32_t id { 0 };
  GoalVec intent {};            // [aggression, mapControl, stealthFlank, tempoShift, utilitySetup, tradeSupport, anchorHold, econPreserve]
  Vec targetAnchor {};
  uint32_t targetSector { 0 };
  float urgency { 0.5f };
  float expectedValue { 0.0f };
  float noveltyScore { 0.0f };
  float horizonSec { 8.0f };
  uint8_t phaseCount { 1 };
  std::string emergentLabel {};
};

struct SynthesizedStrategy {
  uint32_t strategyId { 1 };
  std::array<GoalVec, 3> phases {};
  std::array<float, 3> phaseSwitchTime { 18.0f, 45.0f, 80.0f };
  uint8_t activePhase { 0 };
  uint32_t roundsUsed { 0 };
  float emaWinRate { 0.5f };
  float fitness { 0.5f };
};

class AutonomousGoalGenerator final {
  std::vector<SynthesizedStrategy> strategies_ {};
  uint32_t nextGoalId_ { 1 };
  uint32_t nextStrategyId_ { 1 };
  uint32_t activeStrategyIdx_ { 0 };
  std::array<uint32_t, 2> activeTeamStrategyIdx_ { 0u, 1u };
  uint32_t goalsGenerated_ { 0 };

public:
  AutonomousGoalGenerator ();
  void reset ();

  std::vector<AutonomousGoal> generateCandidates (
    const WorldObservation &obs,
    const StateVec &state,
    const GoalVec &memoryCounterBias,
    float curiosityWeight,
    uint32_t &rng) const;

  const SynthesizedStrategy &selectOrSynthesizeStrategy (
    uint32_t roundNumber,
    float teamWinRate,
    float opponentPredictability,
    uint32_t &rng);

  const SynthesizedStrategy &selectOrSynthesizeTeamStrategy (
    uint8_t team,
    uint32_t roundNumber,
    float teamWinRate,
    float opponentPredictability,
    uint32_t &rng);

  void recordStrategyOutcome (float reward);
  void recordTeamStrategyOutcome (uint8_t team, float reward);
  void advancePhase (float roundElapsed);
  void advanceTeamPhase (uint8_t team, float roundElapsed);
  uint32_t goalsGenerated () const { return goalsGenerated_; }
  void noteGoalChosen () { ++goalsGenerated_; }
  size_t strategyCount () const { return strategies_.size (); }
  const SynthesizedStrategy &activeStrategy () const;
  const SynthesizedStrategy &activeTeamStrategy (uint8_t team) const;
  std::vector<SynthesizedStrategy> &strategies () { return strategies_; }
  const std::vector<SynthesizedStrategy> &strategies () const { return strategies_; }

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// Pillar 2: Advanced World Model & Predictive Planning
// ============================================================================

struct EnemyBelief {
  uint32_t token { 0 };
  Vec lastPos {};
  Vec lastVel {};
  float lastSeenTime { -99.0f };
  float confidence { 0.0f };
  float uncertaintyRadius { 512.0f };

  Vec predictPos (float now) const;
};

struct TransitionPrediction {
  StateVec nextState {};
  float predictedReward { 0.0f };
  float predictedRisk { 0.5f };
  float uncertainty { 0.25f };
};

struct RolloutPlan {
  uint32_t chosenGoalIndex { 0 };
  uint32_t chosenActionIndex { 0 };
  float expectedReturn { 0.0f };
  float riskAdjustedValue { 0.0f };
  float epistemicBonus { 0.0f };
  float predictedRisk { 0.5f };
  uint32_t simulatedSteps { 0 };
};

class PredictiveWorldModel final {
  static constexpr size_t kInputDim = kStateDim + kActionDim;
  std::array<std::array<float, kInputDim>, kWorldHiddenDim> w1_ {};
  std::array<float, kWorldHiddenDim> b1_ {};
  std::array<std::array<float, kWorldHiddenDim>, kStateDim> wState_ {};
  std::array<float, kStateDim> bState_ {};
  std::array<float, kWorldHiddenDim> wReward_ {};
  float bReward_ { 0.0f };
  std::array<float, kWorldHiddenDim> wRisk_ {};
  float bRisk_ { 0.0f };

  std::array<float, kWorldHiddenDim> wRewardAlt_ {};
  float bRewardAlt_ { 0.0f };

  std::map<uint32_t, EnemyBelief> beliefs_ {};
  uint32_t trainSteps_ { 0 };
  uint32_t rollouts_ { 0 };
  float emaPredictionError_ { 0.35f };
  float emaRewardMse_ { 0.25f };

public:
  PredictiveWorldModel ();
  void reset (uint32_t seed = 0x50A1B001u);

  void updateBelief (const WorldObservation &obs);
  void decayBeliefs (float now);
  bool getEnemyBelief (uint32_t token, EnemyBelief &out) const;
  float nearestThreatDistance (const Vec &pos, float now) const;
  size_t activeBeliefCount () const { return beliefs_.size (); }

  TransitionPrediction predict (const StateVec &state, uint32_t actionIdx) const;
  float train (const StateVec &state, uint32_t actionIdx, const StateVec &nextState, float actualReward, float actualRisk, float lr = 0.018f);

  RolloutPlan plan (
    const StateVec &rootState,
    const std::vector<AutonomousGoal> &candidates,
    const std::array<float, kActionDim> &policyPriors,
    float riskAversion,
    float curiosityWeight,
    uint32_t horizon = 4);

  uint32_t trainSteps () const { return trainSteps_; }
  uint32_t rollouts () const { return rollouts_; }
  float avgPredictionError () const { return emaPredictionError_; }
  float avgRewardMse () const { return emaRewardMse_; }

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// Pillar 3: Open-Ended Skill Discovery (MAP-Elites + Compositional Synthesis)
// ============================================================================

struct MicroPrimitive {
  float strafeArc { 0.0f };         // [-1, 1] lateral movement arc
  float forwardDrive { 0.0f };      // [-1, 1] forward/backward pressure
  float crouchCadence { 0.0f };     // [0, 1] crouch-peek rhythm
  float walkStealth { 0.0f };       // [0, 1] silent shift-walk ratio
  float preaimLead { 0.0f };        // [-15, 15] degrees lead offset
  float burstRatio { 0.5f };        // [0, 1] tap/burst vs spray discipline
  float durationSec { 0.45f };      // [0.15, 1.5] phase duration
  bool counterStrafe { false };
  bool utilityCue { false };
};

struct DiscoveredSkill {
  uint32_t id { 0 };
  uint32_t generation { 1 };
  uint32_t parentA { 0 };
  uint32_t parentB { 0 };
  uint8_t stepCount { 2 };
  std::array<MicroPrimitive, kMaxPrimitivesPerSkill> steps {};
  GoalVec conditionCentroid {};
  std::array<float, 3> descriptor {};
  uint32_t uses { 0 };
  uint32_t successes { 0 };
  float avgReward { 0.0f };
  float fitness { 0.5f };
  bool promoted { false };
  bool occupied { false };
};

class OpenEndedSkillEngine final {
  std::array<DiscoveredSkill, kMapElitesCells> archive_ {};
  uint32_t nextSkillId_ { 1 };
  uint32_t totalDiscoveries_ { 0 };
  uint32_t totalMutations_ { 0 };
  uint32_t totalCrossovers_ { 0 };
  uint32_t totalPruned_ { 0 };

  size_t descriptorToCell (const std::array<float, 3> &desc) const;
  std::array<float, 3> computeDescriptor (const DiscoveredSkill &skill) const;

public:
  OpenEndedSkillEngine ();
  void reset (uint32_t seed = 0x50A1B002u);

  uint32_t synthesizeSkill (const GoalVec &contextGoal, uint32_t &rng);
  const DiscoveredSkill &selectSkill (const GoalVec &goalIntent, float explorationTemp, uint32_t &rng) const;
  MotorModulation evaluateSkill (const DiscoveredSkill &skill, float elapsedInSkill, bool unshackled = true) const;
  void recordOutcome (uint32_t skillId, float reward, bool success, uint32_t &rng);
  uint32_t mutateSkillById (uint32_t skillId, uint32_t &rng);

  size_t occupiedCells () const;
  size_t promotedCount () const;
  uint32_t totalDiscoveries () const { return totalDiscoveries_; }
  uint32_t totalMutations () const { return totalMutations_; }
  uint32_t totalCrossovers () const { return totalCrossovers_; }
  const DiscoveredSkill *findById (uint32_t id) const;

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// Pillar 4: Reinforcement Learning & Meta-Learning (Actor-Critic + PER + MAML)
// ============================================================================

struct ReplayTransition {
  StateVec state {};
  StateVec nextState {};
  uint32_t action { 0 };
  float reward { 0.0f };
  float priority { 1.0f };
  bool terminal { false };
  bool valid { false };
};

struct MetaHyperparams {
  float learningRate { 0.032f };
  float discountGamma { 0.94f };
  float traceLambda { 0.72f };
  float explorationTemp { 0.35f };
  float curiosityWeight { 0.22f };
  float riskAversion { 0.30f };
};

struct ActorCriticTraces {
  std::array<std::array<float, kStateDim>, kActionDim> actor {};
  std::array<float, kStateDim> critic {};

  void clear () {
    for (auto &row : actor) row.fill (0.0f);
    critic.fill (0.0f);
  }
};

class ActorCriticMetaLearner final {
  std::array<std::array<float, kStateDim>, kActionDim> metaActorW_ {};
  std::array<float, kActionDim> metaActorB_ {};
  std::array<float, kStateDim> metaCriticW_ {};
  float metaCriticB_ { 0.0f };

  std::array<std::array<float, kStateDim>, kActionDim> fastActorW_ {};
  std::array<float, kActionDim> fastActorB_ {};
  std::array<float, kStateDim> fastCriticW_ {};
  float fastCriticB_ { 0.0f };

  std::array<std::array<float, kStateDim>, kActionDim> actorTrace_ {};
  std::array<float, kStateDim> criticTrace_ {};

  std::array<ReplayTransition, kReplayCapacity> replay_ {};
  size_t replayCursor_ { 0 };
  size_t replayCount_ { 0 };

  MetaHyperparams hyper_ {};
  float emaReturn_ { 0.0f };
  float prevEmaReturn_ { 0.0f };
  uint32_t rlUpdates_ { 0 };
  uint32_t metaUpdates_ { 0 };

public:
  ActorCriticMetaLearner ();
  void reset (uint32_t seed = 0x50A1B003u);
  void clearTraces ();

  std::array<float, kActionDim> policyProbs (const StateVec &state) const;
  float estimateValue (const StateVec &state) const;
  float learnOnline (
    const StateVec &state,
    uint32_t action,
    float reward,
    const StateVec &nextState,
    bool terminal,
    ActorCriticTraces *extTraces = nullptr);
  void consolidateAndMetaAdapt (uint32_t &rng, size_t batchSize = 16);
  void fastAdaptToNewMap ();

  MetaHyperparams &hyperparams () { return hyper_; }
  const MetaHyperparams &hyperparams () const { return hyper_; }
  uint32_t rlUpdates () const { return rlUpdates_; }
  uint32_t metaUpdates () const { return metaUpdates_; }
  size_t replaySize () const { return replayCount_; }
  float emaReturn () const { return emaReturn_; }

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// Pillar 5: Long-Term Memory & Adaptive Intelligence
// ============================================================================

struct EpisodeRecord {
  uint32_t mapHash { 0 };
  uint8_t roundPhase { 0 };
  std::array<float, kEpisodeSigDim> signature {};
  GoalVec goalIntent {};
  uint32_t skillId { 0 };
  uint32_t opponentToken { 0 };
  float reward { 0.0f };
  float surprise { 0.0f };
  uint32_t timestamp { 0 };
  bool valid { false };
};

struct OpponentFingerprint {
  uint32_t token { 0 };
  float aggression { 0.5f };
  float peekTendency { 0.5f };
  float flankTendency { 0.25f };
  float aimLethality { 0.5f };
  float predictability { 0.5f };
  uint32_t encounters { 0 };
  uint32_t winsAgainst { 0 };
  uint32_t lossesAgainst { 0 };
  std::array<uint32_t, 4> recentSectors {};
  uint8_t sectorCursor { 0 };

  GoalVec computeCounterBias () const;
};

struct MapSectorKnowledge {
  uint32_t sectorHash { 0 };
  Vec center {};
  float danger { 0.3f };
  float controlValue { 0.5f };
  float ambushSuccess { 0.5f };
  uint32_t visits { 0 };
};

struct NodeTacticalKnowledge {
  int32_t nodeIndex { -1 };
  Vec origin {};
  // Team [0=T, 1=CT] x Phase [0=early, 1=mid, 2=late, 3=post-plant] learned Q-values
  std::array<std::array<float, 4>, 2> qValue {};
  std::array<float, 2> danger { 0.25f, 0.25f };
  std::array<uint32_t, 2> visits { 0u, 0u };
  // Learned 3D unit sightline vector toward actual enemy peek directions from this node
  std::array<Vec, 2> watchDir {};
  std::array<float, 2> watchConfidence { 0.0f, 0.0f };
};

class EpisodicSemanticMemory final {
  std::array<EpisodeRecord, kMaxEpisodes> episodes_ {};
  uint32_t epCursor_ { 0 };
  uint32_t epCount_ { 0 };
  uint32_t clock_ { 0 };

  std::map<uint32_t, OpponentFingerprint> opponents_ {};
  std::map<uint32_t, std::vector<MapSectorKnowledge>> mapKnowledge_ {};
  std::map<uint32_t, std::map<int32_t, NodeTacticalKnowledge>> nodeKnowledge_ {};
  std::map<uint32_t, std::array<uint32_t, 2>> mapTeamNodeVisits_ {};
  uint32_t currentMapHash_ { 0 };

  GoalVec universalPrior_ {};

public:
  EpisodicSemanticMemory ();
  void reset ();
  void setMap (const std::string &mapName);

  static uint32_t hashString (const std::string &s);
  static uint32_t sectorHashFor (const Vec &pos);
  static std::array<float, kEpisodeSigDim> makeSignature (const StateVec &state);

  void storeEpisode (const StateVec &state, uint8_t roundPhase, const GoalVec &goalIntent, uint32_t skillId, uint32_t opponentToken, float reward, float surprise);
  GoalVec recallGoalBias (const StateVec &state, uint32_t opponentToken, float *outConfidence = nullptr) const;
  void observeOpponent (uint32_t token, const WorldObservation &obs, bool botWonDuel, bool duelEnded);
  GoalVec opponentCounterBias (uint32_t token) const;
  float averageOpponentPredictability () const;

  void updateMapSector (const Vec &pos, float dangerDelta, float controlDelta, float ambushReward);
  float sectorDanger (const Vec &pos) const;
  float sectorOpportunity (const Vec &pos) const;
  bool findSafestSector (const Vec &avoidPos, Vec &outSafePos) const;
  bool isNovelMap () const;

  // AiBo 5.5 Emergent Per-Map Graph-Node Spatial Q-Learning & Sightline Memory
  void recordNodeVisit (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, uint8_t phase);
  void reinforceNodeOutcome (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, uint8_t phase, float reward, float dangerDelta);
  void observeNodeSightline (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, const Vec &enemyPos, float weight = 1.0f);
  float evaluateNodeUtility (int32_t nodeIndex, uint8_t team, uint8_t phase, const GoalVec &intent, float explorationWeight) const;
  bool queryLearnedThreatPoint (int32_t nodeIndex, const Vec &selfPos, uint8_t team, Vec &outThreatPoint, float &outConfidence) const;
  size_t currentMapLearnedNodes () const;
  size_t currentMapLearnedSightlines () const;

  size_t episodeCount () const { return static_cast<size_t> (epCount_); }
  size_t opponentCount () const { return opponents_.size (); }
  size_t mapCount () const { return std::max (mapKnowledge_.size (), nodeKnowledge_.size ()); }
  size_t currentMapSectors () const;

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
  void serializeNodeKnowledge (std::vector<uint8_t> &out) const;
  bool deserializeNodeKnowledge (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// Pillar 6: Autonomous Self-Evaluation
// ============================================================================

enum class FailureCause : uint8_t {
  None = 0,
  AimExecution,
  Overexposure,
  BadTiming,
  PredictablePattern,
  WorldModelError,
  WrongGoal,
  SkillMismatch,
  LowResource
};

const char *failureCauseName (FailureCause cause);

struct DecisionTrace {
  StateVec state {};
  StateVec nextState {};
  bool hasNextState { false };
  GoalVec goalIntent {};
  uint32_t goalId { 0 };
  uint32_t skillId { 0 };
  uint32_t actionIdx { 0 };
  uint32_t opponentToken { 0 };
  float predictedReward { 0.0f };
  float predictedRisk { 0.5f };
  float actualReward { 0.0f };
  bool enemyVisible { false };
  float healthAtDecision { 100.0f };
  bool active { false };
};

struct SelfCorrectionDirective {
  bool boostWorldModelTraining { false };
  bool mutateCurrentSkill { false };
  bool increasePatternEntropy { false };
  float riskAversionDelta { 0.0f };
  float explorationTempDelta { 0.0f };
  uint32_t skillToMutate { 0 };
  FailureCause primaryCause { FailureCause::None };
  float regret { 0.0f };
};

class SelfEvaluationEngine final {
  std::array<uint32_t, 9> causeCounts_ {};
  uint32_t evaluations_ { 0 };
  uint32_t correctionsApplied_ { 0 };
  float emaRegret_ { 0.0f };
  float emaCalibrationError_ { 0.25f };
  float emaAutonomyEfficiency_ { 0.5f };
  FailureCause lastCause_ { FailureCause::None };

public:
  void reset ();

  SelfCorrectionDirective evaluateDecision (
    const DecisionTrace &trace,
    float bestAlternativePredictedReturn,
    float opponentPredictability);

  uint32_t evaluations () const { return evaluations_; }
  uint32_t correctionsApplied () const { return correctionsApplied_; }
  float avgRegret () const { return emaRegret_; }
  float calibrationError () const { return emaCalibrationError_; }
  float autonomyEfficiency () const { return emaAutonomyEfficiency_; }
  FailureCause lastCause () const { return lastCause_; }
  uint32_t causeCount (FailureCause c) const { return causeCounts_[static_cast<size_t> (c)]; }

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &offset);
};

// ============================================================================
// Unified Orchestrator: AiBo 5.1 Unshackled Full Autonomous Brain
// ============================================================================

struct AutonomousDecision {
  AutonomousGoal goal {};
  RolloutPlan plan {};
  uint32_t skillId { 0 };
  MotorModulation motor {};
  ObjectiveAction objectiveAction { ObjectiveAction::Standard };
  EconomyPlan economy {};
  float fakeBaitDuration { 0.45f };
  float autonomyScore { 0.995f };
  float memoryConfidence { 0.0f };
  bool preemptLegacyTask { false };
  bool shouldHide { false };
  float hideDuration { 0.0f };
  CS16Affordance affordance { CS16Affordance::None };
  AutonomousWeaponChoice weaponChoice { AutonomousWeaponChoice::KeepCurrent };
  std::string autonomousChat {};
  bool autonomousChatTeamOnly { false };
};

struct AutonomousTelemetry {
  uint32_t goalsGenerated { 0 };
  size_t synthesizedStrategies { 0 };
  uint32_t worldModelSteps { 0 };
  uint32_t worldRollouts { 0 };
  float worldPredError { 0.0f };
  size_t discoveredSkills { 0 };
  size_t promotedSkills { 0 };
  uint32_t skillMutations { 0 };
  uint32_t rlUpdates { 0 };
  uint32_t metaUpdates { 0 };
  float metaLearningRate { 0.0f };
  float metaExplorationTemp { 0.0f };
  size_t episodicMemories { 0 };
  size_t trackedOpponents { 0 };
  size_t knownMaps { 0 };
  uint32_t selfEvaluations { 0 };
  uint32_t selfCorrections { 0 };
  float avgRegret { 0.0f };
  float calibrationError { 0.0f };
  FailureCause lastFailureCause { FailureCause::None };
  uint32_t fakeObjectives { 0 };
  uint32_t saveDecisions { 0 };
  uint32_t ecoPlans { 0 };
  uint32_t legacyPreemptions { 0 };
  uint32_t selfChosenNames { 0 };
  uint32_t autonomousChats { 0 };
  uint32_t humanChatsLearned { 0 };
  uint32_t affordanceUpdates { 0 };
  uint32_t autonomousSprays { 0 };
  uint32_t weaponUpdates { 0 };
  float overallMastery { 0.44f };
  float aimMastery { 0.45f };
  float recoilMastery { 0.44f };
  float reactionMastery { 0.45f };
  float movementMastery { 0.43f };
  float tacticalMastery { 0.42f };
  float combatXp { 0.0f };
  uint32_t roundsMastered { 0 };
  size_t learnedMapNodes { 0 };
  size_t learnedSightlines { 0 };
  float tWinRateEma { 0.5f };
  float ctWinRateEma { 0.5f };
};

// ============================================================================
// AiBo 6.0.4 Autonomous Self-Tuning Policy Layer (Blank-Slate -> PRO/Legends)
// Persisted inside AiBo/data/copycat/aibo5_autonomous.brain
// ============================================================================
struct SelfTuningPolicy {
  // Aim & AWP skills (evolved autonomously within natural human bounds)
  float awpSettleSec { 0.125f };          // [0.095, 0.145]
  float awpFlickResponse { 22.0f };       // [18.0, 36.0]
  float awpVelocityLead { 0.015f };       // [0.000, 0.065] sec
  float awpDeagleSwitchDist { 360.0f };   // [260.0, 420.0] u
  float awpQuickSwitchDelay { 0.105f };   // [0.085, 0.115] sec
  float awpMaxFireSpeed { 12.0f };        // [8.0, 22.0] u/s
  // Rifle / Pistol combat discipline
  float rifleSprayDist { 480.0f };        // [320.0, 680.0] u
  float rifleTapDist { 900.0f };          // [750.0, 1150.0] u
  float crouchCommitDist { 520.0f };      // [380.0, 720.0] u
  float headshotBias { 0.16f };           // [0.10, 0.38]
  // Exploration, positioning & strategy
  float explorationCuriosity { 0.45f };   // [0.10, 0.85]
  float flankAggression { 0.45f };        // [0.15, 0.90]
  float holdAnglePatience { 0.50f };      // [0.20, 0.95]
  float retakeSyncBias { 0.55f };         // [0.25, 0.95]
  float ecoSaveDiscipline { 0.50f };      // [0.25, 0.95]
  float combatStrafeSpeed { 1.05f };      // [1.00, 1.35]
};

class SelfTuningPolicyEngine final {
public:
  static constexpr size_t kNumGenes = 16u;

private:
  std::array<float, kNumGenes> mean_ {};
  std::array<float, kNumGenes> bestMean_ {};
  float sigma_ { 0.16f };
  float bestFitness_ { -1e6f };
  float emaFitness_ { 0.0f };
  uint32_t generations_ { 0u };
  uint32_t totalEvaluations_ { 0u };

  std::array<std::array<float, kNumGenes>, kMaxBots> candidates_ {};
  std::array<float, kMaxBots> fitness_ {};
  std::array<uint32_t, kMaxBots> samples_ {};
  std::array<bool, kMaxBots> active_ {};

  static SelfTuningPolicy decode (const std::array<float, kNumGenes> &g);

public:
  SelfTuningPolicyEngine () { reset (); }
  void reset ();
  void sampleRoundCandidates (uint32_t &rng);
  void recordFeedback (int slot, float reward);
  void evolveGeneration ();

  SelfTuningPolicy policyForSlot (int slot) const;
  SelfTuningPolicy meanPolicy () const { return decode (mean_); }
  uint32_t generations () const { return generations_; }
  uint32_t totalEvaluations () const { return totalEvaluations_; }
  float sigma () const { return sigma_; }
  float emaFitness () const { return emaFitness_; }

  void serialize (std::vector<uint8_t> &out) const;
  bool deserialize (const uint8_t *data, size_t len, size_t &off);
};

class AutonomousBrain final {
  struct BotRuntime {
    DecisionTrace lastTrace {};
    StateVec prevState {};
    bool hasPrevState { false };
    ActorCriticTraces rlTraces {};
    float lastLearnTime { -99.0f };
    int32_t lastNodeIndex { -1 };
    Vec lastNodeOrigin {};
    uint8_t lastTeam { 0 };
    uint8_t lastPhase { 0 };
    uint32_t activeSkillId { 0 };
    float skillStartTime { 0.0f };
    float lastPlanTime { -99.0f };
    AutonomousDecision cachedDecision {};
    float accumulatedReward { 0.0f };
    BotIdentity identity {};
    bool hasIdentity { false };
    float arousal { 0.15f };
    float dominance { 0.50f };
    CS16Affordance lastAffordance { CS16Affordance::None };
    std::array<float, kAffordanceFeatDim> lastAffordanceFeat {};
    float lastAffordanceTime { -99.0f };
    float lastFlashlightTime { -99.0f };
    float lastChatTime { -99.0f };
    AutonomousWeaponChoice lastWeaponChoice { AutonomousWeaponChoice::KeepCurrent };
    std::array<float, kWeaponFeatDim> lastWeaponFeat {};
    bool hasWeaponTrace { false };
  };

  AutonomousGoalGenerator goalGen_ {};
  PredictiveWorldModel worldModel_ {};
  OpenEndedSkillEngine skillEngine_ {};
  ActorCriticMetaLearner metaLearner_ {};
  EpisodicSemanticMemory memory_ {};
  SelfEvaluationEngine selfEval_ {};
  AutonomousIdentityEngine identityEngine_ {};
  CS16AffordancePolicy affordancePolicy_ {};
  AutonomousWeaponPolicy weaponPolicy_ {};
  AutonomousChatEngine chatEngine_ {};
  LifelongMasteryProfile mastery_ {};
  SelfTuningPolicyEngine selfPolicy_ {};

  std::array<BotRuntime, kMaxBots> bots_ {};
  std::string currentMap_ {};
  uint32_t envHash_ { 0 };
  uint32_t rng_ { 0xA1B05100u };
  uint32_t roundNumber_ { 0 };
  float teamWinRateEma_ { 0.5f };
  std::array<float, 2> teamWinRateEmaByTeam_ { 0.5f, 0.5f };
  uint32_t fakeObjectives_ { 0 };
  uint32_t saveDecisions_ { 0 };
  uint32_t ecoPlans_ { 0 };
  uint32_t legacyPreemptions_ { 0 };
  bool dirty_ { false };

  void applySelfCorrection (const SelfCorrectionDirective &dir, const DecisionTrace &trace);
  ObjectiveAction decideObjectiveAction (const WorldObservation &obs, const AutonomousGoal &goal, const RolloutPlan &plan, float &outBaitSec);

public:
  AutonomousBrain ();
  void reset (uint32_t seed = 0xA1B05100u);
  void startMap (const std::string &mapName, uint32_t envHash);
  void newRound (uint32_t roundNumber);
  void resetBot (int slot);

  static StateVec encodeState (const WorldObservation &obs, const EpisodicSemanticMemory &mem, const PredictiveWorldModel &wm);

  // Full autonomous cognitive cycle for a bot (5.1 Unshackled)
  AutonomousDecision think (int slot, const WorldObservation &obs, bool unshackled = true);

  // Unshackled autonomous economy & loadout planner
  EconomyPlan planEconomy (int slot, const WorldObservation &obs);

  // AiBo 5.2 Autonomous Identity, Human Chat Learning & Expressive CS 1.6 Affordances
  std::string generateSelfChosenName (const std::vector<std::string> &disallowNames = {});
  void observeHumanName (const std::string &name);
  void observeHumanChat (const std::string &text);
  const BotIdentity &botIdentity (int slot) const;

  // AiBo 5.5 Emergent Spatial Q-Learning, Sightlines & Lifelong Human Skill Mastery
  float evaluateTacticalNode (int32_t nodeIndex, uint8_t team, uint8_t phase, const GoalVec &intent) const;
  bool queryLearnedThreatPoint (int32_t nodeIndex, const Vec &selfPos, uint8_t team, Vec &outThreatPoint, float &outConfidence) const;
  void reinforceTacticalNode (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, uint8_t phase, float reward, float dangerDelta = 0.0f);
  void observeNodeSightline (int32_t nodeIndex, const Vec &nodeOrigin, uint8_t team, const Vec &enemyPos, float weight = 1.0f);
  void observeCombatShot (int slot, bool hit, bool headshot, float distance, bool rifleSpray);
  void observeObjectiveOutcome (int slot, bool success, bool tacticalFakeOrClutch, const WorldObservation *obs = nullptr);
  const LifelongMasteryProfile &mastery () const { return mastery_; }
  SelfTuningPolicy activePolicy (int slot) const { return selfPolicy_.policyForSlot (slot); }
  const SelfTuningPolicyEngine &selfPolicy () const { return selfPolicy_; }

  // Event feedback hooks
  void observeDamage (int slot, uint32_t opponentToken, float dealt, float taken, const WorldObservation *obs = nullptr);
  void observeKillOrDeath (int slot, uint32_t opponentToken, bool botSurvivedAndKilled, const WorldObservation *obs = nullptr);
  void observeRoundEnd (uint8_t winningTeam, const std::array<uint8_t, kMaxBots> &botTeams, const std::array<bool, kMaxBots> &botActive);

  // Persistent binary brain storage (ABO5 v510)
  bool save (const std::string &path, std::string &error);
  bool load (const std::string &path, std::string &error);
  bool dirty () const { return dirty_; }

  AutonomousTelemetry telemetry () const;

  const AutonomousGoalGenerator &goalGenerator () const { return goalGen_; }
  const PredictiveWorldModel &worldModel () const { return worldModel_; }
  const OpenEndedSkillEngine &skillEngine () const { return skillEngine_; }
  const ActorCriticMetaLearner &metaLearner () const { return metaLearner_; }
  const EpisodicSemanticMemory &memory () const { return memory_; }
  const SelfEvaluationEngine &selfEvaluator () const { return selfEval_; }
  const AutonomousIdentityEngine &identityEngine () const { return identityEngine_; }
  const CS16AffordancePolicy &affordancePolicy () const { return affordancePolicy_; }
  const AutonomousWeaponPolicy &weaponPolicy () const { return weaponPolicy_; }
  const AutonomousChatEngine &chatEngine () const { return chatEngine_; }
};

} // namespace rbcc::aibo5
