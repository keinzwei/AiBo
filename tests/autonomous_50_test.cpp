// AiBo 5.0 — FULL AUTONOMOUS AI Verification Suite (All 6 Pillars + Persistence)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../src/copycat/copycat_autonomous.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

using namespace rbcc;
using namespace rbcc::aibo5;

static WorldObservation makeObs (float now, uint8_t team, bool enemyVis, uint32_t oppToken, Vec selfPos, Vec enemyPos, Vec enemyVel) {
  WorldObservation obs {};
  obs.now = now;
  obs.dt = 0.016f;
  obs.team = team;
  obs.roundPhase = 1u;
  obs.aliveAllies = 5u;
  obs.aliveEnemies = 5u;
  obs.health = 100.0f;
  obs.armor = 100.0f;
  obs.money = 4500.0f;
  obs.ammoRatio = 1.0f;
  obs.hasPrimary = true;
  obs.hasUtility = true;
  obs.enemyVisible = enemyVis;
  obs.enemyDistance = distance (selfPos, enemyPos);
  obs.enemyYawDelta = 8.0f;
  obs.roundElapsed = 24.0f;
  obs.opponentToken = oppToken;
  obs.selfPos = selfPos;
  obs.enemyPos = enemyPos;
  obs.enemyVel = enemyVel;
  obs.objectivePos = Vec (1200.0f, 800.0f, 0.0f);
  return obs;
}

int main () {
  // ==========================================================================
  // 1. Pillar 1: Autonomous Decision & Goal Generation
  // ==========================================================================
  {
    AutonomousGoalGenerator gen;
    uint32_t rng = 0x1001u;
    const auto obs = makeObs (10.0f, 0u, false, 0u, Vec (0, 0, 0), Vec (600, 100, 0), Vec (0, 0, 0));
    StateVec st {};
    GoalVec memBias { 0.7f, 0.4f, 0.8f, 0.5f, 0.3f, 0.6f, 0.2f, 0.2f };

    const auto cands = gen.generateCandidates (obs, st, memBias, 0.30f, rng);
    assert (cands.size () == 6u);
    for (const auto &g : cands) {
      assert (!g.emergentLabel.empty ());
      assert (g.urgency >= 0.1f && g.urgency <= 1.0f);
    }

    const size_t initStrats = gen.strategyCount ();
    gen.selectOrSynthesizeStrategy (1u, 0.30f, 0.75f, rng);
    assert (gen.strategyCount () == initStrats + 1u);
    gen.advancePhase (50.0f);
    assert (gen.activeStrategy ().activePhase >= 1u);
    std::printf ("[PASS] Pillar 1 Autonomous Goal & Strategy Generation: candidates=%zu strategies=%zu sample='%s'\n",
      cands.size (), gen.strategyCount (), cands[0].emergentLabel.c_str ());
  }

  // ==========================================================================
  // 2. Pillar 2: Advanced World Model & Predictive Planning
  // ==========================================================================
  {
    PredictiveWorldModel wm;
    const auto obsVis = makeObs (20.0f, 1u, true, 0xABC1u, Vec (0, 0, 0), Vec (400, 0, 0), Vec (120, 0, 0));
    wm.updateBelief (obsVis);
    EnemyBelief bel {};
    assert (wm.getEnemyBelief (0xABC1u, bel));
    const Vec predPos = bel.predictPos (21.0f);
    assert (predPos.x > 440.0f && predPos.x < 520.0f);

    // Train world model so action 2 predicts high reward (+1.2) and low risk (0.15)
    StateVec s0 {}, s1 {};
    s0[0] = 0.9f; s0[4] = 1.0f; s0[12] = 1.0f;
    s1 = s0; s1[13] = 0.8f;
    float firstErr = 0.0f, lastErr = 0.0f;
    for (int i = 0; i < 80; ++i) {
      const float e = wm.train (s0, 2u, s1, 1.2f, 0.15f, 0.03f);
      wm.train (s0, 0u, s1, -0.9f, 0.85f, 0.03f);
      if (i == 0) firstErr = e;
      lastErr = e;
    }
    const auto pGood = wm.predict (s0, 2u);
    const auto pBad = wm.predict (s0, 0u);
    assert (pGood.predictedReward > pBad.predictedReward + 0.8f);
    assert (pGood.predictedRisk < pBad.predictedRisk - 0.25f);
    assert (lastErr <= firstErr + 0.05f);

    std::vector<AutonomousGoal> goals (2);
    goals[0].intent.fill (0.1f); goals[0].intent[0] = 0.95f;
    goals[1].intent.fill (0.1f); goals[1].intent[2] = 0.95f;
    std::array<float, kActionDim> priors {};
    priors.fill (1.0f / static_cast<float> (kActionDim));
    const auto plan = wm.plan (s0, goals, priors, 0.35f, 0.10f, 4u);
    assert (plan.chosenGoalIndex == 1u);
    assert (plan.chosenActionIndex == 2u);
    assert (plan.simulatedSteps == 4u);
    std::printf ("[PASS] Pillar 2 Predictive World Model & Rollout Planning: goodR=%.3f badR=%.3f chosenAction=%u rollouts=%u\n",
      static_cast<double> (pGood.predictedReward), static_cast<double> (pBad.predictedReward),
      plan.chosenActionIndex, wm.rollouts ());
  }

  // ==========================================================================
  // 3. Pillar 3: Open-Ended Skill Discovery (MAP-Elites)
  // ==========================================================================
  {
    OpenEndedSkillEngine skills;
    uint32_t rng = 0x3003u;
    const size_t initCells = skills.occupiedCells ();
    assert (initCells >= 1u);

    GoalVec g { 0.8f, 0.5f, 0.7f, 0.6f, 0.4f, 0.3f, 0.2f, 0.1f };
    for (int i = 0; i < 30; ++i) {
      g[i % kGoalDim] = static_cast<float> ((i * 37) % 100) / 100.0f;
      skills.synthesizeSkill (g, rng);
    }
    assert (skills.occupiedCells () > initCells);
    assert (skills.totalCrossovers () > 0u);

    const auto &sel = skills.selectSkill (g, 0.25f, rng);
    const uint32_t selId = sel.id;
    const auto motor = skills.evaluateSkill (sel, 0.2f);
    assert (motor.aggressionScale >= 0.5f && motor.aggressionScale <= 1.4f);

    for (int i = 0; i < 6; ++i) skills.recordOutcome (selId, 1.1f, true, rng);
    assert (skills.promotedCount () >= 1u);

    const uint32_t mutantId = skills.mutateSkillById (selId, rng);
    assert (mutantId != 0u && mutantId != selId);
    assert (skills.totalMutations () >= 1u);
    std::printf ("[PASS] Pillar 3 Open-Ended Skill Discovery: occupied=%zu/64 promoted=%zu crossovers=%u mutations=%u\n",
      skills.occupiedCells (), skills.promotedCount (), skills.totalCrossovers (), skills.totalMutations ());
  }

  // ==========================================================================
  // 4. Pillar 4: Reinforcement Learning & Meta-Learning
  // ==========================================================================
  {
    ActorCriticMetaLearner learner;
    uint32_t rng = 0x4004u;
    StateVec s {}, sNext {};
    s[0] = 0.85f; s[4] = 1.0f; s[10] = 0.4f; s[12] = 1.0f;
    sNext = s; sNext[0] = 0.80f;

    const float pBefore = learner.policyProbs (s)[3];
    for (int i = 0; i < 45; ++i) {
      learner.learnOnline (s, 3u, 1.0f, sNext, false);
      learner.learnOnline (s, 1u, -0.8f, sNext, true);
    }
    learner.consolidateAndMetaAdapt (rng, 16u);
    const float pAfter = learner.policyProbs (s)[3];
    assert (pAfter > pBefore + 0.10f);
    assert (learner.rlUpdates () == 90u);
    assert (learner.metaUpdates () == 1u);

    // Test MAML fast adaptation to a novel map
    learner.fastAdaptToNewMap ();
    assert (learner.hyperparams ().explorationTemp >= 0.45f);
    std::printf ("[PASS] Pillar 4 Actor-Critic RL & Meta-Learning: p(a=3) %.3f->%.3f rl=%u meta=%u\n",
      static_cast<double> (pBefore), static_cast<double> (pAfter), learner.rlUpdates (), learner.metaUpdates ());
  }

  // ==========================================================================
  // 5. Pillar 5: Long-Term Memory & Adaptive Intelligence
  // ==========================================================================
  {
    EpisodicSemanticMemory mem;
    mem.setMap ("de_dust2");
    assert (mem.isNovelMap ());

    StateVec s {};
    s[0] = 0.8f; s[4] = 1.0f; s[12] = 1.0f; s[13] = 0.7f;
    GoalVec winningFlank { 0.1f, 0.3f, 0.95f, 0.8f, 0.2f, 0.4f, 0.2f, 0.1f };
    for (int i = 0; i < 6; ++i) {
      mem.storeEpisode (s, 1u, winningFlank, 5u, 0xFACE1u, 1.2f, 0.5f);
    }
    float conf = 0.0f;
    const auto recalled = mem.recallGoalBias (s, 0xFACE1u, &conf);
    assert (conf > 0.45f);
    assert (recalled[2] > 0.70f); // Strongly recalls StealthFlank

    // Observe aggressive rusher vs passive camper
    const auto rushObs = makeObs (30.0f, 1u, true, 0xAA01u, Vec (0, 0, 0), Vec (220, 0, 0), Vec (245, 0, 0));
    const auto campObs = makeObs (30.0f, 1u, true, 0xBB02u, Vec (0, 0, 0), Vec (1400, 0, 0), Vec (5, 0, 0));
    for (int i = 0; i < 12; ++i) {
      mem.observeOpponent (0xAA01u, rushObs, false, true);
      mem.observeOpponent (0xBB02u, campObs, true, true);
    }
    const auto counterRush = mem.opponentCounterBias (0xAA01u);
    const auto counterCamp = mem.opponentCounterBias (0xBB02u);
    assert (counterRush[6] > counterCamp[6]); // AnchorHold higher vs rusher
    assert (counterCamp[2] > counterRush[2]); // StealthFlank higher vs camper

    // Map adaptation on new map
    mem.updateMapSector (Vec (300, 400, 0), +0.35f, -0.10f, -0.8f);
    assert (mem.sectorDanger (Vec (300, 400, 0)) > 0.55f);
    mem.setMap ("de_inferno_brand_new");
    assert (mem.isNovelMap ());
    std::printf ("[PASS] Pillar 5 Long-Term Memory & Adaptive Intelligence: episodes=%zu conf=%.3f rushAnchor=%.3f campFlank=%.3f\n",
      mem.episodeCount (), static_cast<double> (conf), static_cast<double> (counterRush[6]), static_cast<double> (counterCamp[2]));
  }

  // ==========================================================================
  // 6. Pillar 6: Autonomous Self-Evaluation
  // ==========================================================================
  {
    SelfEvaluationEngine eval;
    DecisionTrace t1 {};
    t1.predictedReward = 0.9f;
    t1.actualReward = -1.1f;
    t1.healthAtDecision = 90.0f;
    t1.goalIntent[0] = 0.8f;
    const auto d1 = eval.evaluateDecision (t1, 0.8f, 0.3f);
    assert (d1.primaryCause == FailureCause::WorldModelError);
    assert (d1.boostWorldModelTraining);
    assert (d1.regret > 1.5f);

    DecisionTrace t2 {};
    t2.predictedReward = -0.3f;
    t2.actualReward = -0.7f;
    t2.healthAtDecision = 20.0f;
    t2.goalIntent[0] = 0.85f;
    const auto d2 = eval.evaluateDecision (t2, 0.3f, 0.3f);
    assert (d2.primaryCause == FailureCause::LowResource);
    assert (d2.riskAversionDelta > 0.0f);

    DecisionTrace t3 {};
    t3.predictedReward = -0.4f;
    t3.actualReward = -0.8f;
    t3.healthAtDecision = 85.0f;
    t3.enemyVisible = true;
    t3.skillId = 7u;
    const auto d3 = eval.evaluateDecision (t3, 0.4f, 0.3f);
    assert (d3.primaryCause == FailureCause::SkillMismatch);
    assert (d3.mutateCurrentSkill && d3.skillToMutate == 7u);
    std::printf ("[PASS] Pillar 6 Autonomous Self-Evaluation: evals=%u corrections=%u regret=%.3f calibErr=%.3f\n",
      eval.evaluations (), eval.correctionsApplied (), static_cast<double> (eval.avgRegret ()), static_cast<double> (eval.calibrationError ()));
  }

  // ==========================================================================
  // 7. End-to-End Unified Brain + Binary Persistence & Corruption Check
  // ==========================================================================
  {
    AutonomousBrain brain;
    brain.startMap ("de_dust2", 0x50505050u);

    for (uint32_t r = 1; r <= 5; ++r) {
      brain.newRound (r);
      for (int step = 0; step < 6; ++step) {
        const float now = static_cast<float> (r * 30 + step);
        const auto obs0 = makeObs (now, 0u, step >= 3, 0xE001u, Vec (step * 50.0f, 0, 0), Vec (500, 20, 0), Vec (-100, 0, 0));
        const auto dec = brain.think (0, obs0);
        assert (dec.skillId > 0u);
        assert (dec.autonomyScore >= 0.90f);
        if (step == 4) brain.observeDamage (0, 0xE001u, 45.0f, 30.0f, &obs0);
        if (step == 5) brain.observeKillOrDeath (0, 0xE001u, (r % 2 == 1), &obs0);
      }
      std::array<uint8_t, kMaxBots> teams {};
      std::array<bool, kMaxBots> active {};
      teams[0] = 0u; active[0] = true;
      brain.observeRoundEnd (r % 2 == 1 ? 0u : 1u, teams, active);
    }

    const auto tBefore = brain.telemetry ();
    assert (tBefore.goalsGenerated >= 5u);
    assert (tBefore.worldModelSteps > 0u);
    assert (tBefore.worldRollouts > 0u);
    assert (tBefore.rlUpdates > 0u);
    assert (tBefore.metaUpdates == 5u);
    assert (tBefore.episodicMemories >= 5u);
    assert (tBefore.trackedOpponents >= 1u);
    assert (tBefore.selfEvaluations >= 5u);

    const std::string brainFile = "/tmp/aibo5_test_brain.bin";
    std::string err;
    assert (brain.save (brainFile, err));
    assert (!brain.dirty ());

    AutonomousBrain reloaded;
    reloaded.startMap ("de_dust2", 0x50505050u);
    assert (reloaded.load (brainFile, err));
    const auto tAfter = reloaded.telemetry ();
    assert (tAfter.worldModelSteps == tBefore.worldModelSteps);
    assert (tAfter.rlUpdates == tBefore.rlUpdates);
    assert (tAfter.metaUpdates == tBefore.metaUpdates);
    assert (tAfter.episodicMemories == tBefore.episodicMemories);
    assert (tAfter.trackedOpponents == tBefore.trackedOpponents);
    assert (tAfter.selfEvaluations == tBefore.selfEvaluations);

    // Verify checksum rejects corrupted files
    {
      std::fstream f (brainFile, std::ios::binary | std::ios::in | std::ios::out);
      f.seekp (20);
      char bad = 0x5A;
      f.write (&bad, 1);
    }
    AutonomousBrain badBrain;
    assert (!badBrain.load (brainFile, err));
    std::remove (brainFile.c_str ());

    std::printf ("[PASS] End-to-End AiBo 5.0 Brain & Persistence: goals=%u worldSteps=%u skills=%zu rl=%u meta=%u episodes=%zu selfEvals=%u\n",
      tAfter.goalsGenerated, tAfter.worldModelSteps, tAfter.discoveredSkills,
      tAfter.rlUpdates, tAfter.metaUpdates, tAfter.episodicMemories, tAfter.selfEvaluations);
  }

  // ==========================================================================
  // 8. AiBo 5.1 Unshackled: Fake Defuse, Fake Plant, Save Weapon, Economy & Full Motor Authority
  // ==========================================================================
  {
    AutonomousBrain unshackledBrain;
    unshackledBrain.startMap ("de_nuke_unseen", 0x51515151u);
    unshackledBrain.newRound (1u);

    // 8a. Autonomous Save Weapon (CT 1v4, low HP, bomb late, has primary)
    auto saveObs = makeObs (60.0f, 1u, false, 0xD001u, Vec (200, 200, 0), Vec (900, 200, 0), Vec (0, 0, 0));
    saveObs.aliveAllies = 1u;
    saveObs.aliveEnemies = 4u;
    saveObs.health = 32.0f;
    saveObs.hasPrimary = true;
    saveObs.bombPlanted = true;
    saveObs.bombElapsed = 27.0f;
    const auto saveDec = unshackledBrain.think (0, saveObs, true);
    assert (saveDec.objectiveAction == ObjectiveAction::SaveWeapon);
    assert (saveDec.preemptLegacyTask);
    assert (saveDec.motor.authorityWeight >= 0.99f);
    assert (saveDec.motor.allowOffGraphSteer);

    // 8b. Autonomous Fake Defuse (CT post-plant, early bomb timer, enemy heard nearby)
    auto fakeDefObs = makeObs (90.0f, 1u, false, 0xD002u, Vec (1100, 780, 0), Vec (1400, 780, 0), Vec (0, 0, 0));
    fakeDefObs.aliveAllies = 2u;
    fakeDefObs.aliveEnemies = 2u;
    fakeDefObs.health = 95.0f;
    fakeDefObs.bombPlanted = true;
    fakeDefObs.bombElapsed = 10.0f;
    fakeDefObs.heardEnemy = true;
    fakeDefObs.enemyDistance = 300.0f;
    const auto fakeDefDec = unshackledBrain.think (1, fakeDefObs, true);
    assert (fakeDefDec.objectiveAction == ObjectiveAction::FakeDefuse);
    assert (fakeDefDec.fakeBaitDuration >= 0.35f && fakeDefDec.fakeBaitDuration <= 0.70f);

    // 8c. Autonomous Economy Planner (EcoSave vs FullBuy vs SniperInvest)
    auto ecoObs = makeObs (5.0f, 0u, false, 0u, Vec (0, 0, 0), Vec (1000, 0, 0), Vec (0, 0, 0));
    ecoObs.money = 1600.0f;
    ecoObs.teamAvgMoney = 1800.0f;
    ecoObs.hasPrimary = false;
    const auto ecoPlan = unshackledBrain.planEconomy (0, ecoObs);
    assert (ecoPlan.saveForNextRound);

    ecoObs.money = 4600.0f;
    ecoObs.teamAvgMoney = 4800.0f;
    const auto fullPlan = unshackledBrain.planEconomy (0, ecoObs);
    assert (fullPlan.action == EconomyAction::FullBuy || fullPlan.action == EconomyAction::SniperInvest);

    const auto tel = unshackledBrain.telemetry ();
    assert (tel.saveDecisions >= 1u);
    assert (tel.fakeObjectives >= 1u);
    assert (tel.ecoPlans >= 2u);
    assert (tel.legacyPreemptions >= 1u);
    std::printf ("[PASS] AiBo 5.1 Unshackled Authority: saves=%u fakes=%u ecoPlans=%u preempts=%u motorAuth=%.2f\n",
      tel.saveDecisions, tel.fakeObjectives, tel.ecoPlans, tel.legacyPreemptions,
      static_cast<double> (saveDec.motor.authorityWeight));
  }

  // ==========================================================================
  // 9. AiBo 5.2: Autonomous Identity, Online Human-Adaptive Chat & Emergent CS 1.6 Affordances
  // ==========================================================================
  {
    AutonomousBrain b52;
    b52.startMap ("de_dust2", 0x52525252u);
    b52.newRound (1u);

    // 9a. Self-chosen unique names + learning from human player names
    b52.observeHumanName ("Keinzwei");
    b52.observeHumanName ("SawahanPro");
    const std::string n1 = b52.generateSelfChosenName ();
    const std::string n2 = b52.generateSelfChosenName ();
    assert (!n1.empty () && !n2.empty () && n1 != n2);

    // 9b. Online human chat learning
    b52.observeHumanChat ("gg nice ace bro clean shots");
    b52.observeHumanChat ("watch long they rushing fast");
    assert (b52.chatEngine ().humanSamplesLearned () == 2u);

    // 9c. Emergent CS 1.6 Affordance RL: train policy via intrinsic reward (safe Ace -> Spraypaint wins; unsafe -> punished)
    CS16AffordancePolicy affPol;
    uint32_t rng = 0x5252u;
    const auto safeAceFeat = CS16AffordancePolicy::extractFeatures (5u, false, 1200.0f, true, 90.0f, 8000.0f, false, 0.95f, 0.90f, 0.85f);
    const auto unsafeFeat = CS16AffordancePolicy::extractFeatures (2u, true, 180.0f, false, 50.0f, 3000.0f, false, 0.70f, 0.50f, 0.85f);
    for (int i = 0; i < 60; ++i) {
      affPol.reinforce (safeAceFeat, CS16Affordance::Spraypaint, 1.35f, 0.08f);
      affPol.reinforce (safeAceFeat, CS16Affordance::None, -0.25f, 0.08f);
      affPol.reinforce (unsafeFeat, CS16Affordance::Spraypaint, -1.40f, 0.08f);
      affPol.reinforce (unsafeFeat, CS16Affordance::None, 0.60f, 0.08f);
    }
    int safeSprays = 0, unsafeSprays = 0;
    for (int i = 0; i < 40; ++i) {
      if (affPol.selectAffordance (safeAceFeat, 0.25f, rng) == CS16Affordance::Spraypaint) ++safeSprays;
      if (affPol.selectAffordance (unsafeFeat, 0.25f, rng) == CS16Affordance::Spraypaint) ++unsafeSprays;
    }
    assert (safeSprays > unsafeSprays + 15);

    // 9d. End-to-end bot achieves Triple Kill / Ace in live brain -> triggers autonomous expressive chat & affordance updates
    bool gotChat = false;
    for (int k = 0; k < 5; ++k) {
      auto obsKill = makeObs (20.0f + k * 4.0f, 0u, false, 0xF001u + static_cast<uint32_t> (k), Vec (100, 100, 0), Vec (1400, 100, 0), Vec (0, 0, 0));
      b52.observeKillOrDeath (0, 0xF001u + static_cast<uint32_t> (k), true, &obsKill);
      const auto dec = b52.think (0, obsKill, true);
      if (!dec.autonomousChat.empty ()) gotChat = true;
    }
    assert (b52.botIdentity (0).roundKills == 5u);
    assert (b52.botIdentity (0).aces == 1u);
    assert (gotChat || b52.telemetry ().autonomousChats >= 1u);

    // 9e. Save & reload v520 binary persistence including AffordancePolicy
    const std::string p52 = "/tmp/aibo52_test_brain.bin";
    std::string err;
    assert (b52.save (p52, err));
    AutonomousBrain b52Reload;
    assert (b52Reload.load (p52, err));
    assert (b52Reload.telemetry ().affordanceUpdates == b52.telemetry ().affordanceUpdates);
    std::remove (p52.c_str ());

    std::printf ("[PASS] AiBo 5.2 Identity, Chat & CS1.6 Affordances: names=('%s','%s') safeSprays=%d/40 unsafeSprays=%d/40 aces=%u chats=%u\n",
      n1.c_str (), n2.c_str (), safeSprays, unsafeSprays, b52.botIdentity (0).aces, b52.telemetry ().autonomousChats);
  }


  // =========================================================================
  // TEST 10: AiBo 5.2.1 Fixes (Map-Aware Nav, C4 Duty, Anti-Flashlight-Spam,
  //          Autonomous Weapon RL & Double-Duck/Crouch-Jump)
  // =========================================================================
  {
    AutonomousBrain b521;
    b521.reset (0x5210F101u);
    b521.startMap ("de_dust2", 0x521u);
    b521.newRound (1u);

    // 1. Map-aware navigation from T-Spawn (0,0,0) toward Bombsite A (2400,1200,0)
    WorldObservation tObs = makeObs (5.0f, 0u, false, 0u, Vec (0.0f, 0.0f, 0.0f), Vec (2400.0f, 1200.0f, 0.0f), Vec (2400.0f, 1200.0f, 0.0f));
    tObs.hasValidObjective = true;
    tObs.hasBomb = true;
    tObs.isDarkArea = false;
    tObs.flashlightOn = false;
    tObs.hasPrimary = true;
    tObs.hasSecondary = true;
    const auto decT = b521.think (1, tObs, true);
    const float anchorDistFromSpawn = rbcc::distance (decT.goal.targetAnchor, tObs.selfPos);
    const float anchorDistToSite = rbcc::distance (decT.goal.targetAnchor, tObs.objectivePos);
    assert (anchorDistFromSpawn > 800.0f);
    assert (anchorDistToSite < rbcc::distance (tObs.selfPos, tObs.objectivePos));
    // C4 carrier pre-plant must NOT be preempted away from bomb duty
    assert (!decT.preemptLegacyTask);
    // Autonomous double-duck & crouch-jump probabilities populated in [0, 1]
    assert (decT.motor.doubleDuckProb >= 0.0f && decT.motor.doubleDuckProb <= 1.0f);
    assert (decT.motor.crouchJumpProb >= 0.0f && decT.motor.crouchJumpProb <= 1.0f);

    // 2. Anti-Flashlight-Spam: 60 steps in bright daylight -> ZERO flashlight toggles!
    uint32_t brightFlashlights = 0u;
    for (int i = 0; i < 60; ++i) {
      tObs.now = 10.0f + static_cast<float> (i) * 3.0f;
      tObs.isDarkArea = false;
      tObs.flashlightOn = false;
      const auto d = b521.think (1, tObs, true);
      if (d.affordance == CS16Affordance::FlashlightToggle) ++brightFlashlights;
    }
    assert (brightFlashlights == 0u);

    // 3. Autonomous Weapon RL updates on combat & persists in v521 binary brain
    tObs.enemyVisible = true;
    tObs.enemyDistance = 650.0f;
    tObs.ammoRatio = 0.85f;
    b521.think (1, tObs, true);
    b521.observeDamage (1, 9001u, 85.0f, 10.0f, &tObs);
    b521.observeKillOrDeath (1, 9001u, true, &tObs);
    assert (b521.telemetry ().weaponUpdates >= 2u);

    std::string err;
    const std::string p521 = "/tmp/aibo521_brain_test.bin";
    assert (b521.save (p521, err));
    AutonomousBrain b521Loaded;
    assert (b521Loaded.load (p521, err));
    assert (b521Loaded.telemetry ().weaponUpdates == b521.telemetry ().weaponUpdates);

    std::printf ("[PASS] AiBo 5.2.1 Fixes: anchorDistFromSpawn=%.0f brightFlashlights=%u weaponRL=%u ddProb=%.2f cjProb=%.2f\n",
      static_cast<double> (anchorDistFromSpawn), brightFlashlights, b521.telemetry ().weaponUpdates,
      static_cast<double> (decT.motor.doubleDuckProb), static_cast<double> (decT.motor.crouchJumpProb));
  }


  // =========================================================================
  // TEST 11: AiBo 5.2.2 Autonomous Hiding & Ambush
  // =========================================================================
  {
    AutonomousBrain b522;
    b522.reset (0x5220A101u);
    b522.startMap ("de_dust2", 0x522u);
    b522.newRound (1u);

    // Low-HP bot right after enemy contact (not carrying C4) should autonomously choose to hide/ambush
    WorldObservation hideObs = makeObs (25.0f, 1u, false, 0u, Vec (500.0f, 1200.0f, 0.0f), Vec (900.0f, 1500.0f, 0.0f), Vec (1120.0f, 2420.0f, 96.0f));
    hideObs.hasValidObjective = true;
    hideObs.health = 28.0f;
    hideObs.timeSinceContact = 2.0f;
    hideObs.heardEnemy = true;
    hideObs.hasBomb = false;
    hideObs.bombPlanted = false;
    const auto dHide = b522.think (2, hideObs, true);
    assert (dHide.shouldHide);
    assert (dHide.hideDuration >= 3.5f && dHide.hideDuration <= 6.5f);

    // C4 carrier pre-plant must NEVER hide instead of planting
    hideObs.team = 0u;
    hideObs.hasBomb = true;
    const auto dCarrier = b522.think (3, hideObs, true);
    assert (!dCarrier.shouldHide);

    std::printf ("[PASS] AiBo 5.2.2 Autonomous Hide & Ambush: hide=%d dur=%.2fs carrierHide=%d\n",
      dHide.shouldHide ? 1 : 0, static_cast<double> (dHide.hideDuration), dCarrier.shouldHide ? 1 : 0);
  }

  // =========================================================================
  // TEST 12: AiBo 5.5 Emergent Spatial Waypoint Q-Learning & 3D Sightlines
  // =========================================================================
  {
    AutonomousBrain b55;
    b55.reset (0x5500A101u);
    b55.startMap ("de_mirage_unseen", 0x5501u);
    b55.newRound (1u);

    GoalVec holdIntent { 0.35f, 0.70f, 0.25f, 0.40f, 0.50f, 0.55f, 0.85f, 0.30f };
    const float unvisitedScore = b55.evaluateTacticalNode (42, 1u, 1u, holdIntent);

    // Reinforce node 42 as a winning CT hold spot and node 77 as a losing death-trap
    for (int i = 0; i < 8; ++i) {
      b55.reinforceTacticalNode (42, Vec (600.0f, 400.0f, 0.0f), 1u, 1u, +0.95f, -0.05f);
      b55.reinforceTacticalNode (77, Vec (900.0f, -200.0f, 0.0f), 1u, 1u, -0.95f, +0.18f);
    }
    const float goodNodeScore = b55.evaluateTacticalNode (42, 1u, 1u, holdIntent);
    const float badNodeScore = b55.evaluateTacticalNode (77, 1u, 1u, holdIntent);
    assert (goodNodeScore > badNodeScore + 0.50f);
    assert (unvisitedScore > badNodeScore); // UCB1 curiosity prefers unexplored over known trap

    // Learn 3D enemy peek sightline at node 42 toward (1400, 400, 64)
    for (int i = 0; i < 6; ++i) {
      b55.observeNodeSightline (42, Vec (600.0f, 400.0f, 0.0f), 1u, Vec (1400.0f, 400.0f, 64.0f), 1.0f);
    }
    Vec threatPt {};
    float threatConf = 0.0f;
    assert (b55.queryLearnedThreatPoint (42, Vec (600.0f, 400.0f, 0.0f), 1u, threatPt, threatConf));
    assert (threatConf >= 0.40f);
    assert (threatPt.x > 900.0f && std::fabs (threatPt.y - 400.0f) < 120.0f);

    // Neighbor sightline transfer: querying an unseen node 120u away should reuse node 42's sightline
    Vec nearThreat {};
    float nearConf = 0.0f;
    assert (b55.queryLearnedThreatPoint (43, Vec (660.0f, 460.0f, 0.0f), 1u, nearThreat, nearConf));
    assert (nearConf > 0.14f && nearThreat.x > 900.0f);

    const auto tel12 = b55.telemetry ();
    assert (tel12.learnedMapNodes >= 2u);
    assert (tel12.learnedSightlines >= 1u);
    std::printf ("[PASS] AiBo 5.5 Spatial Q-Learning & 3D Sightlines: good=%.3f bad=%.3f nodes=%zu sightlines=%zu conf=%.2f\n",
      static_cast<double> (goodNodeScore), static_cast<double> (badNodeScore),
      tel12.learnedMapNodes, tel12.learnedSightlines, static_cast<double> (threatConf));
  }

  // =========================================================================
  // TEST 13: AiBo 5.5 Lifelong Human Skill Mastery Progression
  // =========================================================================
  {
    AutonomousBrain bMastery;
    bMastery.reset (0x5500B202u);
    bMastery.startMap ("de_inferno_unseen", 0x5502u);
    const auto initMast = bMastery.mastery ();
    const float initOverall = initMast.overallMastery ();

    for (uint32_t r = 1; r <= 12; ++r) {
      bMastery.newRound (r);
      auto obs = makeObs (static_cast<float> (r * 40), 0u, true, 0xA000u + r, Vec (100, 100, 0), Vec (850, 140, 0), Vec (0, 60, 0));
      obs.currentNodeIndex = static_cast<int32_t> (10 + r);
      bMastery.think (0, obs, true);
      for (int s = 0; s < 6; ++s) {
        bMastery.observeCombatShot (0, s % 2 == 0, s == 4, 750.0f, s >= 3);
      }
      bMastery.observeDamage (0, 0xA000u + r, 92.0f, 18.0f, &obs);
      bMastery.observeKillOrDeath (0, 0xA000u + r, true, &obs);
      if (r % 3 == 0) bMastery.observeObjectiveOutcome (0, true, true, &obs);
      std::array<uint8_t, kMaxBots> teams {};
      std::array<bool, kMaxBots> active {};
      teams[0] = 0u; active[0] = true;
      bMastery.observeRoundEnd (0u, teams, active);
    }

    const auto postMast = bMastery.mastery ();
    assert (postMast.overallMastery () > initOverall + 0.01f);
    assert (postMast.aimMastery > initMast.aimMastery);
    assert (postMast.recoilMastery > initMast.recoilMastery);
    assert (postMast.reactionMastery > initMast.reactionMastery);
    assert (postMast.tacticalMastery > initMast.tacticalMastery);
    assert (postMast.combatXp > 0.0f);
    assert (postMast.roundsPlayed == 12u);
    assert (postMast.overallMastery () <= 0.98f);
    std::printf ("[PASS] AiBo 5.5 Lifelong Mastery: overall %.3f->%.3f aim=%.3f recoil=%.3f react=%.3f tactic=%.3f xp=%.0f\n",
      static_cast<double> (initOverall), static_cast<double> (postMast.overallMastery ()),
      static_cast<double> (postMast.aimMastery), static_cast<double> (postMast.recoilMastery),
      static_cast<double> (postMast.reactionMastery), static_cast<double> (postMast.tacticalMastery),
      static_cast<double> (postMast.combatXp));
  }

  // =========================================================================
  // TEST 14: AiBo 5.5 Dual-Team Strategy Co-Evolution
  // =========================================================================
  {
    AutonomousBrain bCoevo;
    bCoevo.reset (0x5500C303u);
    bCoevo.startMap ("de_train_unseen", 0x5503u);

    std::array<uint8_t, kMaxBots> teams {};
    std::array<bool, kMaxBots> active {};
    teams[0] = 0u; active[0] = true; // T bot
    teams[1] = 1u; active[1] = true; // CT bot

    // 6 rounds won by T -> T EMA rises, CT EMA drops
    for (uint32_t r = 1; r <= 6; ++r) {
      bCoevo.newRound (r);
      auto obsT = makeObs (static_cast<float> (r * 30), 0u, false, 0u, Vec (0, 0, 0), Vec (1200, 0, 0), Vec (0, 0, 0));
      auto obsCT = makeObs (static_cast<float> (r * 30), 1u, false, 0u, Vec (1200, 0, 0), Vec (0, 0, 0), Vec (0, 0, 0));
      bCoevo.think (0, obsT, true);
      bCoevo.think (1, obsCT, true);
      bCoevo.observeRoundEnd (0u, teams, active);
    }
    const auto midTel = bCoevo.telemetry ();
    assert (midTel.tWinRateEma > 0.70f);
    assert (midTel.ctWinRateEma < 0.30f);

    // Next 6 rounds won by CT -> CT EMA recovers strongly
    for (uint32_t r = 7; r <= 12; ++r) {
      bCoevo.newRound (r);
      bCoevo.observeRoundEnd (1u, teams, active);
    }
    const auto endTel = bCoevo.telemetry ();
    assert (endTel.ctWinRateEma > midTel.ctWinRateEma + 0.35f);
    assert (endTel.tWinRateEma < midTel.tWinRateEma - 0.35f);
    std::printf ("[PASS] AiBo 5.5 Dual-Team Co-Evolution: mid(T=%.2f CT=%.2f) -> end(T=%.2f CT=%.2f) strats=%zu\n",
      static_cast<double> (midTel.tWinRateEma), static_cast<double> (midTel.ctWinRateEma),
      static_cast<double> (endTel.tWinRateEma), static_cast<double> (endTel.ctWinRateEma),
      endTel.synthesizedStrategies);
  }

  // =========================================================================
  // TEST 15: Weapon/Chat/Aim Alignment & v550 Full Binary Persistence
  // =========================================================================
  {
    // 15a. 4-way AutonomousWeaponPolicy RL convergence (Primary vs Secondary vs Knife)
    AutonomousWeaponPolicy wp;
    wp.reset (0x5500D404u);
    uint32_t rng = 0x5500D405u;
    const auto midRangeFeat = AutonomousWeaponPolicy::extractFeatures (true, 720.0f, 0.85f, true, true, false, 95.0f, false);
    const auto emptyClipFeat = AutonomousWeaponPolicy::extractFeatures (true, 320.0f, 0.0f, true, true, true, 80.0f, false);
    for (int i = 0; i < 60; ++i) {
      wp.reinforce (midRangeFeat, AutonomousWeaponChoice::Primary, +1.20f, 0.08f);
      wp.reinforce (midRangeFeat, AutonomousWeaponChoice::KeepCurrent, -0.70f, 0.08f);
      wp.reinforce (midRangeFeat, AutonomousWeaponChoice::Secondary, -0.70f, 0.08f);
      wp.reinforce (midRangeFeat, AutonomousWeaponChoice::Knife, -1.10f, 0.08f);
      wp.reinforce (emptyClipFeat, AutonomousWeaponChoice::Secondary, +1.25f, 0.08f);
      wp.reinforce (emptyClipFeat, AutonomousWeaponChoice::Primary, -0.70f, 0.08f);
      wp.reinforce (emptyClipFeat, AutonomousWeaponChoice::KeepCurrent, -1.00f, 0.08f);
    }
    int priWins = 0, secWins = 0;
    for (int i = 0; i < 40; ++i) {
      if (wp.selectWeapon (midRangeFeat, 0.20f, rng) == AutonomousWeaponChoice::Primary) ++priWins;
      if (wp.selectWeapon (emptyClipFeat, 0.20f, rng) == AutonomousWeaponChoice::Secondary) ++secWins;
    }
    assert (priWins >= 28);
    assert (secWins >= 28);

    // 15b. Full v550 Save/Load Round-Trip (Mastery + Spatial Nodes + Sightlines + Co-Evo + Weapon RL)
    AutonomousBrain bPersist;
    bPersist.reset (0x5500E505u);
    bPersist.startMap ("de_nuke_v550", 0x5505u);
    bPersist.newRound (1u);
    auto obs = makeObs (35.0f, 1u, true, 0xCAFEu, Vec (300, 300, 0), Vec (950, 320, 0), Vec (0, 0, 0));
    obs.currentNodeIndex = 88;
    bPersist.think (0, obs, true);
    bPersist.observeCombatShot (0, true, true, 650.0f, false);
    bPersist.observeDamage (0, 0xCAFEu, 100.0f, 0.0f, &obs);
    bPersist.observeKillOrDeath (0, 0xCAFEu, true, &obs);
    bPersist.observeObjectiveOutcome (0, true, true, &obs);
    std::array<uint8_t, kMaxBots> teams {};
    std::array<bool, kMaxBots> active {};
    teams[0] = 1u; active[0] = true;
    bPersist.observeRoundEnd (1u, teams, active);

    const auto before = bPersist.telemetry ();
    const std::string p550 = "/tmp/aibo550_brain_test.bin";
    std::string err;
    assert (bPersist.save (p550, err));
    assert (!bPersist.dirty ());

    AutonomousBrain bLoaded;
    bLoaded.startMap ("de_nuke_v550", 0x5505u);
    assert (bLoaded.load (p550, err));
    const auto after = bLoaded.telemetry ();
    assert (after.learnedMapNodes == before.learnedMapNodes && after.learnedMapNodes >= 1u);
    assert (after.learnedSightlines == before.learnedSightlines && after.learnedSightlines >= 1u);
    assert (std::fabs (after.overallMastery - before.overallMastery) < 1e-4f);
    assert (after.roundsMastered == before.roundsMastered);
    assert (after.weaponUpdates == before.weaponUpdates);
    assert (std::fabs (after.ctWinRateEma - before.ctWinRateEma) < 1e-4f);
    std::remove (p550.c_str ());

    std::printf ("[PASS] AiBo 5.5 Weapon/Chat/Aim Alignment & v550 Persistence: pri=%d/40 sec=%d/40 nodes=%zu mastery=%.3f\n",
      priWins, secWins, after.learnedMapNodes, static_cast<double> (after.overallMastery));
  }

  std::printf ("ALL AIBO 5.5 PURE AUTONOMOUS BRAIN TESTS PASSED!\n");
  return 0;
}
