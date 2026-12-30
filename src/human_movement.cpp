// Single-Authority Unified Human First-Person Movement & Camera Controller.
// Consolidates ALL live bot locomotion, hull-verified path string-pulling,
// doorway/crate sliding, lateral teammate separation, combat footwork,
// jump/crouch/air-strafe physics, corner pie-slicing camera, ceiling-safe utility,
// human optical mouse kinematics, and 1:1 WASD keyboard sync into ONE file.
// SPDX-License-Identifier: GPL-2.0-or-later

#include <aibo.h>

#if !defined(YSTL_TESTS)
#include "copycat/copycat_core.h"
#include "copycat/copycat_aim.h"
#include "copycat/copycat_bhop.h"
#include "copycat/copycat_pro_tech.h"
#include "copycat/copycat_tactics.h"
#include "copycat/copycat_teamplay.h"
#include "copycat/copycat_omniscience.h"
#include "copycat/copycat_individuality.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include "pure_nav_bridge.h"

namespace bot {
namespace {

inline float ClampF (float v, float lo, float hi) noexcept {
  return std::isfinite (v) ? std::clamp (v, lo, hi) : lo;
}

inline float WrapAngle180 (float deg) noexcept {
  float a = std::fmod (deg, 360.0f);
  if (a > 180.0f) a -= 360.0f;
  if (a < -180.0f) a += 360.0f;
  return a;
}

inline rbcc::Vec ToCoreVec (const ystl::Vector &v) noexcept {
  return { v.x, v.y, v.z };
}

inline ystl::Vector ToEngineVec (const rbcc::Vec &v) noexcept {
  return { v.x, v.y, v.z };
}

inline std::string ResolveAiboDataDir () {
  const auto running = bstor.GetRunningPath ();
  if (!running.empty ()) {
    std::filesystem::path p (running.chars ());
    p /= "data";
    return p.string ();
  }
  char buf[260] {};
  if (engfuncs.pfnGetGameDir) {
    engfuncs.pfnGetGameDir (buf);
  }
  std::filesystem::path p (buf[0] != '\0' ? buf : "cstrike");
  p /= "addons";
  p /= "AiBo";
  p /= "data";
  return p.string ();
}

inline std::string SanitizeBrainKey (const char *name, int slot) {
  std::string out;
  if (name) {
    for (const char *c = name; *c != '\0' && out.size () < 32u; ++c) {
      const unsigned char uc = static_cast<unsigned char> (*c);
      if ((uc >= 'a' && uc <= 'z') || (uc >= 'A' && uc <= 'Z') || (uc >= '0' && uc <= '9')) {
        out.push_back (static_cast<char> ((uc >= 'A' && uc <= 'Z') ? (uc - 'A' + 'a') : uc));
      } else if (uc == '_' || uc == '-' || uc == ' ') {
        if (!out.empty () && out.back () != '_') out.push_back ('_');
      }
    }
  }
  if (out.empty ()) out = "bot_" + std::to_string (slot);
  return out;
}

inline rbcc::omniscience::MapZone ClassifyMapZone (const ystl::Vector &pt) {
  if (PureNav::IsLoaded ()) {
    const auto &areas = PureNav::Mesh ().areas ();
    float best_a2 = 1e18f;
    float best_b2 = 1e18f;
    bool has_a = false, has_b = false;
    for (const auto &ar : areas) {
      if (ar.flags & aibo::NAV_BOMBSITE_A) {
        const float dx = pt.x - ar.center.x;
        const float dy = pt.y - ar.center.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_a2) { best_a2 = d2; has_a = true; }
      }
      if (ar.flags & aibo::NAV_BOMBSITE_B) {
        const float dx = pt.x - ar.center.x;
        const float dy = pt.y - ar.center.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_b2) { best_b2 = d2; has_b = true; }
      }
    }
    if (has_a || has_b) {
      constexpr float kSiteRadiusSq = 1150.0f * 1150.0f;
      if (has_a && best_a2 <= kSiteRadiusSq && (!has_b || best_a2 <= best_b2)) {
        return rbcc::omniscience::MapZone::SiteA;
      }
      if (has_b && best_b2 <= kSiteRadiusSq && (!has_a || best_b2 < best_a2)) {
        return rbcc::omniscience::MapZone::SiteB;
      }
      return rbcc::omniscience::MapZone::Mid;
    }
  }
  return (pt.x > 300.0f) ? rbcc::omniscience::MapZone::SiteA
                         : ((pt.x < -300.0f) ? rbcc::omniscience::MapZone::SiteB : rbcc::omniscience::MapZone::Mid);
}


inline bool IsAliveClient (const edict_t *e) noexcept {
  return e && !e->free && (e->v.flags & FL_CLIENT) && e->v.deadflag == DEAD_NO && e->v.health > 0.0f;
}

inline int EntitySlot (const edict_t *e) noexcept {
  if (!e || e->free || !(e->v.flags & FL_CLIENT)) return -1;
  const int idx = game.IndexOfEntity (e);
  return (idx >= 1 && idx <= kGameMaxPlayers) ? (idx - 1) : -1;
}

inline uint32_t EntityToken (const edict_t *e) noexcept {
  if (!e || e->free) return 0u;
  return (static_cast<uint32_t> (game.IndexOfEntity (e)) << 16u) ^ (static_cast<uint32_t> (e->serialnumber) & 0xFFFFu);
}

inline float HorizontalDistSq (const ystl::Vector &a, const ystl::Vector &b) noexcept {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  return dx * dx + dy * dy;
}

inline ystl::Vector Rotate2D (const ystl::Vector &dir, float deg) noexcept {
  const float rad = deg * (3.14159265358979323846f / 180.0f);
  const float c = std::cos (rad);
  const float s = std::sin (rad);
  return { dir.x * c - dir.y * s, dir.x * s + dir.y * c, 0.0f };
}

inline float AccurateSpeedThreshold (Weapon w) noexcept {
  switch (w) {
  case Weapon::AWP:
  case Weapon::Scout:
  case Weapon::G3SG1:
  case Weapon::SG550:
    return 14.0f;
  case Weapon::AK47:
  case Weapon::M4A1:
  case Weapon::AUG:
  case Weapon::SG552:
  case Weapon::Galil:
  case Weapon::Famas:
    return 34.0f;
  case Weapon::Deagle:
    return 44.0f;
  case Weapon::USP:
  case Weapon::Glock18:
  case Weapon::P228:
  case Weapon::Elite:
  case Weapon::FiveSeven:
    return 65.0f;
  case Weapon::Knife:
  case Weapon::C4:
  case Weapon::Flashbang:
  case Weapon::Explosive:
  case Weapon::Smoke:
    return 250.0f;
  default:
    return 110.0f;
  }
}

bool IsFlatHullClear (edict_t *self, const ystl::Vector &from, const ystl::Vector &to, bool duck) {
  if (std::fabs (to.z - from.z) > 18.0f) return false;
  TraceResult tr {};
  engfuncs.pfnTraceHull (from, to, 1 /* ignore_monsters */, duck ? head_hull : human_hull, self, &tr);
  if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 0.99f) return false;
  // Verify continuous walkable floor at midpoint so string-pulling never cuts across pits/ledges
  const ystl::Vector mid = (from + to) * 0.5f;
  TraceResult tr_floor {};
  engfuncs.pfnTraceLine (mid, mid + ystl::Vector (0.0f, 0.0f, -64.0f), 1, self, &tr_floor);
  return !tr_floor.fStartSolid && !tr_floor.fAllSolid && tr_floor.flFraction < 0.88f && (tr_floor.flFraction * 64.0f) <= 56.0f;
}

rbcc::SkillModel BuildHumanSkillModel () {
  rbcc::SkillModel m {};
  const float skill = ClampF (cv_human_aim_skill.As<float> () * 0.01f, 0.30f, 1.05f);
  const float reaction = ClampF (cv_human_reaction_skill.As<float> () * 0.01f, 0.30f, 1.05f);
  m.turnRate = ClampF (165.0f + 265.0f * skill, 95.0f, 480.0f);
  m.aimError = ClampF (1.65f - 1.28f * skill, 0.28f, 3.5f);
  m.reactionMs = ClampF (295.0f - 155.0f * reaction, 138.0f, 420.0f);
  m.counterStrafeSharpness = 0.90f;
  for (unsigned i = 0; i < 31u; ++i) {
    const bool rifle = (i == 28u || i == 22u);
    m.recoil[i] = rifle ? 1.0f : 0.88f;
    m.recoilSamples[i] = 1u;
  }
  return m;
}

struct MovementActor {
  rbcc::HumanAim aim {};
  rbcc::HumanStress stress {};
  rbcc::bhop::LegendsBhopController bhop {};
  rbcc::pro_tech::LegendsProTechController pro_tech {};
  rbcc::tactics::LegendsTacticsController tactics {};
  rbcc::individuality::BotCharacterBrain brain {};
  bool bhop_want_knife { false };
  int prev_frags { 0 };
  int prev_hp { 100 };
  int shots_in_duel { 0 };
  uint32_t last_thrown_lineup_id { 0u };
  float last_thrown_lineup_at { -100.0f };
  float last_peek_at { -100.0f };
  bool last_peek_awp { false };
  ystl::Vector last_enemy_pos {};
  float last_enemy_seen_at { -100.0f };
  float enemy_first_seen_at { -100.0f };
  float last_miss_feedback_at { -100.0f };
  int last_enemy_hp { 100 };
  uint8_t last_weapon_used { 0u };
  uint8_t last_team { 255u };
  std::string brain_key {};
  int prev_alive_enemies { 0 };
  bool was_alive { false };
  ystl::Vector last_alive_origin {};
  int serial { -1 };
  bool initialized {};
  float last_time {};
  float sim_time {};

  // Visual perception tracking (human latency)
  ystl::Vector perceived_aim {};
  ystl::Vector perceived_vel {};
  uint32_t perceived_token {};
  float next_perceive {};

  // Smooth 3D navigation look point (zero step-jumps between nodes)
  ystl::Vector smooth_look_pt {};
  bool has_smooth_look {};

  // Flashbang reaction & calm blind state
  float blind_until {};
  edict_t *flash_seen_ent {};
  float flash_seen_at { -1.0f };
  float flash_dodge_until { -1.0f };
  float flash_dodge_yaw {};
  float last_clear_yaw {};

  // Combat footwork state
  float strafe_dir { 1.0f };
  float strafe_switch_at {};
  float crouch_spray_until {};
  float last_awp_shot_at { -100.0f };

  // Clean sidestep unstuck & single-owner jump/climb state
  float stuck_accum {};
  float sidestep_until {};
  float sidestep_dir { 1.0f };
  float last_jump_at { -10.0f };
  float jump_climb_until { -10.0f };
  float jump_duck_at { -1.0f };
  float low_block_accum {};
  float goal_stall_accum {};
  float best_target_dist { 1e9f };
  int tracked_goal_node { -1 };

  // Post-round natural momentum glide & celebratory knife flourish
  float round_end_at { -1.0f };
  bool round_end_switched {};
  float knife_flourish_until {};

  // Bounded grenade pin-pull & guaranteed release window
  float gren_pin_started { -1.0f };
  float gren_release_until { -1.0f };

  void resetKeepBlind (int new_serial, float keep_blind) {
    const auto keep_brain = (serial == new_serial && brain.isInitialized ()) ? brain : rbcc::individuality::BotCharacterBrain {};
    const auto keep_key = (serial == new_serial && !brain_key.empty ()) ? brain_key : std::string {};
    *this = MovementActor {};
    serial = new_serial;
    blind_until = keep_blind;
    brain = keep_brain;
    brain_key = keep_key;
  }
};

std::array<MovementActor, kGameMaxPlayers> g_actors {};
uint64_t g_total_ticks { 0u };
uint64_t g_stuck_sidesteps { 0u };
uint64_t g_ceiling_gren_cancels { 0u };
uint64_t g_jumps_issued { 0u };
uint64_t g_vaults_issued { 0u };
bool g_omni_loaded_from_disk { false };
rbcc::omniscience::MapZone g_round_attack_zone { rbcc::omniscience::MapZone::Mid };
bool g_round_enemy_mid_awp { false };
bool g_round_enemy_rushed_early { false };

} // namespace

void HumanMovement::ResetAll () {
  for (auto &a : g_actors) a = MovementActor {};
  g_total_ticks = 0u;
  g_stuck_sidesteps = 0u;
  g_ceiling_gren_cancels = 0u;
  g_jumps_issued = 0u;
  g_vaults_issued = 0u;
}

void HumanMovement::ResetBot (Bot &bot) {
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return;
  g_actors[static_cast<size_t> (slot)] = MovementActor {};
}

void HumanMovement::NewRound () {
  for (auto &a : g_actors) {
    a.has_smooth_look = false;
    a.stuck_accum = 0.0f;
    a.sidestep_until = 0.0f;
    a.last_jump_at = -10.0f;
    a.jump_climb_until = -10.0f;
    a.jump_duck_at = -1.0f;
    a.low_block_accum = 0.0f;
    a.goal_stall_accum = 0.0f;
    a.best_target_dist = 1e9f;
    a.tracked_goal_node = -1;
    a.last_awp_shot_at = -100.0f;
    a.crouch_spray_until = 0.0f;
    a.round_end_at = -1.0f;
    a.round_end_switched = false;
    a.knife_flourish_until = 0.0f;
    a.flash_seen_ent = nullptr;
    a.flash_seen_at = -1.0f;
    a.flash_dodge_until = -1.0f;
    a.perceived_token = 0u;
    a.gren_pin_started = -1.0f;
    a.gren_release_until = -1.0f;
    a.bhop.onRoundStart ();
    a.pro_tech.onRoundStart ();
    a.tactics.onRoundStart ();
    if (a.brain.isInitialized ()) {
      a.brain.onRoundStart ();
    }
    // v9.3 Bidirectional death/loss RL feedback for bots that died in combat
    if (a.brain.isInitialized () && !a.was_alive && a.shots_in_duel > 0) {
      const float death_d = (!a.last_enemy_pos.empty () && !a.last_alive_origin.empty ())
        ? a.last_alive_origin.distance (a.last_enemy_pos)
        : 480.0f;
      a.brain.onDuelResult (false, death_d, 0);
      a.brain.onSprayFeedback (a.last_weapon_used, death_d, a.shots_in_duel, false, false);
    }
    if (a.last_thrown_lineup_id != 0u && a.was_alive) {
      rbcc::omniscience::ApexOmniscienceBrain::instance ().reinforceLineup (a.last_thrown_lineup_id, 0.85f);
      a.brain.onUtilityFeedback (true, true);
    } else if (a.last_thrown_lineup_id != 0u && !a.was_alive) {
      rbcc::omniscience::ApexOmniscienceBrain::instance ().reinforceLineup (a.last_thrown_lineup_id, 0.25f);
      a.brain.onUtilityFeedback (false, false);
    }
    a.last_thrown_lineup_id = 0u;
    a.shots_in_duel = 0;
    a.bhop_want_knife = false;
    a.last_enemy_seen_at = -100.0f;
    a.enemy_first_seen_at = -100.0f;
    a.last_miss_feedback_at = -100.0f;
    a.last_enemy_hp = 100;
    a.prev_alive_enemies = 0;
    a.was_alive = false;
  }
  // v9.3 Live cross-round Tactical Formation reinforcement + disk persistence
  {
    int ct_alive = 0, t_alive = 0;
    for (const auto &cl : clients) {
      if (!(cl.flags & ClientFlags::Used) || !(cl.flags & ClientFlags::Alive)) continue;
      if (cl.team == Team::CT) ++ct_alive;
      else if (cl.team == Team::Terrorist) ++t_alive;
    }
    const bool ct_won = (ct_alive > 0 && t_alive == 0) || (ct_alive >= t_alive && !game_state.IsBombPlanted ());
    auto &omni = rbcc::omniscience::ApexOmniscienceBrain::instance ();
    omni.recordRoundOutcome (g_round_attack_zone, g_round_enemy_mid_awp, g_round_enemy_rushed_early);
    omni.reinforceFormationOutcome (1u, ct_won, ct_won ? 1.0f : 0.15f, g_round_attack_zone, g_round_enemy_mid_awp, g_round_enemy_rushed_early);
    omni.reinforceFormationOutcome (0u, !ct_won, !ct_won ? 1.0f : 0.15f, g_round_attack_zone, g_round_enemy_mid_awp, g_round_enemy_rushed_early);
    g_round_attack_zone = rbcc::omniscience::MapZone::Mid;
    g_round_enemy_mid_awp = false;
    g_round_enemy_rushed_early = false;

    const std::string data_dir = ResolveAiboDataDir ();
    std::error_code ec;
    std::filesystem::create_directories (data_dir + "/brains", ec);
    omni.saveToFile (data_dir + "/omniscience_v9.dat");
    for (const auto &a : g_actors) {
      if (a.brain.isInitialized () && !a.brain_key.empty ()) {
        a.brain.saveToFile (data_dir + "/brains/" + a.brain_key + ".brain");
      }
    }
  }
  rbcc::tactics::LegendsTacticsController::resetTeamDeaths ();
  rbcc::teamplay::LegendsTeamplayCoordinator::instance ().onNewRound (static_cast<uint32_t> (HumanCopycat::RoundNumber ()));
}

void HumanMovement::Blind (edict_t *player, float seconds) {
  const int slot = EntitySlot (player);
  if (slot < 0) return;
  auto &a = g_actors[static_cast<size_t> (slot)];
  if (a.serial != player->serialnumber) {
    a.resetKeepBlind (player->serialnumber, 0.0f);
  }
  a.blind_until = game.Time () + ClampF (seconds, 0.0f, 20.0f);
}

bool HumanMovement::IsBlinded (int slot) {
  if (slot < 0 || slot >= kGameMaxPlayers) return false;
  return g_actors[static_cast<size_t> (slot)].blind_until > game.Time ();
}

bool HumanMovement::WantsBhopKnife (int slot) {
  if (slot < 0 || slot >= kGameMaxPlayers) return false;
  return g_actors[static_cast<size_t> (slot)].bhop_want_knife;
}

void HumanMovement::OnBotShot (int slot, unsigned weapon) {
  if (slot < 0 || slot >= kGameMaxPlayers) return;
  if (weapon == static_cast<unsigned> (Weapon::AWP)) {
    g_actors[static_cast<size_t> (slot)].last_awp_shot_at = game.Time ();
  }
}

void HumanMovement::Status () {
  uint64_t bhop_hops = 0u, bhop_1f = 0u, bhop_saves = 0u, bhop_ticks = 0u;
  double bhop_sync_sum = 0.0;
  float bhop_peak = 0.0f;
  int bhop_chain = 0;
  for (const auto &a : g_actors) {
    const auto &bs = a.bhop.stats ();
    bhop_hops += bs.totalHops;
    bhop_1f += bs.perfectOneFrameHops;
    bhop_saves += bs.speedCapSaves;
    bhop_ticks += bs.airStrafeTicks;
    bhop_sync_sum += bs.strafeSyncSum;
    if (bs.peakSpeed > bhop_peak) bhop_peak = bs.peakSpeed;
    if (bs.maxChain > bhop_chain) bhop_chain = bs.maxChain;
  }
  const double avg_sync = bhop_ticks > 0u ? (100.0 * bhop_sync_sum / static_cast<double> (bhop_ticks)) : 0.0;
  const double pct_1f = bhop_hops > 0u ? (100.0 * static_cast<double> (bhop_1f) / static_cast<double> (bhop_hops)) : 0.0;
  game.Print ("[AiBo HumanMovement Unified] ticks=%llu sidesteps=%llu jumps=%llu vaults=%llu ceiling_gren_cancels=%llu",
              static_cast<unsigned long long> (g_total_ticks),
              static_cast<unsigned long long> (g_stuck_sidesteps),
              static_cast<unsigned long long> (g_jumps_issued),
              static_cast<unsigned long long> (g_vaults_issued),
              static_cast<unsigned long long> (g_ceiling_gren_cancels));
  game.Print ("[AiBo Legends Pro BHOP] enabled=%d skill=%.0f%% hops=%llu perfect_1f=%.1f%% peak_spd=%.1f max_chain=%d avg_sync=%.1f%% cap_saves=%llu",
              cv_pro_bhop.As<int> (), static_cast<double> (cv_pro_bhop_skill.As<float> ()),
              static_cast<unsigned long long> (bhop_hops), pct_1f,
              static_cast<double> (bhop_peak), bhop_chain, avg_sync,
              static_cast<unsigned long long> (bhop_saves));
}

void HumanMovement::Update (Bot &bot, HumanCommand &cmd) {
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return;
  auto &s = g_actors[static_cast<size_t> (slot)];
  edict_t *e = bot.Ent ();
  if (!IsAliveClient (e) || !bot.is_alive_) {
    if (s.was_alive) {
      const rbcc::Vec deathPos = ToCoreVec (s.last_alive_origin);
      const rbcc::Vec killerPos = !s.last_enemy_pos.empty () ? ToCoreVec (s.last_enemy_pos) : deathPos;
      rbcc::tactics::LegendsTacticsController::recordTeammateDeath (static_cast<uint8_t> (bot.team_), deathPos, killerPos, game.Time ());
      rbcc::teamplay::LegendsTeamplayCoordinator::instance ().recordCompromisedSpot (static_cast<uint8_t> (bot.team_), deathPos);
    }
    s = MovementActor {};
    return;
  }
  s.was_alive = true;
  s.last_alive_origin = e->v.origin;

  // Enforce valid weapon selection if bot ever ended up on an unusable weapon
  if (bot.current_weapon_ != Weapon::Invalid && !human_policy::Usable (bot.current_weapon_)) {
    cmd.buttons &= static_cast<uint16_t> (~(IN_ATTACK | IN_ATTACK2 | IN_RELOAD));
    bot.pev->button = cmd.buttons;
    bot.reload_data_.Clear ();
    bot.SelectBestWeapon ();
    return;
  }

  const float raw_now = game.Time ();
  cmd.msec = static_cast<uint8_t> (std::clamp (static_cast<int> (cmd.msec), 1, 100));
  // True 100Hz (10ms) GoldSrc physics sub-stepping during Pro BHOP!
  // manager.cpp runs while(remaining > 0) { Finalize(); pfnRunPlayerMove(..., cmd.msec); remaining -= cmd.msec; }
  // Sub-stepping at 10ms gives 100 PM_AirAccelerate ticks/sec (600+ u/s on sv_airaccelerate 100)
  // AND guarantees exact 1-frame zero-friction touchdown hops without increasing idle CPU cost!
  if (cv_pro_bhop.As<bool> () && cmd.msec > 10u &&
      (s.bhop.isActive () || !(e->v.flags & FL_ONGROUND) || e->v.velocity.length2d () >= 180.0f) &&
      e->v.maxspeed >= 10.0f && !game_state.IsRoundOver ()) {
    cmd.msec = 10u;
  }
  const float dt = static_cast<float> (cmd.msec) * 0.001f;
  const float now = (raw_now > s.sim_time + 0.0005f || raw_now + 0.25f < s.sim_time)
                      ? raw_now
                      : (s.sim_time + dt);
  s.sim_time = now;

  if (!s.initialized || s.serial != e->serialnumber || now < s.last_time) {
    const float preserve_blind = (s.serial == e->serialnumber) ? s.blind_until : 0.0f;
    s.resetKeepBlind (e->serialnumber, preserve_blind);
    s.initialized = true;
    const uint32_t seed = static_cast<uint32_t> (slot + 1) * 2654435761u ^ static_cast<uint32_t> (e->serialnumber);
    s.aim.reset (ToCoreVec (e->v.v_angle), seed);
    s.bhop.reset (seed);
    s.pro_tech.reset (seed);
    s.tactics.reset ();
    if (!g_omni_loaded_from_disk) {
      g_omni_loaded_from_disk = true;
      rbcc::omniscience::ApexOmniscienceBrain::instance ().loadFromFile (ResolveAiboDataDir () + "/omniscience_v9.dat");
    }
    if (!s.brain.isInitialized ()) {
      const char *bname = e->v.netname.chars ();
      s.brain_key = SanitizeBrainKey (bname, slot);
      const std::string bpath = ResolveAiboDataDir () + "/brains/" + s.brain_key + ".brain";
      if (!s.brain.loadFromFile (bpath)) {
        s.brain.initIndividual (slot, bname ? bname : "", static_cast<int> (bot.personality_), static_cast<uint32_t> (e->serialnumber));
      }
    }
    s.prev_frags = static_cast<int> (e->v.frags);
    s.prev_hp = static_cast<int> (e->v.health);
    s.bhop_want_knife = false;
    s.strafe_dir = (seed & 1u) ? 1.0f : -1.0f;
    s.last_clear_yaw = e->v.v_angle.y;
  }
  s.last_time = now;

  // Clean button slate: HumanMovement is the SOLE writer of all movement/jump/duck bits
  const uint16_t keep_actions = static_cast<uint16_t> (cmd.buttons & (IN_RELOAD | IN_USE | IN_ATTACK | IN_ATTACK2));
  cmd.buttons = keep_actions;
  cmd.forward = 0.0f;
  cmd.side = 0.0f;
  cmd.up = 0.0f;

  const auto task = bot.GetTaskId ();
  const bool on_ground = (e->v.flags & FL_ONGROUND) != 0;
  const bool is_ducking = (e->v.flags & FL_DUCKING) != 0;
  const bool on_ladder = bot.IsOnLadder ();
  const bool in_water = bot.IsInWater ();
  const float max_spd = std::max (e->v.maxspeed, 210.0f);
  const float speed2d = e->v.velocity.length2d ();
  const ystl::Vector origin = e->v.origin;
  const ystl::Vector eyes = bot.GetEyesPos ();

  const bool hard_frozen = (e->v.maxspeed < 10.0f) || !bot.IsMoveAllowed () || cv_freeze_bots.As<bool> ();
  const bool is_flashed = !bot.blind_timer_.elapsed () || (s.blind_until > now);
  const bool round_over = game_state.IsRoundOver ();

  // Count alive teammates & enemies for #16 1vX Clutch Brain, #19/#20 Teamplay & v8 Apex Omniscience
  int alive_friends = 0;
  int alive_enemies = 0;
  for (const auto &cl : clients) {
    if (!(cl.flags & ClientFlags::Used) || !(cl.flags & ClientFlags::Alive) || cl.ent == e) continue;
    if (cl.team == bot.team_) ++alive_friends;
    else if (cl.team == Team::Terrorist || cl.team == Team::CT) ++alive_enemies;
  }
  if (s.prev_alive_enemies > alive_enemies && alive_friends == 0 && alive_enemies >= 1) {
    s.tactics.onClutchKill (now);
  }
  s.prev_alive_enemies = alive_enemies;

  // v9 Organic Self-Developing Skill Brain: live kill, damage, peek & utility reinforcement!
  const int cur_frags = static_cast<int> (e->v.frags);
  const int cur_hp = static_cast<int> (e->v.health);
  s.last_weapon_used = static_cast<uint8_t> (bot.current_weapon_);
  s.last_team = static_cast<uint8_t> (bot.team_ == Team::CT ? 1u : 0u);
  if (cur_frags > s.prev_frags) {
    const float duel_d = (!s.last_enemy_pos.empty ()) ? origin.distance (s.last_enemy_pos) : 420.0f;
    const float real_react = (s.enemy_first_seen_at > 0.0f) ? ClampF (now - s.enemy_first_seen_at, 0.08f, 0.65f) : 0.20f;
    const bool likely_hs = (s.shots_in_duel <= 2) || (s.last_enemy_hp >= 70);
    s.brain.onAimFeedback (true, likely_hs, duel_d, real_react);
    s.brain.onSprayFeedback (static_cast<uint8_t> (bot.current_weapon_), duel_d, std::max (1, s.shots_in_duel), true, is_ducking);
    s.brain.onDuelResult (true, duel_d, cur_hp);
    if (now - s.last_peek_at < 2.2f) {
      s.brain.onPeekFeedback (true, true, false, true, s.last_peek_awp);
    }
    if (s.last_thrown_lineup_id != 0u && (now - s.last_thrown_lineup_at) < 9.0f) {
      rbcc::omniscience::ApexOmniscienceBrain::instance ().reinforceLineup (s.last_thrown_lineup_id, 1.10f);
      s.brain.onUtilityFeedback (true, false);
    }
    s.shots_in_duel = 0;
  }
  if (cur_hp < s.prev_hp && (now - s.last_peek_at) < 1.25f) {
    s.brain.onPeekFeedback (false, false, true, false, s.last_peek_awp);
  }
  s.prev_frags = cur_frags;
  s.prev_hp = cur_hp;

  // v8 Fix: During round_over, keep combat & movement active whenever live enemies remain (exit-frag hunt)!
  const bool round_over_combat = round_over && (alive_enemies > 0);
  const bool blocked = hard_frozen || is_flashed || (round_over && !round_over_combat);

  // Round-end natural glide & celebratory knife slash ONLY when no live enemies remain
  if (round_over) {
    if (s.round_end_at < 0.0f) {
      s.round_end_at = now;
      s.round_end_switched = false;
    }
    if (!hard_frozen && !round_over_combat && !s.round_end_switched && (now - s.round_end_at) >= 0.30f && bot.current_weapon_ != Weapon::Knife) {
      bot.SelectWeaponById (Weapon::Knife);
      s.knife_flourish_until = now + 0.14f;
      s.round_end_switched = true;
    }
  } else {
    s.round_end_at = -1.0f;
    s.round_end_switched = false;
  }
  const bool allow_round_glide = round_over && !hard_frozen && ((now - s.round_end_at <= 1.4f) || round_over_combat);

  const ystl::Vector c4_pos_live = !bot.entity_.empty () ? bot.entity_ : game_state.GetBombOrigin ();
  const float dist_to_c4 = (!c4_pos_live.empty ()) ? origin.distance (c4_pos_live) : 999.0f;
  const bool near_planted_c4 = game_state.IsBombPlanted () && !c4_pos_live.empty () && dist_to_c4 <= 92.0f;
  bool smoke_on_bomb = false;
  if (near_planted_c4) {
    edict_t *smk = nullptr;
    while (!game.IsNullEntity (smk = engfuncs.pfnFindEntityByString (smk, "classname", "grenade"))) {
      const char *mdl = smk->v.model.chars ();
      if (mdl && std::strstr (mdl, "smoke") && smk->v.origin.distance (c4_pos_live) <= 180.0f) {
        smoke_on_bomb = true;
        break;
      }
    }
  }

  const float bomb_time_left = game_state.IsBombPlanted ()
    ? std::max (0.0f, game_state.GetTimeBombPlanted () + mp_c4timer.As<float> () - now)
    : 35.0f;
  const bool has_enemy_ent = (!is_flashed && !game.IsNullEntity (bot.enemy_) && game.IsAliveEntity (bot.enemy_));

  // v8.5 Coordinated CT Defuser Assignment + v8.6 Dynamic Macro Risk-Reward Brain
  auto &omni = rbcc::omniscience::ApexOmniscienceBrain::instance ();
  if (bot.team_ == Team::CT && game_state.IsBombPlanted () && !c4_pos_live.empty ()) {
    std::vector<rbcc::omniscience::DefuseRoleInput> def_cands;
    def_cands.reserve (6);
    def_cands.push_back ({ slot, bot.has_defuser_, static_cast<int> (e->v.health), dist_to_c4 });
    for (const auto &cl : clients) {
      if (!(cl.flags & ClientFlags::Used) || !(cl.flags & ClientFlags::Alive) || cl.ent == e || cl.team != Team::CT) continue;
      const int cslot = EntitySlot (cl.ent);
      if (cslot < 0) continue;
      const float cd = cl.ent->v.origin.distance (c4_pos_live);
      def_cands.push_back ({ cslot, false, static_cast<int> (cl.ent->v.health), cd });
    }
    omni.assignPrimaryDefuser (def_cands);
  }
  rbcc::omniscience::MacroSensor macro_s {};
  macro_s.now = now;
  macro_s.team = (bot.team_ == Team::CT) ? 1u : 0u;
  macro_s.botSlot = slot;
  macro_s.aliveFriends = alive_friends;
  macro_s.aliveEnemies = alive_enemies;
  macro_s.health = static_cast<int> (e->v.health);
  macro_s.hasValuableWeapon = has_flag (e->v.weapons, ystl::bit (Weapon::AWP) | ystl::bit (Weapon::AK47) | ystl::bit (Weapon::M4A1));
  macro_s.bombPlanted = game_state.IsBombPlanted ();
  macro_s.bombTimeLeft = bomb_time_left;
  macro_s.hasDefuseKit = bot.has_defuser_;
  macro_s.roundOver = round_over;
  macro_s.enemyVisible = has_enemy_ent;
  macro_s.distToBomb = dist_to_c4;
  const auto macro_call = omni.evaluateMacro (macro_s);

  rbcc::tactics::ClutchSensor clutch_s {};
  clutch_s.now = now;
  clutch_s.team = (bot.team_ == Team::CT) ? 1u : 0u;
  clutch_s.aliveFriends = alive_friends;
  clutch_s.aliveEnemies = alive_enemies;
  clutch_s.enemyVisible = has_enemy_ent;
  clutch_s.bombPlanted = game_state.IsBombPlanted ();
  clutch_s.atBomb = (task == TaskId::DefuseBomb) || near_planted_c4;
  clutch_s.smokeOnBomb = smoke_on_bomb;
  clutch_s.hasDefuseKit = bot.has_defuser_;
  clutch_s.bombTimeLeft = bomb_time_left;
  clutch_s.distToNearestEnemy = !bot.last_enemy_origin_.empty () ? origin.distance (bot.last_enemy_origin_) : 999.0f;
  const auto clutch_cmd = s.tactics.updateClutch (clutch_s);

  // #16 + v8.5 Reliable CT C4 Defuse: Fake-Defuse Tap (0.25s) -> Bait (2.2s), Smoke-Stick, & Direct Proximity Defuse
  float fake_bait = 0.0f;
  const bool allow_defuse_lock = !clutch_cmd.freeFromObjectiveLock &&
                                 (clutch_cmd.pressUseDefuse || macro_call == rbcc::omniscience::MacroCall::CommitDefuse ||
                                  !HumanAutonomous::ShouldFakeDefuse (bot, fake_bait));
  const bool want_defuse_now = (task == TaskId::DefuseBomb) ||
                               (bot.team_ == Team::CT && near_planted_c4 && !has_enemy_ent &&
                                (clutch_cmd.pressUseDefuse || macro_call == rbcc::omniscience::MacroCall::CommitDefuse));
  if (want_defuse_now && game_state.IsBombPlanted () && allow_defuse_lock && !round_over) {
    if (!c4_pos_live.empty () && dist_to_c4 <= 92.0f) {
      auto c4_ang = (c4_pos_live - eyes).angles ();
      c4_ang.x = ClampF (-c4_ang.x, -89.0f, 89.0f);
      c4_ang.z = 0.0f;
      cmd.angles = c4_ang;
      e->v.v_angle = c4_ang;
      cmd.buttons = IN_USE;
      e->v.button = IN_USE;
      bot.UpdateBodyAngles ();
      return;
    }
  }

  // Visible target acquisition (strictly through HumanCopycat::VisualPoint)
  uint8_t cur_weapon = static_cast<uint8_t> (bot.current_weapon_);
  ystl::Vector enemy_pt {};
  uint32_t enemy_token = 0u;
  float enemy_dist = 0.0f;
  bool visible = false;
  if (!is_flashed && !game.IsNullEntity (bot.enemy_) && game.IsAliveEntity (bot.enemy_)) {
    if (HumanCopycat::VisualPoint (e, bot.enemy_, enemy_pt)) {
      visible = true;
      enemy_token = EntityToken (bot.enemy_);
      enemy_dist = enemy_pt.distance (eyes);
      if (now - s.last_enemy_seen_at > 1.2f) {
        s.enemy_first_seen_at = now;
      }
      const int new_enemy_hp = static_cast<int> (bot.enemy_->v.health);
      if (s.shots_in_duel > 0 && new_enemy_hp < s.last_enemy_hp) {
        const float real_react = (s.enemy_first_seen_at > 0.0f) ? ClampF (now - s.enemy_first_seen_at, 0.08f, 0.65f) : 0.20f;
        const bool heavy_hit = (s.last_enemy_hp - new_enemy_hp) >= 65;
        s.brain.onAimFeedback (true, heavy_hit, enemy_dist, real_react);
        s.last_miss_feedback_at = now;
      } else if (s.shots_in_duel >= 4 && (now - s.last_miss_feedback_at) >= 0.55f) {
        const float real_react = (s.enemy_first_seen_at > 0.0f) ? ClampF (now - s.enemy_first_seen_at, 0.08f, 0.65f) : 0.24f;
        s.brain.onAimFeedback (false, false, enemy_dist, real_react);
        s.last_miss_feedback_at = now;
      }
      s.last_enemy_pos = enemy_pt;
      s.last_enemy_seen_at = now;
      s.last_enemy_hp = new_enemy_hp;
      // v9.3 Shared Tactical Blackboard: .TNAV-grounded Bombsite A/B/Mid callout (0.35-0.65s voice delay)
      const auto zone_guess = ClassifyMapZone (enemy_pt);
      const bool enemy_has_c4 = (bot.enemy_->v.weapons & ystl::bit (Weapon::C4)) != 0;
      const bool enemy_has_awp = (bot.enemy_->v.weapons & ystl::bit (Weapon::AWP)) != 0;
      if (enemy_has_c4 || zone_guess != rbcc::omniscience::MapZone::Mid) {
        g_round_attack_zone = zone_guess;
      }
      if (enemy_has_awp && zone_guess == rbcc::omniscience::MapZone::Mid) {
        g_round_enemy_mid_awp = true;
      }
      if ((now - game_state.GetRoundStartTime ()) < 18.0f &&
          (zone_guess == rbcc::omniscience::MapZone::SiteA || zone_guess == rbcc::omniscience::MapZone::SiteB)) {
        g_round_enemy_rushed_early = true;
      }
      omni.postCallout (static_cast<uint8_t> (bot.team_ == Team::CT ? 1u : 0u), slot, enemy_token,
                        ToCoreVec (enemy_pt), zone_guess, enemy_has_c4, enemy_has_awp, now);
    }
  }

  const bool objective = !clutch_cmd.freeFromObjectiveLock && (bot.has_progress_bar_ || bot.HasBombTask () || task == TaskId::PickupItem ||
    ((cmd.buttons & IN_USE) != 0) || bot.current_weapon_ == Weapon::C4);

  // Cancel accidental grenade switch if an enemy appears right in front of us
  if (visible && !bot.IsGrenadeWar ()) {
    bot.is_using_grenade_ = false;
    bot.aim_flags_ &= ~AimFlags::Grenade;
    bot.states_ &= ~(Sense::ThrowExplosive | Sense::ThrowFlashbang | Sense::ThrowSmoke);
    if (rbcc::isUtility (cur_weapon) && !objective) {
      cmd.buttons &= static_cast<uint16_t> (~(IN_ATTACK | IN_ATTACK2));
      bot.SelectBestWeapon ();
      cur_weapon = static_cast<uint8_t> (bot.current_weapon_);
    }
  }

  bool native_utility = !visible && (bot.is_using_grenade_ || has_flag (bot.aim_flags_, AimFlags::Grenade));

  // Ladder & Water direct handling (v9.3: wires LegendsProTech FastLadder diagonal speed-climb when on_ladder)
  if (on_ladder || in_water) {
    ystl::Vector target = bot.dest_origin_;
    if (target.empty ()) target = origin + e->v.v_angle.forward () * 64.0f;
    ystl::Vector to_t = target - origin;
    ystl::Vector look_ang = to_t.angles ();
    look_ang.x = ClampF (-look_ang.x, -85.0f, 85.0f);
    look_ang.z = 0.0f;
    cmd.forward = max_spd;
    cmd.side = 0.0f;
    cmd.buttons |= IN_FORWARD;
    if (on_ladder && !visible) {
      rbcc::pro_tech::ProTechSensor lpts {};
      lpts.now = now;
      lpts.dt = dt;
      lpts.onGround = false;
      lpts.onLadder = true;
      lpts.ducking = is_ducking;
      lpts.maxSpeed = max_spd;
      lpts.velX = e->v.velocity.x;
      lpts.velY = e->v.velocity.y;
      lpts.velZ = e->v.velocity.z;
      lpts.viewYaw = e->v.v_angle.y;
      lpts.viewPitch = e->v.v_angle.x;
      lpts.wishYaw = look_ang.y;
      lpts.ladderNormalYaw = WrapAngle180 (look_ang.y + 180.0f);
      lpts.ladderGoingUp = (to_t.z >= -8.0f);
      lpts.ladderDistToTop = std::max (0.0f, to_t.z);
      const auto lcmd = s.pro_tech.update (lpts);
      if (lcmd.active && lcmd.mode == rbcc::pro_tech::TechMode::FastLadder) {
        if (lcmd.overrideYaw) look_ang.y = lcmd.targetYaw;
        if (lcmd.overridePitch) look_ang.x = ClampF (lcmd.targetPitch, -85.0f, 85.0f);
        if (lcmd.overrideMove) {
          cmd.forward = lcmd.forward;
          cmd.side = lcmd.side;
        }
        if (cmd.forward > 5.0f) cmd.buttons |= IN_FORWARD;
        else if (cmd.forward < -5.0f) { cmd.buttons &= static_cast<uint16_t> (~IN_FORWARD); cmd.buttons |= IN_BACK; }
        if (cmd.side > 5.0f) cmd.buttons |= IN_MOVERIGHT;
        else if (cmd.side < -5.0f) cmd.buttons |= IN_MOVELEFT;
        if (lcmd.pressJump) { cmd.buttons |= IN_JUMP; s.last_jump_at = now; }
      }
    }
    cmd.angles = look_ang;
    e->v.v_angle = look_ang;
    if (in_water && to_t.z > 16.0f) cmd.buttons |= IN_JUMP;
    e->v.button = cmd.buttons;
    bot.UpdateBodyAngles ();
    ++g_total_ticks;
    return;
  }

  // Active C4 planting in bomb zone: hold still and keep planting
  if ((task == TaskId::PlantBomb || bot.has_progress_bar_) && bot.in_bomb_zone_ && bot.has_c4_ && !visible) {
    cmd.forward = 0.0f;
    cmd.side = 0.0f;
    cmd.angles = e->v.v_angle;
    e->v.button = cmd.buttons;
    bot.UpdateBodyAngles ();
    ++g_total_ticks;
    return;
  }

  // Compute expertise & human aim model
  const float expertise = HumanAimCoach::Update (bot, visible ? bot.enemy_ : nullptr);
  auto model = rbcc::expertModel (BuildHumanSkillModel (), expertise);
  if (expertise > 0.0f && cv_human_hltv_skill) {
    const float gap = 1.0f - human_policy::RankPower (e);
    model.aimError *= 1.0f + gap * 1.5f;
    model.reactionMs += gap * 120.0f;
  }
  if (expertise > 0.0f) {
    const float prof = HumanAimCoach::Practice (bot) * expertise;
    model.aimError *= 1.0f - prof * 0.18f;
    model.reactionMs = std::max (90.0f, model.reactionMs * (1.0f - prof * 0.08f));
  }
  // v9 Individual Self-Developing Aim & Per-Weapon Spray Profile (every bot has its own signature!)
  const auto aim_prof = s.brain.buildAimSprayProfile (cur_weapon);
  model.aimError = std::max (0.12f, model.aimError * aim_prof.aimErrorScale);
  model.reactionMs = std::max (75.0f, model.reactionMs + aim_prof.reactionDeltaMs);
  model.turnRate = std::max (120.0f, model.turnRate * aim_prof.turnRateScale);
  if (cur_weapon < 31u) {
    model.recoil[cur_weapon] = std::max (0.45f, aim_prof.weaponRecoilGain);
  }

  // ========================================================================
  // STAGE 1: Connected Hull-Verified World-Space Locomotion (worldWish)
  // ========================================================================
  ystl::Vector world_wish {};
  const bool holding_spot = HumanAutonomous::IsHoldingTacticalSpot (bot);
  bool air_strafe_active = false;
  bool hold_fire_for_brake = false;
  const float feet_z = origin.z - (is_ducking ? 18.0f : 36.0f);
  bool has_flat_side_bypass = false;
  bool front_low_blocked = false;
  bool want_walk = false;
  float active_dist_to_tgt = 0.0f;
  ystl::Vector active_wish_dir {};
  ystl::Vector active_steer_target = bot.dest_origin_;

  if (!hard_frozen && !is_flashed && (!round_over || allow_round_glide) && !holding_spot) {
    // Clear completed PathFlag::Jump upon landing near destination NavArea
    if (bot.HasJumpTravelFlag () && on_ground && (now - s.last_jump_at) > 0.18f &&
        HorizontalDistSq (origin, bot.path_origin_) < 58.0f * 58.0f &&
        std::fabs (origin.z - bot.path_origin_.z) <= 26.0f) {
      bot.current_travel_flags_ &= ~PathFlag::Jump;
    }

    // Choose steer target along connected path_walk_ using flat hull-verified string-pulling
    ystl::Vector steer_target = bot.dest_origin_;
    const bool allow_pull = !bot.HasJumpTravelFlag () &&
                            !has_flag (bot.path_flags_, NodeFlag::Ladder | NodeFlag::Lift | NodeFlag::Goal | NodeFlag::Crouch);
    if (allow_pull && graph.Exists (bot.current_node_index_) && !bot.path_walk_.Empty ()) {
      const bool n1_ok = bot.path_walk_.HasNext () && graph.Exists (bot.path_walk_.Next ());
      const bool n2_ok = bot.path_walk_.HasNextX2 () && graph.Exists (bot.path_walk_.NextX2 ());
      ystl::Vector cand {};
      if (n2_ok && IsFlatHullClear (e, origin, graph[bot.path_walk_.NextX2 ()].origin, is_ducking)) {
        cand = graph[bot.path_walk_.NextX2 ()].origin;
      } else if (n1_ok && IsFlatHullClear (e, origin, graph[bot.path_walk_.Next ()].origin, is_ducking)) {
        cand = graph[bot.path_walk_.Next ()].origin;
      }
      if (!cand.empty ()) {
        steer_target = cand;
        // Keep NavigateData path_walk_ perfectly synchronized (zero CT Mid <-> Spawn ping-pong!)
        if (bot.current_node_index_ != bot.Task ()->data) {
          const ystl::Vector seg = (steer_target - bot.path_origin_).get2d ();
          const ystl::Vector rel = (origin - bot.path_origin_).get2d ();
          if (HorizontalDistSq (origin, bot.path_origin_) < 68.0f * 68.0f || (seg | rel) > 0.0f) {
            bot.AdvanceMovement ();
            bot.dest_origin_ = bot.path_origin_;
            bot.nav_timer_.start ();
          }
        }
      }
    }
    active_steer_target = steer_target;

    ystl::Vector to_tgt = (steer_target - origin).get2d ();
    const float dist_to_tgt = to_tgt.length2d ();
    active_dist_to_tgt = dist_to_tgt;
    if (dist_to_tgt > 14.0f) {
      ystl::Vector wish_dir = to_tgt * (1.0f / dist_to_tgt);

      // Priority 1: Shin-to-Waist Full-Width Bypass Slide (sweeps [feet+19u .. feet+55u])
      const ystl::Vector shin_probe (origin.x, origin.y, feet_z + 37.0f);
      TraceResult tr_c {}, tr_l {}, tr_r {};
      const ystl::Vector left_dir = Rotate2D (wish_dir, 38.0f);
      const ystl::Vector right_dir = Rotate2D (wish_dir, -38.0f);
      engfuncs.pfnTraceHull (shin_probe, shin_probe + wish_dir * 44.0f, 1, head_hull, e, &tr_c);
      engfuncs.pfnTraceHull (shin_probe, shin_probe + left_dir * 42.0f, 1, head_hull, e, &tr_l);
      engfuncs.pfnTraceHull (shin_probe, shin_probe + right_dir * 42.0f, 1, head_hull, e, &tr_r);

      front_low_blocked = (tr_c.fStartSolid || tr_c.fAllSolid || tr_c.flFraction < 0.86f);
      const bool climb_intended = bot.HasJumpTravelFlag () || ((steer_target.z - origin.z) >= 18.0f && dist_to_tgt < 115.0f);
      if (front_low_blocked && !climb_intended) {
        if ((!tr_l.fStartSolid && tr_l.flFraction >= 0.94f) || (!tr_r.fStartSolid && tr_r.flFraction >= 0.94f)) {
          has_flat_side_bypass = true;
          const float side_sign = (tr_l.flFraction >= tr_r.flFraction) ? 1.0f : -1.0f;
          wish_dir = Rotate2D (wish_dir, side_sign * 40.0f).normalize2d ();
        } else {
          TraceResult tr_wl {}, tr_wr {};
          engfuncs.pfnTraceHull (shin_probe, shin_probe + Rotate2D (wish_dir, 58.0f) * 40.0f, 1, head_hull, e, &tr_wl);
          engfuncs.pfnTraceHull (shin_probe, shin_probe + Rotate2D (wish_dir, -58.0f) * 40.0f, 1, head_hull, e, &tr_wr);
          if ((!tr_wl.fStartSolid && tr_wl.flFraction >= 0.94f) || (!tr_wr.fStartSolid && tr_wr.flFraction >= 0.94f)) {
            has_flat_side_bypass = true;
            const float side_sign = (tr_wl.flFraction >= tr_wr.flFraction) ? 1.0f : -1.0f;
            wish_dir = Rotate2D (wish_dir, side_sign * 56.0f).normalize2d ();
          }
        }
      } else if (tr_l.flFraction < 0.85f || tr_r.flFraction < 0.85f) {
        const float bias = (tr_l.flFraction - tr_r.flFraction);
        wish_dir = Rotate2D (wish_dir, ClampF (bias * 34.0f, -30.0f, 30.0f)).normalize2d ();
      }
      active_wish_dir = wish_dir;

      // Lateral-Only Teammate Separation (side-by-side through choke points, never pushed backwards)
      if (!visible) {
        ystl::Vector sep {};
        for (int ci = 0; ci < std::min (game.MaxClients (), kGameMaxPlayers); ++ci) {
          edict_t *ally = game.PlayerOfIndex (ci);
          if (!IsAliveClient (ally) || ally == e) continue;
          if (!game.Is (GameFlags::FreeForAll) && game.GetPlayerTeam (ally) != bot.team_) continue;
          if (std::fabs (ally->v.origin.z - origin.z) > 64.0f) continue;
          const ystl::Vector diff (origin.x - ally->v.origin.x, origin.y - ally->v.origin.y, 0.0f);
          const float d = diff.length2d ();
          if (d > 1.0f && d < 58.0f) {
            sep += diff * ((58.0f - d) / (58.0f * d));
          }
        }
        const float fwd_proj = sep | wish_dir;
        ystl::Vector sep_lat = sep - wish_dir * fwd_proj;
        const float lat_len = sep_lat.length2d ();
        if (lat_len > 0.01f) {
          const float push = std::min (lat_len, 1.0f) * 0.48f;
          wish_dir = (wish_dir + (sep_lat * (1.0f / lat_len)) * push).normalize2d ();
        }
      }

      // Accumulate low-obstacle contact time so Stage 3 vaulting fires before sidestep unstuck
      if (!visible && on_ground && !objective && (speed2d < 48.0f || front_low_blocked)) {
        s.low_block_accum = std::min (2.0f, s.low_block_accum + dt);
      } else {
        s.low_block_accum = std::max (0.0f, s.low_block_accum - dt * 3.0f);
      }

      // Priority 4: Anti-Cubby Progress Monitor (embargo unreachable pocket goal & reroute)
      const int cur_goal = bot.Task ()->data;
      if (cur_goal != s.tracked_goal_node) {
        s.tracked_goal_node = cur_goal;
        s.best_target_dist = dist_to_tgt;
        s.goal_stall_accum = 0.0f;
      } else if (dist_to_tgt < s.best_target_dist - 24.0f) {
        s.best_target_dist = dist_to_tgt;
        s.goal_stall_accum = 0.0f;
      } else if (!visible && !objective && speed2d < 55.0f) {
        s.goal_stall_accum += dt;
      }
      if (s.goal_stall_accum >= 1.30f) {
        s.goal_stall_accum = 0.0f;
        s.stuck_accum = 0.0f;
        HumanAutonomous::NotifyGoalBlocked (bot);
      }

      // Diagonal Forward Sidestep Unstuck (yields to Stage 3 vaulting first!)
      if (!visible && on_ground && speed2d < 18.0f) {
        s.stuck_accum += dt;
        if (s.stuck_accum >= 0.48f && now >= s.sidestep_until) {
          const ystl::Vector diag_l = Rotate2D (wish_dir, 58.0f);
          const ystl::Vector diag_r = Rotate2D (wish_dir, -58.0f);
          TraceResult sl {}, sr {};
          engfuncs.pfnTraceHull (origin, origin + diag_l * 64.0f, 1, human_hull, e, &sl);
          engfuncs.pfnTraceHull (origin, origin + diag_r * 64.0f, 1, human_hull, e, &sr);
          s.sidestep_dir = (sl.flFraction >= sr.flFraction) ? 1.0f : -1.0f;
          if (sl.flFraction < 0.35f && sr.flFraction < 0.35f) {
            s.sidestep_dir *= 2.32f; // wedged deep in V-corner -> ~135 deg step-out
            s.sidestep_until = now + 0.38f;
          } else {
            s.sidestep_until = now + 0.40f;
          }
          ++g_stuck_sidesteps;
        }
      } else {
        s.stuck_accum = std::max (0.0f, s.stuck_accum - dt * 2.5f);
      }

      if (now < s.sidestep_until && !visible) {
        wish_dir = Rotate2D (wish_dir, s.sidestep_dir * 58.0f).normalize2d ();
      }

      // Natural stealth walk speed when hearing enemy nearby pre-contact
      const bool ct_retaking = (bot.team_ == Team::CT && game_state.IsBombPlanted () && !HumanAutonomous::ShouldSaveWeapon (bot));
      want_walk = !visible && !ct_retaking && ((bot.states_ & Sense::HearingEnemy) != 0) &&
                             !bot.last_enemy_origin_.empty () && origin.distance (bot.last_enemy_origin_) < 780.0f &&
                             bot.pev->health > 35.0f;
      // #16 Clutch sound discipline + #19 LateLurker silent walk
      const auto exec_order = rbcc::teamplay::LegendsTeamplayCoordinator::instance ().getExecuteOrder (slot, now);
      if (clutch_cmd.wantSilentWalk || exec_order.wantSilentWalk) {
        want_walk = true;
      }
      // #15 Instant Refrag Sync (< 0.6s trade-kill swing toward killer)
      const auto refrag = s.tactics.evaluateRefrag (static_cast<uint8_t> (bot.team_), ToCoreVec (origin), now);
      if (refrag.active && !visible && !objective) {
        const ystl::Vector to_killer = (ToEngineVec (refrag.tradeTargetPos) - origin).normalize2d ();
        if (to_killer.length_sq2d () > 0.25f) {
          wish_dir = to_killer;
          want_walk = false;
        }
      }
      const float move_mag = want_walk ? (max_spd * 0.50f) : max_spd;
      world_wish = wish_dir * move_mag;
    }
  }

  // #17 Post-Round Weapon Upgrade Pickup (seek better dropped AK-47/M4A1/AWP on ground during round_over)
  if (round_over && !hard_frozen && on_ground && !has_flag (e->v.weapons, ystl::bit (Weapon::AWP))) {
    const bool has_tier4 = has_flag (e->v.weapons, ystl::bit (Weapon::AK47)) || has_flag (e->v.weapons, ystl::bit (Weapon::M4A1));
    edict_t *wbox = nullptr;
    ystl::Vector best_drop {};
    float best_d2 = 380.0f * 380.0f;
    while (!game.IsNullEntity (wbox = engfuncs.pfnFindEntityByString (wbox, "classname", "weaponbox"))) {
      const char *mdl = wbox->v.model.chars ();
      if (!mdl) continue;
      const bool is_ak_m4 = (std::strstr (mdl, "ak47") != nullptr || std::strstr (mdl, "m4a1") != nullptr);
      const bool is_awp = (std::strstr (mdl, "awp") != nullptr);
      const bool want_upgrade = (!has_tier4 && (is_ak_m4 || is_awp));
      if (!want_upgrade) continue;
      const float d2 = HorizontalDistSq (origin, wbox->v.origin);
      if (d2 < best_d2 && std::fabs (wbox->v.origin.z - origin.z) < 48.0f) {
        best_d2 = d2;
        best_drop = wbox->v.origin;
      }
    }
    if (!best_drop.empty ()) {
      if (best_d2 < 64.0f * 64.0f && bot.HasPrimaryWeapon ()) {
        bot.IssueCommand ("drop");
      }
      world_wish = (best_drop - origin).normalize2d () * max_spd;
    }
  }

  // Calm blinded retreat: smoothly back toward nearest lateral wall
  if (is_flashed && !hard_frozen) {
    const ystl::Vector right_b = ystl::Vector (0.0f, s.last_clear_yaw, 0.0f).right ();
    const ystl::Vector fwd_b = ystl::Vector (0.0f, s.last_clear_yaw, 0.0f).forward ();
    TraceResult tl {}, tr {};
    engfuncs.pfnTraceLine (eyes, eyes - right_b * 120.0f, 1, e, &tl);
    engfuncs.pfnTraceLine (eyes, eyes + right_b * 120.0f, 1, e, &tr);
    const ystl::Vector side_v = (tl.flFraction < tr.flFraction) ? (right_b * -0.45f) : (right_b * 0.45f);
    world_wish = (fwd_b * -0.60f + side_v).normalize2d () * (max_spd * 0.72f);
  }

  // ========================================================================
  // STAGE 2: Single-Owner Combat Footwork (Overrides world_wish when visible)
  // ========================================================================
  if (visible && !hard_frozen && (!round_over || round_over_combat) && !is_flashed) {
    const Weapon w = bot.current_weapon_;
    const ystl::Vector to_e = (bot.enemy_->v.origin - origin).get2d ();
    const float d_e = std::max (to_e.length2d (), 1.0f);
    const ystl::Vector dir_e = to_e * (1.0f / d_e);
    const ystl::Vector perp_e (dir_e.y, -dir_e.x, 0.0f);

    if (w == Weapon::Knife) {
      const float weave = (std::sin (now * 5.2f + static_cast<float> (slot)) >= 0.0f) ? 0.32f : -0.32f;
      world_wish = (d_e > 58.0f) ? (dir_e + perp_e * weave).normalize2d () * max_spd : (dir_e * max_spd);
    } else if (w == Weapon::AWP || w == Weapon::Scout) {
      if (now - s.last_awp_shot_at < 0.72f) {
        // Post-shot lateral glide toward nearest wall cover
        TraceResult wl {}, wr {};
        engfuncs.pfnTraceLine (eyes, eyes - perp_e * 160.0f, 1, e, &wl);
        engfuncs.pfnTraceLine (eyes, eyes + perp_e * 160.0f, 1, e, &wr);
        const float cover_sign = (wl.flFraction < wr.flFraction) ? -1.0f : 1.0f;
        world_wish = perp_e * (cover_sign * max_spd);
      } else if (speed2d > 14.0f) {
        world_wish = (e->v.velocity.get2d () * -1.0f).normalize2d () * max_spd;
        hold_fire_for_brake = true;
      } else {
        world_wish.clear ();
      }
    } else {
      const bool in_pause = HumanAimCoach::InBurstPause (bot);
      const float aim_err = HumanAimCoach::CurrentAimError (bot);
      const float acc_thresh = AccurateSpeedThreshold (w);
      if (in_pause || aim_err > 10.5f) {
        // Inter-burst lateral evade-strafe (0.24..0.38s per beat, immediate wall flip)
        TraceResult tr_s {};
        engfuncs.pfnTraceLine (origin, origin + perp_e * (s.strafe_dir * 38.0f), 1, e, &tr_s);
        if (tr_s.flFraction < 0.90f || now >= s.strafe_switch_at) {
          s.strafe_dir = -s.strafe_dir;
          const float beat_jitter = static_cast<float> ((static_cast<uint32_t> (now * 37.0f) ^ s.brain.dnaHash ()) % 11u) * 0.01f;
          s.strafe_switch_at = now + aim_prof.strafeBeatSec + beat_jitter;
        }
        world_wish = perp_e * (s.strafe_dir * max_spd);
      } else if (speed2d > acc_thresh) {
        // Crisp opposite-key counter-strafe brake before accurate burst
        world_wish = (e->v.velocity.get2d () * -1.0f).normalize2d () * max_spd;
        hold_fire_for_brake = (w == Weapon::AK47 || w == Weapon::M4A1 || w == Weapon::Deagle);
      } else {
        world_wish.clear ();
        // Individual Spray Style: OneTapHeadhunter rarely crouch-sprays; SprayArtisan commits deeply!
        const float crouch_roll = static_cast<float> ((s.brain.dnaHash () ^ static_cast<uint32_t> (now * 5.0f)) % 100u) * 0.01f;
        if ((w == Weapon::AK47 || w == Weapon::M4A1) && d_e < aim_prof.sprayCommitDist && on_ground &&
            crouch_roll <= aim_prof.crouchCommitProb) {
          s.crouch_spray_until = std::max (s.crouch_spray_until, now + aim_prof.crouchCommitDur);
        }
      }
    }
  }

  // ========================================================================
  // STAGE 3: Single-Owner Human Vault, Two-Stage Crouch-Jump & Drop Air-Strafe
  // ========================================================================
  const float stage3_dest_dz = !active_steer_target.empty () ? (active_steer_target.z - origin.z) : 0.0f;
  const float stage3_path_d2d = !bot.path_origin_.empty () ? origin.distance2d (bot.path_origin_) : 999.0f;
  const bool stage3_explicit_jump = bot.HasJumpTravelFlag () && stage3_path_d2d < 105.0f;
  const float stage3_jump_cd = (stage3_explicit_jump || stage3_dest_dz >= 18.0f) ? 0.36f : 0.90f;
  if (!visible && !hard_frozen && !is_flashed && !round_over && on_ground && !objective && !s.bhop.isActive () &&
      !holding_spot && world_wish.length_sq2d () > 100.0f && (now >= s.last_jump_at + stage3_jump_cd)) {
    ystl::Vector probe_dir = active_wish_dir;
    if (probe_dir.length_sq2d () < 0.25f && !active_steer_target.empty ()) {
      probe_dir = (active_steer_target - origin).normalize2d ();
    }

    const float dest_dz = stage3_dest_dz;
    const bool explicit_jump_link = stage3_explicit_jump;
    const bool crouch_window_dest = has_flag (bot.path_flags_, NodeFlag::Crouch) && (explicit_jump_link || dest_dz >= 16.0f);
    const bool candidate_obstacle = explicit_jump_link ||
      (!has_flat_side_bypass &&
       ((front_low_blocked && s.low_block_accum >= 0.055f) ||
        (dest_dz >= 18.0f && origin.distance2d (active_steer_target) < 110.0f)));

    if (candidate_obstacle && probe_dir.length_sq2d () > 0.25f) {
      // Confirm obstacle blocks walking above 18u step height
      const ystl::Vector low_start (origin.x, origin.y, feet_z + 37.0f);
      TraceResult tr_blk {};
      engfuncs.pfnTraceHull (low_start, low_start + probe_dir * 44.0f, 1, head_hull, e, &tr_blk);
      const bool low_hit = tr_blk.fStartSolid || tr_blk.fAllSolid || tr_blk.flFraction < 0.90f;

      // Verify overhead head room to jump at current position & valid floor beyond obstacle
      // v9.1: Crouch-window climbs (e.g. de_dust2 B Window) use head_hull (+20u) so low window lintels don't block!
      TraceResult tr_head_up {}, tr_land {};
      const float head_probe_h = crouch_window_dest ? 20.0f : 30.0f;
      const int head_probe_hull = (is_ducking || crouch_window_dest) ? head_hull : human_hull;
      engfuncs.pfnTraceHull (origin, origin + ystl::Vector (0.0f, 0.0f, head_probe_h), 1, head_probe_hull, e, &tr_head_up);
      const bool head_room_ok = !tr_head_up.fStartSolid && !tr_head_up.fAllSolid &&
                                tr_head_up.flFraction > (crouch_window_dest ? 0.50f : 0.70f);

      const ystl::Vector beyond_top (origin.x + probe_dir.x * 54.0f, origin.y + probe_dir.y * 54.0f, feet_z + 64.0f);
      engfuncs.pfnTraceLine (beyond_top, beyond_top + ystl::Vector (0.0f, 0.0f, -220.0f), 1, e, &tr_land);
      const bool landing_floor_ok = !tr_land.fAllSolid && tr_land.flFraction < 0.96f && tr_land.vecPlaneNormal.z >= 0.60f;

      if ((low_hit || explicit_jump_link || crouch_window_dest) && head_room_ok && landing_floor_ok) {
        // Tier 1 (19u..35u): Low parapet / curb / small obstacle -> pure Normal Jump (NO duck!)
        const ystl::Vector tier1_start (origin.x, origin.y, feet_z + 72.0f); // human_hull bottom at feet + 36u
        TraceResult tr_tier1 {};
        engfuncs.pfnTraceHull (tier1_start, tier1_start + probe_dir * 52.0f, 1, human_hull, e, &tr_tier1);
        const bool tier1_clear = !crouch_window_dest && !tr_tier1.fStartSolid && !tr_tier1.fAllSolid &&
                                 tr_tier1.flFraction >= 0.92f && dest_dz <= 35.0f;

        if (tier1_clear) {
          cmd.buttons |= IN_JUMP;
          s.last_jump_at = now;
          s.jump_duck_at = -1.0f; // clean standing jump, zero crouch jerk!
          s.jump_climb_until = now + 0.42f;
          s.low_block_accum = 0.0f;
          bot.jump_time_ = now;
          ++g_jumps_issued;
          ++g_vaults_issued;
        } else {
          // Tier 2 (36u..63u): Medium crate / crouch-window / tall parapet -> Two-Stage Human Crouch-Jump
          // (Full-speed IN_JUMP on ground frame, followed +45..55ms later in mid-air by IN_DUCK leg-tuck!)
          const bool allow_tier2 = explicit_jump_link || crouch_window_dest || dest_dz >= 18.0f || s.low_block_accum >= 0.16f;
          const ystl::Vector tier2_start (origin.x, origin.y, feet_z + 78.0f); // head_hull bottom at feet + 60u
          TraceResult tr_tier2 {};
          engfuncs.pfnTraceHull (tier2_start, tier2_start + probe_dir * 52.0f, 1, head_hull, e, &tr_tier2);
          bool tier2_clear = !tr_tier2.fStartSolid && !tr_tier2.fAllSolid && tr_tier2.flFraction >= 0.90f && dest_dz <= 63.0f;

          if (!tier2_clear && dest_dz <= 63.0f && (crouch_window_dest || explicit_jump_link || dest_dz >= 16.0f)) {
            // v9.1: Low-lintel crouch-window probe (head_hull aligned to window opening [dest_dz+20u], e.g. de_dust2 B Window)
            const float win_z = feet_z + ClampF (std::max (dest_dz + 20.0f, 54.0f), 52.0f, 72.0f);
            const ystl::Vector win_start (origin.x, origin.y, win_z);
            TraceResult tr_win {};
            engfuncs.pfnTraceHull (win_start, win_start + probe_dir * 50.0f, 1, head_hull, e, &tr_win);
            tier2_clear = !tr_win.fStartSolid && !tr_win.fAllSolid && tr_win.flFraction >= 0.85f;
          }

          if (allow_tier2 && tier2_clear) {
            if (is_ducking) {
              // Release duck for 1 tick so standing jump achieves full 63u GoldSrc crouch-jump height
              cmd.buttons &= static_cast<uint16_t> (~IN_DUCK);
            } else {
              cmd.buttons |= IN_JUMP;
              s.last_jump_at = now;
              s.jump_duck_at = now + (crouch_window_dest ? 0.040f : 0.055f); // crisp mid-air leg tuck!
              s.jump_climb_until = now + (crouch_window_dest ? 0.62f : 0.58f);
              s.low_block_accum = 0.0f;
              bot.jump_time_ = now;
              ++g_jumps_issued;
              ++g_vaults_issued;
            }
          }
        }
      }
    }
  }

  // Crouch rules (sole owner — uses delayed mid-air leg tuck, never ground-frame jump+duck speed penalty!)
  if (now >= s.jump_climb_until) {
    s.jump_duck_at = -1.0f;
  }
  const bool midair_leg_tuck = (s.jump_duck_at > 0.0f) && (now >= s.jump_duck_at) && (now < s.jump_climb_until) &&
                               (!on_ground || (now - s.last_jump_at) > 0.12f);
  const bool path_crouch = has_flag (bot.path_flags_, NodeFlag::Crouch);
  const bool exit_crouch = graph.Exists (bot.previous_nodes_[0]) &&
                           has_flag (graph[bot.previous_nodes_[0]].flags, NodeFlag::Crouch) &&
                           !has_flag (graph[bot.previous_nodes_[0]].flags, NodeFlag::Camp | NodeFlag::Goal) &&
                           HorizontalDistSq (origin, graph[bot.previous_nodes_[0]].origin) < 42.0f * 42.0f;
  bool low_ceiling = false;
  if (on_ground && is_ducking) {
    TraceResult tr_up {};
    engfuncs.pfnTraceLine (origin, origin + ystl::Vector (0.0f, 0.0f, 52.0f), 1, e, &tr_up);
    if (tr_up.flFraction < 0.98f) low_ceiling = true;
  }
  const bool hold_crouch = holding_spot && graph.Exists (bot.current_node_index_) &&
                           has_flag (graph[bot.current_node_index_].flags, NodeFlag::Crouch | NodeFlag::Camp);
  if (midair_leg_tuck || path_crouch || exit_crouch || low_ceiling ||
      (visible && now < s.crouch_spray_until) || hold_crouch) {
    cmd.buttons |= IN_DUCK;
  }

  // ========================================================================
  // STAGE 3.5: Legends-Class Pro BHOP Engine (Zero-Interference with Combat/Vault/Stealth)
  // ========================================================================
  rbcc::bhop::BhopCommand bhop_cmd {};
  s.bhop_want_knife = false;
  {
    const bool pro_bhop_on = cv_pro_bhop.As<bool> ();
    const bool nav_safe = !bot.HasJumpTravelFlag () &&
                          !has_flag (bot.path_flags_, NodeFlag::Crouch | NodeFlag::Ladder | NodeFlag::Lift) &&
                          !front_low_blocked && !low_ceiling && !path_crouch && !exit_crouch &&
                          !midair_leg_tuck && (s.stuck_accum < 0.08f) && (now >= s.sidestep_until) &&
                          (now >= s.jump_climb_until);
    const bool base_clear = pro_bhop_on && !visible && !hard_frozen && !is_flashed && !round_over &&
                            !objective && !holding_spot && !native_utility && !want_walk &&
                            (e->v.fov <= 1.0f || e->v.fov >= 89.0f) && // Never BHOP while scoped!
                            world_wish.length_sq2d () > 100.0f;
    const bool bhop_allowed = base_clear && (nav_safe || (!on_ground && s.bhop.isActive ()));

    if (bhop_allowed || s.bhop.isActive ()) {
      rbcc::bhop::BhopSensor bs {};
      bs.now = now;
      bs.dt = dt;
      bs.velX = e->v.velocity.x;
      bs.velY = e->v.velocity.y;
      bs.velZ = e->v.velocity.z;
      bs.viewYaw = e->v.v_angle.y;
      bs.viewPitch = e->v.v_angle.x;
      bs.wishYaw = std::atan2 (world_wish.y, world_wish.x) * (180.0f / 3.14159265358979323846f);
      bs.maxSpeed = max_spd;
      const float live_aa = engfuncs.pfnCVarGetFloat ("sv_airaccelerate");
      bs.airAccelerate = (live_aa > 0.1f) ? live_aa : 10.0f;
      const float live_grav = sv_gravity.As<float> ();
      bs.gravity = (live_grav > 50.0f) ? live_grav : 800.0f;
      bs.onGround = on_ground;
      bs.ducking = is_ducking;
      bs.oldJumpHeld = (e->v.oldbuttons & IN_JUMP) != 0;
      bs.allowed = bhop_allowed;
      bs.distToTarget = active_dist_to_tgt;
      const auto bhop_prof = s.brain.buildBhopProfile ();
      // Self-developed organic BHOP skill blended with server cvar baseline (no hard wall!)
      bs.skill = std::max (0.15f, bhop_prof.learnedSkill * (0.45f + 0.55f * ClampF (cv_pro_bhop_skill.As<float> () * 0.01f, 0.20f, 1.20f)));
      bs.botSeed = s.brain.dnaHash ();
      bs.bhopStyle = bhop_prof.bhopStyle;
      bs.eagerness = bhop_prof.eagerness;
      bs.strafeCadenceScale = bhop_prof.strafeCadenceScale;
      bs.yawSweepScale = bhop_prof.yawSweepScale;
      bs.preStrafeScale = bhop_prof.preStrafeScale;
      bs.leadBiasDeg = bhop_prof.leadBiasDeg;
      bs.preferredMaxChain = bhop_prof.preferredMaxChain;
      bs.knifeOutTendency = bhop_prof.knifeOutTendency;

      const bool ct_retaking_b = (bot.team_ == Team::CT && game_state.IsBombPlanted () && !HumanAutonomous::ShouldSaveWeapon (bot));
      const bool spawn_rollout_b = (now - game_state.GetRoundStartTime ()) < 8.5f;
      bs.urgentRotate = (task == TaskId::EscapeFromBomb) || ct_retaking_b || spawn_rollout_b || (active_dist_to_tgt > 420.0f);
      bs.approachingCorner = ((bot.states_ & (Sense::HearingEnemy | Sense::SuspectEnemy)) != 0) && !ct_retaking_b;

      // Fast GoldSrc geometry clearance probes (ceiling, forward corridor, lateral walls, floor continuity)
      const float travel_yaw = (speed2d > 40.0f)
        ? (std::atan2 (e->v.velocity.y, e->v.velocity.x) * (180.0f / 3.14159265358979323846f))
        : bs.wishYaw;
      const float tr_rad = travel_yaw * (3.14159265358979323846f / 180.0f);
      const ystl::Vector travel_fwd (std::cos (tr_rad), std::sin (tr_rad), 0.0f);
      const ystl::Vector travel_right (std::sin (tr_rad), -std::cos (tr_rad), 0.0f);

      TraceResult tr_ceil {};
      engfuncs.pfnTraceHull (origin, origin + ystl::Vector (0.0f, 0.0f, 48.0f), 1, human_hull, e, &tr_ceil);
      bs.headClearance = (tr_ceil.fStartSolid || tr_ceil.fAllSolid) ? 0.0f
                         : ((tr_ceil.flFraction >= 0.99f) ? 128.0f : (tr_ceil.flFraction * 48.0f));

      // Raise forward clearance hull by +18u (GoldSrc sv_stepsize) so stairs/small curbs don't false-block BHOP!
      const ystl::Vector fwd_probe_start (origin.x, origin.y, origin.z + 18.0f);
      TraceResult tr_fwd {};
      engfuncs.pfnTraceHull (fwd_probe_start, fwd_probe_start + travel_fwd * 144.0f, 1, head_hull, e, &tr_fwd);
      bs.corridorClearDist = (tr_fwd.fStartSolid || tr_fwd.fAllSolid) ? 0.0f : (tr_fwd.flFraction * 144.0f);

      // Enhancement #1: +/-28 deg hull lookahead & <=36u low-obstacle detection
      const ystl::Vector fwd_l28 = Rotate2D (travel_fwd, 28.0f);
      const ystl::Vector fwd_r28 = Rotate2D (travel_fwd, -28.0f);
      TraceResult tr_l28 {}, tr_r28 {};
      engfuncs.pfnTraceHull (fwd_probe_start, fwd_probe_start + fwd_l28 * 144.0f, 1, head_hull, e, &tr_l28);
      engfuncs.pfnTraceHull (fwd_probe_start, fwd_probe_start + fwd_r28 * 144.0f, 1, head_hull, e, &tr_r28);
      bs.lookaheadLeftDist = (tr_l28.fStartSolid || tr_l28.fAllSolid) ? 0.0f : (tr_l28.flFraction * 144.0f);
      bs.lookaheadRightDist = (tr_r28.fStartSolid || tr_r28.fAllSolid) ? 0.0f : (tr_r28.flFraction * 144.0f);

      if (bs.corridorClearDist < 72.0f) {
        const ystl::Vector clear_top (origin.x, origin.y, feet_z + 36.0f + 18.0f);
        TraceResult tr_top {};
        engfuncs.pfnTraceHull (clear_top, clear_top + travel_fwd * 80.0f, 1, head_hull, e, &tr_top);
        if (!tr_top.fStartSolid && !tr_top.fAllSolid && tr_top.flFraction >= 0.90f) {
          bs.lowObstacleHeight = 32.0f;
          bs.lowObstacleClearAbove = true;
        } else {
          // v9.1: Check 40u parkour parapet/crate edge (e.g. de_dust2 A Site parapet) for ParkourKnifeFlow / PhoonCurveCarve
          const ystl::Vector clear_parapet (origin.x, origin.y, feet_z + 42.0f + 18.0f);
          TraceResult tr_par {};
          engfuncs.pfnTraceHull (clear_parapet, clear_parapet + travel_fwd * 76.0f, 1, head_hull, e, &tr_par);
          if (!tr_par.fStartSolid && !tr_par.fAllSolid && tr_par.flFraction >= 0.90f) {
            bs.lowObstacleHeight = 40.0f;
            bs.lowObstacleClearAbove = true;
          }
        }
      }

      TraceResult tr_wl {}, tr_wr {};
      engfuncs.pfnTraceLine (origin, origin - travel_right * 96.0f, 1, e, &tr_wl);
      engfuncs.pfnTraceLine (origin, origin + travel_right * 96.0f, 1, e, &tr_wr);
      bs.leftWallDist = tr_wl.flFraction * 96.0f;
      bs.rightWallDist = tr_wr.flFraction * 96.0f;

      const ystl::Vector ahead_pt (origin.x + travel_fwd.x * 64.0f, origin.y + travel_fwd.y * 64.0f, feet_z + 18.0f);
      TraceResult tr_fl {};
      engfuncs.pfnTraceLine (ahead_pt, ahead_pt + ystl::Vector (0.0f, 0.0f, -80.0f), 1, e, &tr_fl);
      bs.floorAheadOk = !tr_fl.fStartSolid && !tr_fl.fAllSolid && tr_fl.flFraction < 0.94f;

      if (!on_ground) {
        const ystl::Vector feet_pt (origin.x, origin.y, feet_z);
        TraceResult tr_dn {};
        engfuncs.pfnTraceLine (feet_pt, feet_pt + ystl::Vector (0.0f, 0.0f, -256.0f), 1, e, &tr_dn);
        bs.heightAboveGround = tr_dn.flFraction * 256.0f;
      }

      bhop_cmd = s.bhop.update (bs);
      s.bhop_want_knife = bhop_cmd.wantKnife;
      if (bhop_cmd.justHoppedClean || (bhop_cmd.active && bhop_cmd.obstacleAvoided)) {
        s.brain.onBhopFeedback (bhop_cmd.hopSpeedGain, bhop_cmd.strafeSync, bhop_cmd.justHoppedClean, bhop_cmd.chainLength, bhop_cmd.obstacleAvoided);
      }

      if (bhop_cmd.pressJump) {
        cmd.buttons |= IN_JUMP;
        s.last_jump_at = now;
        bot.jump_time_ = now;
        ++g_jumps_issued;
      }
      if (bhop_cmd.clearJump) {
        cmd.buttons &= static_cast<uint16_t> (~IN_JUMP);
      }
      if (bhop_cmd.pressDuck) {
        cmd.buttons |= IN_DUCK;
      }
      if (bhop_cmd.clearDuck && !low_ceiling && !path_crouch && !exit_crouch && !midair_leg_tuck) {
        cmd.buttons &= static_cast<uint16_t> (~IN_DUCK);
      }
    }
  }

  // ========================================================================
  // STAGE 3.6: Legends Pro Movement Tech (#2 Jiggle, #3 Fast Ladder, #4 Wide-Swing/Duck-Tuck, #5 JB/SilentDrop, #6 LJ/CJ)
  // ========================================================================
  rbcc::pro_tech::ProTechCommand pt_cmd {};
  if (!bhop_cmd.active && !hard_frozen && !is_flashed && !round_over && !objective) {
    rbcc::pro_tech::ProTechSensor pts {};
    pts.now = now;
    pts.dt = dt;
    pts.velX = e->v.velocity.x;
    pts.velY = e->v.velocity.y;
    pts.velZ = e->v.velocity.z;
    pts.viewYaw = e->v.v_angle.y;
    pts.viewPitch = e->v.v_angle.x;
    pts.wishYaw = (world_wish.length_sq2d () > 16.0f) ? (std::atan2 (world_wish.y, world_wish.x) * (180.0f / 3.14159265358979323846f)) : e->v.v_angle.y;
    pts.maxSpeed = max_spd;
    pts.onGround = on_ground;
    pts.ducking = is_ducking;
    pts.onLadder = on_ladder;
    pts.oldJumpHeld = (e->v.oldbuttons & IN_JUMP) != 0;
    pts.enemyVisible = visible;
    pts.enemySuspected = ((bot.states_ & (Sense::HearingEnemy | Sense::SuspectEnemy)) != 0);
    pts.enemyHasAwp = (visible && !game.IsNullEntity (bot.enemy_) && (bot.enemy_->v.weapons & ystl::bit (Weapon::AWP)) != 0);
    pts.crossingFireLine = (!on_ground && (visible || pts.enemySuspected));
    pts.cornerPeekDir = s.strafe_dir;
    pts.distToCorner = active_dist_to_tgt;
    pts.nearCover = (s.stuck_accum < 0.05f && !holding_spot);
    const auto peek_prof = s.brain.buildPeekProfile ();
    pts.skill = peek_prof.learnedSkill;
    pts.botSeed = s.brain.dnaHash ();
    pts.peekStyle = peek_prof.peekStyle;
    pts.learnedJiggleOutDur = peek_prof.jiggleOutDur;
    pts.learnedJiggleBackDur = peek_prof.jiggleBackDur;
    pts.learnedWideSwingDur = peek_prof.wideSwingDur;
    pts.jiggleEagerness = peek_prof.jiggleEagerness;
    pts.wideSwingEagerness = peek_prof.wideSwingEagerness;
    pts.doubleJiggleChance = peek_prof.doubleJiggleChance;
    pts.crouchPeekChance = peek_prof.crouchPeekChance;
    if (!on_ground) {
      const ystl::Vector feet_pt (origin.x, origin.y, feet_z);
      TraceResult tr_dn {};
      engfuncs.pfnTraceLine (feet_pt, feet_pt + ystl::Vector (0.0f, 0.0f, -512.0f), 1, e, &tr_dn);
      pts.heightAboveGround = tr_dn.flFraction * 512.0f;
      pts.dropHeight = pts.heightAboveGround;
    }
    if (on_ladder) {
      pts.ladderNormalYaw = WrapAngle180 (e->v.v_angle.y + 180.0f);
      pts.ladderGoingUp = (!active_steer_target.empty () ? (active_steer_target.z >= origin.z - 8.0f) : true);
      pts.ladderDistToTop = !active_steer_target.empty () ? std::max (0.0f, active_steer_target.z - origin.z) : 96.0f;
    }
    pt_cmd = s.pro_tech.update (pts);
    if (pt_cmd.active) {
      if (pt_cmd.mode == rbcc::pro_tech::TechMode::JigglePeek || pt_cmd.mode == rbcc::pro_tech::TechMode::WideSwing) {
        s.last_peek_at = now;
        s.last_peek_awp = pts.enemyHasAwp;
      }
      if (pt_cmd.pressJump) { cmd.buttons |= IN_JUMP; s.last_jump_at = now; }
      if (pt_cmd.clearJump) { cmd.buttons &= static_cast<uint16_t> (~IN_JUMP); }
      if (pt_cmd.pressDuck) { cmd.buttons |= IN_DUCK; }
      if (pt_cmd.clearDuck && !low_ceiling) { cmd.buttons &= static_cast<uint16_t> (~IN_DUCK); }
      if (pt_cmd.holdFire) { hold_fire_for_brake = true; }
    }
  }

  // Fallback single-arc drop air-strafe when BHOP is inactive
  if (!bhop_cmd.active && !on_ground && now >= s.jump_climb_until && e->v.velocity.z < -35.0f && !visible && world_wish.length_sq2d () > 100.0f) {
    air_strafe_active = true;
  }

  // ========================================================================
  // STAGE 4: Single-Owner First-Person Camera, Corner Pie-Slicing & Utility
  // ========================================================================
  ystl::Vector desired = e->v.v_angle;

  // 4A. Ceiling-safe grenade throw check (prevents throwing smokes straight into CT Mid ceiling!)
  if (native_utility && bot.grenade_.length_sq () > 100.0f) {
    const auto launch = bot.grenade_.angles ();
    const float pitch = -launch.x;
    const ystl::Vector gren_ang (
      ClampF ((pitch + 10.0f) * (pitch < -10.0f ? 90.0f / 80.0f : 90.0f / 100.0f), -89.0f, 89.0f),
      launch.y, 0.0f);
    TraceResult tr_ceil {};
    engfuncs.pfnTraceLine (eyes, eyes + gren_ang.forward () * 135.0f, 1, e, &tr_ceil);
    if (!tr_ceil.fStartSolid && tr_ceil.flFraction < 0.82f && tr_ceil.vecPlaneNormal.z < -0.5f) {
      bool lowered_ok = false;
      if (!bot.throw_.empty ()) {
        const auto flat_launch = (bot.throw_ - eyes).angles ();
        const ystl::Vector low_ang (ClampF (-flat_launch.x - 4.0f, -14.0f, 18.0f), flat_launch.y, 0.0f);
        TraceResult tr_low {};
        engfuncs.pfnTraceLine (eyes, eyes + low_ang.forward () * 140.0f, 1, e, &tr_low);
        if (!tr_low.fStartSolid && tr_low.flFraction >= 0.82f) {
          desired = low_ang;
          lowered_ok = true;
        }
      }
      if (!lowered_ok) {
        bot.is_using_grenade_ = false;
        bot.aim_flags_ &= ~AimFlags::Grenade;
        bot.states_ &= ~(Sense::ThrowExplosive | Sense::ThrowFlashbang | Sense::ThrowSmoke);
        cmd.buttons &= static_cast<uint16_t> (~(IN_ATTACK | IN_ATTACK2));
        bot.SelectBestWeapon ();
        native_utility = false;
        cur_weapon = static_cast<uint8_t> (bot.current_weapon_);
        ++g_ceiling_gren_cancels;
      }
    } else {
      desired = gren_ang;
    }
    // v8.3 Map-Specific Pro Utility Lineup override when standing on a known competitive lineup spot
    const auto lineup = omni.findProLineup (
      game.GetMapName (), static_cast<uint8_t> (bot.team_ == Team::CT ? 1u : 0u), ToCoreVec (origin),
      cur_weapon == 9u, cur_weapon == 25u, cur_weapon == 4u, s.brain.tacticalState ().utilityCreativity);
    if (lineup.found) {
      desired.x = lineup.aimPitch;
      desired.y = lineup.aimYaw;
      if (lineup.jumpThrow && on_ground) {
        cmd.buttons |= IN_JUMP;
      }
    }
  }

  // 4B. Visible enemy perception tracking
  if (visible && !native_utility) {
    if (HumanAimCoach::PreferHead (bot, enemy_token) || (aim_prof.headshotBias >= 0.72f && enemy_dist > 280.0f)) {
      HumanCopycat::VisualPoint (e, bot.enemy_, enemy_pt, true);
    }
    const float sample_interval = 0.032f - 0.020f * ClampF (expertise, 0.0f, 1.0f);
    if (s.perceived_token != enemy_token || now >= s.next_perceive || s.perceived_aim.empty ()) {
      s.perceived_token = enemy_token;
      s.next_perceive = now + sample_interval;
      s.perceived_aim = enemy_pt;
      s.perceived_vel = bot.enemy_->v.velocity * (0.72f + 0.24f * ClampF (expertise, 0.0f, 1.0f));
      s.perceived_vel.z *= 0.30f;
    } else {
      s.perceived_aim += s.perceived_vel * dt;
      s.perceived_aim.z += (enemy_pt.z - s.perceived_aim.z) * ClampF (dt * 10.0f, 0.0f, 1.0f);
    }
    ystl::Vector aim_target_pt = s.perceived_aim;
    if (cur_weapon == 18u && !game.IsNullEntity (bot.enemy_)) {
      // Enhancement #9: markeloff AWP moving-target lateral velocity lead (<= 11u)
      const rbcc::Vec lead = rbcc::computeAwpVelocityLead (ToCoreVec (origin), ToCoreVec (s.perceived_aim), ToCoreVec (bot.enemy_->v.velocity));
      aim_target_pt += ToEngineVec (lead);
    }
    desired = (aim_target_pt - eyes).angles ();
    desired.x = -desired.x;
    HumanAimCoach::Seen (bot, enemy_token, s.perceived_aim);
    s.has_smooth_look = false;
  } else {
    s.perceived_token = 0u;
  }

  // 4C. Connected-path head-height navigation camera & corner edge pie-slicing
  if (!visible && !native_utility && !is_flashed) {
    ystl::Vector look_pt {};
    ystl::Vector hold_look {};
    if (!bot.ForcedLookAt ().empty ()) {
      look_pt = bot.ForcedLookAt ();
    } else if (holding_spot && HumanAutonomous::GetHoldLookTarget (bot, hold_look)) {
      look_pt = hold_look;
    } else if (holding_spot && !bot.look_at_.empty ()) {
      look_pt = bot.look_at_;
    } else if (graph.Exists (bot.current_node_index_) && !bot.path_walk_.Empty ()) {
      // Walk up to 3 nodes ahead (~340u) at standing enemy head height (+17u above node center)
      ystl::Vector n1 = bot.path_origin_;
      ystl::Vector n2 {};
      ystl::Vector n3 {};
      if (bot.path_walk_.HasNext () && graph.Exists (bot.path_walk_.Next ())) {
        n2 = graph[bot.path_walk_.Next ()].origin;
      }
      if (bot.path_walk_.HasNextX2 () && graph.Exists (bot.path_walk_.NextX2 ())) {
        n3 = graph[bot.path_walk_.NextX2 ()].origin;
      }
      const ystl::Vector n1_h (n1.x, n1.y, n1.z + 17.0f);
      look_pt = n1_h;
      if (!n2.empty ()) {
        const ystl::Vector n2_h (n2.x, n2.y, n2.z + 17.0f);
        TraceResult tr_n2 {};
        engfuncs.pfnTraceLine (eyes, n2_h, 1, e, &tr_n2);
        if (tr_n2.flFraction >= 0.94f) {
          look_pt = n2_h;
          if (!n3.empty () && origin.distance2d (n3) < 360.0f) {
            const ystl::Vector n3_h (n3.x, n3.y, n3.z + 17.0f);
            TraceResult tr_n3 {};
            engfuncs.pfnTraceLine (eyes, n3_h, 1, e, &tr_n3);
            if (tr_n3.flFraction >= 0.94f) look_pt = n3_h;
          }
        } else {
          // Corner edge pie-slicing: hug 24u past N1 toward occluded N2 at head height
          const ystl::Vector corner_dir = (n2 - n1).normalize2d ();
          look_pt = ystl::Vector (n1.x + corner_dir.x * 24.0f, n1.y + corner_dir.y * 24.0f, n1.z + 17.0f);
        }
      }
    } else if (!bot.dest_origin_.empty ()) {
      look_pt = ystl::Vector (bot.dest_origin_.x, bot.dest_origin_.y, bot.dest_origin_.z + 17.0f);
    }

    if (!look_pt.empty ()) {
      if (holding_spot) {
        // Enhancement #11: NEO Holding-Angle Reaction Gap (+20u Rifle / +28u AWP)
        const rbcc::Vec gap = rbcc::computeHoldingAngleGapOffset (cur_weapon, ToCoreVec (origin), ToCoreVec (look_pt), s.strafe_dir);
        look_pt += ToEngineVec (gap);
      }
      if (!s.has_smooth_look) {
        s.smooth_look_pt = look_pt;
        s.has_smooth_look = true;
      } else {
        const float alpha = 1.0f - std::exp (-dt / 0.070f);
        s.smooth_look_pt = s.smooth_look_pt + (look_pt - s.smooth_look_pt) * alpha;
      }
      const ystl::Vector to_look = s.smooth_look_pt - eyes;
      if (to_look.length_sq2d () > 16.0f) {
        desired = to_look.angles ();
        desired.x = -desired.x;
        const float dz = std::fabs (s.smooth_look_pt.z - eyes.z);
        if (dz > 20.0f || !on_ground) {
          desired.x = ClampF (desired.x, -20.0f, 22.0f);
        } else {
          desired.x = ClampF (desired.x, -6.5f, 8.5f);
        }
        // v8.4 3D Geometric Angle-Clearing ("Slicing the Pie"): 5-ray depth scan when moving into uncleared areas
        if (!holding_spot && on_ground && !s.bhop.isActive () && speed2d > 48.0f && !round_over) {
          rbcc::omniscience::PieSliceInput pin {};
          pin.baseYaw = desired.y;
          constexpr float kOffsets[5] = { -55.0f, -28.0f, 0.0f, 28.0f, 55.0f };
          for (int ri = 0; ri < 5; ++ri) {
            const float ryaw = WrapAngle180 (desired.y + kOffsets[ri]);
            const ystl::Vector rdir = ystl::Vector (0.0f, ryaw, 0.0f).forward ();
            TraceResult rtr {};
            engfuncs.pfnTraceLine (eyes, eyes + rdir * 720.0f, 1, e, &rtr);
            pin.rayDistances[static_cast<size_t> (ri)] = rtr.flFraction * 720.0f;
            pin.rayCleared[static_cast<size_t> (ri)] = (ri == 2);
          }
          const auto pout = omni.computePieSlicePreAim (pin);
          if (pout.hasPriorityAngle) {
            const float delta = WrapAngle180 (pout.preAimYaw - desired.y);
            desired.y = WrapAngle180 (desired.y + ClampF (delta, -28.0f, 28.0f) * 0.45f);
          }
        }
      }
    }
  }

  // 4D. Calm blinded view hold
  if (is_flashed && !hard_frozen) {
    desired = { 0.0f, s.last_clear_yaw, 0.0f };
  }

  // 4E. Enhancement #12: Anti-Flash Turn-Away (162 deg ballistic flick @ ~1350 deg/s + instant snap-back)
  bool dodging_flash = false;
  rbcc::tactics::AntiFlashCommand af_cmd {};
  if (!is_flashed && !native_utility && !objective && !blocked) {
    rbcc::tactics::AntiFlashSensor afs {};
    afs.now = now;
    afs.dt = dt;
    afs.currentYaw = e->v.v_angle.y;
    afs.currentPitch = e->v.v_angle.x;
    const auto fwd = e->v.v_angle.forward ();
    edict_t *gren = nullptr;
    while (!game.IsNullEntity (gren = engfuncs.pfnFindEntityByString (gren, "classname", "grenade"))) {
      if (!game.IsNullEntity (gren->v.owner) && game.GetPlayerTeam (gren->v.owner) == bot.team_) continue;
      const char *mdl = gren->v.model.chars ();
      if (!mdl || !std::strstr (mdl, "flashbang")) continue;
      const ystl::Vector to_f = gren->v.origin - eyes;
      const float d2 = to_f.length_sq ();
      if (d2 < 16.0f || d2 > 540.0f * 540.0f) continue;
      if ((fwd | (to_f * (1.0f / std::sqrt (d2)))) < 0.22f) continue;
      TraceResult tr_f {};
      engfuncs.pfnTraceLine (eyes, gren->v.origin, 1, e, &tr_f);
      if (!tr_f.fAllSolid && !tr_f.fStartSolid && tr_f.flFraction >= 0.88f) {
        afs.flashVisible = true;
        afs.flashYaw = to_f.angles ().y;
        afs.flashDist = std::sqrt (d2);
        afs.flashToken = EntityToken (gren);
        break;
      }
    }
    af_cmd = s.tactics.updateAntiFlash (afs);
    if (af_cmd.active) {
      desired.y = af_cmd.targetYaw;
      desired.x = af_cmd.targetPitch;
      dodging_flash = af_cmd.suppressFire;
    }
  }

  // Wallbang target check
  if (visible && bot.reload_data_.is_reloading && bot.HasAnotherWeaponWithAmmoInClip (bot.current_weapon_)) {
    bot.reload_data_.Clear ();
    cmd.buttons &= static_cast<uint16_t> (~IN_RELOAD);
  }
  const bool aim_available = !objective && !native_utility && !blocked &&
                             bot.buying_finished_ && !bot.reload_data_.is_reloading && task != TaskId::ShootBreakable;
  ystl::Vector remembered {};
  uint32_t remembered_token = 0u;
  bool wallbang = !visible && aim_available && HumanAimCoach::Wallbang (bot, remembered, remembered_token);
  if (!wallbang && !visible && aim_available) {
    // Enhancement #13: CS 1.6 thin-cover wallbang follow-up & directional sound-spam
    rbcc::tactics::WallbangSensor wbs {};
    wbs.now = now;
    wbs.weapon = cur_weapon;
    wbs.selfEyes = ToCoreVec (eyes);
    wbs.enemyVisible = false;
    wbs.lastEnemyPos = ToCoreVec (s.last_enemy_pos);
    wbs.lastEnemySeenAt = s.last_enemy_seen_at;
    wbs.coverPenetrable = (cur_weapon == 28u || cur_weapon == 22u || cur_weapon == 18u || cur_weapon == 26u);
    wbs.coverThickness = 16.0f;
    wbs.coverMaterial = 'W';
    wbs.soundHeard = ((bot.states_ & Sense::HearingEnemy) != 0) && !bot.last_enemy_origin_.empty ();
    wbs.soundOrigin = ToCoreVec (bot.last_enemy_origin_);
    wbs.soundHeardAt = wbs.soundHeard ? now : -100.0f;
    wbs.soundWallPenetrable = wbs.coverPenetrable;
    const auto wb_cmd = s.tactics.evaluateWallbang (wbs);
    if (wb_cmd.shouldSpam) {
      wallbang = true;
      remembered = ToEngineVec (wb_cmd.aimPoint);
      remembered_token = 0x57424E47u;
    }
  }
  if (wallbang) {
    desired = (remembered - eyes).angles ();
    desired.x = -desired.x;
  }

  HumanAimCoach::Prepare (bot, cmd, desired, visible, wallbang, aim_available, holding_spot);
  const float aim_distance = visible ? enemy_dist : (wallbang ? remembered.distance (eyes) : 0.0f);

  const float stress = s.stress.update (dt, static_cast<int> (e->v.health), visible, 1u, bot.reload_data_.is_reloading);
  if (stress > 0.3f) bot.fear_level_ = std::max (bot.fear_level_, stress);

  bool request_fire = (cmd.buttons & IN_ATTACK) != 0 || (cur_weapon == 29u && (cmd.buttons & IN_ATTACK2));
  if (dodging_flash || hold_fire_for_brake || (round_over && !round_over_combat)) request_fire = false;
  if (!visible && !wallbang && !native_utility && !objective && task != TaskId::ShootBreakable) request_fire = false;
  if (!dodging_flash && !hold_fire_for_brake && (!round_over || round_over_combat) && expertise > 0.0f && cv_human_aim_techniques && aim_available && (visible || wallbang)) {
    request_fire = true;
  }

  const auto aim_out = s.aim.update (
    dt, ToCoreVec (desired), ToCoreVec (e->v.punchangle), cur_weapon,
    visible ? enemy_token : remembered_token, request_fire, stress, model,
    aim_distance, speed2d, (e->v.fov > 1.0f && e->v.fov < 89.0f),
    true, expertise, expertise > 0.0f && cv_human_aim_techniques,
    clutch_cmd.iceInVeins);

  cmd.angles = ToEngineVec (aim_out.angles);
  // Direct 1350 deg/s ballistic anti-flash flick & snap-back angle override
  if (af_cmd.active) {
    cmd.angles.y = af_cmd.targetYaw;
    cmd.angles.x = af_cmd.targetPitch;
  }
  if (pt_cmd.active && pt_cmd.overrideYaw && !visible && !af_cmd.active && !is_flashed) {
    cmd.angles.y = pt_cmd.targetYaw;
    if (pt_cmd.overridePitch) cmd.angles.x = pt_cmd.targetPitch;
  }
  if (bhop_cmd.active && bhop_cmd.overrideYaw && !visible && !native_utility && !dodging_flash && !wallbang && !is_flashed) {
    cmd.angles.y = bhop_cmd.targetYaw;
    if (bhop_cmd.overridePitch) {
      cmd.angles.x = bhop_cmd.targetPitch;
    }
    // Keep smooth_look_pt synced to BHOP view so exit transition back to normal camera has zero pop!
    s.smooth_look_pt = eyes + cmd.angles.forward () * 160.0f;
    s.has_smooth_look = true;
  }
  cmd.angles.clamp_angles ();
  cmd.angles.x = ClampF (cmd.angles.x, -89.0f, 89.0f);
  cmd.angles.z = 0.0f;
  if (!is_flashed) {
    s.last_clear_yaw = cmd.angles.y;
  }

  // ========================================================================
  // STAGE 5: Single World-to-View Projection & 1:1 Same-Frame WASD Sync
  // ========================================================================
  if (bhop_cmd.active && bhop_cmd.overrideMove && !visible && !is_flashed && !hard_frozen) {
    cmd.forward = bhop_cmd.forward;
    cmd.side = bhop_cmd.side;
  } else if (pt_cmd.active && pt_cmd.overrideMove && !is_flashed && !hard_frozen) {
    cmd.forward = pt_cmd.forward;
    cmd.side = pt_cmd.side;
  } else if (air_strafe_active) {
    const float wish_yaw = std::atan2 (world_wish.y, world_wish.x) * (180.0f / 3.14159265358979323846f);
    const float err = WrapAngle180 (wish_yaw - cmd.angles.y);
    cmd.forward = 0.0f;
    cmd.side = (std::fabs (err) > 6.0f) ? ((err >= 0.0f ? -1.0f : 1.0f) * max_spd) : 0.0f;
  } else {
    const float rad = cmd.angles.y * (3.14159265358979323846f / 180.0f);
    const float c = std::cos (rad);
    const float sn = std::sin (rad);
    cmd.forward = world_wish.x * c + world_wish.y * sn;
    cmd.side = world_wish.x * sn - world_wish.y * c;
    // Straight-corridor deadzone so slight angle drift doesn't wiggle A/D
    if (std::fabs (cmd.side) < 26.0f && std::fabs (cmd.forward) > 120.0f) {
      cmd.side = 0.0f;
    }
  }

  cmd.forward = ClampF (cmd.forward, -max_spd, max_spd);
  cmd.side = ClampF (cmd.side, -max_spd, max_spd);
  cmd.buttons &= static_cast<uint16_t> (~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT));
  if (cmd.forward > 12.0f) cmd.buttons |= IN_FORWARD;
  else if (cmd.forward < -12.0f) cmd.buttons |= IN_BACK;
  if (cmd.side > 12.0f) cmd.buttons |= IN_MOVERIGHT;
  else if (cmd.side < -12.0f) cmd.buttons |= IN_MOVELEFT;

  // Firing discipline & knife attack
  const bool firearm = cur_weapon != 0u && cur_weapon != 6u && cur_weapon != 29u && !rbcc::isUtility (cur_weapon);
  if (firearm && task != TaskId::ShootBreakable && (!aim_out.fire || blocked || hold_fire_for_brake)) {
    cmd.buttons &= static_cast<uint16_t> (~IN_ATTACK);
  }
  if (firearm && task != TaskId::ShootBreakable && !objective && !native_utility) {
    if (aim_out.fire && !hold_fire_for_brake && (cmd.buttons & IN_ATTACK)) {
      ++s.shots_in_duel;
    }
    HumanAimCoach::Finish (bot, cmd, visible, wallbang, aim_available, aim_out.fire && !hold_fire_for_brake, aim_distance);
  }
  if (cur_weapon == 29u && !objective) {
    cmd.buttons &= static_cast<uint16_t> (~(IN_ATTACK | IN_ATTACK2));
    if (now < s.knife_flourish_until) {
      cmd.buttons |= IN_ATTACK;
    } else if (visible && !blocked && !game.IsNullEntity (bot.enemy_) && game.IsAliveEntity (bot.enemy_)) {
      const float kdist = origin.distance (bot.enemy_->v.origin);
      const float aim_err = std::hypot (rbcc::angleDelta (desired.x, cmd.angles.x), rbcc::angleDelta (desired.y, cmd.angles.y));
      if (kdist <= 76.0f && aim_err <= 42.0f) {
        const bool behind = (util.ViewDot (bot.enemy_, origin) < -0.25f);
        cmd.buttons |= (behind || bot.enemy_->v.health <= 55.0f || kdist <= 56.0f) ? IN_ATTACK2 : IN_ATTACK;
      }
    }
  }
  if (native_utility && rbcc::isUtility (cur_weapon)) {
    const float error = std::hypot (rbcc::angleDelta (desired.x, cmd.angles.x), rbcc::angleDelta (desired.y, cmd.angles.y));
    if (blocked) {
      cmd.buttons |= IN_ATTACK;
    } else if (now < s.gren_release_until) {
      cmd.buttons &= static_cast<uint16_t> (~(IN_ATTACK | IN_ATTACK2));
    } else {
      if (s.gren_pin_started < 0.0f) s.gren_pin_started = now;
      const float held_sec = now - s.gren_pin_started;
      if ((held_sec >= 0.16f && error <= 6.8f) || held_sec >= 0.52f) {
        s.gren_release_until = now + 0.24f;
        s.gren_pin_started = -1.0f;
        cmd.buttons &= static_cast<uint16_t> (~(IN_ATTACK | IN_ATTACK2));
        // v9 Dynamic Utility Lineup Discovery: record bot's own thrown grenade into self-learning DB!
        s.last_thrown_lineup_id = omni.recordThrownLineup (
          game.GetMapName (), static_cast<uint8_t> (bot.team_ == Team::CT ? 1u : 0u), cur_weapon,
          ToCoreVec (origin), cmd.angles.x, cmd.angles.y, !on_ground, slot);
        s.last_thrown_lineup_at = now;
      } else {
        cmd.buttons |= IN_ATTACK;
      }
    }
  } else {
    s.gren_pin_started = -1.0f;
    s.gren_release_until = -1.0f;
    if (native_utility && !objective) {
      cmd.buttons &= static_cast<uint16_t> (~(IN_ATTACK | IN_ATTACK2));
    }
  }

  // Friendly fire safety check
  if (firearm && (cmd.buttons & IN_ATTACK)) {
    TraceResult tr_ff {};
    engfuncs.pfnTraceLine (eyes, eyes + (cmd.angles + e->v.punchangle).forward () * 8192.0f, 0, e, &tr_ff);
    if (IsAliveClient (tr_ff.pHit) && game.GetPlayerTeam (tr_ff.pHit) == bot.team_ && !game.Is (GameFlags::FreeForAll)) {
      cmd.buttons &= static_cast<uint16_t> (~IN_ATTACK);
    }
  }

  if (!std::isfinite (cmd.forward) || !std::isfinite (cmd.side) || !std::isfinite (cmd.up) ||
      !std::isfinite (cmd.angles.x) || !std::isfinite (cmd.angles.y)) {
    cmd.angles = e->v.v_angle;
    cmd.forward = cmd.side = cmd.up = 0.0f;
    cmd.buttons = 0;
    s.initialized = false;
  }

  e->v.v_angle = cmd.angles;
  e->v.button = cmd.buttons;
  bot.UpdateBodyAngles ();
  ++g_total_ticks;
}

} // namespace bot
#endif
