#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace rbcc::sima {

struct Vec3 {
  float x {}, y {}, z {};
};

// ---------------------------------------------------------------------------
// 1. Goal-Oriented Team Chat Reasoning (SIMA 2 Natural Language Intent)
// ---------------------------------------------------------------------------
enum class DirectiveGoal : uint8_t {
  None = 0,
  AttackA,
  AttackB,
  ControlMid,
  HoldAngle,
  SupportHuman,
  FallbackSave
};

struct TeamDirective {
  DirectiveGoal goal { DirectiveGoal::None };
  float issuedAt { -999.0f };
  float expiresAt { -999.0f };
  float stealthBias { 0.0f };     // 0..1 (1 = silent walk / slow play)
  float aggressionBias { 0.0f };  // 0..1 (1 = fast rush / aggressive swing)
  bool holdPosition { false };
  bool requestFlash { false };
  bool requestSmoke { false };
  bool active (float now) const { return goal != DirectiveGoal::None && now <= expiresAt; }
};

class TeamChatReasoner {
public:
  void reset ();
  // Parses natural-language English / Indonesian team chat into structured tactical directive.
  // Returns true if a directive was understood and fills `replyOut` with a concise SIMA-style confirmation.
  bool interpret (float now, const std::string &text, std::string &replyOut);
  const TeamDirective &current (float now) const;
  void expireIfNeeded (float now);

private:
  TeamDirective directive_ {};
  TeamDirective empty_ {};
};

// ---------------------------------------------------------------------------
// 2. Closed-Loop Round Self-Improvement (Spatial Risk & Peek Mastery Memory)
// ---------------------------------------------------------------------------
struct SpatialLesson {
  int32_t cellX { 0 };
  int32_t cellY { 0 };
  bool occupied { false };
  float dangerScore { 0.0f };     // 0..1 learned lethality of this map cell
  float masteryScore { 0.0f };    // 0..1 learned kill-success at this map cell
  float threatYaw { 0.0f };       // dominant angle where deaths/damage came from
  bool hasThreatYaw { false };
  uint16_t deaths { 0 };
  uint16_t kills { 0 };
};

struct SpatialAdvice {
  float danger { 0.0f };          // 0..1
  float mastery { 0.0f };         // 0..1
  bool cautionPieSlice { false }; // true -> slow down, pre-aim threatYaw, slice corner
  bool hasThreatYaw { false };
  float threatYaw { 0.0f };
  float suggestedStealth { 0.0f };
};

class RoundSelfImprover {
public:
  static constexpr size_t kTableSize = 256u;
  static constexpr float kCellSize = 128.0f;

  void reset ();
  void onNewRound ();
  void observeDeath (const Vec3 &victimPos, const Vec3 &killerPos, bool hasKillerPos);
  void observeDamageTaken (const Vec3 &victimPos, const Vec3 &attackerPos, float dmg, bool hasAttackerPos);
  void observeKill (const Vec3 &killerPos);
  SpatialAdvice query (const Vec3 &pos) const;
  uint32_t totalDeathsLearned () const { return totalDeaths_; }
  uint32_t totalKillsLearned () const { return totalKills_; }

private:
  SpatialLesson *findOrCreate (int32_t cx, int32_t cy);
  const SpatialLesson *find (int32_t cx, int32_t cy) const;
  static uint32_t hashCell (int32_t cx, int32_t cy);

  std::array<SpatialLesson, kTableSize> table_ {};
  uint32_t totalDeaths_ { 0u };
  uint32_t totalKills_ { 0u };
  uint32_t roundsObserved_ { 0u };
};

// ---------------------------------------------------------------------------
// 3. Continuous Free-Space Fluid Locomotion (Spline + 3D Obstacle Avoidance + Pie-Slicing)
// ---------------------------------------------------------------------------
struct FluidSensor {
  float dt { 0.01f };
  float now { 0.0f };
  Vec3 pos {};
  Vec3 vel {};
  Vec3 currentTarget {};
  Vec3 nextTarget {};
  bool hasNextTarget { false };
  float viewYaw { 0.0f };
  float viewPitch { 0.0f };
  float maxSpeed { 250.0f };
  bool onGround { true };
  bool combatVisible { false };
  bool narrowSpace { false };
  bool holdingSpot { false };
  // 5-ray obstacle clearance fractions (0.0 = blocked immediately, 1.0 = clear up to probe distance)
  float feelerLeft45 { 1.0f };
  float feelerLeft20 { 1.0f };
  float feelerCenter { 1.0f };
  float feelerRight20 { 1.0f };
  float feelerRight45 { 1.0f };
  // Context from TeamChatReasoner + RoundSelfImprover
  TeamDirective directive {};
  SpatialAdvice advice {};
};

struct FluidCommand {
  bool active { false };
  float forward { 0.0f };
  float side { 0.0f };
  bool applyLook { false };
  float desiredYaw { 0.0f };
  float desiredPitch { 0.0f };
  bool walkStealth { false };
};

class FluidLocomotionEngine {
public:
  void reset ();
  FluidCommand update (const FluidSensor &s);

private:
  float smoothYaw_ { 0.0f };
  float smoothPitch_ { 0.0f };
  float smoothFwd_ { 0.0f };
  float smoothSide_ { 0.0f };
  bool initialized_ { false };
};

} // namespace rbcc::sima
