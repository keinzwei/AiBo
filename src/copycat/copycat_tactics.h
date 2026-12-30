#pragma once
// AiBo 6.0.0 — Legends Game Sense & Micro-Tactics Engine (v6.1)
// Implements:
//   #12 Anti-Flash Turn-Away (162 deg ballistic flick @ ~1350 deg/s + instant snap-back)
//   #13 CS 1.6 Wallbang Follow-Up & Sound-Spam (thin cover continuation + sound-source spam)
//   #14 Pro Pop-Flash (anti-rush counter-flash, bounce pop-flash + swing) & HE Finisher
//   #15 Instant Refrag Sync (< 0.6s trade-kill response when nearby teammate falls)
//   #16 1vX Clutch Brain (sound discipline, post-kill 1v1 isolation, Fake-Defuse Tap 0.25s -> Bait 2.2s, Smoke-Stick)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_core.h"
#include <array>
#include <cstdint>

namespace rbcc::tactics {

enum class FlashTurnState : uint8_t {
  Idle = 0,
  TurningAway,
  HoldingAway,
  SnappingBack
};

enum class UtilityAction : uint8_t {
  None = 0,
  AntiRushCounterFlash,
  BouncePopFlash,
  PopFlashSwing,
  HeFinisher
};

enum class ClutchDefusePhase : uint8_t {
  None = 0,
  FakeTap,     // 0.25s +use tap on C4 to bait T peek
  BaitHold,    // 2.20s freed from objective lock to aim & shoot peeking T
  SmokeStick,  // Full committed defuse inside smoke
  RealDefuse   // Normal committed defuse
};

struct AntiFlashSensor {
  float now { 0.0f };
  float dt { 0.01f };
  float currentYaw { 0.0f };
  float currentPitch { 0.0f };
  bool flashVisible { false };
  float flashYaw { 0.0f };       // Yaw toward the incoming flashbang
  float flashDist { 999.0f };
  uint32_t flashToken { 0u };
};

struct AntiFlashCommand {
  bool active { false };
  float targetYaw { 0.0f };
  float targetPitch { 0.0f };
  bool suppressFire { false };
  FlashTurnState state { FlashTurnState::Idle };
};

struct WallbangSensor {
  float now { 0.0f };
  unsigned weapon { 0u };
  Vec selfEyes {};
  bool enemyVisible { false };
  Vec lastEnemyPos {};
  float lastEnemySeenAt { -100.0f };
  bool coverPenetrable { false };
  float coverThickness { 16.0f };
  char coverMaterial { 'W' };
  bool soundHeard { false };
  Vec soundOrigin {};
  float soundHeardAt { -100.0f };
  bool soundWallPenetrable { false };
};

struct WallbangCommand {
  bool shouldSpam { false };
  bool isSoundSpam { false };
  Vec aimPoint {};
};

struct UtilitySensor {
  float now { 0.0f };
  Vec selfEyes {};
  bool enemyVisible { false };
  int enemyRushCount { 0 };       // Enemies rushing choke simultaneously
  Vec chokePos {};
  bool hasFlash { false };
  bool hasHe { false };
  int lastEnemyHp { 100 };
  Vec lastEnemyCoverPos {};
  float lastEnemySeenAt { -100.0f };
  bool nearCornerWithBounceWall { false };
  Vec bouncePoint {};
};

struct UtilityCommand {
  UtilityAction action { UtilityAction::None };
  Vec throwTarget {};
  bool swingNow { false };
};

struct RefragEvent {
  uint8_t team { 255u };
  Vec deathPos {};
  Vec killerPos {};
  float timestamp { -100.0f };
  bool valid { false };
};

struct RefragDecision {
  bool active { false };
  Vec tradeTargetPos {};
  float elapsedSinceDeath { 0.0f };
};

struct ClutchSensor {
  float now { 0.0f };
  uint8_t team { 0u };           // 0 = T, 1 = CT
  int aliveFriends { 0 };
  int aliveEnemies { 0 };
  bool enemyVisible { false };
  bool bombPlanted { false };
  bool atBomb { false };
  bool smokeOnBomb { false };
  bool hasDefuseKit { false };
  float bombTimeLeft { 35.0f };
  float distToNearestEnemy { 999.0f };
};

struct ClutchCommand {
  bool isClutch { false };
  bool wantSilentWalk { false };
  bool iceInVeins { false };
  bool isolateReposition { false };
  bool pressUseDefuse { false };
  bool freeFromObjectiveLock { false }; // True during 2.2s Fake-Defuse Bait so bot can aim & shoot!
  ClutchDefusePhase defusePhase { ClutchDefusePhase::None };
};

struct TacticsStats {
  uint64_t antiFlashFlicks { 0u };
  uint64_t antiFlashSnapBacks { 0u };
  uint64_t wallbangContinuations { 0u };
  uint64_t soundSpams { 0u };
  uint64_t popFlashes { 0u };
  uint64_t heFinishers { 0u };
  uint64_t refragsTriggered { 0u };
  uint64_t fakeDefuseTaps { 0u };
  uint64_t smokeStickDefuses { 0u };
};

class LegendsTacticsController {
public:
  static constexpr float kAntiFlashTurnDeg = 162.0f;
  static constexpr float kAntiFlashTurnRateDegPerSec = 1350.0f;
  static constexpr float kRefragWindowSec = 0.58f;      // < 0.6s instant trade response
  static constexpr float kRefragMaxDist = 650.0f;
  static constexpr float kFakeDefuseTapSec = 0.25f;
  static constexpr float kFakeDefuseBaitSec = 2.20f;

  LegendsTacticsController () { reset (); }
  void reset () noexcept;
  void onRoundStart () noexcept;

  // #12 Anti-Flash 162 deg ballistic flick (~1350 deg/s) + instant snap-back
  AntiFlashCommand updateAntiFlash (const AntiFlashSensor &s) noexcept;

  // #13 CS 1.6 Wallbang follow-up & sound-source spam
  WallbangCommand evaluateWallbang (const WallbangSensor &s) noexcept;

  // #14 Pro Pop-Flash (anti-rush, bounce pop-flash + swing) & HE Finisher
  UtilityCommand evaluateUtility (const UtilitySensor &s) noexcept;

  // #15 Instant Refrag Sync (< 0.6s trade-kill response)
  static void resetTeamDeaths () noexcept;
  static void recordTeammateDeath (uint8_t team, const Vec &deathPos, const Vec &killerPos, float now) noexcept;
  RefragDecision evaluateRefrag (uint8_t team, const Vec &selfPos, float now) noexcept;

  // #16 1vX Clutch Brain & Fake-Defuse Tap (0.25s) -> Bait (2.2s) + Smoke-Stick
  void onClutchKill (float now) noexcept;
  ClutchCommand updateClutch (const ClutchSensor &s) noexcept;

  const TacticsStats &stats () const noexcept { return stats_; }

private:
  static float wrapAngle180 (float deg) noexcept;
  static float angleDiff (float target, float current) noexcept;

  // #12 Anti-Flash state
  FlashTurnState flashState_ { FlashTurnState::Idle };
  uint32_t lastFlashToken_ { 0u };
  float flashSavedYaw_ { 0.0f };
  float flashSavedPitch_ { 0.0f };
  float flashAwayYaw_ { 0.0f };
  float flashHoldUntil_ { -10.0f };
  float flashCooldownUntil_ { 0.0f };

  // #14 Pop-flash swing state
  float popFlashSwingAt_ { -10.0f };
  float popFlashSwingUntil_ { -10.0f };
  float utilityCooldownUntil_ { 0.0f };

  // #16 Clutch & Fake-Defuse state
  float isolateRepositionUntil_ { -10.0f };
  ClutchDefusePhase defusePhase_ { ClutchDefusePhase::None };
  float defusePhaseStart_ { -10.0f };
  bool fakeDefuseDone_ { false };

  TacticsStats stats_ {};

  static std::array<RefragEvent, 8> s_recentDeaths_;
  static size_t s_deathCursor_;
};

} // namespace rbcc::tactics
