#pragma once
// AiBo 6.0.0 — APEX OMNISCIENCE Grandmaster Intelligence Engine (v9 — Self-Evolving Utility & Tactical Formations)
// 100% Fair Human-Perception Architecture (Zero Wallhack / Zero Cheating):
//   1. Shared Tactical Blackboard (Team Info Fusion with 0.35-0.65s human comms delay + Fast-Rotate)
//   2. Self-Evolving Cross-Round Tactical Formation Brain (Contextual RL Bandit + Continuous Site Allocator)
//   3. Self-Learning Dynamic Utility Lineup Brain (7-map evolvable seeds + live runtime lineup discovery & refinement on ANY map)
//   4. 3D Geometric Angle-Clearing ("Slicing the Pie") Pre-Aim Scanner
//   5. Coordinated CT Defuser + Escort Cover Assignment
//   6. Dynamic Macro Risk-Reward Decision Engine (Win-Prob, Smart Save, Post-Round Exit-Frag Hunt)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_core.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rbcc::omniscience {

enum class MapZone : uint8_t {
  Unknown = 0,
  SiteA,
  SiteB,
  Mid
};

enum class CtFormation : uint8_t {
  Default_2_1_2 = 0,
  StackA_3_1_1,
  StackB_1_1_3,
  MidControl_1_2_2
};

enum class TStrategy : uint8_t {
  DefaultSlowPick = 0,
  FastExecuteA,
  FastExecuteB,
  FakeSplit,
  AntiEcoTradePack
};

enum class MacroCall : uint8_t {
  PlayNormal = 0,
  CommitDefuse,
  EscortDefuser,
  FastRotateSiteA,
  FastRotateSiteB,
  HuntExitFrag,
  SmartSave
};

struct TeamCallout {
  uint8_t team { 255u };
  int reporterSlot { -1 };
  uint32_t enemyToken { 0u };
  Vec enemyPos {};
  MapZone zone { MapZone::Unknown };
  bool hasC4 { false };
  bool hasAwp { false };
  float reportedAt { -100.0f };
  float commsReadyAt { -100.0f }; // reportedAt + 0.35..0.65s realistic human callout delay
  bool valid { false };
};

struct BlackboardSummary {
  int enemiesAtA { 0 };
  int enemiesAtB { 0 };
  int enemiesAtMid { 0 };
  bool c4Spotted { false };
  MapZone c4Zone { MapZone::Unknown };
  Vec c4Pos {};
  bool awpSpottedMid { false };
  bool triggerFastRotateA { false };
  bool triggerFastRotateB { false };
};

struct OpponentTendencies {
  float siteARushRate { 0.50f };
  float siteBRushRate { 0.50f };
  float awpMidRate { 0.25f };
  float aggressionScore { 0.50f };
  uint32_t roundsObserved { 0u };
};

// v9 Self-Learning Dynamic Utility Lineup (evolvable in pitch/yaw/confidence + bot-discovered on ANY map!)
struct LearnedLineup {
  uint32_t id { 0u };
  std::string mapName {};
  std::string label {};
  uint8_t team { 0u };        // 0 = T, 1 = CT
  uint8_t grenadeType { 9u }; // 4 = HE, 9 = Smoke, 25 = Flashbang
  Vec standPos {};
  float aimPitch { 0.0f };
  float aimYaw { 0.0f };
  bool jumpThrow { false };
  float avgReward { 0.50f };  // Learned combat effectiveness [0..+inf)
  float confidence { 0.50f }; // Increases with positive feedback, decays on failure
  uint32_t uses { 0u };
  bool botDiscovered { false };
};

struct LineupMatch {
  bool found { false };
  uint32_t lineupId { 0u };
  uint8_t grenadeType { 0u };
  float aimPitch { 0.0f };
  float aimYaw { 0.0f };
  bool jumpThrow { false };
  bool botDiscovered { false };
  const char *label { "" };
};

// v9 Continuous Self-Synthesized Tactical Plan (replaces rigid static formation tables)
struct DynamicTacticalPlan {
  float allocSiteA { 0.40f };       // Learned continuous share of team assigned to Site A
  float allocMid { 0.20f };         // Learned continuous share assigned to Mid
  float allocSiteB { 0.40f };       // Learned continuous share assigned to Site B
  float aggressionTempo { 0.50f };  // Learned round tempo [0=patient pick, 1=fast execute]
  float utilityCommitRate { 0.55f };// Learned utility investment aggressiveness
  float fakeProbability { 0.20f };  // Learned fake/split probability
  CtFormation primaryCt { CtFormation::Default_2_1_2 };
  TStrategy primaryT { TStrategy::DefaultSlowPick };
};

struct PieSliceInput {
  float baseYaw { 0.0f };
  // Raycast hit distances (u) at [-55, -28, 0, +28, +55] deg relative to baseYaw
  std::array<float, 5> rayDistances { 256.0f, 256.0f, 256.0f, 256.0f, 256.0f };
  // Whether each ray angle was already visually cleared within last 1.2s
  std::array<bool, 5> rayCleared { false, false, false, false, false };
};

struct PieSliceOutput {
  bool hasPriorityAngle { false };
  float preAimYaw { 0.0f };
  int chosenRayIndex { 2 };
};

struct DefuseRoleInput {
  int botSlot { 0 };
  bool hasDefuseKit { false };
  int health { 100 };
  float distToBomb { 999.0f };
};

struct MacroSensor {
  float now { 0.0f };
  uint8_t team { 0u }; // 0 = T, 1 = CT
  int botSlot { 0 };
  int aliveFriends { 0 };
  int aliveEnemies { 0 };
  int health { 100 };
  bool hasValuableWeapon { false }; // AK-47 / M4A1 / AWP
  bool bombPlanted { false };
  float bombTimeLeft { 35.0f };
  bool hasDefuseKit { false };
  bool roundOver { false };
  bool enemyVisible { false };
  float distToBomb { 999.0f };
};

struct OmniscienceStats {
  uint64_t calloutsPosted { 0u };
  uint64_t fastRotatesTriggered { 0u };
  uint64_t counterStratsAdapted { 0u };
  uint64_t lineupsMatched { 0u };
  uint64_t lineupsDiscovered { 0u };
  uint64_t lineupsReinforced { 0u };
  uint64_t formationsReinforced { 0u };
  uint64_t pieSlicesComputed { 0u };
  uint64_t defuserAssignments { 0u };
  uint64_t exitFragHunts { 0u };
  uint64_t smartSaves { 0u };
};

class ApexOmniscienceBrain {
public:
  static constexpr float kMinCommsDelaySec = 0.35f;
  static constexpr float kMaxCommsDelaySec = 0.65f;
  static constexpr float kCalloutFreshSec = 6.5f;

  static ApexOmniscienceBrain &instance () noexcept;

  ApexOmniscienceBrain () noexcept { seedEvolvableLineups (); }

  void resetMatch () noexcept;
  void onNewRound (uint32_t roundNumber, const char *mapName) noexcept;

  // v8.1 Shared Tactical Blackboard
  void postCallout (uint8_t team, int reporterSlot, uint32_t enemyToken, const Vec &enemyPos,
                    MapZone zone, bool hasC4, bool hasAwp, float now) noexcept;
  BlackboardSummary queryBlackboard (uint8_t team, float now) const noexcept;

  // v9.2 Self-Evolving Cross-Round Tactical Formation Brain
  void recordRoundOutcome (MapZone enemyAttackZone, bool enemyUsedMidAwp, bool enemyRushedEarly) noexcept;
  void reinforceFormationOutcome (uint8_t team, bool won, float reward,
                                  MapZone enemyAttackZone, bool enemyUsedMidAwp, bool enemyRushedEarly) noexcept;
  CtFormation selectCtFormation () noexcept;
  TStrategy selectTStrategy (bool enemyOnEco) noexcept;
  DynamicTacticalPlan synthesizeDynamicPlan (uint8_t team, bool enemyOnEco) noexcept;
  const OpponentTendencies &tendencies () const noexcept { return tendencies_; }

  // v9.3 Self-Learning Dynamic Utility Lineup Engine (7-map seeds + live discovery/refinement on ANY map)
  LineupMatch findProLineup (const char *mapName, uint8_t team, const Vec &selfOrigin,
                             bool hasSmoke, bool hasFlash, bool hasHe,
                             float botCreativity = 0.0f) noexcept;
  uint32_t recordThrownLineup (const char *mapName, uint8_t team, uint8_t grenadeType,
                               const Vec &standPos, float aimPitch, float aimYaw,
                               bool jumpThrow, int botSlot) noexcept;
  void reinforceLineup (uint32_t lineupId, float reward, float pitchNudge = 0.0f, float yawNudge = 0.0f) noexcept;
  size_t learnedLineupCount () const noexcept { return lineups_.size (); }
  size_t discoveredLineupCount () const noexcept;

  // v8.4 3D Geometric Angle-Clearing ("Slicing the Pie")
  PieSliceOutput computePieSlicePreAim (const PieSliceInput &in) noexcept;

  // v8.5 Coordinated CT Defuser & Escort Cover
  int assignPrimaryDefuser (const std::vector<DefuseRoleInput> &candidates) noexcept;
  int currentDefuserSlot () const noexcept { return activeDefuserSlot_; }

  // v8.6 Dynamic Macro Risk-Reward Brain (Win-Prob, Exit-Frag Hunt, Smart Save)
  static float estimateWinProbability (int aliveFriends, int aliveEnemies, bool bombPlanted, uint8_t team, float bombTimeLeft) noexcept;
  MacroCall evaluateMacro (const MacroSensor &s) noexcept;

  const OmniscienceStats &stats () const noexcept { return stats_; }

  // v9.3 Persistent disk save/load for learned formations, opponent tendencies & dynamic lineups
  bool saveToFile (const std::string &path) const noexcept;
  bool loadFromFile (const std::string &path) noexcept;

private:
  void seedEvolvableLineups () noexcept;
  static float wrapAngle180 (float deg) noexcept;

  uint32_t currentRound_ { 1u };
  std::string currentMap_ {};

  static constexpr size_t kMaxCallouts = 24u;
  std::array<TeamCallout, kMaxCallouts> callouts_ {};
  size_t calloutCursor_ { 0u };

  OpponentTendencies tendencies_ {};
  CtFormation activeCtFormation_ { CtFormation::Default_2_1_2 };
  TStrategy activeTStrategy_ { TStrategy::DefaultSlowPick };
  int activeDefuserSlot_ { -1 };

  // v9 Self-Evolving Tactical Formation RL State
  std::array<float, 4> ctFormationQ_ { 0.52f, 0.50f, 0.50f, 0.50f };
  std::array<uint32_t, 4> ctFormationUses_ { 1u, 0u, 0u, 0u };
  std::array<float, 5> tStrategyQ_ { 0.52f, 0.50f, 0.50f, 0.50f, 0.55f };
  std::array<uint32_t, 5> tStrategyUses_ { 1u, 0u, 0u, 0u, 0u };
  float learnedCtAggression_ { 0.45f };
  float learnedTTempo_ { 0.55f };
  float learnedUtilityCommit_ { 0.55f };

  // v9 Dynamic Self-Learning Utility Lineup Database (grows & evolves organically!)
  std::vector<LearnedLineup> lineups_ {};
  uint32_t nextLineupId_ { 1u };

  OmniscienceStats stats_ {};
};

} // namespace rbcc::omniscience
