// AiBo v9.3 Triple Audit Verification Test Suite
#include "copycat/copycat_individuality.h"
#include "copycat/copycat_omniscience.h"
#include "copycat/copycat_aim.h"
#include "copycat/copycat_bhop.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>

int main () {
  namespace ind = rbcc::individuality;
  namespace omni = rbcc::omniscience;

  const std::string tmp_dir = "/tmp/aibo_v93_test_data";
  std::filesystem::create_directories (tmp_dir);

  // 1. BotCharacterBrain disk save/load round-trip + bidirectional RL feedback
  {
    ind::BotCharacterBrain b1;
    b1.initIndividual (3, "f0rest", 1, 0xCAFEBABEu);
    const float m0 = b1.aimState ().mastery;
    for (int i = 0; i < 12; ++i) {
      b1.onAimFeedback (true, true, 480.0f, 0.14f);
      b1.onDuelResult (true, 480.0f, 85);
      b1.onSprayFeedback (28u, 480.0f, 4, true, true);
      b1.onBhopFeedback (38.0f, 0.88f, true, 5, false);
    }
    const float m_after_wins = b1.aimState ().mastery;
    assert (m_after_wins > m0);

    // Bidirectional loss/miss feedback should temper mastery organically without collapsing it
    for (int i = 0; i < 6; ++i) {
      b1.onAimFeedback (false, false, 650.0f, 0.34f);
      b1.onDuelResult (false, 650.0f, 0);
    }
    assert (b1.aimState ().duelsLost == 6u);
    assert (b1.aimState ().duelsWon == 12u);

    const std::string bpath = tmp_dir + "/f0rest.brain";
    assert (b1.saveToFile (bpath));

    ind::BotCharacterBrain b2;
    assert (b2.loadFromFile (bpath));
    assert (b2.isInitialized ());
    assert (b2.dnaHash () == b1.dnaHash ());
    assert (b2.archetype () == b1.archetype ());
    assert (b2.bhopStyle () == b1.bhopStyle ());
    assert (b2.sprayStyle () == b1.sprayStyle ());
    assert (b2.peekStyle () == b1.peekStyle ());
    assert (std::fabs (b2.aimState ().mastery - b1.aimState ().mastery) < 1e-4f);
    assert (std::fabs (b2.sprayState ().weaponRecoilMastery[28] - b1.sprayState ().weaponRecoilMastery[28]) < 1e-4f);
    assert (b2.aimState ().duelsWon == 12u && b2.aimState ().duelsLost == 6u);
    assert (b2.bhopState ().hopsLearned == b1.bhopState ().hopsLearned);
    std::cout << "[PASS] 1. BotCharacterBrain disk persistence & bidirectional RL feedback\n";
  }

  // 2. ApexOmniscienceBrain disk save/load round-trip + live reinforceFormationOutcome
  {
    omni::ApexOmniscienceBrain o1;
    o1.onNewRound (1u, "de_dust2");
    const uint32_t lu_id = o1.recordThrownLineup ("de_dust2", 0u, 9u, { -512.0f, 840.0f, 64.0f }, -18.5f, 112.0f, true, 2);
    assert (lu_id != 0u);
    o1.reinforceLineup (lu_id, 1.25f, -0.5f, 0.75f);
    o1.recordRoundOutcome (omni::MapZone::SiteB, true, true);
    o1.reinforceFormationOutcome (1u, true, 1.0f, omni::MapZone::SiteB, true, true);
    o1.reinforceFormationOutcome (0u, false, 0.15f, omni::MapZone::SiteB, true, true);
    assert (o1.stats ().formationsReinforced == 2u);

    const std::string opath = tmp_dir + "/omniscience_v9.dat";
    assert (o1.saveToFile (opath));

    omni::ApexOmniscienceBrain o2;
    const size_t base_count = o2.learnedLineupCount ();
    assert (o2.loadFromFile (opath));
    assert (o2.learnedLineupCount () == base_count + 1u);
    assert (o2.tendencies ().roundsObserved == o1.tendencies ().roundsObserved);
    assert (std::fabs (o2.tendencies ().siteBRushRate - o1.tendencies ().siteBRushRate) < 1e-4f);
    std::cout << "[PASS] 2. ApexOmniscienceBrain disk persistence & live formation RL\n";
  }

  // 3. AK-47/M4A1 unified preferKnifeForBhop (instant Knife, never Pistol, instant PreCornerPrimaryDraw)
  {
    rbcc::ProWeaponSwitchController sw;
    sw.reset ();
    const uint32_t mask = (1u << rbcc::ProWeaponSwitchController::kWeaponAK47) |
                          (1u << rbcc::ProWeaponSwitchController::kWeaponDeagle) |
                          (1u << rbcc::ProWeaponSwitchController::kWeaponKnife);
    // AK-47 (28) with preferKnifeForBhop=true in open lane -> MUST pick Knife directly (even when Deagle is available)
    const auto d1 = sw.evaluate (10.0f, rbcc::ProWeaponSwitchController::kWeaponAK47, mask,
                                 30, 7, false, false, 800.0f, false, 0u,
                                 rbcc::AimStyle::Balanced, false, true, false, nullptr, true, 0x12345u);
    assert (d1.shouldSwitch);
    assert (d1.targetWeapon == rbcc::ProWeaponSwitchController::kWeaponKnife);
    assert (d1.reason == rbcc::SwitchReason::AwpBhopKnifeMobility);

    // Approaching combat corner while holding knife -> MUST instantly return to AK-47
    const auto d2 = sw.evaluate (11.5f, rbcc::ProWeaponSwitchController::kWeaponKnife, mask,
                                 30, 7, false, false, 800.0f, false, 0u,
                                 rbcc::AimStyle::Balanced, false, false, true, nullptr, false, 0x12345u);
    assert (d2.shouldSwitch);
    assert (d2.targetWeapon == rbcc::ProWeaponSwitchController::kWeaponAK47);
    assert (d2.reason == rbcc::SwitchReason::PreCornerPrimaryDraw);

    // Back in open lane 0.5s later -> MUST switch to Knife again with ZERO 5.5s RifleMobilitySprint cooldown!
    const auto d3 = sw.evaluate (12.0f, rbcc::ProWeaponSwitchController::kWeaponAK47, mask,
                                 30, 7, false, false, 800.0f, false, 0u,
                                 rbcc::AimStyle::Balanced, false, true, false, nullptr, true, 0x12345u);
    assert (d3.shouldSwitch);
    assert (d3.targetWeapon == rbcc::ProWeaponSwitchController::kWeaponKnife);
    std::cout << "[PASS] 3. AK-47/M4A1 unified ParkourKnifeFlow Knife switch (zero cooldown, zero pistol)\n";
  }

  // 4. ParkourKnifeFlow slope-safe apex duck-tuck
  {
    rbcc::bhop::LegendsBhopController bhop;
    bhop.reset (0x7777u);
    rbcc::bhop::BhopSensor s {};
    s.now = 10.0f;
    s.dt = 0.01f;
    s.onGround = true;
    s.velX = 250.0f;
    s.velY = 0.0f;
    s.maxSpeed = 250.0f;
    s.viewYaw = 0.0f;
    s.wishYaw = 0.0f;
    s.distToTarget = 1200.0f;
    s.corridorClearDist = 400.0f;
    s.leftWallDist = 180.0f;
    s.rightWallDist = 180.0f;
    s.allowed = true;
    s.urgentRotate = true;
    s.skill = 0.92f;
    s.bhopStyle = static_cast<uint8_t> (ind::BhopStyle::ParkourKnifeFlow);
    s.eagerness = 0.95f;
    s.knifeOutTendency = 0.95f;

    // Trigger hop 1 (odd consecutiveHops_ = 1)
    for (int i = 0; i < 40; ++i) {
      s.now += 0.01f;
      auto cmd = bhop.update (s);
      if (cmd.pressJump) break;
    }

    // Mid-air at apex (height=28u, velZ=20) -> should duck-tuck
    s.onGround = false;
    s.heightAboveGround = 28.0f;
    s.velZ = 20.0f;
    s.now += 0.02f;
    const auto apex_cmd = bhop.update (s);
    assert (apex_cmd.pressDuck);

    // Approaching uphill slope (height=18u, velZ=-40) -> MUST release duck early!
    s.heightAboveGround = 18.0f;
    s.velZ = -40.0f;
    s.now += 0.02f;
    const auto slope_cmd = bhop.update (s);
    assert (!slope_cmd.pressDuck && slope_cmd.clearDuck);
    std::cout << "[PASS] 4. ParkourKnifeFlow slope-safe apex duck-tuck\n";
  }

  std::filesystem::remove_all (tmp_dir);
  std::cout << "ALL v9.3 TRIPLE AUDIT TESTS PASSED!\n";
  return 0;
}
