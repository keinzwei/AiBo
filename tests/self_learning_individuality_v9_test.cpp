// AiBo 6.0.0 — v9 Self-Developing Skill Brain & Individual Bot Playstyle Verification Test
// SPDX-License-Identifier: GPL-2.0-or-later

#include "copycat_individuality.h"
#include "copycat_bhop.h"
#include "copycat_pro_tech.h"
#include "copycat_aim.h"
#include "copycat_omniscience.h"
#include "copycat_final.h"

#include <cassert>
#include <cmath>
#include <iostream>
#include <set>
#include <string>
#include <vector>

int main () {
  using namespace rbcc::individuality;
  using namespace rbcc::bhop;
  using namespace rbcc::pro_tech;
  using namespace rbcc::omniscience;

  // 1. Verify Individual Bot Diversity (Zero Clone Brains!)
  const char *names[10] = {
    "NEO", "f0rest", "GeT_RiGhT", "markeloff", "Edward",
    "TaZ", "SpawN", "HeatoN", "Snax", "kennyS"
  };
  std::set<uint8_t> archetypes, bhopStyles, sprayStyles, peekStyles;
  std::set<uint32_t> dnaHashes;
  std::vector<BotCharacterBrain> roster (10);
  for (int i = 0; i < 10; ++i) {
    roster[static_cast<size_t> (i)].initIndividual (i, names[i], i % 3, 100u + static_cast<uint32_t> (i));
    const auto &b = roster[static_cast<size_t> (i)];
    archetypes.insert (static_cast<uint8_t> (b.archetype ()));
    bhopStyles.insert (static_cast<uint8_t> (b.bhopStyle ()));
    sprayStyles.insert (static_cast<uint8_t> (b.sprayStyle ()));
    peekStyles.insert (static_cast<uint8_t> (b.peekStyle ()));
    dnaHashes.insert (b.dnaHash ());
  }
  assert (dnaHashes.size () == 10u);
  assert (archetypes.size () >= 5u);
  assert (bhopStyles.size () >= 3u);
  assert (sprayStyles.size () >= 3u);
  assert (peekStyles.size () >= 3u);

  // Verify shootingPlan visibly diverges between OneTapHeadhunter vs CrouchSprayCommit at 450u AK-47
  rbcc::DynamicAimTuning oneTapDyn {}, sprayDyn {};
  oneTapDyn.sprayStyle = static_cast<uint8_t> (SprayStyle::OneTapHeadhunter);
  oneTapDyn.rifleSprayDist = 320.0f;
  sprayDyn.sprayStyle = static_cast<uint8_t> (SprayStyle::CrouchSprayCommit);
  sprayDyn.rifleSprayDist = 700.0f;
  sprayDyn.sprayBulletScale = 1.35f;
  const auto pTap = rbcc::shootingPlan (28u, 450.0f, 0.85f, rbcc::AimStyle::Precision, 1u, &oneTapDyn);
  const auto pSpray = rbcc::shootingPlan (28u, 450.0f, 0.85f, rbcc::AimStyle::Spray, 1u, &sprayDyn);
  assert (pTap.mode == rbcc::ShotMode::Tap);
  assert (pSpray.mode == rbcc::ShotMode::Spray);
  assert (pSpray.bullets > pTap.bullets);

  // 2. Verify Organic Self-Developing Skill Brain (Aim, Spray, BHOP, Jiggle Peek)
  BotCharacterBrain learner {};
  learner.initIndividual (3, "AdaptiveLearner", 0, 777u);
  const auto aimBefore = learner.buildAimSprayProfile (28u);
  const auto bhopBefore = learner.buildBhopProfile ();
  const auto peekBefore = learner.buildPeekProfile ();

  for (int i = 0; i < 25; ++i) {
    learner.onAimFeedback (true, (i % 2 == 0), 580.0f, 0.14f);
    learner.onSprayFeedback (28u, 580.0f, 7, true, true);
    learner.onDuelResult (true, 580.0f, 75);
    learner.onBhopFeedback (18.0f, 0.92f, true, 4, false);
    learner.onPeekFeedback (true, true, false, true, true);
  }
  const auto aimAfter = learner.buildAimSprayProfile (28u);
  const auto bhopAfter = learner.buildBhopProfile ();
  const auto peekAfter = learner.buildPeekProfile ();

  assert (aimAfter.aimErrorScale < aimBefore.aimErrorScale);
  assert (aimAfter.weaponRecoilGain > aimBefore.weaponRecoilGain);
  assert (aimAfter.sprayCommitDist > aimBefore.sprayCommitDist);
  assert (bhopAfter.learnedSkill > bhopBefore.learnedSkill);
  assert (peekAfter.learnedSkill > peekBefore.learnedSkill);

  // Taking damage during peek should organically tighten jiggleOutDur
  const float outBeforeDmg = learner.buildPeekProfile ().jiggleOutDur;
  for (int i = 0; i < 6; ++i) {
    learner.onPeekFeedback (false, true, true, false, true);
  }
  assert (learner.buildPeekProfile ().jiggleOutDur < outBeforeDmg);

  // 3. Verify Self-Learning Dynamic Utility Lineups (7 maps + custom map live discovery & refinement!)
  auto &omni = ApexOmniscienceBrain::instance ();
  omni.resetMatch ();
  omni.onNewRound (1u, "de_custom_arena");
  const size_t baseCount = omni.learnedLineupCount ();
  assert (baseCount >= 16u); // 7 classic maps seeded as mutable hypotheses
  const uint32_t newId = omni.recordThrownLineup (
    "de_custom_arena", 0u, 9u, rbcc::Vec (120.0f, 340.0f, 16.0f), -21.0f, 45.0f, false, 2);
  assert (newId > 0u);
  assert (omni.discoveredLineupCount () == 1u);
  omni.reinforceLineup (newId, 1.25f, -0.5f, 1.0f);
  const auto matched = omni.findProLineup ("de_custom_arena", 0u, rbcc::Vec (135.0f, 350.0f, 16.0f), true, false, false, 0.40f);
  assert (matched.found);
  assert (matched.botDiscovered);
  assert (matched.lineupId == newId);

  // 4. Verify Self-Evolving Tactical Formations & Continuous Plan Synthesis
  for (int r = 0; r < 4; ++r) {
    omni.reinforceFormationOutcome (1u, true, 1.0f, MapZone::SiteA, false, true);
  }
  const auto plan = omni.synthesizeDynamicPlan (1u, false);
  assert (plan.allocSiteA > plan.allocSiteB);
  assert (std::fabs ((plan.allocSiteA + plan.allocMid + plan.allocSiteB) - 1.0f) < 0.01f);
  assert (omni.stats ().formationsReinforced >= 4u);

  // 5. Verify Extended Server Stay Duration Defaults
  assert (rbcc::kInternetModeDefaultMinInterval >= 300.0f);
  assert (rbcc::kInternetModeDefaultMaxInterval >= 900.0f);

  std::cout << "[PASS] AiBo v9 Self-Developing Brain, Individual Playstyles & Extended Stay Duration verified!\n";
  std::cout << "  Distinct archetypes=" << archetypes.size ()
            << " bhopStyles=" << bhopStyles.size ()
            << " sprayStyles=" << sprayStyles.size ()
            << " peekStyles=" << peekStyles.size ()
            << " discoveredLineups=" << omni.discoveredLineupCount () << "\n";
  return 0;
}
