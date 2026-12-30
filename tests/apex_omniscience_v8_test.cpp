// Unit tests for AiBo 6.0.0 — APEX OMNISCIENCE Grandmaster Intelligence Engine (v8)
// Verifies all 6 fair human-perception Grandmaster AI modules.
#include "copycat/copycat_omniscience.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace rbcc::omniscience;

static void testSharedBlackboardCommsDelayAndFastRotate () {
  auto &brain = ApexOmniscienceBrain::instance ();
  brain.resetMatch ();
  brain.onNewRound (1u, "de_dust2");

  // Reporter spots enemy #1 with C4 at Site A at t = 10.0s
  brain.postCallout (1u, 0, 1001u, { 1200.0f, 1800.0f, 0.0f }, MapZone::SiteA, true, false, 10.0f);

  // Immediately at t = 10.10s (before 0.35s human radio comms delay), teammates do NOT have the callout yet!
  const auto early = brain.queryBlackboard (1u, 10.10f);
  assert (early.enemiesAtA == 0);
  assert (!early.c4Spotted);
  assert (!early.triggerFastRotateA);

  // At t = 10.80s (after 0.35-0.65s comms delay), callout propagates and C4 sighting triggers Fast-Rotate A!
  const auto ready = brain.queryBlackboard (1u, 10.80f);
  assert (ready.enemiesAtA == 1);
  assert (ready.c4Spotted);
  assert (ready.c4Zone == MapZone::SiteA);
  assert (ready.triggerFastRotateA);

  // Separate team (T = 0) must NOT see CT (1) blackboard!
  const auto otherTeam = brain.queryBlackboard (0u, 10.80f);
  assert (otherTeam.enemiesAtA == 0);
  assert (!otherTeam.c4Spotted);

  // Stale callout (> 6.5s later) expires cleanly
  const auto stale = brain.queryBlackboard (1u, 20.0f);
  assert (stale.enemiesAtA == 0);
  assert (!stale.triggerFastRotateA);

  std::printf ("[PASS] v8.1 Shared Tactical Blackboard (comms delay + Fast-Rotate + team isolation)\n");
}

static void testCrossRoundCounterStratting () {
  auto &brain = ApexOmniscienceBrain::instance ();
  brain.resetMatch ();

  // Enemy repeatedly rushes Site B for 4 rounds
  for (int r = 0; r < 4; ++r) {
    brain.recordRoundOutcome (MapZone::SiteB, false, true);
  }
  const auto ctForm = brain.selectCtFormation ();
  assert (ctForm == CtFormation::StackB_1_1_3);

  // Now enemy spams Mid AWP for 4 rounds
  brain.resetMatch ();
  for (int r = 0; r < 4; ++r) {
    brain.recordRoundOutcome (MapZone::Mid, true, false);
  }
  const auto ctFormMid = brain.selectCtFormation ();
  assert (ctFormMid == CtFormation::MidControl_1_2_2);

  // T-side anti-eco adaptation
  const auto tEco = brain.selectTStrategy (true);
  assert (tEco == TStrategy::AntiEcoTradePack);

  std::printf ("[PASS] v8.2 Cross-Round Adaptive Counter-Stratting (CT stack & T anti-eco)\n");
}

static void testProUtilityLineups () {
  auto &brain = ApexOmniscienceBrain::instance ();
  brain.resetMatch ();

  // de_dust2 T Xbox smoke lineup spot: (-420, -280, 128)
  const auto m = brain.findProLineup ("de_dust2", 0u, { -475.0f, -755.0f, 128.0f }, true, false, false);
  assert (m.found);
  assert (m.grenadeType == 9u);

  // Wrong grenade or far away -> no match
  const auto noMatch = brain.findProLineup ("de_dust2", 0u, { 5000.0f, 5000.0f, 0.0f }, true, true, true);
  assert (!noMatch.found);

  std::printf ("[PASS] v8.3 Map-Specific Pro Utility Lineups (de_dust2 verified)\n");
}

static void testPieSlicePreAim () {
  auto &brain = ApexOmniscienceBrain::instance ();
  PieSliceInput in {};
  in.baseYaw = 90.0f;
  // Center is short wall (110u), +28 deg (index 3) is deep open corridor (640u, uncleared)
  in.rayDistances = { 120.0f, 180.0f, 110.0f, 640.0f, 200.0f };
  in.rayCleared = { false, false, true, false, false };

  const auto out = brain.computePieSlicePreAim (in);
  assert (out.hasPriorityAngle);
  assert (out.chosenRayIndex == 3);
  assert (std::fabs (out.preAimYaw - 118.0f) < 0.01f);

  std::printf ("[PASS] v8.4 3D Geometric Angle-Clearing (Pie-Slicing Pre-Aim)\n");
}

static void testCoordinatedDefuserAndMacroBrain () {
  auto &brain = ApexOmniscienceBrain::instance ();
  brain.resetMatch ();
  brain.onNewRound (3u, "de_inferno");

  // Slot 2 has a defuse kit and is close -> must be chosen over slot 1 without kit
  std::vector<DefuseRoleInput> cands {
    { 1, false, 100, 120.0f },
    { 2, true, 85, 220.0f },
    { 3, false, 100, 400.0f }
  };
  const int chosen = brain.assignPrimaryDefuser (cands);
  assert (chosen == 2);

  // Macro: Slot 2 near C4 with enough time -> CommitDefuse
  MacroSensor sDef {};
  sDef.now = 50.0f;
  sDef.team = 1u;
  sDef.botSlot = 2;
  sDef.aliveFriends = 2;
  sDef.aliveEnemies = 1;
  sDef.health = 85;
  sDef.bombPlanted = true;
  sDef.bombTimeLeft = 18.0f;
  sDef.hasDefuseKit = true;
  sDef.distToBomb = 72.0f;
  assert (brain.evaluateMacro (sDef) == MacroCall::CommitDefuse);

  // Macro: Slot 1 nearby while Slot 2 defuses -> EscortDefuser
  MacroSensor sEsc = sDef;
  sEsc.botSlot = 1;
  sEsc.hasDefuseKit = false;
  sEsc.distToBomb = 180.0f;
  assert (brain.evaluateMacro (sEsc) == MacroCall::EscortDefuser);

  // Macro: round_over with live enemy -> HuntExitFrag (no freeze!)
  MacroSensor sExit {};
  sExit.roundOver = true;
  sExit.aliveEnemies = 2;
  assert (brain.evaluateMacro (sExit) == MacroCall::HuntExitFrag);

  // Macro: Hopeless 1v4 CT retake with AWP and 8s left without kit -> SmartSave
  MacroSensor sSave {};
  sSave.team = 1u;
  sSave.botSlot = 4;
  sSave.aliveFriends = 0;
  sSave.aliveEnemies = 4;
  sSave.hasValuableWeapon = true;
  sSave.bombPlanted = true;
  sSave.bombTimeLeft = 8.0f;
  sSave.hasDefuseKit = false;
  sSave.distToBomb = 900.0f;
  assert (brain.evaluateMacro (sSave) == MacroCall::SmartSave);

  std::printf ("[PASS] v8.5 Coordinated CT Defuser & v8.6 Macro Risk-Reward Brain\n");
}

int main () {
  testSharedBlackboardCommsDelayAndFastRotate ();
  testCrossRoundCounterStratting ();
  testProUtilityLineups ();
  testPieSlicePreAim ();
  testCoordinatedDefuserAndMacroBrain ();
  std::printf ("ALL APEX OMNISCIENCE v8 UNIT TESTS PASSED!\n");
  return 0;
}
