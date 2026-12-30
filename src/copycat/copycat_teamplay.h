#pragma once
// AiBo 6.0.0 — Legends Teamplay & Anti-Predictability Engine (v7)
// Implements:
//   #18 Dynamic Off-Angle & Anti-Prefire Memory (3-round compromised spot memory -> 65-115u off-angle shift)
//   #19 Synchronized 3-2-1 Site Execute & Fake-Site Split + Late Lurker
//   #20 Post-Plant 90-120 deg Crossfire & Play-Off-Contact (ContactAnchor + CrossfireBaiter double-swing)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_core.h"
#include <array>
#include <cstdint>
#include <vector>

namespace rbcc::teamplay {

// #18: Cross-round compromised spot record
struct CompromisedSpot {
  uint8_t team { 255u };
  Vec origin {};
  uint32_t roundRecorded { 0u };
  bool valid { false };
};

struct OffAngleDecision {
  bool shifted { false };
  Vec adjustedHoldOrigin {};
  float shiftDistance { 0.0f };
};

// #19: Synchronized 3-2-1 Site Execute & Fake-Site Split + Late Lurker
enum class ExecuteRole : uint8_t {
  None = 0,
  Support,      // Throws site smoke & pop-flash on 3-2-1 countdown
  Entry,        // First swing on T=0 flash pop
  Trade,        // Immediate trade swing behind Entry on T=0
  FakeSquad,    // Distraction utility/noise on opposite bombsite
  LateLurker    // Silent flank/mid lurk cutting CT rotations
};

struct ExecuteOrder {
  ExecuteRole role { ExecuteRole::None };
  int targetSite { 0 };         // 0 = A, 1 = B
  float countdownSec { 0.0f };  // Seconds until T=0 synchronized swing
  bool throwSmokeNow { false };
  bool throwFlashNow { false };
  bool swingNow { false };
  bool createFakeNoise { false };
  bool wantSilentWalk { false };
};

// #20: Post-Plant 90-120 deg Crossfire & Play-Off-Contact
enum class PostPlantRole : uint8_t {
  None = 0,
  ContactAnchor,    // Holds first contact line on planted C4
  CrossfireBaiter   // Stays hidden at 90-120 deg until contact / defuse / bomb <= 7s -> double-swing!
};

struct PostPlantSensor {
  float now { 0.0f };
  int botSlot { 0 };
  Vec selfPos {};
  Vec bombPos {};
  bool partnerInContact { false };
  bool defuseHeard { false };
  float bombTimeLeft { 35.0f };
};

struct PostPlantOrder {
  PostPlantRole role { PostPlantRole::None };
  Vec crossfirePos {};
  float crossfireAngleDeg { 105.0f }; // Strictly 90..120 deg separation from ContactAnchor
  bool stayHidden { false };
  bool doubleSwingNow { false };
};

struct TeamplayStats {
  uint64_t offAngleShifts { 0u };
  uint64_t siteExecutesPlanned { 0u };
  uint64_t crossfireDoubleSwings { 0u };
};

class LegendsTeamplayCoordinator {
public:
  static constexpr uint32_t kAntiPrefireMemoryRounds = 3u;
  static constexpr float kMinOffAngleShift = 65.0f;
  static constexpr float kMaxOffAngleShift = 115.0f;
  static constexpr float kCrossfireMinDeg = 90.0f;
  static constexpr float kCrossfireMaxDeg = 120.0f;
  static constexpr float kPostPlantForceSwingBombSec = 7.0f;

  static LegendsTeamplayCoordinator &instance () noexcept;

  void resetAll () noexcept;
  void onNewRound (uint32_t roundNumber) noexcept;

  // #18: Record a spot where a bot was killed/prefired; query dynamic 65-115u off-angle shift
  void recordCompromisedSpot (uint8_t team, const Vec &origin) noexcept;
  OffAngleDecision evaluateOffAngle (uint8_t team, const Vec &plannedHold, const Vec &lookTarget, uint32_t seed) noexcept;

  // #19: Synchronized 3-2-1 Site Execute & Fake-Site Split + Late Lurker
  void planSiteExecute (const std::vector<int> &aliveTerroristSlots, int targetSite, float executeAtTime, bool enableFakeSplit) noexcept;
  ExecuteOrder getExecuteOrder (int botSlot, float now) const noexcept;

  // #20: Post-Plant 90-120 deg Crossfire & Play-Off-Contact
  void assignPostPlantCrossfire (const std::vector<int> &aliveTerroristSlots, const Vec &bombPos, float baseAngleDeg) noexcept;
  PostPlantOrder updatePostPlant (const PostPlantSensor &s) noexcept;

  const TeamplayStats &stats () const noexcept { return stats_; }

private:
  uint32_t currentRound_ { 1u };

  // #18: Rolling buffer of compromised spots across last 3 rounds
  static constexpr size_t kMaxCompromisedSpots = 32u;
  std::array<CompromisedSpot, kMaxCompromisedSpots> compromisedSpots_ {};
  size_t compromisedCursor_ { 0u };

  // #19: Active execute plan per slot (0..31)
  static constexpr size_t kMaxSlots = 32u;
  std::array<ExecuteRole, kMaxSlots> executeRoles_ {};
  int executeTargetSite_ { 0 };
  float executeGoTime_ { -100.0f };
  bool executeActive_ { false };

  // #20: Post-plant crossfire assignment per slot
  std::array<PostPlantRole, kMaxSlots> postPlantRoles_ {};
  std::array<Vec, kMaxSlots> postPlantPositions_ {};
  std::array<float, kMaxSlots> postPlantAngles_ {};
  bool postPlantActive_ { false };
  bool doubleSwingTriggered_ { false };

  TeamplayStats stats_ {};
};

} // namespace rbcc::teamplay
