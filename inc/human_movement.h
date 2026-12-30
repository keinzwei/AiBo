#pragma once
// Single-Authority Unified Human First-Person Movement & Camera Controller.
// Owns ALL bot locomotion, hull-verified path string-pulling, doorway/crate sliding,
// lateral teammate separation, combat footwork, jump/crouch/air-strafe physics,
// first-person corner pie-slicing camera, human mouse kinematics, and 1:1 WASD sync.
// SPDX-License-Identifier: GPL-2.0-or-later

#if defined(YSTL_TESTS)
namespace bot {
class Bot;
struct HumanCommand;
class HumanMovement final {
public:
  static void ResetAll () {}
  static void ResetBot (Bot &) {}
  static void NewRound () {}
  static void Blind (edict_t *, float) {}
  static bool IsBlinded (int) { return false; }
  static bool WantsBhopKnife (int) { return false; }
  static void OnBotShot (int, unsigned) {}
  static void Update (Bot &, HumanCommand &) {}
  static void Status () {}
};
} // namespace bot
#else
namespace bot {
class Bot;
struct HumanCommand;
class HumanMovement final {
public:
  static void ResetAll ();
  static void ResetBot (Bot &bot);
  static void NewRound ();
  static void Blind (edict_t *player, float seconds);
  static bool IsBlinded (int slot);
  static bool WantsBhopKnife (int slot);
  static void OnBotShot (int slot, unsigned weapon);
  static void Update (Bot &bot, HumanCommand &cmd);
  static void Status ();
};
} // namespace bot
#endif
