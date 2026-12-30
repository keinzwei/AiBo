#pragma once
// AiBo 5.5 — UNSHACKLED PURE AUTONOMOUS AI GoldSrc Bridge
// Preserves YSTL_TESTS regression builds untouched while giving AutonomousBrain
// primary decision authority over legacy Arena/FSM rules, emergent map-agnostic
// spatial Q-learning, unified weapon/chat/aim integration, and lifelong mastery.
// SPDX-License-Identifier: GPL-2.0-or-later

#if defined(YSTL_TESTS)
namespace bot {
class Bot;
struct HumanCommand;
class HumanAutonomous final {
public:
  static bool Enabled () { return false; }
  static bool Unshackled () { return false; }
  static bool ControlsMotor (const Bot &) { return false; }
  static bool ShouldPreemptLegacyTask (const Bot &) { return false; }
  static bool ShouldSaveWeapon (const Bot &) { return false; }
  static bool ShouldFakeDefuse (const Bot &, float &) { return false; }
  static bool ShouldFakePlant (const Bot &, float &) { return false; }
  static bool ShouldEcoSave (const Bot &) { return false; }
  static bool ShouldForceBuy (const Bot &) { return false; }
  static bool ShouldBuySniper (const Bot &) { return false; }
  static bool AllowFreeKnife (const Bot &) { return false; }
  static bool SelectAutonomousWeapon (Bot &) { return false; }
  static bool ShouldCrouchJump (const Bot &) { return false; }
  static bool ExpressiveEnabled () { return false; }
  static ystl::String GenerateSelfChosenName () { return {}; }
  static void ObserveHumanNickname (ystl::StringRef) {}
  static void ObserveHumanChat (ystl::StringRef) {}
  static void Start (const char *, uint32_t, const char *) {}
  static void Stop () {}
  static bool Save () { return false; }
  static bool Dirty () { return false; }
  static void NewRound (unsigned) {}
  static void ResetBot (Bot &) {}
  static void BeforeThink (Bot &) {}
  static int AutonomousGoalNode (Bot &) { return -1; }
  static int RetakeGoalNode (Bot &) { return -1; }
  static bool IsHiding (const Bot &) { return false; }
  static bool IsHoldingTacticalSpot (const Bot &) { return false; }
  static bool GetHoldLookTarget (const Bot &, ystl::Vector &) { return false; }
  static void NotifyGoalBlocked (Bot &) {}
  static bool IsPlayingKnifeAnim (const Bot &) { return false; }
  static void ApplyMotor (Bot &, HumanCommand &, ystl::Vector &, bool) {}
  static void ObserveDamage (edict_t *, edict_t *, int, int) {}
  static void ObserveDeath (edict_t *, edict_t *) {}
  static void ObserveRoundEnd (Team) {}
  static void Status () {}
};
} // namespace bot
#else
namespace bot {
class Bot;
struct HumanCommand;

class HumanAutonomous final {
public:
  struct Detail;
  static bool Enabled ();
  static bool Unshackled ();
  static bool ControlsMotor (const Bot &bot);
  static bool ShouldPreemptLegacyTask (const Bot &bot);
  static bool ShouldSaveWeapon (const Bot &bot);
  static bool ShouldFakeDefuse (const Bot &bot, float &bait_duration);
  static bool ShouldFakePlant (const Bot &bot, float &bait_duration);
  static bool ShouldEcoSave (const Bot &bot);
  static bool ShouldForceBuy (const Bot &bot);
  static bool ShouldBuySniper (const Bot &bot);
  static bool AllowFreeKnife (const Bot &bot);
  static bool SelectAutonomousWeapon (Bot &bot);
  static bool ShouldCrouchJump (const Bot &bot);
  static bool ExpressiveEnabled ();
  static ystl::String GenerateSelfChosenName ();
  static void ObserveHumanNickname (ystl::StringRef name);
  static void ObserveHumanChat (ystl::StringRef text);
  static void Start (const char *map, uint32_t environment, const char *data_dir);
  static void Stop ();
  static bool Save ();
  static bool Dirty ();
  static void NewRound (unsigned round_number);
  static void ResetBot (Bot &bot);
  static void BeforeThink (Bot &bot);
  static int AutonomousGoalNode (Bot &bot);
  static int RetakeGoalNode (Bot &bot);
  static bool IsHiding (const Bot &bot);
  static bool IsHoldingTacticalSpot (const Bot &bot);
  static bool GetHoldLookTarget (const Bot &bot, ystl::Vector &out_look_pt);
  static void NotifyGoalBlocked (Bot &bot);
  static bool IsPlayingKnifeAnim (const Bot &bot);
  static void ApplyMotor (Bot &bot, HumanCommand &cmd, ystl::Vector &desired, bool combat_visible);
  static void ObserveDamage (edict_t *victim, edict_t *attacker, int health, int armor);
  static void ObserveDeath (edict_t *killer, edict_t *victim);
  static void ObserveRoundEnd (Team winner);
  static void Status ();
};
} // namespace bot
#endif
