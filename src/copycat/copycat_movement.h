#pragma once
// AiBo 5.6 — Apex Kinetic Pro Movement System (Counter-Strike 1.6 / GoldSrc Physics)
// Covers Advanced Movement Mechanics, Professional Tactical Combat Movement,
// Advanced KZ/HNS Movement, Exact PM_AirAccelerate Optimal Air-Strafing,
// Continuous Bhop Chain, Stand-Up Ground Strafe (SGS), Post-Shot AWP Bhop Escape,
// Human-Like Smoothness & Autonomous Decision-Making.
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_core.h"
#include <array>
#include <cstdint>

namespace rbcc::pro_move {

constexpr int kMaxSlots = 32;

// Complete taxonomy of all 36 CS 1.6 professional movement techniques + normal modes.
enum class MoveTechnique : uint8_t {
  None = 0,
  NormalRun,
  NormalWalk,

  // 1. Advanced Movement Mechanics (15)
  AirStrafe,
  StrafeJump,
  LongJump,
  PreStrafe,
  DuckJump,
  DoubleDuck,
  DuckTap,
  LadderJump,
  LadderStrafe,
  EdgeJump,
  WallStrafe,
  BhopDrop,
  WeirdJump,

  // 2. Professional Tactical Combat Movement (12)
  CounterStrafe,
  JigglePeek,
  ShoulderPeek,
  WideSwing,
  TightAnglePeek,
  JumpPeek,
  CrouchPeek,
  StrafePeek,
  CounterPeek,
  RePeek,
  SilentWalk,
  SilentDrop,

  // 3. Advanced KZ / HNS Movement (8)
  EdgeBug,
  JumpBug,
  AirControl,
  PrecisionLanding,
  MomentumPreserve,
  JumpTiming,
  DynamicDirChange,
  AdvancedCrouch,

  // 4. Apex Kinetic & Pro AWPer Movement (3)
  BhopChain,           // Continuous frame-perfect GoldSrc bunny hop chain with speedcap control
  GroundStrafeSGS,     // Stand-Up Ground Strafe / Fast Stair SGS speed boost (270-310 u/s)
  PostShotBhopEscape,  // Instant post-AWP-shot Knife quick-switch + air-strafe bhop escape

  Count
};

enum class MoveCategory : uint8_t {
  Normal = 0,
  AdvancedMechanics,
  TacticalCombat,
  KzHns
};

const char *techniqueName (MoveTechnique t) noexcept;
MoveCategory techniqueCategory (MoveTechnique t) noexcept;

// Weapon mobility/accuracy class for movement-weapon coordination.
enum class WeaponMoveClass : uint8_t {
  Knife = 0,
  Pistol,
  Deagle,
  SmgShotgun,
  Rifle,       // AK-47, M4A1, AUG, SG552, Galil, Famas
  Sniper,      // AWP, Scout, Auto-sniper
  Utility      // Grenade / C4
};

// GoldSrc physics + map geometry + combat + autonomous brain context for one tick.
struct MovementSensor {
  float now { 0.0f };
  float dt { 0.01f };

  // Kinematics (GoldSrc units: u, u/s, degrees)
  Vec origin {};
  Vec velocity {};
  float viewYaw { 0.0f };
  float viewPitch { 0.0f };
  float wishYaw { 0.0f };      // Direction toward current navigation goal / target
  float maxSpeed { 250.0f };   // GoldSrc pev->maxspeed (210 AWP, 221 AK, 230 M4, 250 knife/pistol)
  float gravity { 800.0f };
  float airAccelerate { 10.0f };

  // Engine flags & state
  bool onGround { true };
  bool ducking { false };
  bool inWater { false };
  bool onLadder { false };
  bool narrowSpace { false };
  bool hasProgressBar { false };
  bool hasBombTask { false };
  bool holdingSpot { false };
  bool reloading { false };
  float health { 100.0f };

  // Weapon & duel constraints
  WeaponMoveClass weaponClass { WeaponMoveClass::Rifle };
  bool forbidDuelJump { false }; // True for AWP, AK-47, M4A1 in active duel
  bool allowDeagleCrouchJump { false };

  // Geometry probes (real GoldSrc trace results)
  float heightAboveGround { 0.0f };  // Feet-to-ground vertical distance (0 when onGround)
  float distToLedgeAhead { 999.0f }; // Horizontal distance to drop edge along travel dir
  float dropHeightAhead { 0.0f };    // Depth of drop immediately past ledge
  float gapWidthAhead { 0.0f };      // Estimated horizontal gap width across ledge (0 if none)
  float obstacleHeightAhead { 0.0f };// Height of step/crate in front (0..64u)
  float headClearance { 128.0f };    // Overhead clearance above standing head
  float leftWallDist { 256.0f };     // Lateral clearance left
  float rightWallDist { 256.0f };    // Lateral clearance right
  Vec wallNormal {};                 // Normal of nearest lateral wall (if < 48u)
  bool hasEdgeBugLip { false };      // Sharp lower edge lip reachable during high-speed fall
  Vec edgeBugTarget {};              // 3D coordinates of reachable edge-bug lip
  float ladderTopDist { 999.0f };    // Distance to top of ladder when onLadder
  Vec ladderNormal {};               // Outward normal of ladder surface

  // Tactical / Combat context
  bool enemyVisible { false };
  bool enemySuspectedNear { false };
  bool hearingEnemy { false };
  bool enemyAimingAtMe { false };
  bool enemySniperSuspected { false };
  bool enemyRecentlyMissedOrReload { false };
  bool enemyFlashedOrVuln { false };
  float enemyDist { 9999.0f };
  Vec enemyPos {};
  Vec lastEnemyPos {};
  bool nearCorner { false };
  int cornerCoverSide { 0 };         // -1 = cover on left (peek right), +1 = cover on right (peek left)
  float distToCover { 999.0f };

  // AutonomousBrain personality & mastery inputs
  float skillMastery { 0.65f };      // [0, 1] from LifelongMasteryProfile
  float aggression { 0.50f };        // [0, 1] from BotIdentity
  float caution { 0.50f };           // [0, 1] from BotIdentity
  float stealthIntent { 0.0f };      // [0, 1] from brain walkProb / flank / clutch
  float urgency { 0.50f };           // [0, 1] from retake / bomb timer / rotate
  float brainStrafeBias { 0.0f };    // [-1, 1] from AutonomousBrain::motor
  float brainForwardBias { 0.0f };   // [-1, 1] from AutonomousBrain::motor
  float brainCrouchProb { 0.0f };    // [0, 1]
  float brainDoubleDuckProb { 0.0f };// [0, 1]
  uint32_t botSeed { 1u };           // Deterministic personality seed for organic variation

  // Existing command baseline from AiBo navigator/combat
  float baseForward { 0.0f };
  float baseSide { 0.0f };
  bool baseJump { false };
  bool baseDuck { false };
  bool wantsToFire { false };

  // Apex Kinetic & Pro AWPer extensions (non-breaking defaults)
  bool justFiredSniper { false };         // True within ~0.95s after AWP shot -> triggers PostShotBhopEscape
  bool hasSniperInInventory { false };    // True if bot owns AWP/Scout -> enables Knife-Bhop + Mid-Air AWP Pre-Draw
  bool approachingCombatCorner { false }; // True when closing on a contested angle/corner
  bool onStairs { false };                // True when ascending stairs -> climb cleanly without SGS duck-spam
  bool bhopChainAllowed { false };        // True during active knife-out rotation/reposition (keeps calm runs disciplined)
  bool inBurstPause { false };            // True during ShotDiscipline inter-burst pause / recoil reset
  float aimErrorDeg { 0.0f };             // Current 2D angular error to target (degrees)
  bool justGotKill { false };             // True briefly (~0.38s) after a kill with no other enemy visible
};

// Output motor command blended cleanly into HumanCommand.
struct MovementCommand {
  float forward { 0.0f };
  float side { 0.0f };
  float up { 0.0f };
  float yawDelta { 0.0f };    // Smooth per-frame yaw delta (degrees), NEVER fights combat aim
  float pitchDelta { 0.0f };  // Smooth per-frame pitch delta (degrees, e.g. ladder strafe)

  bool overrideForward { false };
  bool overrideSide { false };
  bool applyYawDelta { false };
  bool applyPitchDelta { false };

  bool pressJump { false };
  bool clearJump { false };
  bool pressDuck { false };
  bool clearDuck { false };
  bool holdFireForAccuracy { false }; // True during active counter-strafe brake before accurate shot

  // Pro AWPer kinetic coordination signals
  bool requestKnifeForBhop { false };   // Request Knife (250 u/s) during BhopChain / PostShotBhopEscape / Balcony Drop
  bool requestPrimaryPreDraw { false }; // Request Mid-Air / Pre-Peek AWP draw before landing at contested corner
  bool requestFastScope { false };      // Request immediate AWP quick-scope during tight/strafe/counter peek

  MoveTechnique activeTechnique { MoveTechnique::NormalRun };
  float strafeSyncQuality { 0.0f };   // [0, 1] GoldSrc air-strafe efficiency metric
};

struct MovementStats {
  std::array<uint32_t, static_cast<size_t> (MoveTechnique::Count)> techniqueCounts {};
  uint32_t totalTicks { 0 };
  uint32_t airStrafeTicks { 0 };
  float airStrafeSyncSum { 0.0f };
  uint32_t edgeBugTriggers { 0 };
  uint32_t jumpBugTriggers { 0 };
  uint32_t counterStrafeStops { 0 };
  uint32_t peekSequences { 0 };
  uint32_t silentWalkTicks { 0 };
  uint32_t bhopChainHops { 0 };
  uint32_t sgsPulses { 0 };
  uint32_t postShotEscapes { 0 };
  float peakAirSpeed { 0.0f };

  float avgAirStrafeSync () const noexcept {
    return airStrafeTicks > 0 ? (airStrafeSyncSum / static_cast<float> (airStrafeTicks)) : 0.0f;
  }
  uint32_t uniqueTechniquesUsed () const noexcept {
    uint32_t n = 0;
    for (size_t i = 1; i < techniqueCounts.size (); ++i) {
      if (techniqueCounts[i] > 0) ++n;
    }
    return n;
  }
};

// Stateful per-bot professional movement intelligence & physics controller.
class ProMovementController {
public:
  ProMovementController () { reset (1u); }

  void reset (uint32_t seed = 1u) noexcept;
  void onRoundStart () noexcept;

  // Main per-frame update: evaluates geometry, physics, combat, and brain intent,
  // selects/combines the optimal movement technique, and outputs fluid commands.
  MovementCommand update (const MovementSensor &s) noexcept;

  // Query state for debugging/telemetry & cross-system coordination.
  MoveTechnique activeTechnique () const noexcept { return active_; }
  bool isCounterStrafing () const noexcept { return active_ == MoveTechnique::CounterStrafe; }
  bool isPeeking () const noexcept;
  bool isBhopChaining () const noexcept {
    return active_ == MoveTechnique::BhopChain || active_ == MoveTechnique::PostShotBhopEscape;
  }
  const MovementStats &stats () const noexcept { return stats_; }

  // GoldSrc physics utility helpers (also unit-testable directly).
  static float optimalAirStrafeYawRateDeg (float speed2d, float airAccel, float maxWish, float dt) noexcept;
  // Exact GoldSrc PM_AirAccelerate optimal lead angle (degrees) between viewYaw and velocity yaw.
  static float exactGoldSrcOptimalLeadDeg (float speed2d, float airAccel, float maxWish, float dt) noexcept;
  static float wrapAngle180 (float deg) noexcept;
  static float angleDiff (float target, float current) noexcept;
  static float horizontalSpeed (const Vec &v) noexcept;
  static float accurateSpeedThreshold (WeaponMoveClass wc) noexcept;

private:
  // Internal deterministic PRNG for organic human variation (zero predictable loops)
  float nextRand01 () noexcept;
  bool recentlyUsed (MoveTechnique t) const noexcept;
  void recordTechnique (MoveTechnique t) noexcept;
  void startTechnique (MoveTechnique t, float now, float duration) noexcept;
  void finishTechnique (float now, float cooldown) noexcept;

  // Category evaluators (priority-ordered, context-aware, non-overlapping)
  bool tryKzFallSurvival (const MovementSensor &s, MovementCommand &out) noexcept;
  bool tryLadderMovement (const MovementSensor &s, MovementCommand &out) noexcept;
  bool tryCombatMovement (const MovementSensor &s, MovementCommand &out) noexcept;
  bool tryAirborneMovement (const MovementSensor &s, MovementCommand &out) noexcept;
  bool tryGroundMechanics (const MovementSensor &s, MovementCommand &out) noexcept;
  void applySmoothMomentum (const MovementSensor &s, MovementCommand &out) noexcept;

  // Peek & strafe sub-executors
  MoveTechnique chooseBestPeek (const MovementSensor &s) noexcept;
  void executePeekSequence (const MovementSensor &s, MovementCommand &out) noexcept;
  void executeAirStrafe (const MovementSensor &s, MovementCommand &out, bool preferDirectionSwitch, bool tightLanding) noexcept;
  void executeCounterStrafe (const MovementSensor &s, MovementCommand &out) noexcept;

  uint32_t rng_ { 0x9E3779B9u };
  MoveTechnique active_ { MoveTechnique::NormalRun };
  MoveTechnique lastPeek_ { MoveTechnique::None };
  std::array<MoveTechnique, 3> history_ { MoveTechnique::None, MoveTechnique::None, MoveTechnique::None };
  uint8_t historyIdx_ { 0 };

  float techStart_ { 0.0f };
  float techEnd_ { 0.0f };
  float globalCooldownUntil_ { 0.0f };
  float jumpCooldownUntil_ { 0.0f };
  float duckCooldownUntil_ { 0.0f };
  float peekCooldownUntil_ { 0.0f };

  // Continuous physics / smoothness state
  bool prevOnGround_ { true };
  float airTime_ { 0.0f };
  float groundTime_ { 0.0f };
  float peakFallSpeed_ { 0.0f };
  int strafeDir_ { 1 };        // +1 right (D), -1 left (A)
  float strafeSwitchAt_ { 0.0f };
  int peekSide_ { 1 };         // +1 right, -1 left relative to viewYaw
  int peekPhase_ { 0 };        // 0=expose, 1=counter-brake/hold, 2=retreat, 3=re-peek delay
  float peekPhaseUntil_ { 0.0f };
  bool pendingRePeek_ { false };
  float rePeekAt_ { 0.0f };
  bool bhopDropArmed_ { false };
  bool weirdJumpArmed_ { false };
  bool preStrafeReady_ { false };
  int preStrafeDir_ { 1 };
  float smoothFwd_ { 0.0f };
  float smoothSide_ { 0.0f };
  float smoothYawDelta_ { 0.0f };
  float prevSpeed2d_ { 0.0f };

  // Apex Kinetic Bhop / SGS / Post-Shot Escape state
  int bhopConsecutiveHops_ { 0 };
  bool bhopChainActive_ { false };
  float bhopChainUntil_ { 0.0f };
  float postShotEscapeUntil_ { 0.0f };
  float sgsNextPulseAt_ { 0.0f };
  bool sgsHoldingDuck_ { false };

  MovementStats stats_ {};
};

// Fleet-wide manager for all 32 bot slots.
class ProMovementManager {
public:
  void resetAll () noexcept;
  void resetSlot (int slot, uint32_t seed) noexcept;
  void onRoundStart () noexcept;
  MovementCommand update (int slot, const MovementSensor &s) noexcept;
  const ProMovementController *controller (int slot) const noexcept;
  MovementStats aggregateStats () const noexcept;

private:
  std::array<ProMovementController, kMaxSlots> slots_ {};
};

} // namespace rbcc::pro_move
