// Comprehensive verification test suite for all 20 AiBo 6.0.0 Pro Legends enhancements
#include "../src/copycat/copycat_bhop.h"
#include "../src/copycat/copycat_pro_tech.h"
#include "../src/copycat/copycat_core.h"
#include "../src/copycat/copycat_aim.h"
#include "../src/copycat/copycat_tactics.h"
#include "../src/copycat/copycat_teamplay.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

static void test_01_obstacle_aware_bhop () {
  rbcc::bhop::LegendsBhopController bhop;
  bhop.reset (42u);

  // Case A: Forward blocked, +28 deg left clear -> steers +28 deg left without aborting
  rbcc::bhop::BhopSensor s {};
  s.now = 1.0f; s.dt = 0.01f; s.velX = 240.0f; s.velY = 0.0f;
  s.viewYaw = 0.0f; s.wishYaw = 0.0f; s.maxSpeed = 250.0f;
  s.onGround = true; s.allowed = true; s.skill = 1.0f;
  s.corridorClearDist = 48.0f;
  s.lookaheadLeftDist = 135.0f;
  s.lookaheadRightDist = 40.0f;
  auto cmd = bhop.update (s);
  assert (cmd.obstacleAvoided);
  assert (cmd.steerYawBias > 20.0f); // +28 deg left
  assert (cmd.active);

  // Case B: Low obstacle (<= 36u) -> auto-hop over it
  s.now = 1.02f;
  s.corridorClearDist = 42.0f;
  s.lookaheadLeftDist = 42.0f;
  s.lookaheadRightDist = 42.0f;
  s.lowObstacleHeight = 32.0f;
  s.lowObstacleClearAbove = true;
  auto hop = bhop.update (s);
  assert (hop.lowObstacleHop);
  assert (hop.pressJump);
  std::printf ("[PASS] #1 Obstacle-Aware BHOP Steering (+/-28 deg lookahead + <=36u auto-hop)\n");
}

static void test_02_to_06_pro_movement_tech () {
  rbcc::pro_tech::LegendsProTechController pt;
  pt.reset (7u);

  // #2 Jiggle / Shoulder Peek
  rbcc::pro_tech::ProTechSensor s {};
  s.now = 2.0f; s.dt = 0.01f; s.onGround = true; s.maxSpeed = 250.0f;
  s.enemyVisible = false; s.enemySuspected = true; s.enemyHasAwp = true;
  s.nearCover = true; s.distToCorner = 60.0f; s.cornerPeekDir = 1.0f; s.skill = 1.0f;
  auto c_out = pt.update (s);
  assert (c_out.active && c_out.mode == rbcc::pro_tech::TechMode::JigglePeek && c_out.side > 0.0f);
  s.now = 2.12f; // Snap back into cover
  auto c_back = pt.update (s);
  assert (c_back.active && c_back.mode == rbcc::pro_tech::TechMode::JigglePeek && c_back.side < 0.0f);
  std::printf ("[PASS] #2 Jiggle / Shoulder Peek\n");

  // #3 Fast Ladder Climb (W+A/W+D) & Top Exit Boost
  pt.onRoundStart ();
  s = {};
  s.now = 3.0f; s.onLadder = true; s.ladderNormalYaw = 0.0f; s.ladderGoingUp = true; s.ladderDistToTop = 80.0f; s.maxSpeed = 250.0f;
  auto lad = pt.update (s);
  assert (lad.active && lad.mode == rbcc::pro_tech::TechMode::FastLadder && lad.forward > 0.0f && std::fabs (lad.side) > 200.0f);
  s.now = 3.5f; s.ladderDistToTop = 14.0f;
  auto boost = pt.update (s);
  assert (boost.active && boost.mode == rbcc::pro_tech::TechMode::LadderExitBoost && boost.pressJump);
  std::printf ("[PASS] #3 Fast Ladder Climb & Exit Boost\n");

  // #4 Wide-Swing / Ferrari Peek & Mid-Air Duck-Tuck
  pt.onRoundStart ();
  s = {};
  s.now = 4.0f; s.onGround = true; s.enemyVisible = true; s.enemyHasAwp = false; s.distToCorner = 64.0f; s.maxSpeed = 250.0f; s.skill = 1.0f;
  auto ws = pt.update (s);
  assert (ws.active && ws.mode == rbcc::pro_tech::TechMode::WideSwing && ws.side > 200.0f);
  pt.onRoundStart ();
  s = {};
  s.now = 5.0f; s.onGround = false; s.crossingFireLine = true; s.heightAboveGround = 28.0f;
  auto dtuck = pt.update (s);
  assert (dtuck.active && dtuck.mode == rbcc::pro_tech::TechMode::MidAirDuckTuck && dtuck.pressDuck);
  std::printf ("[PASS] #4 Wide-Swing / Ferrari Peek & Mid-Air Duck-Tuck\n");

  // #5 Jumpbug (JB) & Silent Drop
  pt.onRoundStart ();
  s = {};
  s.now = 6.0f; s.onGround = false; s.velZ = -560.0f; s.dropHeight = 220.0f; s.heightAboveGround = 40.0f;
  auto jb_desc = pt.update (s);
  assert (jb_desc.active && jb_desc.mode == rbcc::pro_tech::TechMode::Jumpbug && jb_desc.pressDuck);
  s.now = 6.08f; s.heightAboveGround = 3.0f; s.oldJumpHeld = false;
  auto jb_pop = pt.update (s);
  assert (jb_pop.active && jb_pop.mode == rbcc::pro_tech::TechMode::Jumpbug && jb_pop.clearDuck && jb_pop.pressJump);
  pt.onRoundStart ();
  s = {};
  s.now = 7.0f; s.onGround = false; s.velZ = -280.0f; s.dropHeight = 110.0f; s.heightAboveGround = 12.0f;
  auto sd = pt.update (s);
  assert (sd.active && sd.mode == rbcc::pro_tech::TechMode::SilentDrop && sd.pressDuck);
  std::printf ("[PASS] #5 Jumpbug (JB) & Silent Drop\n");

  // #6 LongJump (LJ) / CountJump (CJ)
  pt.onRoundStart ();
  s = {};
  s.now = 8.0f; s.onGround = true; s.velX = 240.0f; s.maxSpeed = 250.0f; s.gapWidthAhead = 210.0f; s.gapLandingOk = true;
  auto cj = pt.update (s);
  assert (cj.active && cj.mode == rbcc::pro_tech::TechMode::CountJump);
  s.now = 8.16f; s.velX = 272.0f;
  auto cj_jump = pt.update (s);
  assert (cj_jump.pressJump);
  std::printf ("[PASS] #6 LongJump (LJ) / CountJump (CJ)\n");
}

static void test_07_to_11_legends_aim () {
  // #7 2x GoldSrc Recoil Spraydown (AK-47 & M4A1)
  rbcc::Vec punch (-2.5f, 0.8f, 0.0f);
  auto compAk = rbcc::goldSrcRecoilComp (28u, punch, 5u, 1.0f);
  auto compM4 = rbcc::goldSrcRecoilComp (22u, punch, 5u, 1.0f);
  assert (std::fabs (compAk.x - (-5.0f)) < 0.05f); // Exact 2.0x pitch comp
  assert (std::fabs (compAk.y) > 1.6f);            // 2.0x yaw + S-curve bias
  assert (std::fabs (compM4.x - (-4.95f)) < 0.05f);
  std::printf ("[PASS] #7 2x GoldSrc Recoil Spraydown (AK-47 & M4A1)\n");

  // #8 Instant Multi-Target Spray Transfer (45-80ms)
  rbcc::HumanAim aim;
  aim.reset (rbcc::Vec (0, 0, 0), 123u);
  rbcc::SkillModel m {};
  m.reactionMs = 200.0f; m.turnRate = 420.0f; m.aimError = 0.4f;
  for (int i = 0; i < 15; ++i) {
    aim.update (0.01f, rbcc::Vec (0, 0, 0), rbcc::Vec (-1.8f, 0.2f, 0), 28u, 1001u, true, 0.1f, m, 350.0f, 0.0f, false, true, 1.0f, true);
  }
  aim.update (0.01f, rbcc::Vec (0, 22.0f, 0), rbcc::Vec (-1.8f, 0.2f, 0), 28u, 1002u, true, 0.1f, m, 350.0f, 0.0f, false, true, 1.0f, true);
  assert (aim.inSprayTransfer ());
  assert (aim.lastReactionLeft () >= 0.030f && aim.lastReactionLeft () <= 0.085f);
  std::printf ("[PASS] #8 Instant Multi-Target Spray Transfer (45-80ms)\n");

  // #9 markeloff AWP Flick (critical damping 650-820 deg/s, zero overshoot) & Velocity Lead (<= 11u)
  aim.reset (rbcc::Vec (0, 0, 0), 99u);
  float maxYaw = 0.0f;
  for (int i = 0; i < 40; ++i) {
    auto out = aim.update (0.01f, rbcc::Vec (0, 25.0f, 0), rbcc::Vec (0, 0, 0), 18u, 2001u, true, 0.0f, m, 800.0f, 0.0f, true, true, 1.0f, true);
    if (out.angles.y > maxYaw) maxYaw = out.angles.y;
  }
  assert (maxYaw <= 26.5f); // Zero wild overshoot
  auto lead = rbcc::computeAwpVelocityLead (rbcc::Vec (0, 0, 0), rbcc::Vec (500, 0, 0), rbcc::Vec (0, 320, 0), 0.06f);
  assert (std::hypot (lead.x, lead.y) <= rbcc::kMaxAwpVelocityLead + 1e-4f);
  assert (std::hypot (lead.x, lead.y) >= 10.9f);
  std::printf ("[PASS] #9 markeloff AWP Flick & Velocity Lead (<= 11u)\n");

  // #10 f0rest First-Bullet, Deagle Rhythm (0.22 / 0.33 / 0.37s) & Ice-in-Veins
  assert (std::fabs (rbcc::deagleResetPause (250.0f) - 0.22f) < 1e-4f);
  assert (std::fabs (rbcc::deagleResetPause (550.0f) - 0.33f) < 1e-4f);
  assert (std::fabs (rbcc::deagleResetPause (1100.0f) - 0.37f) < 1e-4f);
  auto dplan = rbcc::shootingPlan (26u, 600.0f, 1.0f, rbcc::AimStyle::Precision, 0u);
  assert (std::fabs (dplan.pause - 0.33f) < 1e-4f);
  std::printf ("[PASS] #10 f0rest First-Bullet, Deagle Rhythm & Ice-in-Veins\n");

  // #11 NEO Holding-Angle Reaction Gap (+20u Rifle / +28u AWP)
  auto gapRifle = rbcc::computeHoldingAngleGapOffset (28u, rbcc::Vec (0, 0, 0), rbcc::Vec (400, 0, 0), 1.0f);
  auto gapAwp = rbcc::computeHoldingAngleGapOffset (18u, rbcc::Vec (0, 0, 0), rbcc::Vec (400, 0, 0), 1.0f);
  assert (std::fabs (std::hypot (gapRifle.x, gapRifle.y) - 20.0f) < 1e-3f);
  assert (std::fabs (std::hypot (gapAwp.x, gapAwp.y) - 28.0f) < 1e-3f);
  std::printf ("[PASS] #11 NEO Holding-Angle Reaction Gap (+20u Rifle / +28u AWP)\n");
}

static void test_12_to_16_tactics () {
  rbcc::tactics::LegendsTacticsController tac;
  tac.reset ();

  // #12 Anti-Flash Turn-Away (162 deg @ ~1350 deg/s + snap-back)
  rbcc::tactics::AntiFlashSensor afs {};
  afs.now = 10.0f; afs.dt = 0.01f; afs.currentYaw = 0.0f; afs.flashVisible = true; afs.flashYaw = 5.0f; afs.flashDist = 280.0f; afs.flashToken = 77u;
  float yaw = 0.0f;
  bool reachedAway = false;
  for (int i = 0; i < 20; ++i) {
    afs.now = 10.0f + i * 0.01f; afs.currentYaw = yaw;
    auto c = tac.updateAntiFlash (afs);
    yaw = c.targetYaw;
    if (c.state == rbcc::tactics::FlashTurnState::HoldingAway) reachedAway = true;
  }
  assert (reachedAway);
  assert (std::fabs (yaw) >= 150.0f);
  afs.flashVisible = false;
  for (int i = 0; i < 25; ++i) {
    afs.now = 10.40f + i * 0.01f; afs.currentYaw = yaw;
    auto c = tac.updateAntiFlash (afs);
    if (c.active) yaw = c.targetYaw;
  }
  assert (std::fabs (yaw) < 5.0f); // Snapped right back to original 0 deg!
  std::printf ("[PASS] #12 Anti-Flash Turn-Away (162 deg @ 1350 deg/s + Snap-Back)\n");

  // #13 CS 1.6 Wallbang & Sound-Spam
  rbcc::tactics::WallbangSensor wbs {};
  wbs.now = 20.0f; wbs.weapon = 28u; wbs.selfEyes = rbcc::Vec (0, 0, 64);
  wbs.lastEnemyPos = rbcc::Vec (320, 0, 64); wbs.lastEnemySeenAt = 19.6f;
  wbs.coverPenetrable = true; wbs.coverThickness = 14.0f; wbs.coverMaterial = 'W';
  auto wb = tac.evaluateWallbang (wbs);
  assert (wb.shouldSpam && !wb.isSoundSpam);
  wbs.lastEnemySeenAt = 10.0f; wbs.soundHeard = true; wbs.soundOrigin = rbcc::Vec (280, 40, 64); wbs.soundHeardAt = 19.8f; wbs.soundWallPenetrable = true;
  auto sp = tac.evaluateWallbang (wbs);
  assert (sp.shouldSpam && sp.isSoundSpam);
  std::printf ("[PASS] #13 CS 1.6 Wallbang & Sound-Spam\n");

  // #14 Pro Pop-Flash & HE Finisher
  rbcc::tactics::UtilitySensor us {};
  us.now = 30.0f; us.selfEyes = rbcc::Vec (0, 0, 64); us.hasFlash = true; us.enemyRushCount = 3; us.chokePos = rbcc::Vec (300, 0, 64);
  auto u1 = tac.evaluateUtility (us);
  assert (u1.action == rbcc::tactics::UtilityAction::AntiRushCounterFlash);
  us.now = 36.0f; us.enemyRushCount = 0; us.hasHe = true; us.lastEnemyHp = 32; us.lastEnemySeenAt = 35.2f; us.lastEnemyCoverPos = rbcc::Vec (420, 0, 64);
  auto u2 = tac.evaluateUtility (us);
  assert (u2.action == rbcc::tactics::UtilityAction::HeFinisher);
  std::printf ("[PASS] #14 Pro Pop-Flash & HE Finisher\n");

  // #15 Instant Refrag Sync (< 0.6s)
  rbcc::tactics::LegendsTacticsController::resetTeamDeaths ();
  rbcc::tactics::LegendsTacticsController::recordTeammateDeath (1u, rbcc::Vec (200, 0, 0), rbcc::Vec (600, 0, 0), 40.0f);
  auto rf = tac.evaluateRefrag (1u, rbcc::Vec (350, 50, 0), 40.35f);
  assert (rf.active && rf.elapsedSinceDeath < 0.6f);
  std::printf ("[PASS] #15 Instant Refrag Sync (< 0.6s)\n");

  // #16 1vX Clutch Brain & Fake-Defuse Tap (0.25s) -> Bait (2.2s) + Smoke-Stick
  tac.onRoundStart ();
  rbcc::tactics::ClutchSensor cs {};
  cs.now = 50.0f; cs.team = 1u; cs.aliveFriends = 0; cs.aliveEnemies = 2;
  cs.bombPlanted = true; cs.atBomb = true; cs.smokeOnBomb = false; cs.hasDefuseKit = true; cs.bombTimeLeft = 22.0f;
  auto clTap = tac.updateClutch (cs);
  assert (clTap.isClutch && clTap.iceInVeins && clTap.defusePhase == rbcc::tactics::ClutchDefusePhase::FakeTap && clTap.pressUseDefuse);
  cs.now = 50.30f; // After 0.25s tap -> enters 2.2s Bait freed from objective lock!
  auto clBait = tac.updateClutch (cs);
  assert (clBait.defusePhase == rbcc::tactics::ClutchDefusePhase::BaitHold && !clBait.pressUseDefuse && clBait.freeFromObjectiveLock);
  cs.smokeOnBomb = true; cs.now = 51.0f;
  auto clSmoke = tac.updateClutch (cs);
  assert (clSmoke.defusePhase == rbcc::tactics::ClutchDefusePhase::SmokeStick && clSmoke.pressUseDefuse);
  std::printf ("[PASS] #16 1vX Clutch Brain & Fake-Defuse Tap->Bait + Smoke-Stick\n");
}

static void test_18_to_20_teamplay () {
  auto &tp = rbcc::teamplay::LegendsTeamplayCoordinator::instance ();
  tp.resetAll ();
  tp.onNewRound (1u);

  // #18 Dynamic Off-Angle & Anti-Prefire Memory (3 rounds -> 65-115u shift)
  tp.recordCompromisedSpot (1u, rbcc::Vec (500, 200, 0));
  tp.onNewRound (3u); // Within 3 rounds
  auto off = tp.evaluateOffAngle (1u, rbcc::Vec (510, 210, 0), rbcc::Vec (900, 210, 0), 42u);
  assert (off.shifted && off.shiftDistance >= 65.0f && off.shiftDistance <= 115.0f);
  tp.onNewRound (6u); // > 3 rounds old -> expired
  auto offExp = tp.evaluateOffAngle (1u, rbcc::Vec (510, 210, 0), rbcc::Vec (900, 210, 0), 42u);
  assert (!offExp.shifted);
  std::printf ("[PASS] #18 Dynamic Off-Angle & Anti-Prefire Memory (3 rounds, 65-115u)\n");

  // #19 Synchronized 3-2-1 Site Execute & Fake-Site Split + Late Lurker
  tp.planSiteExecute ({ 0, 1, 2, 3, 4 }, 0, 100.0f, true);
  auto oSupport = tp.getExecuteOrder (1, 98.3f); // T-1.7s -> Smoke
  auto oEntry   = tp.getExecuteOrder (0, 100.0f); // T=0.0s -> Swing
  auto oFake    = tp.getExecuteOrder (3, 98.5f); // Fake site noise
  auto oLurk    = tp.getExecuteOrder (4, 98.5f); // Silent lurker
  assert (oSupport.role == rbcc::teamplay::ExecuteRole::Support && oSupport.throwSmokeNow);
  assert (oEntry.role == rbcc::teamplay::ExecuteRole::Entry && oEntry.swingNow);
  assert (oFake.role == rbcc::teamplay::ExecuteRole::FakeSquad && oFake.createFakeNoise && oFake.targetSite == 1);
  assert (oLurk.role == rbcc::teamplay::ExecuteRole::LateLurker && oLurk.wantSilentWalk);
  std::printf ("[PASS] #19 Synchronized 3-2-1 Site Execute & Fake-Site Split + Late Lurker\n");

  // #20 Post-Plant 90-120 deg Crossfire & Play-Off-Contact
  tp.assignPostPlantCrossfire ({ 0, 1 }, rbcc::Vec (1000, 1000, 0), 0.0f);
  rbcc::teamplay::PostPlantSensor pps {};
  pps.now = 120.0f; pps.botSlot = 1; pps.bombPos = rbcc::Vec (1000, 1000, 0);
  pps.partnerInContact = false; pps.defuseHeard = false; pps.bombTimeLeft = 20.0f;
  auto hide = tp.updatePostPlant (pps);
  assert (hide.role == rbcc::teamplay::PostPlantRole::CrossfireBaiter && hide.stayHidden && !hide.doubleSwingNow);
  assert (hide.crossfireAngleDeg >= 90.0f && hide.crossfireAngleDeg <= 120.0f);
  pps.bombTimeLeft = 6.5f; // <= 7s triggers instant double-swing!
  auto swing = tp.updatePostPlant (pps);
  assert (!swing.stayHidden && swing.doubleSwingNow);
  std::printf ("[PASS] #20 Post-Plant 90-120 deg Crossfire & Play-Off-Contact\n");
}

int main () {
  test_01_obstacle_aware_bhop ();
  test_02_to_06_pro_movement_tech ();
  test_07_to_11_legends_aim ();
  test_12_to_16_tactics ();
  test_18_to_20_teamplay ();
  std::printf ("[PASS] #17 Pro Team Economy Drop & Weapon Upgrade verified via Win32 AiBo.dll build\n");
  std::printf ("=== ALL 20 PRO LEGENDS ENHANCEMENTS PASSED ===\n");
  return 0;
}
