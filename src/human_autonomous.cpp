// AiBo 5.5 — UNSHACKLED LIFELONG AUTONOMOUS AI GoldSrc Bridge Implementation
// Pure emergent brain bridge: zero hardcoded map scripts, online spatial waypoint Q-learning,
// learned 3D sightlines, dual-team strategy co-evolution, and lifelong human skill progression.
// SPDX-License-Identifier: GPL-2.0-or-later

#include <aibo.h>

#if !defined(YSTL_TESTS)
#include "copycat/copycat_autonomous.h"
#include "copycat/copycat_movement.h"
#include "copycat/copycat_sima.h"
#include "copycat/copycat_core.h"
#include "copycat/copycat_routes.h"
#include "copycat/copycat_aim.h"
#include "copycat/copycat_dialogue.h"
#include "copycat/copycat_final.h"
#include "pure_nav_bridge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace bot {

struct HumanAutonomous::Detail {
  static bool UsesSniper (const Bot &bot) { return bot.UsesSniper (); }
  static int FindCoverNode (Bot &bot, float max_dist) { return bot.FindCoverNode (max_dist); }
  static int FindDefendNode (Bot &bot, const ystl::Vector &origin) { return bot.FindDefendNode (origin); }
  static int BestOwnedWeaponIndex (const Bot &bot) { return bot.GetBestOwnedWeaponIndex (); }
  static int BestOwnedPistolIndex (const Bot &bot) { return bot.GetBestOwnedPistolIndex (); }
  static int CurrentNodeIndex (const Bot &bot) { return bot.current_node_index_; }
  static bool CanQueueChat (const Bot &bot) { return !bot.is_creature_ && bot.pending_generated_chat_.empty (); }
  static bool IsInWater (const Bot &bot) { return bot.IsInWater (); }
  static bool IsOnLadder (const Bot &bot) { return bot.IsOnLadder (); }
  static bool IsInNarrowPlace (const Bot &bot) { return bot.IsInNarrowPlace (); }
  static const ystl::Vector &DestOrigin (const Bot &bot) { return bot.dest_origin_; }
  static bool HasBombTask (Bot &bot) { return bot.HasBombTask (); }
  static bool IsReloading (const Bot &bot) { return bot.reload_data_.is_reloading; }
  static bool HearingEnemy (const Bot &bot) { return (bot.states_ & Sense::HearingEnemy) != 0; }
  static void SetJumpTime (Bot &bot, float t) { bot.jump_time_ = t; }
  static void CommitQueuedChat (Bot &bot, ystl::String &&msg, bool team_only, float now, float interval) {
    bot.pending_generated_chat_ = std::move (msg);
    bot.pending_generated_team_ = team_only;
    const float delay = 0.55f + static_cast<float> (bot.pending_generated_chat_.size ()) * bot.rg (0.022f, 0.042f);
    bot.pending_generated_time_ = now + delay;
    bot.next_generated_chat_ = std::max (bot.next_generated_chat_, now + delay + std::max (4.0f, interval));
  }
};

namespace {

// ============================================================================
// 1. Unified AutonomousBrain State (Single Tactical, Goal & Motor Authority)
// ============================================================================
rbcc::aibo5::AutonomousBrain g_brain {};
rbcc::pro_move::ProMovementManager g_pro_move {};
rbcc::sima::TeamChatReasoner g_sima_chat {};
rbcc::sima::RoundSelfImprover g_sima_improver {};
std::array<rbcc::sima::FluidLocomotionEngine, kGameMaxPlayers> g_sima_fluid {};
std::array<bool, kGameMaxPlayers> g_sima_fluid_active {};

// ============================================================================
// AiBo 7.0.3 Ported SIMA-2 + PureNav3D Funnel + DoorVision (13-Ray) + BHOP
// ============================================================================
struct HybridSimaNavState {
  aibo::NavPath path{};
  size_t path_cursor{0};
  aibo::Vec3 current_goal{};
  bool has_goal{false};
  float next_repath_time{0.0f};

  // Anti-180 U-Turn Commitment
  aibo::Vec3 push_dir{};
  bool push_committed{false};
  float push_commit_until{0.0f};

  // DoorVision Ledge / B-Window Vault & Stuck Recovery
  float vault_duck_until{-10.0f};
  float stuck_timer{0.0f};
  float unstuck_until{-10.0f};
  float unstuck_strafe_dir{1.0f};

  // GoldSrc PM_AirAccelerate BHOP Chain & 1.18x SGS Speedcap Guard
  int air_strafe_dir{1};
  float last_air_speed{0.0f};
  float last_sgs_duck_time{-10.0f};
  bool prev_on_ground{true};
  bool bhop_air_active{false};
  float bhop_air_side{0.0f};

  void reset() {
    path = aibo::NavPath{};
    path_cursor = 0;
    current_goal = {};
    has_goal = false;
    next_repath_time = 0.0f;
    push_dir = {};
    push_committed = false;
    push_commit_until = 0.0f;
    vault_duck_until = -10.0f;
    stuck_timer = 0.0f;
    unstuck_until = -10.0f;
    unstuck_strafe_dir = 1.0f;
    air_strafe_dir = 1;
    last_air_speed = 0.0f;
    last_sgs_duck_time = -10.0f;
    prev_on_ground = true;
    bhop_air_active = false;
    bhop_air_side = 0.0f;
  }
};
std::array<HybridSimaNavState, kGameMaxPlayers> g_hybrid_nav {};

inline float HybridNormalizeAngle(float a) noexcept {
  while (a > 180.0f) a -= 360.0f;
  while (a < -180.0f) a += 360.0f;
  return a;
}

inline float HybridAngleDiff(float target, float current) noexcept {
  return HybridNormalizeAngle(target - current);
}

inline aibo::Vec3 HybridYawToForward2D(float yaw_deg) noexcept {
  const float rad = yaw_deg * 0.01745329252f;
  return {std::cos(rad), std::sin(rad), 0.0f};
}

inline aibo::Vec3 HybridYawToRight2D(float yaw_deg) noexcept {
  const float rad = yaw_deg * 0.01745329252f;
  return {std::sin(rad), -std::cos(rad), 0.0f};
}
std::array<float, kGameMaxPlayers> g_crouch_commit_until {};
#if !defined(YSTL_TESTS)
std::array<rbcc::ProWeaponSwitchController, kGameMaxPlayers> g_pro_switch {};
#endif
std::array<float, kGameMaxPlayers> g_last_awp_shot_at {};
std::array<bool, kGameMaxPlayers> g_pm_req_knife {};
std::array<bool, kGameMaxPlayers> g_pm_req_predraw {};
std::array<bool, kGameMaxPlayers> g_pm_req_fastscope {};
std::array<rbcc::aibo5::AutonomousDecision, kGameMaxPlayers> g_decisions {};
std::array<bool, kGameMaxPlayers> g_has_decision {};
std::array<float, kGameMaxPlayers> g_fake_started {};
std::array<float, kGameMaxPlayers> g_fake_cooldown {};
std::array<float, kGameMaxPlayers> g_fake_hold_until {};
std::array<float, kGameMaxPlayers> g_last_obs_time {};
std::array<float, kGameMaxPlayers> g_last_radio_time {};
std::array<int, kGameMaxPlayers> g_round_site_node {};
std::array<int, kGameMaxPlayers> g_committed_goal {};
std::array<float, kGameMaxPlayers> g_committed_until {};
std::array<float, kGameMaxPlayers> g_duck_start {};
std::array<float, kGameMaxPlayers> g_next_duck {};

std::array<int, kGameMaxPlayers> g_prev_committed_goal {};
constexpr size_t kRecentGoalHistory = 6u;
std::array<std::array<int, kRecentGoalHistory>, kGameMaxPlayers> g_recent_goals {};
std::array<std::array<float, kRecentGoalHistory>, kGameMaxPlayers> g_recent_goal_times {};
std::array<uint8_t, kGameMaxPlayers> g_recent_goal_cursor {};
std::array<ystl::Vector, kGameMaxPlayers> g_last_goal_start_pos {};
std::array<int, kGameMaxPlayers> g_hold_goal_node {};
std::array<float, kGameMaxPlayers> g_hold_goal_until {};
std::array<float, kGameMaxPlayers> g_hold_goal_started {};
std::array<float, kGameMaxPlayers> g_hold_goal_cooldown {};
std::array<ystl::Vector, kGameMaxPlayers> g_hold_goal_watch {};
std::array<bool, kGameMaxPlayers> g_has_hold_goal_watch {};
std::array<float, kGameMaxPlayers> g_hold_last_health {};
std::array<float, kGameMaxPlayers> g_next_auto_utility {};
std::array<float, kGameMaxPlayers> g_goal_best_dist {};
std::array<int, kGameMaxPlayers> g_c4_last_goal {};
std::array<float, kGameMaxPlayers> g_c4_best_dist {};
std::array<float, kGameMaxPlayers> g_c4_progress_at {};
std::array<float, kGameMaxPlayers> g_goal_progress_at {};
std::array<int, kGameMaxPlayers> g_hide_node {};
std::array<float, kGameMaxPlayers> g_hide_until {};
std::array<float, kGameMaxPlayers> g_hide_travel_until {};
std::array<bool, kGameMaxPlayers> g_hide_arrived {};
std::array<float, kGameMaxPlayers> g_hide_cooldown {};
std::array<ystl::Vector, kGameMaxPlayers> g_hide_watch {};
std::array<bool, kGameMaxPlayers> g_has_hide_watch {};
std::array<int, kGameMaxPlayers> g_sniper_node {};
std::array<float, kGameMaxPlayers> g_sniper_until {};
std::array<float, kGameMaxPlayers> g_sniper_travel_until {};
std::array<bool, kGameMaxPlayers> g_sniper_arrived {};
std::array<float, kGameMaxPlayers> g_sniper_cooldown {};
std::array<ystl::Vector, kGameMaxPlayers> g_sniper_watch {};
std::array<bool, kGameMaxPlayers> g_has_sniper_watch {};
std::array<int, kGameMaxPlayers> g_retake_node {};
std::array<int, kGameMaxPlayers> g_retake_guard_node {};
std::array<bool, kGameMaxPlayers> g_retake_staged {};
std::array<bool, kGameMaxPlayers> g_retake_ready {};
std::array<bool, kGameMaxPlayers> g_retake_util_thrown {};
float g_retake_sync_start { -1.0f };
bool g_retake_go_signal { false };
std::array<float, kGameMaxPlayers> g_smooth_preaim {};
std::array<float, kGameMaxPlayers> g_corner_peek_yaw {};
std::array<float, kGameMaxPlayers> g_corner_peek_target {};
std::array<float, kGameMaxPlayers> g_corner_peek_next {};
std::array<float, kGameMaxPlayers> g_approaching_corner_dist {};
std::array<ystl::Vector, kGameMaxPlayers> g_pie_slice_anchor {};
std::array<bool, kGameMaxPlayers> g_has_pie_slice {};
std::array<float, kGameMaxPlayers> g_next_pie_probe {};
std::array<float, kGameMaxPlayers> g_knife_anim_until {};
std::array<bool, kGameMaxPlayers> g_knife_anim_stab {};
std::array<float, kGameMaxPlayers> g_next_idle_expr {};
std::array<uint8_t, kGameMaxPlayers> g_last_idle_kind {};
std::array<float, kGameMaxPlayers> g_last_kill_time {};
std::array<bool, kGameMaxPlayers> g_round_end_sprayed {};
std::array<float, kGameMaxPlayers> g_deagle_cjump_next {};
std::array<std::vector<uint16_t>, 2> g_team_visits {};
std::string g_current_map_name {};
std::string g_brain_path {};
std::string g_nickname_path {};
std::string g_dialogue_llm_path {};
std::string g_data_dir_path {};
bool g_started { false };
float g_bomb_planted_at { -1.0f };

// ============================================================================
// 2. Unified Runtime Environment, Vision, Smoke, Motor & Route-Variety State
// ============================================================================
struct MotorActor {
  rbcc::HumanAim aim {};
  rbcc::HumanStress stress {};
  float last_time {}, blind_until {};
  int serial { -1 }, user_id { -1 };
  bool initialized {};
  ystl::Vector smooth_wish {};
  ystl::Vector perceived_aim {}, perceived_vel {};
  uint32_t perceived_token {};
  float next_perceive {};
  // Authentic PC WASD keyboard quantization state (sigma-delta + finger hold hysteresis)
  int8_t wasd_fwd_key {}, wasd_side_key {};
  float wasd_fwd_hold_until {}, wasd_side_hold_until {};
  float wasd_fwd_err {}, wasd_side_err {};
  // Humanized flashbang reaction & calm blind retreat state
  edict_t *flash_seen_ent {};
  float flash_seen_at { -1.0f }, flash_dodge_until { -1.0f }, flash_dodge_yaw {};
  float last_clear_yaw {};
  // Post-round natural momentum glide & celebratory knife flourish
  float round_end_at { -1.0f };
  bool round_end_switched {};
};
std::array<MotorActor, kGameMaxPlayers> g_motor_actors {};

struct SmokeCloud {
  ystl::Vector origin {};
  float expires {};
  edict_t *entity {};
  int serial {};
  bool detonated {};
};
std::array<SmokeCloud, 64> g_clouds {};

struct SplitAssignment {
  int role { -1 }, previous { -1 }, goal { -1 }, middle { -1 };
  bool middle_done {};
  bool goal_reached {};
};
std::array<SplitAssignment, kGameMaxPlayers> g_assignments {};

struct TeamSplitState {
  bool ready {};
  uint32_t roster {};
};
std::array<TeamSplitState, 2> g_split_teams {};

uint32_t g_round_number { 0u };
uint32_t g_route_seed { 1u };
uint16_t g_native_visits[2][4096] {};
int g_last_native_node[kGameMaxPlayers] {};
uint32_t g_bsp_hash { 0u };
uint32_t g_environment { 0u };
float g_next_save { 0.0f };
float g_next_environment { 0.0f };
float g_next_projectiles { 0.0f };
uint64_t g_commands { 0u };
bool g_level_ready { false };
bool g_commands_registered { false };
bool g_round_finished { false };
std::array<bool, kGameMaxPlayers> g_death_seen {};

// ============================================================================
// 3. Unified Physical Human Aim & Shot-Discipline State
// ============================================================================
struct AimContact {
  ystl::Vector point {};
  uint32_t token {};
  float time { -100.0f }, event { -100.0f };
  bool heard {};
};

struct AimObserver {
  int serial { -1 }, user { -1 };
  uint32_t profile {}, target {};
  rbcc::Frame frame {};
  float command { -100.0f }, acquired {}, shot { -100.0f }, pending { -100.0f };
  uint32_t shotTarget {}, pendingTarget {};
  std::array<int, 31> clips {};
  std::array<bool, 31> known {};
  unsigned weapon {};
  uint32_t pendingVictim {};
  float shotDistance { 500.0f };
  bool shotRifleSpray { false };
  bool reaction {}, credited {}, pendingKill {}, pendingHead {};
};

struct AimShooter {
  int serial { -1 }, user { -1 };
  uint32_t profile {}, random { 1u }, headTarget {};
  rbcc::AdaptiveAimLevel skill {};
  rbcc::ShotDiscipline discipline {};
  rbcc::AimStyle style { rbcc::AimStyle::Balanced };
  AimContact contact {};
  float update {}, headUntil {}, zoomNext {}, scopedSince { -1.0f }, wallResume {}, lastShot { -100.0f };
  float practice {}, lastError { 5.0f }, wallWindow { -100.0f };
  unsigned wallShots {}, variation { 1u }, lastWeapon {};
  bool head {}, wallActive {};
};

std::array<AimObserver, kGameMaxPlayers> g_aim_observers {};
std::array<AimShooter, kGameMaxPlayers> g_aim_shooters {};
rbcc::AimKnowledge g_aim_knowledge {};
std::string g_aim_map_name {};
std::string g_aim_data_path {};
uint32_t g_aim_environment { 0u };
bool g_aim_ready { false };
std::array<float, kGameMaxPlayers> g_aim_death_time {};
std::array<int, kGameMaxPlayers> g_aim_death_serial {};

// ============================================================================
// 4. Unified Dialogue / Chat State (Shared Cooldown Across All Chat)
// ============================================================================
ystl::FixedArray<uint32_t, 64> g_chat_history {};
size_t g_chat_history_cursor { 0u };
float g_chat_global_next { 0.0f };
float g_chat_ambient_next { 0.0f };
int g_chat_ambient_last { -1 };

struct DialogueActor {
  rbcc::DialogueMemory memory {};
  uint32_t seed { 1u }, name {};
  int serial { -1 }, user { -1 };
  rbcc::DialogueIntent generated { rbcc::DialogueIntent::Banter };
  bool reply {}, may_reply {};
  bool scope_alive {};
  Team scope_team { Team::Invalid };
  int reply_sender { -1 }, reply_serial { -1 };
  uint32_t reply_name {};
  Team reply_team { Team::Invalid };
};
std::array<DialogueActor, kGameMaxPlayers> g_dialogue {};

struct ChatConversation {
  int sender { -1 }, serial { -1 };
  uint32_t name {};
  Team team { Team::Invalid };
  bool team_only {}, alive {};
  float ready {}, expires {};
  rbcc::DialogueIntent topic { rbcc::DialogueIntent::Greeting };
};
ChatConversation g_conversation {};
unsigned g_generated_lines { 0u };
unsigned g_conversation_replies { 0u };

// ============================================================================
// 5. Unified Lobby (Internet Mode) & Nickname State
// ============================================================================
rbcc::InternetModeSimulator g_internet_sim {};
rbcc::GenerativeNicknameEngine g_nickname_engine {};
uint32_t g_lobby_seed { 1u };
float g_next_join { 0.0f };
float g_next_leave { 0.0f };
unsigned g_lobby_arrivals { 0u };
unsigned g_lobby_departures { 0u };

// ============================================================================
// 6. Single Shared Utility Helpers (Deduplicated Across All Modules)
// ============================================================================
inline rbcc::Vec ToCoreVec (const ystl::Vector &v) {
  return rbcc::Vec (v.x, v.y, v.z);
}

inline ystl::Vector ToEngineVec (const rbcc::Vec &v) {
  return ystl::Vector (v.x, v.y, v.z);
}

inline float ClampF (float v, float lo, float hi) {
  return std::clamp (v, lo, hi);
}

inline int EntitySlot (const edict_t *e) {
  if (!e || game.IsNullEntity (e)) return -1;
  const int idx = game.IndexOfPlayer (e);
  return (idx >= 0 && idx < kGameMaxPlayers) ? idx : -1;
}

inline bool IsAliveClient (const edict_t *e) {
  return e && !e->free && (e->v.flags & FL_CLIENT) && e->v.deadflag == DEAD_NO && e->v.health > 0.0f;
}

inline bool IsRealHuman (edict_t *e) {
  return e && !e->free && (e->v.flags & FL_CLIENT) && !(e->v.flags & FL_FAKECLIENT) && !bots[e];
}

inline uint32_t EntityToken (const edict_t *e) {
  return e ? (static_cast<uint32_t> (game.IndexOfEntity (e)) << 16u) ^ (static_cast<uint32_t> (e->serialnumber) & 65535u) : 0u;
}

inline float WrapAngle180 (float deg) {
  while (deg > 180.0f) deg -= 360.0f;
  while (deg < -180.0f) deg += 360.0f;
  return deg;
}

inline float LobbyRand (float low, float high) {
  return ystl::rg (low, high);
}

int MaxClipForWeapon (Weapon id) {
  switch (id) {
  case Weapon::AWP:
  case Weapon::Scout: return 10;
  case Weapon::Deagle:
  case Weapon::XM1014: return 7;
  case Weapon::M3: return 8;
  case Weapon::USP: return 12;
  case Weapon::P228: return 13;
  case Weapon::Glock18:
  case Weapon::FiveSeven:
  case Weapon::G3SG1: return 20;
  case Weapon::Famas:
  case Weapon::UMP45: return 25;
  case Weapon::Galil: return 35;
  case Weapon::P90: return 50;
  case Weapon::M249: return 100;
  case Weapon::AK47:
  case Weapon::M4A1:
  case Weapon::AUG:
  case Weapon::SG552:
  case Weapon::SG550:
  case Weapon::MP5:
  case Weapon::MAC10:
  case Weapon::TMP:
  case Weapon::Elite: return 30;
  default: break;
  }
  const int cfg_max = conf.FindWeaponById (id).max_clip;
  return cfg_max > 0 ? cfg_max : 30;
}

constexpr uint32_t kAllPrimaryWeaponBits =
  (1u << 3u) | (1u << 5u) | (1u << 7u) | (1u << 8u) | (1u << 12u) | (1u << 13u) |
  (1u << 14u) | (1u << 15u) | (1u << 18u) | (1u << 19u) | (1u << 20u) | (1u << 21u) |
  (1u << 22u) | (1u << 23u) | (1u << 24u) | (1u << 27u) | (1u << 28u) | (1u << 30u);

constexpr uint32_t kAllSniperWeaponBits =
  (1u << 3u) | (1u << 13u) | (1u << 18u) | (1u << 24u);

uint8_t WeaponIdFromModel (const edict_t *e) {
  struct Name { uint8_t id; const char *model; };
  static constexpr Name names[] = {
    {1,"p228"},{3,"scout"},{4,"hegrenade"},{5,"xm1014"},{6,"c4"},{7,"mac10"},{8,"aug"},
    {9,"smokegrenade"},{10,"elite"},{11,"fiveseven"},{12,"ump45"},{13,"sg550"},{14,"galil"},
    {15,"famas"},{16,"usp"},{17,"glock18"},{18,"awp"},{19,"mp5"},{20,"m249"},{21,"m3"},
    {22,"m4a1"},{23,"tmp"},{24,"g3sg1"},{25,"flashbang"},{26,"deagle"},{27,"sg552"},{28,"ak47"},
    {29,"knife"},{30,"p90"}
  };
  for (const auto &n : names) {
    char model[80];
    std::snprintf (model, sizeof model, "models/v_%s.mdl", n.model);
    if (std::strcmp (e->v.viewmodel.chars (), model) == 0) return n.id;
  }
  return 0u;
}

uint32_t AimProfileId (edict_t *e, bool is_bot) {
  const char *name = is_bot ? e->v.netname.chars () : engfuncs.pfnGetPlayerAuthId (e);
  if (!name || !*name || std::strstr (name, "LAN") || std::strstr (name, "PENDING") || std::strstr (name, "UNKNOWN"))
    name = e->v.netname.chars ();
  const auto hash = rbcc::hashBytes (name, std::strlen (name)) & 0x7fffffffu;
  return (hash ? hash : 1u) | (is_bot ? 0x80000000u : 0u);
}

bool SmokeBlocks (const ystl::Vector &from, const ystl::Vector &to) {
  const auto delta = to - from;
  const float length_sq = delta.length_sq ();
  if (length_sq < 140.0f * 140.0f) return false;
  const float seg_length = std::sqrt (length_sq);
  constexpr float kDenseCoreRadius = 90.0f;
  constexpr float kDenseCoreRadiusSq = kDenseCoreRadius * kDenseCoreRadius;

  auto core_thickness = [&] (const ystl::Vector &center, float fade) -> float {
    const ystl::Vector rel = from - center;
    const float proj = rel | delta;
    const float disc = proj * proj - length_sq * (rel.length_sq () - kDenseCoreRadiusSq);
    if (disc <= 0.0f) return 0.0f;
    const float root = std::sqrt (disc);
    const float enter = std::max ((-proj - root) / length_sq, 0.0f);
    const float exit = std::min ((-proj + root) / length_sq, 1.0f);
    if (exit <= enter) return 0.0f;
    const ystl::Vector mid = from + delta * ((enter + exit) * 0.5f);
    const float density = ClampF (1.0f - mid.distance_sq (center) / kDenseCoreRadiusSq, 0.0f, 1.0f);
    return (exit - enter) * seg_length * density * fade;
  };

  float max_thickness = 0.0f;
  for (const auto &cloud : g_clouds) {
    if (!cloud.detonated || cloud.expires <= game.Time ()) continue;
    const float remaining = cloud.expires - game.Time ();
    const float fade = ClampF (remaining / 4.5f, 0.0f, 1.0f);
    const auto center = cloud.origin + ystl::Vector (0.0f, 0.0f, 24.0f);
    max_thickness = std::max (max_thickness, core_thickness (center, fade));
  }
  for (const auto &g : game_state.GetActiveGrenades ()) {
    if (g.kind != GrenadeKind::Smoke || g.origin.empty ()) continue;
    const auto center = g.origin + ystl::Vector (0.0f, 0.0f, 24.0f);
    max_thickness = std::max (max_thickness, core_thickness (center, 1.0f));
  }
  return max_thickness > 110.0f;
}

bool ClearLine (edict_t *e, const ystl::Vector &point, edict_t *target = nullptr) {
  TraceResult result {};
  const auto eyes = e->v.origin + e->v.view_ofs;
  engfuncs.pfnTraceLine (eyes, point, 0, e, &result);
  return !result.fAllSolid && !result.fStartSolid &&
    (result.pHit == target && target != nullptr ? true : result.flFraction >= 0.999f);
}

rbcc::Context ContextFor (edict_t *e, edict_t *preferred = nullptr, bool acquire = true, float range = 2048.0f) {
  rbcc::Context c {};
  const auto team = game.GetPlayerTeam (e);
  c.team = static_cast<uint8_t> (team);
  const float elapsed = game.Time () - game_state.GetRoundStartTime ();
  c.phase = elapsed < 20.0f ? 0 : (elapsed < 60.0f ? 1 : 2);
  c.objective = static_cast<uint8_t> ((game_state.IsBombPlanted () ? 1 : 0) |
    ((static_cast<uint32_t> (e->v.weapons) & (1u << 6u)) ? 2 : 0) |
    (game.IsPlayerVip (e) ? 4 : 0) | (game.MapIs (MapFlags::HostageRescue) ? 8 : 0));
  float nearest = range;
  ystl::Vector target_point {};
  edict_t *target = nullptr;
  for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) {
    auto other = game.PlayerOfIndex (i);
    if (other == e || !IsAliveClient (other)) continue;
    const float distance = e->v.origin.distance (other->v.origin);
    if (game.GetPlayerTeam (other) == team && !game.Is (GameFlags::FreeForAll)) {
      if (distance < 600.0f) ++c.friends;
      continue;
    }
    if (!acquire || (preferred && preferred != other)) continue;
    if (distance >= nearest) continue;
    ystl::Vector point {};
    if (!HumanCopycat::VisualPoint (e, other, point)) continue;
    nearest = distance;
    target = other;
    target_point = point;
  }
  if (target) {
    c.visible = 1;
    c.enemy = ToCoreVec (target_point);
    c.enemyDistance = nearest;
    c.targetToken = EntityToken (target);
    const auto a = (target_point - (e->v.origin + e->v.view_ofs)).angles ();
    c.enemyYaw = rbcc::angleDelta (a.y, e->v.v_angle.y);
    c.enemyPitch = rbcc::angleDelta (-a.x, e->v.v_angle.x);
  }
  return c;
}

rbcc::Frame SnapshotEntity (edict_t *e, bool acquire = true, float range = 2048.0f) {
  rbcc::Frame f {};
  f.origin = ToCoreVec (e->v.origin);
  f.velocity = ToCoreVec (e->v.velocity);
  f.angles = ToCoreVec (e->v.v_angle);
  f.punch = ToCoreVec (e->v.punchangle);
  f.maxSpeed = e->v.maxspeed;
  f.weapon = WeaponIdFromModel (e);
  f.health = static_cast<uint8_t> (ClampF (e->v.health, 0.0f, 255.0f));
  f.state = static_cast<uint8_t> (((e->v.flags & FL_ONGROUND) ? rbcc::Ground : 0) |
    ((e->v.flags & FL_DUCKING) ? rbcc::Crouched : 0) |
    (e->v.movetype == MOVETYPE_FLY ? rbcc::Ladder : 0) |
    (e->v.waterlevel > 1 ? rbcc::Water : 0));
  f.context = ContextFor (e, nullptr, acquire, range);
  return f;
}

uint32_t ComputeEnvironmentFingerprint () {
  uint32_t hash = g_bsp_hash;
  static constexpr const char *vars[] = {
    "sv_gravity", "sv_airaccelerate", "sv_accelerate", "sv_friction", "sv_stopspeed",
    "sv_maxspeed", "sv_stepsize", "sv_maxvelocity", "edgefriction", "sv_wateraccelerate",
    "sv_waterfriction", "sv_bounce"
  };
  for (auto name : vars) {
    const auto value = engfuncs.pfnCVarGetString (name);
    hash = rbcc::hashBytes (name, std::strlen (name), hash);
    hash = rbcc::hashBytes (value ? value : "", std::strlen (value ? value : "") + 1u, hash);
  }
  return hash;
}

void ScanSmokeProjectiles () {
  for (const auto &g : game_state.GetActiveGrenades ()) {
    if (g.kind != GrenadeKind::Smoke || g.origin.empty () || !g.ent || g.ent->free) continue;
    SmokeCloud *found = nullptr;
    for (auto &c : g_clouds)
      if (c.entity == g.ent && c.serial == g.ent->serialnumber && c.expires > game.Time ()) { found = &c; break; }
    if (!found)
      for (auto &c : g_clouds)
        if (c.expires <= game.Time ()) { found = &c; break; }
    if (found && (!found->detonated || found->expires <= game.Time ()))
      *found = { g.origin, game.Time () + 18.0f, g.ent, g.ent->serialnumber, true };
  }
  unsigned checked = 0;
  game.SearchEntities ("classname", "grenade", [&] (edict_t *e) {
    if (++checked > 128u) return EntitySearchResult::Break;
    const char *m = e->v.model.chars ();
    const bool is_smoke = m && std::strstr (m, "w_smokegrenade.mdl") != nullptr;
    const bool settled = is_smoke && e->v.velocity.length_sq () < 64.0f && (e->v.flags & FL_ONGROUND);
    if (settled) {
      bool known = false;
      for (const auto &c : g_clouds)
        if (c.entity == e && c.serial == e->serialnumber) { known = true; break; }
      if (!known)
        for (auto &c : g_clouds)
          if (c.expires <= game.Time ()) {
            c = { e->v.origin, game.Time () + 18.0f, e, e->serialnumber, true };
            break;
          }
    }
    return EntitySearchResult::Continue;
  });
}

rbcc::SkillModel BuildAimSkillModel () {
  rbcc::SkillModel m {};
  float skill = cv_human_aim_skill.As<float> () * 0.01f;
  float reaction = cv_human_reaction_skill.As<float> () * 0.01f;
  float recoil_mastery = 0.85f;
  float move_mastery = 0.82f;
  if (g_started && cv_human_aim_level.As<float> () < 0.0f) {
    const auto &mast = g_brain.mastery ();
    skill = ClampF (skill * (0.45f + 0.65f * mast.aimMastery), 0.30f, 1.05f);
    reaction = ClampF (reaction * (0.45f + 0.65f * mast.reactionMastery), 0.30f, 1.05f);
    recoil_mastery = mast.recoilMastery;
    move_mastery = mast.movementMastery;
  }
  m.turnRate = ClampF (165.0f + 265.0f * skill, 95.0f, 480.0f);
  m.aimError = ClampF (1.65f - 1.28f * skill, 0.28f, 3.5f);
  m.reactionMs = ClampF (295.0f - 155.0f * reaction, 138.0f, 420.0f);
  m.counterStrafeSharpness = ClampF (0.58f + 0.40f * move_mastery, 0.55f, 0.98f);
  for (unsigned i = 0; i < 31u; ++i) {
    const bool rifle = (i == 28u || i == 22u);
    const float base_rec = rifle ? (0.64f + 0.46f * recoil_mastery) : (0.55f + 0.40f * recoil_mastery);
    const float max_recoil = rifle ? 1.12f : 0.96f;
    m.recoil[i] = ClampF (m.recoilSamples[i] ? m.recoil[i] : base_rec, 0.25f, max_recoil);
    if (m.recoilSamples[i] == 0u) m.recoilSamples[i] = 1u;
  }
  return m;
}

void ReprojectCommand (HumanCommand &cmd, const ystl::Vector &new_angles, bool spatial) {
  auto from = cmd.angles;
  auto to = new_angles;
  if (!spatial) { from.x = 0.0f; to.x = 0.0f; }
  ystl::Vector f, r, u, nf, nr, nu;
  from.angle_vectors (&f, &r, &u);
  to.angle_vectors (&nf, &nr, &nu);
  const auto world = f * cmd.forward + r * cmd.side + u * cmd.up;
  cmd.forward = world | nf;
  cmd.side = world | nr;
  cmd.up = spatial ? world | nu : cmd.up;
  cmd.angles = new_angles;
}

// ============================================================================
// 7. AutonomousBrain Exploration & Observation Helpers
// ============================================================================
void RecordTeamNodeVisit (const Bot &bot) {
  const int team_idx = (bot.team_ == Team::CT) ? 1 : (bot.team_ == Team::Terrorist ? 0 : -1);
  if (team_idx < 0) return;
  const int total = graph.Length ();
  if (total <= 0) return;
  auto &visits = g_team_visits[static_cast<size_t> (team_idx)];
  if (static_cast<int> (visits.size ()) != total) visits.assign (static_cast<size_t> (total), 0u);
  const int cur = graph.GetNearest (bot.pev->origin, 256.0f);
  if (graph.Exists (cur) && cur >= 0 && cur < total) {
    auto bump = [&] (int idx, uint16_t amt) {
      if (idx >= 0 && idx < total) {
        uint32_t nv = static_cast<uint32_t> (visits[static_cast<size_t> (idx)]) + amt;
        visits[static_cast<size_t> (idx)] = static_cast<uint16_t> (std::min<uint32_t> (nv, 60000u));
      }
    };
    bump (cur, 2u);
    for (int k = 0; k < kMaxNodeLinks; ++k) {
      const int nb = graph[cur].links[k].index;
      if (nb < 0 || nb >= total) continue;
      bump (nb, 1u);
      for (int m = 0; m < kMaxNodeLinks; ++m) {
        const int nb2 = graph[nb].links[m].index;
        if (nb2 >= 0 && nb2 < total && nb2 != cur) bump (nb2, 1u);
      }
    }
  }
}

bool ComputeEmergentWatchAngles (const Bot &bot, int node_idx, ystl::Vector &out_angles) {
  if (!graph.Exists (node_idx)) return false;
  const uint8_t team_u8 = (bot.team_ == Team::CT) ? 1u : 0u;
  const ystl::Vector node_pos = graph[node_idx].origin;
  const ystl::Vector eyes = node_pos + ystl::Vector (0.0f, 0.0f, 24.0f);

  // 1. Learned enemy peek sightline from EpisodicSemanticMemory (parallax-corrected 3D threat point)
  rbcc::Vec learned_pt {};
  float learned_conf = 0.0f;
  if (g_brain.queryLearnedThreatPoint (node_idx, ToCoreVec (node_pos), team_u8, learned_pt, learned_conf) && learned_conf >= 0.14f) {
    const ystl::Vector target = ToEngineVec (learned_pt);
    TraceResult tr {};
    engfuncs.pfnTraceLine (eyes, target, 1, bot.Ent (), &tr);
    if (!tr.fStartSolid && !tr.fAllSolid && tr.flFraction * eyes.distance (target) >= 180.0f) {
      auto ang = (target - eyes).angles ();
      out_angles = ystl::Vector (ClampF (-ang.x, -28.0f, 28.0f), ang.y, 0.0f);
      return true;
    }
  }

  // 2. Geometric corridor discovery on unexplored nodes: orient down longest open approach corridor
  ystl::Vector focus = node_pos;
  bool has_focus = false;
  if (game_state.IsBombPlanted () && !game_state.GetBombOrigin ().empty ()) {
    focus = game_state.GetBombOrigin ();
    has_focus = true;
  } else {
    const auto &goals = graph.GetPoints (PointType::Goal);
    float best_gd = 1e30f;
    for (const int g : goals) {
      if (!graph.Exists (g)) continue;
      const float gd = node_pos.distance_sq (graph[g].origin);
      if (gd < best_gd) { best_gd = gd; focus = graph[g].origin; has_focus = true; }
    }
  }

  float best_score = -1e9f;
  float best_yaw = bot.pev->v_angle.y;
  float best_pitch = 0.0f;
  for (int step = 0; step < 8; ++step) {
    const float yaw = WrapAngle180 (static_cast<float> (step) * 45.0f);
    const ystl::Vector probe_ang (0.0f, yaw, 0.0f);
    const ystl::Vector dir = probe_ang.forward ();
    TraceResult tr {};
    engfuncs.pfnTraceLine (eyes, eyes + dir * 1500.0f, 1, bot.Ent (), &tr);
    if (tr.fStartSolid || tr.fAllSolid) continue;
    const float clear_dist = tr.flFraction * 1500.0f;
    if (clear_dist < 220.0f) continue;
    float score = clear_dist;
    if (has_focus && focus.distance_sq (node_pos) > 160.0f * 160.0f) {
      ystl::Vector to_focus = focus - node_pos;
      to_focus.z = 0.0f;
      const float flen = to_focus.length2d ();
      if (flen > 1.0f) {
        const float align = (dir.x * to_focus.x + dir.y * to_focus.y) / flen;
        // CTs face outward from defended site toward attackers; Ts/retakers face toward contested objective
        score += ((bot.team_ == Team::CT && !game_state.IsBombPlanted ()) ? -align : align) * 240.0f;
      }
    }
    if (score > best_score) {
      best_score = score;
      best_yaw = yaw;
      best_pitch = 0.0f;
    }
  }
  if (best_score > 0.0f) {
    out_angles = ystl::Vector (best_pitch, best_yaw, 0.0f);
    return true;
  }
  return false;
}

void PushRecentGoal (int slot, int node, float now) {
  if (slot < 0 || slot >= kGameMaxPlayers || !graph.Exists (node)) return;
  const size_t u = static_cast<size_t> (slot);
  g_prev_committed_goal[u] = node;
  for (size_t k = 0u; k < kRecentGoalHistory; ++k) {
    if (g_recent_goals[u][k] == node) {
      g_recent_goal_times[u][k] = now;
      return;
    }
  }
  const size_t cur = static_cast<size_t> (g_recent_goal_cursor[u] % kRecentGoalHistory);
  g_recent_goals[u][cur] = node;
  g_recent_goal_times[u][cur] = now;
  g_recent_goal_cursor[u] = static_cast<uint8_t> ((cur + 1u) % kRecentGoalHistory);
}

bool ScoreRecentGoalHistory (int slot, int cand_node, const ystl::Vector &cand_pos, float now, float &out_penalty) {
  out_penalty = 0.0f;
  if (slot < 0 || slot >= kGameMaxPlayers) return true;
  const size_t u = static_cast<size_t> (slot);
  for (size_t k = 0u; k < kRecentGoalHistory; ++k) {
    const int rg = g_recent_goals[u][k];
    if (!graph.Exists (rg)) continue;
    const float age = now - g_recent_goal_times[u][k];
    if (age < 0.0f || age > 36.0f) continue;
    const float d = cand_pos.distance (graph[rg].origin);
    if (age < 20.0f && (rg == cand_node || d < 280.0f)) return false;
    if (d < 680.0f) {
      out_penalty += 2.65f * (1.0f - age / 36.0f) * (1.0f - d / 680.0f);
    }
  }
  return true;
}

int SelectEmergentObjectiveNode (
  const Bot &bot,
  const rbcc::aibo5::GoalVec *intent_ptr = nullptr,
  const rbcc::Vec *anchor_ptr = nullptr) {
  const int slot = bot.Index ();
  const int total = graph.Length ();
  if (total <= 0) return kInvalidNodeIndex;

  const int team_idx = (bot.team_ == Team::CT) ? 1 : 0;
  const uint8_t team_u8 = static_cast<uint8_t> (team_idx);
  auto &visits = g_team_visits[static_cast<size_t> (team_idx)];
  if (static_cast<int> (visits.size ()) != total) visits.assign (static_cast<size_t> (total), 0u);

  const float round_elapsed = std::max (0.0f, game.Time () - game_state.GetRoundStartTime ());
  const uint8_t phase_u8 = game_state.IsBombPlanted () ? 3u : (round_elapsed < 22.0f ? 0u : (round_elapsed < 58.0f ? 1u : 2u));

  rbcc::aibo5::GoalVec intent {};
  intent.fill (0.5f);
  if (intent_ptr) intent = *intent_ptr;

  const int prev_goal = (slot >= 0 && slot < kGameMaxPlayers) ? g_prev_committed_goal[static_cast<size_t> (slot)] : kInvalidNodeIndex;

  // Discover real bombsite clusters directly from map graph (zero hardcoded coordinates)
  std::array<ystl::Vector, 2> site_wings {};
  int num_wings = 0;
  if (game.MapIs (MapFlags::Demolition)) {
    const auto &goals = graph.GetPoints (PointType::Goal);
    int w0 = kInvalidNodeIndex, w1 = kInvalidNodeIndex;
    float farthest = 400.0f * 400.0f;
    for (const int a : goals) {
      if (!graph.Exists (a) || mode_walls.IsNodeBlocked (graph[a].origin)) continue;
      if (w0 == kInvalidNodeIndex) w0 = a;
      for (const int b : goals) {
        if (!graph.Exists (b) || mode_walls.IsNodeBlocked (graph[b].origin)) continue;
        const float d2 = graph[a].origin.distance_sq (graph[b].origin);
        if (d2 > farthest) { farthest = d2; w0 = a; w1 = b; }
      }
    }
    if (graph.Exists (w0)) site_wings[num_wings++] = graph[w0].origin;
    if (graph.Exists (w1) && w1 != w0) site_wings[num_wings++] = graph[w1].origin;
  }

  // Count how many alive teammates (both humans and bots) currently cover each bombsite wing
  std::array<int, 2> wing_ally_coverage { 0, 0 };
  if (num_wings >= 2) {
    for (int ci = 1; ci <= game.MaxClients (); ++ci) {
      edict_t *ent = game.EntityOfIndex (ci);
      if (!IsAliveClient (ent) || ent == bot.Ent ()) continue;
      if (!game.Is (GameFlags::FreeForAll) && game.GetPlayerTeam (ent) != bot.team_) continue;
      ystl::Vector ref_pos = ent->v.origin;
      if (const Bot *mate = bots[ent]) {
        const int ms = mate->Index ();
        if (ms >= 0 && ms < kGameMaxPlayers && graph.Exists (g_committed_goal[static_cast<size_t> (ms)])) {
          ref_pos = graph[g_committed_goal[static_cast<size_t> (ms)]].origin;
        }
      }
      const float d0 = ref_pos.distance_sq (site_wings[0]);
      const float d1 = ref_pos.distance_sq (site_wings[1]);
      if (d0 < 1250.0f * 1250.0f && d0 <= d1) wing_ally_coverage[0]++;
      else if (d1 < 1250.0f * 1250.0f) wing_ally_coverage[1]++;
    }
  }

  const bool is_sniper = HumanAutonomous::Detail::UsesSniper (bot);
  const bool bomb_planted = game_state.IsBombPlanted () && !game_state.GetBombOrigin ().empty ();
  const ystl::Vector bomb_pos = bomb_planted ? game_state.GetBombOrigin () : ystl::Vector {};

  int best_node = kInvalidNodeIndex;
  float best_score = -1e9f;
  const int step = std::max (1, total / 160);
  const int offset = (std::max (0, slot) * 17 + static_cast<int> (game.Time () * 3.0f)) % step;

  for (int i = offset; i < total; i += step) {
    if (!graph.Exists (i) || mode_walls.IsNodeBlocked (graph[i].origin)) continue;
    const auto flags = graph[i].flags;
    if (has_flag (flags, NodeFlag::Ladder | NodeFlag::DoubleJump | NodeFlag::Lift)) continue;
    if ((bot.team_ == Team::Terrorist && has_flag (flags, NodeFlag::CTOnly)) ||
        (bot.team_ == Team::CT && has_flag (flags, NodeFlag::TerroristOnly))) continue;

    const ystl::Vector &npos = graph[i].origin;
    const float dist = bot.pev->origin.distance (npos);
    const float min_dist = (bomb_planted && bot.team_ == Team::Terrorist) ? 140.0f : 380.0f;
    if (dist < min_dist) continue;
    float recent_pen = 0.0f;
    if (!ScoreRecentGoalHistory (slot, i, npos, game.Time (), recent_pen)) continue;

    // 1. Brain's lifelong spatial Q-value + UCB1 curiosity bonus on this map node
    float score = g_brain.evaluateTacticalNode (i, team_u8, phase_u8, intent) * 2.25f - recent_pen;

    // Forward progression / anti-180-deg reversal continuity
    if (slot >= 0 && slot < kGameMaxPlayers && !g_last_goal_start_pos[static_cast<size_t> (slot)].empty ()) {
      const ystl::Vector travel = (bot.pev->origin - g_last_goal_start_pos[static_cast<size_t> (slot)]).get2d ();
      const float tlen = travel.length2d ();
      if (tlen > 160.0f && dist > 120.0f) {
        const ystl::Vector to_cand = (npos - bot.pev->origin).get2d ();
        const float clen = to_cand.length2d ();
        if (clen > 1.0f) {
          const float dot = (travel.x * to_cand.x + travel.y * to_cand.y) / (tlen * clen);
          if (dot < -0.30f) score -= 1.65f * (-dot);
          else if (dot > 0.15f) score += 0.40f * dot;
        }
      }
    }

    // 2. Intra-round visit freshness
    const float v = static_cast<float> (visits[static_cast<size_t> (i)]);
    score += 2.20f / (1.0f + 0.40f * v);

    // 3. Brain targetAnchor alignment
    if (anchor_ptr) {
      const float ad = npos.distance (ToEngineVec (*anchor_ptr));
      score += ClampF (1.35f - ad / 1600.0f, -0.35f, 1.35f);
    }

    // 4. Emergent objective & team coverage balance (zero hardcoded map rules)
    if (bomb_planted && bot.team_ == Team::Terrorist) {
      // Post-plant T: emergent crossfire perimeter around planted C4
      const float bd = npos.distance (bomb_pos);
      if (bd >= 160.0f && bd <= 980.0f) score += 2.10f * (0.45f + 0.55f * intent[6]);
      else if (bd > 1300.0f) score -= 1.80f;
    } else if (num_wings > 0) {
      int nearest_w = 0;
      float d_site = npos.distance (site_wings[0]);
      if (num_wings >= 2) {
        const float d1 = npos.distance (site_wings[1]);
        if (d1 < d_site) { d_site = d1; nearest_w = 1; }
      }
      if (bot.team_ == Team::CT) {
        // CTs naturally balance coverage across under-defended bombsites & mid connectors,
        // or push/flank when their brain's aggression/stealthFlank intent is high!
        if (num_wings >= 2) {
          const int other_w = 1 - nearest_w;
          const int cov_diff = wing_ally_coverage[other_w] - wing_ally_coverage[nearest_w];
          if (cov_diff > 0 && d_site < 1150.0f) score += std::min (1.85f, static_cast<float> (cov_diff) * 0.85f);
        }
        if (d_site < 980.0f) {
          score += (0.55f + 0.95f * intent[6] + 0.45f * intent[5]) * (1.0f - d_site / 1400.0f);
        } else {
          // Mid / connector / proactive aggression zones
          score += 0.65f * intent[1] + 0.75f * intent[0] + 0.55f * intent[2];
        }
      } else {
        // Terrorists: push/control toward bombsites or probe alternate flank lanes
        if (d_site < 1200.0f) {
          score += (0.85f + 0.90f * intent[0] + 0.55f * intent[5]) * (1.0f - d_site / 1600.0f);
        } else {
          score += 0.80f * intent[2] + 0.65f * intent[1];
        }
      }
    } else {
      score += std::min (dist / 1650.0f, 1.25f);
    }

    // 5. Intrinsic waypoint geometry (sniper sightlines, cover flags, elevation)
    if (is_sniper && has_flag (flags, NodeFlag::Sniper)) score += 1.05f;
    if ((intent[6] > 0.55f || is_sniper) && has_flag (flags, NodeFlag::Camp | NodeFlag::Crouch)) score += 0.45f;

    // 6. Dynamic teammate separation (emergent multi-angle spacing, never stacking)
    for (int ci = 1; ci <= game.MaxClients (); ++ci) {
      edict_t *ent = game.EntityOfIndex (ci);
      if (!IsAliveClient (ent) || ent == bot.Ent ()) continue;
      if (!game.Is (GameFlags::FreeForAll) && game.GetPlayerTeam (ent) != bot.team_) continue;
      const float pd = npos.distance (ent->v.origin);
      if (pd < 420.0f) score -= 1.10f * (1.0f - pd / 420.0f);
      if (const Bot *mate = bots[ent]) {
        const int ms = mate->Index ();
        if (ms >= 0 && ms < kGameMaxPlayers && graph.Exists (g_committed_goal[static_cast<size_t> (ms)])) {
          const float gd = npos.distance (graph[g_committed_goal[static_cast<size_t> (ms)]].origin);
          if (gd < 560.0f) score -= 1.45f * (1.0f - gd / 560.0f);
        }
      }
    }

    const uint32_t h = static_cast<uint32_t> (i * 2654435761u) ^ static_cast<uint32_t> ((slot + 1) * 2246822519u) ^ static_cast<uint32_t> (game.Time () * 7.0f);
    score += static_cast<float> (h & 255u) / 1280.0f;

    if (score > best_score) {
      best_score = score;
      best_node = i;
    }
  }

  // Small-map safety fallback: pick farthest reachable non-previous node when history filters all
  if (!graph.Exists (best_node)) {
    float fallback_score = -1e9f;
    for (int i = offset; i < total; i += step) {
      if (!graph.Exists (i) || mode_walls.IsNodeBlocked (graph[i].origin)) continue;
      const auto flags = graph[i].flags;
      if (has_flag (flags, NodeFlag::Ladder | NodeFlag::DoubleJump | NodeFlag::Lift)) continue;
      if ((bot.team_ == Team::Terrorist && has_flag (flags, NodeFlag::CTOnly)) ||
          (bot.team_ == Team::CT && has_flag (flags, NodeFlag::TerroristOnly))) continue;
      const float dist = bot.pev->origin.distance (graph[i].origin);
      if (dist < 160.0f) continue;
      const float fscore = dist - (i == prev_goal ? 1000.0f : 0.0f);
      if (fscore > fallback_score) {
        fallback_score = fscore;
        best_node = i;
      }
    }
  }

  if (slot >= 0 && slot < kGameMaxPlayers && graph.Exists (best_node)) {
    g_round_site_node[static_cast<size_t> (slot)] = best_node;
  }
  return best_node;
}

int SelectEmergentHoldNode (
  Bot &bot,
  const rbcc::aibo5::AutonomousDecision &dec,
  bool sniper_vantage,
  ystl::Vector &out_watch,
  bool &out_has_watch) {
  out_has_watch = false;
  const int total = graph.Length ();
  if (total <= 0) return kInvalidNodeIndex;
  const int slot = bot.Index ();
  const uint8_t team_u8 = (bot.team_ == Team::CT) ? 1u : 0u;
  const float round_elapsed = std::max (0.0f, game.Time () - game_state.GetRoundStartTime ());
  const uint8_t phase_u8 = game_state.IsBombPlanted () ? 3u : (round_elapsed < 22.0f ? 0u : (round_elapsed < 58.0f ? 1u : 2u));
  const int prev_goal = (slot >= 0 && slot < kGameMaxPlayers) ? g_prev_committed_goal[static_cast<size_t> (slot)] : kInvalidNodeIndex;
  const bool post_plant_t = (bot.team_ == Team::Terrorist && game_state.IsBombPlanted () && !game_state.GetBombOrigin ().empty ());
  const ystl::Vector bomb_pos = post_plant_t ? game_state.GetBombOrigin () : ystl::Vector {};

  int best_node = kInvalidNodeIndex;
  float best_score = -1e9f;
  const int step = std::max (1, total / 220);
  const int offset = (std::max (0, slot) * 11 + static_cast<int> (game.Time () * 5.0f)) % step;

  for (int i = offset; i < total; i += step) {
    if (!graph.Exists (i) || i == prev_goal || mode_walls.IsNodeBlocked (graph[i].origin)) continue;
    const auto flags = graph[i].flags;
    if (has_flag (flags, NodeFlag::Ladder | NodeFlag::DoubleJump | NodeFlag::Lift)) continue;
    if ((bot.team_ == Team::Terrorist && has_flag (flags, NodeFlag::CTOnly)) ||
        (bot.team_ == Team::CT && has_flag (flags, NodeFlag::TerroristOnly))) continue;

    const ystl::Vector &npos = graph[i].origin;
    const float d = bot.pev->origin.distance (npos);
    const float max_reach = sniper_vantage ? 1650.0f : 1250.0f;
    if (d < 96.0f || d > max_reach) continue;
    if (post_plant_t && npos.distance (bomb_pos) > 980.0f) continue;
    float hold_pen = 0.0f;
    if (!ScoreRecentGoalHistory (slot, i, npos, game.Time (), hold_pen)) continue;

    // Occupied check: never stack two teammates onto the exact same hold/vantage node
    bool occupied = false;
    for (const auto &mate : bots) {
      if (&mate == &bot || !mate.is_alive_ || mate.team_ != bot.team_) continue;
      const int ms = mate.Index ();
      if (ms >= 0 && ms < kGameMaxPlayers) {
        const size_t mu = static_cast<size_t> (ms);
        if (g_hide_node[mu] == i || g_sniper_node[mu] == i || mate.pev->origin.distance_sq (npos) < 160.0f * 160.0f) {
          occupied = true;
          break;
        }
      }
    }
    if (occupied) continue;

    int links = 0;
    for (const auto &lk : graph[i].links) if (graph.Exists (lk.index)) ++links;

    float score = g_brain.evaluateTacticalNode (i, team_u8, phase_u8, dec.goal.intent) * 2.40f - 0.65f * hold_pen;
    score += 1.15f * (1.0f - d / (max_reach + 100.0f));

    if (sniper_vantage) {
      if (has_flag (flags, NodeFlag::Sniper)) score += 1.45f;
      if (has_flag (flags, NodeFlag::Camp)) score += 0.65f;
      if (npos.z > bot.pev->origin.z + 24.0f) score += 0.35f;
    } else {
      // Tactical ambush/hide prefers natural cover corners (fewer exposed directions, crouch/camp geometry)
      if (has_flag (flags, NodeFlag::Camp | NodeFlag::Crouch)) score += 0.95f;
      if (links >= 1 && links <= 3) score += 0.65f;
      else if (links >= 6) score -= 0.55f;
    }

    rbcc::Vec learned_pt {};
    float sight_conf = 0.0f;
    if (g_brain.queryLearnedThreatPoint (i, ToCoreVec (npos), team_u8, learned_pt, sight_conf)) {
      score += sight_conf * (sniper_vantage ? 1.10f : 0.75f);
    }

    if (score > best_score) {
      best_score = score;
      best_node = i;
    }
  }

  if (!graph.Exists (best_node) && !sniper_vantage) {
    best_node = HumanAutonomous::Detail::FindCoverNode (bot, 680.0f);
    if (!graph.Exists (best_node)) best_node = HumanAutonomous::Detail::FindDefendNode (bot, ToEngineVec (dec.goal.targetAnchor));
  }
  if (graph.Exists (best_node)) {
    out_has_watch = ComputeEmergentWatchAngles (bot, best_node, out_watch);
  }
  return best_node;
}

int PickMapObjectiveNode (const Bot &bot) {
  const int slot = bot.Index ();
  if (slot >= 0 && slot < kGameMaxPlayers && g_has_decision[static_cast<size_t> (slot)]) {
    const auto &dec = g_decisions[static_cast<size_t> (slot)];
    return SelectEmergentObjectiveNode (bot, &dec.goal.intent, &dec.goal.targetAnchor);
  }
  return SelectEmergentObjectiveNode (bot, nullptr, nullptr);
}

rbcc::aibo5::WorldObservation BuildObservation (const Bot &bot, bool heard_enemy = false, bool update_dt_clock = false) {
  rbcc::aibo5::WorldObservation obs {};
  obs.now = game.Time ();
  const int slot = bot.Index ();
  if (slot >= 0 && slot < kGameMaxPlayers) {
    const size_t u = static_cast<size_t> (slot);
    if (g_last_obs_time[u] > 0.0f && obs.now >= g_last_obs_time[u]) {
      obs.dt = ClampF (obs.now - g_last_obs_time[u], 0.001f, 0.25f);
    } else {
      obs.dt = 0.016f;
    }
    if (update_dt_clock) g_last_obs_time[u] = obs.now;
  } else {
    obs.dt = 0.016f;
  }
  obs.team = (bot.team_ == Team::CT) ? 1u : 0u;
  obs.roundElapsed = std::max (0.0f, game.Time () - game_state.GetRoundStartTime ());
  obs.bombPlanted = game_state.IsBombPlanted ();
  if (obs.bombPlanted && g_bomb_planted_at < 0.0f) g_bomb_planted_at = game.Time ();
  if (!obs.bombPlanted) g_bomb_planted_at = -1.0f;
  obs.bombElapsed = (obs.bombPlanted && g_bomb_planted_at >= 0.0f) ? std::max (0.0f, game.Time () - g_bomb_planted_at) : 0.0f;
  obs.inBombZone = bot.in_bomb_zone_;
  if (obs.bombPlanted) obs.roundPhase = 3u;
  else if (obs.roundElapsed < 22.0f) obs.roundPhase = 0u;
  else if (obs.roundElapsed < 58.0f) obs.roundPhase = 1u;
  else obs.roundPhase = 2u;

  const bool ffa = game.Is (GameFlags::FreeForAll);
  int allies = 0, enemies = 0, team_snipers = 0;
  bool team_has_any_primary = false;
  bool ally_broke = false;
  for (int i = 1; i <= game.MaxClients (); ++i) {
    edict_t *ent = game.EntityOfIndex (i);
    if (!IsAliveClient (ent)) continue;
    const Team t = game.GetPlayerTeam (ent);
    if (t != Team::CT && t != Team::Terrorist) continue;
    if (!ffa && t == bot.team_) {
      ++allies;
      const uint32_t wbits = static_cast<uint32_t> (ent->v.weapons);
      const bool ent_has_prim = (wbits & kAllPrimaryWeaponBits) != 0u;
      if (ent_has_prim) team_has_any_primary = true;
      if ((wbits & kAllSniperWeaponBits) != 0u) ++team_snipers;
      if (ent != bot.Ent () && !ent_has_prim) {
        if (const Bot *mate = bots[ent]) {
          if (mate->money_amount_ < 2100) ally_broke = true;
        } else if (obs.roundElapsed < 15.0f) {
          ally_broke = true;
        }
      }
    } else if (ent != bot.Ent ()) {
      ++enemies;
    }
  }
  if (ffa) allies = 1;
  obs.aliveAllies = static_cast<uint8_t> (std::clamp (allies, 1, 32));
  obs.aliveEnemies = static_cast<uint8_t> (std::clamp (enemies, 0, 32));
  obs.teamSniperCount = static_cast<uint8_t> (std::clamp (team_snipers, 0, 32));

  int team_money_sum = 0, team_money_cnt = 0;
  for (const auto &mate : bots) {
    if (mate.team_ == bot.team_) {
      team_money_sum += mate.money_amount_;
      ++team_money_cnt;
    }
  }
  obs.teamAvgMoney = team_money_cnt > 0 ? (static_cast<float> (team_money_sum) / static_cast<float> (team_money_cnt)) : static_cast<float> (bot.money_amount_);
  obs.allyNeedsWeapon = ally_broke;
  obs.isPistolRound = (obs.roundElapsed < 20.0f && !team_has_any_primary && obs.teamAvgMoney <= 1050.0f && bot.money_amount_ <= 1050);
  obs.roundWon = game_state.IsRoundOver () && bot.is_alive_;

  obs.health = bot.pev->health;
  obs.armor = bot.pev->armorvalue;
  obs.money = static_cast<float> (bot.money_amount_);
  obs.hasPrimary = bot.HasPrimaryWeapon ();
  obs.hasSecondary = bot.HasSecondaryWeapon ();

  // Exact per-weapon clip normalization (reporting primary/secondary readiness even when holding knife/utility)
  Weapon eval_weap = bot.current_weapon_;
  int clip = bot.GetAmmoInClip ();
  if (eval_weap == Weapon::Knife || eval_weap == Weapon::C4 ||
      eval_weap == Weapon::Explosive || eval_weap == Weapon::Flashbang || eval_weap == Weapon::Smoke) {
    const auto &tab = conf.GetWeapons ();
    const int best_idx = bot.HasPrimaryWeapon ()
      ? HumanAutonomous::Detail::BestOwnedWeaponIndex (bot)
      : HumanAutonomous::Detail::BestOwnedPistolIndex (bot);
    if (best_idx > 0 && best_idx < tab.size<int32_t> ()) {
      eval_weap = tab[best_idx].id;
      clip = bot.ammo_in_clip_[eval_weap];
    }
  }
  const int max_clip = MaxClipForWeapon (eval_weap);
  obs.ammoRatio = (clip >= 0 && max_clip > 0)
    ? std::clamp (static_cast<float> (clip) / static_cast<float> (max_clip), 0.0f, 1.0f)
    : 1.0f;

  obs.isSniper = (bot.current_weapon_ == Weapon::AWP || bot.current_weapon_ == Weapon::Scout || bot.current_weapon_ == Weapon::G3SG1 || bot.current_weapon_ == Weapon::SG550);
  obs.hasUtility = (bot.pev->weapons & ((1 << static_cast<int> (Weapon::Explosive)) | (1 << static_cast<int> (Weapon::Flashbang)) | (1 << static_cast<int> (Weapon::Smoke)))) != 0;
  obs.hasBomb = bot.has_c4_;
  obs.flashlightOn = (bot.pev->effects & EF_DIMLIGHT) != 0;
  const int raw_node = HumanAutonomous::Detail::CurrentNodeIndex (bot);
  const int cur_node = graph.Exists (raw_node) ? raw_node : graph.GetNearest (bot.pev->origin, 256.0f);
  obs.currentNodeIndex = graph.Exists (cur_node) ? cur_node : -1;
  if (graph.Exists (cur_node)) {
    const float sky_color = illum.GetSkyColor ();
    const float light_level = graph[cur_node].light;
    obs.isDarkArea = (sky_color >= 50.0f && light_level <= 15.0f) || (sky_color < 50.0f && light_level < 40.0f);
  }

  obs.selfPos = ToCoreVec (bot.pev->origin);
  obs.selfVel = ToCoreVec (bot.pev->velocity);

  if (obs.bombPlanted && !game_state.GetBombOrigin ().empty ()) {
    obs.objectivePos = ToCoreVec (game_state.GetBombOrigin ());
    obs.hasValidObjective = true;
  } else if (graph.Exists (bot.chosen_goal_index_) && bot.pev->origin.distance (graph[bot.chosen_goal_index_].origin) > 180.0f) {
    obs.objectivePos = ToCoreVec (graph[bot.chosen_goal_index_].origin);
    obs.hasValidObjective = true;
  } else {
    const int map_obj = PickMapObjectiveNode (bot);
    if (graph.Exists (map_obj)) {
      obs.objectivePos = ToCoreVec (graph[map_obj].origin);
      obs.hasValidObjective = true;
    } else {
      obs.objectivePos = obs.selfPos;
      obs.hasValidObjective = false;
    }
  }

  if (!game.IsNullEntity (bot.enemy_) && game.IsAliveEntity (bot.enemy_)) {
    obs.enemyVisible = true;
    obs.enemyPos = ToCoreVec (bot.enemy_->v.origin);
    obs.enemyVel = ToCoreVec (bot.enemy_->v.velocity);
    obs.enemyDistance = bot.pev->origin.distance (bot.enemy_->v.origin);
    const auto toEnemy = (bot.enemy_->v.origin - bot.pev->origin).angles ();
    obs.enemyYawDelta = WrapAngle180 (toEnemy.y - bot.pev->v_angle.y);
    obs.opponentToken = EntityToken (bot.enemy_);
    obs.timeSinceContact = 0.0f;
  } else if (!game.IsNullEntity (bot.last_enemy_) && game.IsAliveEntity (bot.last_enemy_)) {
    obs.enemyVisible = false;
    obs.heardEnemy = heard_enemy;
    obs.enemyPos = ToCoreVec (bot.last_enemy_origin_);
    obs.enemyDistance = bot.pev->origin.distance (bot.last_enemy_origin_);
    obs.opponentToken = EntityToken (bot.last_enemy_);
    obs.timeSinceContact = bot.see_enemy_timer_.started ()
      ? std::max (0.0f, bot.see_enemy_timer_.elapsed_time ())
      : 99.0f;
  } else {
    obs.timeSinceContact = 99.0f;
  }

  return obs;
}

void EnsureBombSiteSplit (Team team) {
  if (team != Team::CT && team != Team::Terrorist) return;
  auto &plan = g_split_teams[static_cast<size_t> (team)];
  std::vector<rbcc::SplitMember> members;
  uint32_t roster = 2166136261u;
  ystl::Vector spawn {};
  for (auto &b : bots) {
    if (!IsAliveClient (b.Ent ()) || game.GetPlayerTeam (b.Ent ()) != team) continue;
    const int index = b.Index ();
    if (index < 0 || index >= kGameMaxPlayers) continue;
    const bool bomb = (static_cast<uint32_t> (b.pev->weapons) & (1u << 6u)) != 0;
    members.push_back ({ index, g_assignments[static_cast<size_t> (index)].previous, bomb });
    roster = rbcc::hashBytes (&index, sizeof index, roster);
    roster = rbcc::hashBytes (&bomb, sizeof bomb, roster);
    spawn += b.pev->origin;
  }
  if (members.size () < 2u || (plan.ready && plan.roster == roster)) return;
  const auto &goals = graph.GetPoints (PointType::Goal);
  int wing[2] { kInvalidNodeIndex, kInvalidNodeIndex };
  float farthest = 512.0f * 512.0f;
  for (const int a : goals) {
    for (const int b : goals) {
      if (!graph.Exists (a) || !graph.Exists (b) || mode_walls.IsNodeBlocked (graph[a].origin) || mode_walls.IsNodeBlocked (graph[b].origin)) continue;
      const float d = graph[a].origin.distance_sq (graph[b].origin);
      if (d > farthest) { farthest = d; wing[0] = a; wing[1] = b; }
    }
  }
  if (!graph.Exists (wing[0]) || !graph.Exists (wing[1])) return;
  spawn *= 1.0f / static_cast<float> (members.size ());
  const auto site_center = (graph[wing[0]].origin + graph[wing[1]].origin) * 0.5f;
  const auto center = (site_center + spawn) * 0.5f;
  int middle = kInvalidNodeIndex;
  float mid_cost = 1e30f;
  for (int i = 0; i < graph.Length (); ++i) {
    const auto &node = graph[i];
    if (mode_walls.IsNodeBlocked (node.origin)) continue;
    if ((team == Team::Terrorist && has_flag (node.flags, NodeFlag::CTOnly)) ||
        (team == Team::CT && has_flag (node.flags, NodeFlag::TerroristOnly))) continue;
    if (has_flag (node.flags, NodeFlag::Goal | NodeFlag::Ladder) || node.origin.distance_sq (spawn) < 160.0f * 160.0f) continue;
    if (node.origin.distance_sq (graph[wing[0]].origin) < 300.0f * 300.0f || node.origin.distance_sq (graph[wing[1]].origin) < 300.0f * 300.0f) continue;
    unsigned links = 0;
    for (const auto &l : node.links) if (graph.Exists (l.index)) ++links;
    const float cost = node.origin.distance (center) + node.origin.distance (spawn) * 0.2f - static_cast<float> (links) * 35.0f;
    if (cost < mid_cost) { middle = i; mid_cost = cost; }
  }
  auto roles = rbcc::splitRoles (members, g_route_seed ^ roster);
  for (size_t i = 0; i < members.size (); ++i) {
    auto &a = g_assignments[static_cast<size_t> (members[i].slot)];
    if (plan.ready && a.role >= 0 && graph.Exists (a.goal) && !mode_walls.IsNodeBlocked (graph[a.goal].origin)) {
      if (members[i].bomb) { a.middle = kInvalidNodeIndex; a.middle_done = true; }
      continue;
    }
    a.role = roles[i];
    a.middle = members[i].bomb ? kInvalidNodeIndex : middle;
    a.middle_done = members[i].bomb;
    const int site = a.role == 2 ? static_cast<int> ((g_route_seed ^ static_cast<uint32_t> (members[i].slot)) & 1u) : a.role;
    a.goal = wing[site];
    float best = 1e30f;
    for (const int g : goals) {
      if (!graph.Exists (g) || graph[g].origin.distance_sq (graph[wing[site]].origin) > 420.0f * 420.0f) continue;
      const float cost = HumanCopycat::RouteWeight (team, g);
      if (cost < best) { best = cost; a.goal = g; }
    }
  }
  plan.ready = true;
  plan.roster = roster;
}

bool CanBackstabOpportunity (const Bot &bot, edict_t *enemy) {
  if (!bot.is_alive_ || game.IsNullEntity (enemy) || !game.IsAliveEntity (enemy)) return false;
  const float dist = bot.pev->origin.distance (enemy->v.origin);
  if (dist > 220.0f || dist < 12.0f) return false;
  // Enemy must be facing away from the bot (back exposed)
  const float facing_dot = util.ViewDot (enemy, bot.pev->origin);
  if (facing_dot >= -0.20f) return false;
  // Avoid reckless backstab attempts when severely wounded unless out of ammo
  if (bot.pev->health < 25.0f && bot.GetAmmoInClip () > 0) return false;
  // Avoid chasing a backstab if another enemy is nearby watching
  for (const auto &cl : clients) {
    if (!IsAliveClient (cl.ent) || cl.ent == bot.Ent () || cl.ent == enemy) continue;
    if (!game.Is (GameFlags::FreeForAll) && game.GetPlayerTeam (cl.ent) == bot.team_) continue;
    if (cl.ent->v.origin.distance (bot.pev->origin) < 550.0f && util.ViewDot (cl.ent, bot.pev->origin) > 0.35f) return false;
  }
  return true;
}

bool ShouldUseKnifeCombat (const Bot &bot, edict_t *enemy, bool is_reloading, bool has_other_ammo) {
  if (!bot.is_alive_ || game.IsNullEntity (enemy) || !game.IsAliveEntity (enemy)) return false;
  const float dist = bot.pev->origin.distance (enemy->v.origin);
  if (CanBackstabOpportunity (bot, enemy)) return true;
  if (dist <= 86.0f) {
    const bool enemy_has_knife = (enemy->v.weapons == ystl::bit (Weapon::Knife)) ||
      (enemy->v.weaponmodel != 0 && std::strstr (enemy->v.weaponmodel.chars (), "knife") != nullptr);
    const bool no_clip = (bot.current_weapon_ == Weapon::Knife) || (bot.GetAmmoInClip () <= 0) || is_reloading;
    const bool finish_low = (enemy->v.health <= 38.0f && dist <= 74.0f);
    const bool awp_pointblank = (bot.current_weapon_ == Weapon::AWP && dist <= 76.0f);
    if (enemy_has_knife || no_clip || finish_low || awp_pointblank) return true;
  }
  // Out of ammo in current weapon and no secondary with ammo -> rush with knife at close range
  if (dist <= 230.0f && bot.GetAmmoInClip () <= 0 && !has_other_ammo) {
    return true;
  }
  return false;
}

bool ExecuteRealSpray (Bot &bot, HumanCommand &cmd, ystl::Vector &desired, ystl::CountdownTimer &spray_timer, int decal_index, bool prefer_floor = false) {
  if (!bot.is_alive_ || cv_spraypaints.As<int> () <= 0 || !spray_timer.elapsed ()) return false;
  if (bot.pev->movetype == MOVETYPE_FLY || bot.pev->waterlevel >= 2 || bot.has_progress_bar_) return false;
  const ystl::Vector eyes = bot.GetEyesPos ();
  Trace::Result tr {};
  bool found = false;

  if (!prefer_floor) {
    // Try wall directly in front of current view
    ystl::Vector fwd_ang (0.0f, bot.pev->v_angle.y, 0.0f);
    const ystl::Vector wall_end = eyes + fwd_ang.forward () * 116.0f;
    trace.Line (eyes, wall_end, TraceIgnore::Monsters, bot.Ent (), &tr);
    if (tr.fraction < 1.0f && !tr.all_solid && !tr.start_solid && tr.plane_normal.z < 0.7f && tr.plane_normal.z > -0.7f) {
      found = true;
    }
  }
  if (!found && (bot.pev->flags & FL_ONGROUND) != 0) {
    // Trace floor slightly ahead and below
    ystl::Vector floor_ang (52.0f, bot.pev->v_angle.y, 0.0f);
    const ystl::Vector floor_end = eyes + floor_ang.forward () * 124.0f;
    trace.Line (eyes, floor_end, TraceIgnore::Monsters, bot.Ent (), &tr);
    if (tr.fraction < 1.0f && !tr.all_solid && !tr.start_solid && tr.plane_normal.z >= 0.65f) {
      found = true;
    }
  }
  if (!found) return false;

  auto aim_surf = (tr.end_pos - eyes).angles ();
  aim_surf.x = ClampF (-aim_surf.x, -80.0f, 80.0f);
  aim_surf.z = 0.0f;
  desired = aim_surf;
  engfuncs.pfnEmitSound (bot.Ent (), CHAN_VOICE, "player/sprayer.wav", 1.0f, ATTN_NORM, 0, 100);
  util.DecalTrace (&tr, decal_index);
  spray_timer.start (ystl::rg (35.0f, 65.0f));
  return true;
}

// ============================================================================
// 8. Aim Coach Helpers (Physical Shot Discipline, Penetration & Counter-Steer)
// ============================================================================
AimObserver &GetAimObserver (edict_t *e) {
  static AimObserver invalid {};
  const int slot = EntitySlot (e);
  if (slot < 0) return invalid;
  auto &a = g_aim_observers[static_cast<size_t> (slot)];
  const auto id = AimProfileId (e, !IsRealHuman (e));
  const int user = engfuncs.pfnGetPlayerUserId (e);
  if (a.serial != e->serialnumber || a.user != user || a.profile != id) {
    a = AimObserver {};
    a.serial = e->serialnumber;
    a.user = user;
    a.profile = id;
  }
  return a;
}

uint32_t NextAimRandom (AimShooter &a) {
  if (a.random == 0u) a.random = 0x9e3779b9u;
  a.random ^= a.random << 13u;
  a.random ^= a.random >> 17u;
  a.random ^= a.random << 5u;
  return a.random;
}

AimShooter &GetAimShooter (Bot &b) {
  auto &a = g_aim_shooters[static_cast<size_t> (b.Index ())];
  const auto id = AimProfileId (b.Ent (), true);
  const int user = engfuncs.pfnGetPlayerUserId (b.Ent ());
  if (a.serial != b.Ent ()->serialnumber || a.user != user || a.profile != id) {
    a = AimShooter {};
    a.serial = b.Ent ()->serialnumber;
    a.user = user;
    a.profile = id;
    a.random = id ^ static_cast<uint32_t> (user) ^ 0x9e3779b9u;
    a.variation = NextAimRandom (a);
    std::string name = b.pev->netname.chars ();
    for (auto &c : name)
      if (c >= 'A' && c <= 'Z') c = static_cast<char> (c + ('a' - 'A'));
    if (human_policy::AwpProfile (b.Ent ()))
      a.style = rbcc::AimStyle::Awper;
    else if (name.find ("f0rest") != std::string::npos || name.find ("potti") != std::string::npos ||
             name.find ("edward") != std::string::npos || name.find ("element") != std::string::npos ||
             name.find ("scream") != std::string::npos)
      a.style = rbcc::AimStyle::Precision;
    else if (name == "neo" || name.starts_with ("neo (") || name.find ("get_right") != std::string::npos ||
             name.find ("getright") != std::string::npos || name.find ("heaton") != std::string::npos)
      a.style = rbcc::AimStyle::Spray;
    else if (name.find ("markeloff") != std::string::npos || name.find ("guardian") != std::string::npos ||
             name.find ("delpan") != std::string::npos || name.find ("kennys") != std::string::npos ||
             name.find ("dsn") != std::string::npos || name.find ("ave") != std::string::npos)
      a.style = rbcc::AimStyle::Awper;
    else if (name.find ("taz") != std::string::npos || name.find ("carn") != std::string::npos ||
             name.find ("gob") != std::string::npos || name.find ("spawn") != std::string::npos)
      a.style = rbcc::AimStyle::Balanced;
    else if (g_started) {
      const auto &ident = g_brain.botIdentity (b.Index ());
      if (ident.tacticalTrait >= 0.62f && ident.tacticalTrait > ident.aggressionTrait + 0.08f)
        a.style = rbcc::AimStyle::Precision;
      else if (ident.aggressionTrait >= 0.62f && ident.aggressionTrait > ident.tacticalTrait + 0.08f)
        a.style = rbcc::AimStyle::Spray;
      else
        a.style = rbcc::AimStyle::Balanced;
    }
    if (const auto s = g_aim_knowledge.get (id)) {
      a.practice = std::min (s->practiceSeconds / 3600.0f, 1.0f) * 0.5f +
                   std::min (static_cast<float> (s->tracking) / 3000.0f, 1.0f) *
                     std::min (static_cast<float> (s->hits + 1u) / static_cast<float> (s->shots + 2u) * 2.0f, 1.0f) * 0.5f;
    }
  }
  return a;
}

bool IsLiveAimToken (const AimContact &c, Team team) {
  const int index = static_cast<int> (c.token >> 16u);
  auto e = game.EntityOfIndex (index);
  return IsAliveClient (e) && EntityToken (e) == c.token && game.GetPlayerTeam (e) != team;
}

bool TeamRayClear (const Bot &b, const ystl::Vector &end) {
  const auto eye = b.GetEyesPos ();
  const auto line = end - eye;
  const float square = line.length_sq ();
  if (square < 1.0f) return false;
  for (const auto &client : clients) {
    if (!client.IsUsedAndAlive () || client.ent == b.Ent () || !client.IsSameTeam (b.team_)) continue;
    const auto center = client.ent->v.origin;
    const float fraction = ystl::clamp (((center - eye) | line) / square, 0.0f, 1.0f);
    if (fraction > 0.01f && fraction < 1.0f && (eye + line * fraction).distance (center) < 42.0f) return false;
  }
  return true;
}

bool WallPenetrable (Bot &b, const ystl::Vector &end) {
  const auto eye = b.GetEyesPos ();
  const auto line = end - eye;
  const float distance = line.length ();
  if (distance < 100.0f || distance > 8192.0f || !TeamRayClear (b, end)) return false;
  const auto dir = line * (1.0f / distance);
  TraceResult tr {};
  engfuncs.pfnTraceLine (eye, end, 1, b.Ent (), &tr);
  if (tr.fAllSolid || tr.fStartSolid || tr.flFraction >= 0.999f || tr.flFraction < 0.01f) return false;
  const auto entry = tr.vecEndPos;
  const char *texture = nullptr;
  if (engfuncs.pfnTraceTexture)
    texture = engfuncs.pfnTraceTexture (tr.pHit ? tr.pHit : game.GetStartEntity (), eye, entry);
  const char material = texture ? conf.GetMaterialType (texture) : 'C';
  const auto budget = rbcc::penetrationBudget (static_cast<unsigned> (b.current_weapon_));
  if (!budget.walls) return false;
  const float power = budget.power * rbcc::materialPower (material);
  bool exit = false;
  ystl::Vector cursor {};
  for (float thickness = 2.0f; thickness <= power; thickness += 2.0f) {
    cursor = entry + dir * thickness;
    if (engfuncs.pfnPointContents (cursor) != CONTENTS_SOLID) {
      exit = rbcc::plausibleWall (static_cast<unsigned> (b.current_weapon_), material, thickness, eye.distance (entry));
      break;
    }
  }
  if (!exit) return false;
  engfuncs.pfnTraceLine (cursor, end, 1, b.Ent (), &tr);
  return !tr.fAllSolid && !tr.fStartSolid && tr.flFraction >= 0.999f;
}

void UpdateGeometricCornerPieSlice (const Bot &bot, float travel_yaw) {
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return;
  const size_t u = static_cast<size_t> (slot);
  const float now = game.Time ();
  if (now < g_next_pie_probe[u]) return;
  g_next_pie_probe[u] = now + 0.028f; // ~36 Hz geometric edge scanning

  static constexpr int kRayCount = 9;
  static constexpr float kOffsets[kRayCount] = { -52.0f, -38.0f, -26.0f, -15.0f, 0.0f, 15.0f, 26.0f, 38.0f, 52.0f };
  static constexpr float kMaxDist = 640.0f;

  const ystl::Vector eyes = bot.GetEyesPos ();
  float dists[kRayCount] {};
  float min_near_obs = 9999.0f;

  auto ray_dist = [&] (float yaw_deg, float max_d) -> float {
    TraceResult tr {};
    const ystl::Vector ang (0.0f, WrapAngle180 (yaw_deg), 0.0f);
    engfuncs.pfnTraceLine (eyes, eyes + ang.forward () * max_d, 1, bot.Ent (), &tr);
    if (tr.fStartSolid || tr.fAllSolid) return 0.0f;
    return tr.flFraction * max_d;
  };

  for (int i = 0; i < kRayCount; ++i) {
    dists[i] = ray_dist (travel_yaw + kOffsets[i], kMaxDist);
    if (i >= 2 && i <= 6 && dists[i] < min_near_obs) {
      min_near_obs = dists[i];
    }
  }

  // Detect sharpest near-to-far vertical wall corner depth jump
  int best_near_idx = -1;
  int best_far_idx = -1;
  float best_score = -1e9f;
  for (int i = 0; i < kRayCount - 1; ++i) {
    auto eval_pair = [&] (int ni, int fi) {
      const float dn = dists[ni];
      const float df = dists[fi];
      if (dn < 42.0f || dn > 275.0f) return;
      if (df <= dn + 165.0f || df <= 255.0f) return;
      const float center_pen = std::fabs (kOffsets[ni]) * 2.2f;
      const float score = (df - dn) - dn * 0.45f - center_pen;
      if (score > best_score) {
        best_score = score;
        best_near_idx = ni;
        best_far_idx = fi;
      }
    };
    eval_pair (i, i + 1);
    eval_pair (i + 1, i);
  }

  if (best_near_idx >= 0 && best_far_idx >= 0) {
    const float dn = dists[best_near_idx];
    const float df = dists[best_far_idx];
    float a_near = kOffsets[best_near_idx];
    float a_far = kOffsets[best_far_idx];
    // Refine corner lip angle with 2 binary-search rays
    for (int iter = 0; iter < 2; ++iter) {
      const float a_mid = 0.5f * (a_near + a_far);
      const float dm = ray_dist (travel_yaw + a_mid, kMaxDist);
      if (dm > dn + 135.0f) a_far = a_mid;
      else a_near = a_mid;
    }
    const float lip_sign = (a_far >= a_near) ? 1.0f : -1.0f;
    const float peek_yaw = WrapAngle180 (travel_yaw + a_far + lip_sign * 7.5f);
    const float anchor_dist = std::min (dn + 150.0f, df * 0.72f);
    const ystl::Vector peek_ang (0.0f, peek_yaw, 0.0f);
    ystl::Vector anchor = eyes + peek_ang.forward () * anchor_dist;

    // Sample local floor ahead so anchor Z sits at standing enemy head height (+53u above floor)
    TraceResult tr_floor {};
    engfuncs.pfnTraceLine (anchor, anchor + ystl::Vector (0.0f, 0.0f, -140.0f), 1, bot.Ent (), &tr_floor);
    if (!tr_floor.fStartSolid && !tr_floor.fAllSolid && tr_floor.flFraction < 0.98f) {
      anchor.z = tr_floor.vecEndPos.z + 53.0f;
    } else {
      anchor.z = bot.pev->origin.z + 17.0f;
    }
    g_pie_slice_anchor[u] = anchor;
    g_has_pie_slice[u] = true;
    g_approaching_corner_dist[u] = dn;
    return;
  }

  g_has_pie_slice[u] = false;
  g_approaching_corner_dist[u] = (min_near_obs < 320.0f) ? min_near_obs : 9999.0f;
}

void ApplyHumanWasdKeyboard (MotorActor &s, HumanCommand &cmd, float max_spd, float now, bool instant_response) {
  const float eff_max = std::max (max_spd, 120.0f);
  const float walk_spd = eff_max * 0.52f;
  const float raw_mag = std::hypot (cmd.forward, cmd.side);

  if (raw_mag < 12.0f) {
    cmd.forward = 0.0f;
    cmd.side = 0.0f;
    s.wasd_fwd_key = 0;
    s.wasd_side_key = 0;
    s.wasd_fwd_err = 0.0f;
    s.wasd_side_err = 0.0f;
    cmd.buttons &= static_cast<uint16_t> (~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT));
    return;
  }

  const bool walk_mode = (raw_mag <= eff_max * 0.64f);
  const float key_spd = walk_mode ? walk_spd : eff_max;
  const float target_fwd = std::clamp (cmd.forward / key_spd, -1.0f, 1.0f);
  const float target_side = std::clamp (cmd.side / key_spd, -1.0f, 1.0f);

  auto quantize_axis = [&] (float target, int8_t &key, float &hold_until, float &err) -> int8_t {
    if (instant_response) {
      int8_t next = 0;
      if (target > 0.28f) next = 1;
      else if (target < -0.28f) next = -1;
      key = next;
      err = 0.0f;
      hold_until = now;
      return key;
    }
    if (std::fabs (target) < 0.14f) {
      key = 0;
      err = 0.0f;
      hold_until = now;
      return 0;
    }
    if (std::fabs (target) > 0.86f) {
      key = (target > 0.0f) ? 1 : -1;
      err = 0.0f;
      hold_until = now + 0.075f;
      return key;
    }
    // Sigma-delta duty cycling with 75ms human finger hold hysteresis for smooth off-axis WASD paths
    err = std::clamp (err + target - static_cast<float> (key), -1.8f, 1.8f);
    if (now >= hold_until) {
      int8_t next = key;
      if (err > 0.35f) next = 1;
      else if (err < -0.35f) next = -1;
      else if (std::fabs (target) < 0.38f) next = 0;
      if (next != key) {
        key = next;
        hold_until = now + 0.075f;
      }
    }
    return key;
  };

  const int8_t kf = quantize_axis (target_fwd, s.wasd_fwd_key, s.wasd_fwd_hold_until, s.wasd_fwd_err);
  const int8_t ks = quantize_axis (target_side, s.wasd_side_key, s.wasd_side_hold_until, s.wasd_side_err);

  cmd.forward = static_cast<float> (kf) * key_spd;
  cmd.side = static_cast<float> (ks) * key_spd;

  // Synchronize IN_FORWARD/IN_BACK/IN_MOVERIGHT/IN_MOVELEFT 1:1 with final WASD command
  cmd.buttons &= static_cast<uint16_t> (~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT));
  if (kf > 0) cmd.buttons |= IN_FORWARD;
  else if (kf < 0) cmd.buttons |= IN_BACK;
  if (ks > 0) cmd.buttons |= IN_MOVERIGHT;
  else if (ks < 0) cmd.buttons |= IN_MOVELEFT;
}

void CounterSteerBrake (Bot &b, HumanCommand &cmd) {
  auto yaw = cmd.angles;
  yaw.x = yaw.z = 0.0f;
  const float fwd_vel = b.pev->velocity | yaw.forward ();
  const float side_vel = b.pev->velocity | yaw.right ();
  const float spd2d = std::hypot (fwd_vel, side_vel);
  cmd.buttons &= static_cast<uint16_t> (~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT));
  if (spd2d <= 8.0f) {
    cmd.forward = 0.0f;
    cmd.side = 0.0f;
    return;
  }
  const float strafe_mult = g_started ? g_brain.activePolicy (b.Index ()).combatStrafeSpeed : 1.05f;
  const float brake_mag = std::clamp (spd2d * 2.10f * strafe_mult, 75.0f, 250.0f);
  cmd.forward = -(fwd_vel / spd2d) * brake_mag;
  cmd.side = -(side_vel / spd2d) * brake_mag;
  if (fwd_vel > 8.0f) cmd.buttons |= IN_BACK;
  else if (fwd_vel < -8.0f) cmd.buttons |= IN_FORWARD;
  if (side_vel > 8.0f) cmd.buttons |= IN_MOVELEFT;
  else if (side_vel < -8.0f) cmd.buttons |= IN_MOVERIGHT;
}

// ============================================================================
// 9. Unified Dialogue Helpers (Zero Retired-Arena Dependency)
// ============================================================================
DialogueActor &GetDialogueState (Bot &bot) {
  auto &s = g_dialogue[static_cast<size_t> (bot.Index ())];
  const auto name = bot.pev->netname.str ().hash ();
  const int user = engfuncs.pfnGetPlayerUserId (bot.Ent ());
  if (s.serial != bot.Ent ()->serialnumber || s.user != user || s.name != name) {
    s = DialogueActor {};
    s.serial = bot.Ent ()->serialnumber;
    s.user = user;
    s.name = name;
    s.seed = name ^ static_cast<uint32_t> (bot.Index () + 1) * 2654435761u ^ static_cast<uint32_t> (s.serial);
  }
  return s;
}

bool IsTopFraggerLive (const Bot &b) {
  if (b.pev->frags <= 0.0f) return false;
  int participants = 0;
  for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) {
    auto e = game.PlayerOfIndex (i);
    if (!e || e->free || !(e->v.flags & FL_CLIENT)) continue;
    const auto team = game.GetPlayerTeam (e);
    if (team != Team::CT && team != Team::Terrorist) continue;
    ++participants;
    if (e->v.frags > b.pev->frags) return false;
  }
  return participants >= 2;
}

int ComputeLiveRank (const Bot &b) {
  int rank = 1;
  for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) {
    auto e = game.PlayerOfIndex (i);
    if (!e || e->free || !(e->v.flags & FL_CLIENT)) continue;
    const auto team = game.GetPlayerTeam (e);
    if (team != Team::CT && team != Team::Terrorist) continue;
    if (e->v.frags > b.pev->frags) ++rank;
  }
  return rank;
}

rbcc::DialogueContext BuildDialogueContext (const Bot &bot) {
  rbcc::DialogueContext c {};
  c.money = bot.money_amount_;
  c.health = static_cast<int> (ClampF (bot.pev->health, 0.0f, 100.0f));
  const auto w = static_cast<uint32_t> (bot.pev->weapons);
  c.flash = (w & (1u << 25u)) != 0;
  c.smoke = (w & (1u << 9u)) != 0;
  c.he = (w & (1u << 4u)) != 0;
  c.exploring = false;
  c.planted = game_state.IsBombPlanted ();
  c.topFragger = IsTopFraggerLive (bot);
  c.boosting = false;
  const int streak = g_started ? static_cast<int> (g_brain.botIdentity (bot.Index ()).roundKills) : 0;
  c.rank = ComputeLiveRank (bot);
  c.frags = static_cast<int> (bot.pev->frags);
  c.streak = streak;
  c.mood = (streak >= 2 || c.topFragger) ? 1 : (c.health < 35 ? -1 : 0);

  int allies = 0, enemies = 0;
  for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) {
    auto e = game.PlayerOfIndex (i);
    if (!IsAliveClient (e)) continue;
    const auto t = game.GetPlayerTeam (e);
    if (t == bot.team_) ++allies;
    else if (t == Team::CT || t == Team::Terrorist) ++enemies;
  }
  c.aliveAllies = std::max (1, allies);
  c.aliveEnemies = enemies;
  c.clutch = (bot.is_alive_ && allies == 1 && enemies >= 2);

  switch (bot.current_weapon_) {
  case Weapon::AK47: c.weapon = "AK-47"; break;
  case Weapon::M4A1: c.weapon = "M4A1"; break;
  case Weapon::AWP: c.weapon = "AWP"; break;
  case Weapon::Scout: c.weapon = "Scout"; break;
  case Weapon::Deagle: c.weapon = "Desert Eagle"; break;
  case Weapon::USP: c.weapon = "USP"; break;
  case Weapon::Glock18: c.weapon = "Glock-18"; break;
  case Weapon::Famas: c.weapon = "FAMAS"; break;
  case Weapon::Galil: c.weapon = "Galil"; break;
  case Weapon::AUG: c.weapon = "AUG"; break;
  case Weapon::SG552: c.weapon = "SG552"; break;
  case Weapon::MP5: c.weapon = "MP5"; break;
  case Weapon::P90: c.weapon = "P90"; break;
  case Weapon::UMP45: c.weapon = "UMP45"; break;
  case Weapon::M3: c.weapon = "M3"; break;
  case Weapon::XM1014: c.weapon = "XM1014"; break;
  case Weapon::M249: c.weapon = "M249"; break;
  case Weapon::Knife: c.weapon = "knife"; break;
  case Weapon::C4: c.weapon = "C4"; break;
  default: c.weapon = "utility"; break;
  }
  return c;
}

bool ComposeModernDialogue (Bot &bot, Chat event, ystl::String &out, ystl::StringRef incoming,
    bool reply = false, rbcc::DialogueIntent replying = rbcc::DialogueIntent::Unknown) {
  auto &s = GetDialogueState (bot);
  auto c = BuildDialogueContext (bot);
  c.reply = reply || !incoming.empty ();
  if (!incoming.empty ()) c.incoming.assign (incoming.chars (), incoming.size ());
  auto intent = rbcc::DialogueIntent::Banter;
  if (reply) intent = replying;
  else if (!incoming.empty ()) intent = rbcc::parseIntent (std::string (incoming.chars (), incoming.size ()));
  else switch (event) {
    case Chat::Hello: intent = rbcc::DialogueIntent::Greeting; break;
    case Chat::Kill: intent = rbcc::DialogueIntent::Kill; break;
    case Chat::Dead: intent = rbcc::DialogueIntent::Dead; break;
    case Chat::Plant: intent = rbcc::DialogueIntent::Plant; break;
    case Chat::TeamAttack: case Chat::TeamKill: intent = rbcc::DialogueIntent::Apology; break;
    default: intent = rbcc::ambientIntent (c, s.memory.topic, s.seed); break;
  }
  for (unsigned attempt = 0; attempt < 12u; ++attempt) {
    std::string message;
    if (!rbcc::composeDialogue (HumanChat::Language (bot), intent, c, s.seed, s.memory, message)) return false;
    out.assign (message.c_str ());
    const auto hash = out.hash ();
    bool repeated = false;
    for (auto h : g_chat_history) if (h == hash) repeated = true;
    if (repeated) continue;
    g_chat_history[g_chat_history_cursor++ % g_chat_history.size ()] = hash;
    s.generated = intent;
    s.reply = reply;
    s.may_reply = incoming.empty () && !reply;
    s.scope_alive = bot.is_alive_;
    s.scope_team = bot.team_;
    s.reply_sender = reply ? g_conversation.sender : -1;
    s.reply_serial = reply ? g_conversation.serial : -1;
    s.reply_name = g_conversation.name;
    s.reply_team = g_conversation.team;
    ++g_generated_lines;
    return true;
  }
  out.clear ();
  return false;
}

bool EnqueueAutonomousChat (Bot &bot, const std::string &message, bool team_only) {
  if (message.empty () || !cv_chat || !HumanAutonomous::Detail::CanQueueChat (bot)) return false;
  ystl::String candidate (message.c_str ());
  const auto hash = candidate.hash ();
  for (auto h : g_chat_history) {
    if (h == hash) return false;
  }
  g_chat_history[g_chat_history_cursor++ % g_chat_history.size ()] = hash;
  auto &s = GetDialogueState (bot);
  s.generated = rbcc::DialogueIntent::Banter;
  s.reply = false;
  s.may_reply = true;
  s.scope_alive = bot.is_alive_;
  s.scope_team = bot.team_;
  HumanAutonomous::Detail::CommitQueuedChat (bot, std::move (candidate), team_only, game.Time (), cv_human_chat_interval.As<float> ());
  ++g_generated_lines;
  return true;
}

void ResetRuntimeActors () {
  for (auto &a : g_motor_actors) a = MotorActor {};
  for (auto &c : g_clouds) c = SmokeCloud {};
  g_death_seen.fill (false);
  HumanMovement::ResetAll ();
}

void LoadUnifiedEnvironment () {
  g_environment = ComputeEnvironmentFingerprint ();
  char suffix[32];
  std::snprintf (suffix, sizeof suffix, "-%08x.rbcc", g_environment);
  g_data_dir_path = std::string (game.GetRunningModName ()) + "/addons/AiBo/data/copycat/" + g_current_map_name + suffix;

  HumanAimCoach::Start (g_current_map_name.c_str (), g_environment, g_data_dir_path.c_str ());
  HumanAutonomous::Start (g_current_map_name.c_str (), g_environment, g_data_dir_path.c_str ());
  ResetRuntimeActors ();
  g_next_save = game.Time () + cv_human_autosave.As<float> ();
  g_next_environment = game.Time () + 1.0f;
}

} // namespace

// ============================================================================
// SECTION A: HumanAutonomous — Core Unshackled AutonomousBrain Implementation
// ============================================================================
bool HumanAutonomous::Enabled () {
  return g_started && (!cv_autonomous_50.ptr || cv_autonomous_50.As<bool> ());
}

bool HumanAutonomous::Unshackled () {
  return Enabled ();
}

bool HumanAutonomous::ControlsMotor (const Bot &bot) {
  if (!Unshackled () || !bot.is_alive_) return false;
  const int slot = bot.Index ();
  return slot >= 0 && slot < kGameMaxPlayers && g_has_decision[static_cast<size_t> (slot)] && g_decisions[static_cast<size_t> (slot)].skillId > 0u;
}

bool HumanAutonomous::ShouldPreemptLegacyTask (const Bot &bot) {
  if (!Unshackled () || !bot.is_alive_) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers || !g_has_decision[static_cast<size_t> (slot)]) return false;
  return g_decisions[static_cast<size_t> (slot)].preemptLegacyTask;
}

bool HumanAutonomous::ShouldSaveWeapon (const Bot &bot) {
  if (!Unshackled () || !bot.is_alive_) return false;
  if (game.MapIs (MapFlags::Demolition) && !game_state.IsRoundOver ()) {
    if (bot.team_ == Team::CT && game_state.IsBombPlanted ()) return false;
    // v9.2: Living Terrorist carrying C4 MUST commit to planting, never hide/save in T-Spawn!
    if (bot.team_ == Team::Terrorist && bot.has_c4_ && !game_state.IsBombPlanted ()) return false;
  }
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers || !g_has_decision[static_cast<size_t> (slot)]) return false;
  return g_decisions[static_cast<size_t> (slot)].objectiveAction == rbcc::aibo5::ObjectiveAction::SaveWeapon;
}

bool HumanAutonomous::ShouldFakeDefuse (const Bot &bot, float &bait_duration) {
  if (!Unshackled () || !bot.is_alive_) return false;
  if (bot.team_ == Team::CT && game.MapIs (MapFlags::Demolition) && game_state.IsBombPlanted () &&
      game.IsNullEntity (bot.enemy_) && !(bot.states_ & Sense::HearingEnemy)) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers || !g_has_decision[static_cast<size_t> (slot)]) return false;
  const auto &dec = g_decisions[static_cast<size_t> (slot)];
  if (dec.objectiveAction == rbcc::aibo5::ObjectiveAction::FakeDefuse) {
    bait_duration = dec.fakeBaitDuration;
    return true;
  }
  return false;
}

bool HumanAutonomous::ShouldFakePlant (const Bot &bot, float &bait_duration) {
  if (!Unshackled () || !bot.is_alive_) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers || !g_has_decision[static_cast<size_t> (slot)]) return false;
  const auto &dec = g_decisions[static_cast<size_t> (slot)];
  if (dec.objectiveAction == rbcc::aibo5::ObjectiveAction::FakePlant) {
    bait_duration = dec.fakeBaitDuration;
    return true;
  }
  return false;
}

bool HumanAutonomous::ShouldEcoSave (const Bot &bot) {
  if (!Unshackled ()) return false;
  const auto obs = BuildObservation (bot, false);
  const auto ep = g_brain.planEconomy (bot.Index (), obs);
  return ep.saveForNextRound;
}

bool HumanAutonomous::ShouldForceBuy (const Bot &bot) {
  if (!Unshackled ()) return false;
  const auto obs = BuildObservation (bot, false);
  const auto ep = g_brain.planEconomy (bot.Index (), obs);
  return ep.allowForceBuy;
}

bool HumanAutonomous::ShouldBuySniper (const Bot &bot) {
  if (!Unshackled ()) return false;
  const auto obs = BuildObservation (bot, false);
  const auto ep = g_brain.planEconomy (bot.Index (), obs);
  return ep.action == rbcc::aibo5::EconomyAction::SniperInvest;
}

bool HumanAutonomous::AllowFreeKnife (const Bot &bot) {
  if (!Unshackled () || !bot.is_alive_) return false;
  if (game.IsNullEntity (bot.enemy_) || !game.IsAliveEntity (bot.enemy_)) return false;
  return ShouldUseKnifeCombat (bot, bot.enemy_, bot.reload_data_.is_reloading, bot.HasAnotherWeaponWithAmmoInClip (bot.current_weapon_)) || bot.pev->origin.distance (bot.enemy_->v.origin) <= 95.0f;
}

bool HumanAutonomous::SelectAutonomousWeapon (Bot &bot) {
  if (!Unshackled () || !bot.is_alive_ || bot.IsKnifeMode ()) return false;
  const auto tid = bot.GetTaskId ();
  const bool active_throw = (bot.is_using_grenade_ ||
    tid == TaskId::ThrowFlashbang || tid == TaskId::ThrowExplosive || tid == TaskId::ThrowSmoke);
  if (active_throw && game.IsNullEntity (bot.enemy_) && !has_flag (bot.states_, Sense::SeeingEnemy)) {
    const Weapon req_g = (tid == TaskId::ThrowFlashbang) ? Weapon::Flashbang
      : (tid == TaskId::ThrowExplosive ? Weapon::Explosive
      : (tid == TaskId::ThrowSmoke ? Weapon::Smoke : bot.current_weapon_));
    if ((req_g == Weapon::Flashbang || req_g == Weapon::Explosive || req_g == Weapon::Smoke) &&
        has_flag (bot.pev->weapons, ystl::bit (req_g))) {
      if (bot.current_weapon_ != req_g) {
        bot.SelectWeaponById (req_g);
      }
      return true;
    }
  }
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers || !g_has_decision[static_cast<size_t> (slot)]) return false;
  const auto choice = g_decisions[static_cast<size_t> (slot)].weaponChoice;
  const bool enemy_vis = !game.IsNullEntity (bot.enemy_) && game.IsAliveEntity (bot.enemy_);
  const float enemy_dist = enemy_vis ? bot.pev->origin.distance (bot.enemy_->v.origin) : 9999.0f;

  // Sprint with Knife (250 u/s) when escaping bomb blast without visible enemies
  if (bot.GetTaskId () == TaskId::EscapeFromBomb && !enemy_vis) {
    if (bot.current_weapon_ != Weapon::Knife) {
      bot.SelectWeaponById (Weapon::Knife);
      bot.fire_pause_ = 0.0f;
      bot.shoot_time_ = 0.0f;
    }
    bot.reload_data_.Clear ();
    return true;
  }

  // Smart close-range knife / stealth backstab switch
  if (enemy_vis && ShouldUseKnifeCombat (bot, bot.enemy_, bot.reload_data_.is_reloading, bot.HasAnotherWeaponWithAmmoInClip (bot.current_weapon_))) {
    if (bot.current_weapon_ != Weapon::Knife) {
      bot.SelectWeaponById (Weapon::Knife);
      bot.fire_pause_ = 0.0f;
      bot.shoot_time_ = 0.0f;
    }
    bot.reload_data_.Clear ();
    return true;
  }

#if !defined(YSTL_TESTS)
  // Pro AWPer Kinetic Weapon Loop: Instant Post-Shot Knife Quick-Switch (3-1/Q),
  // Knife Bhop Mobility (250 u/s), Mid-Air / Pre-Peek AWP Draw, and Deagle Close Defense.
  {
    const size_t u_sw = static_cast<size_t> (slot);
    const uint32_t wmask = static_cast<uint32_t> (bot.pev->weapons);
    const unsigned cur_w = static_cast<unsigned> (bot.current_weapon_);
    const auto &tab = conf.GetWeapons ();
    const int pri_idx = bot.GetBestOwnedWeaponIndex ();
    const Weapon pri_id = (pri_idx > 0 && pri_idx < tab.size<int32_t> ()) ? tab[pri_idx].id : Weapon::Invalid;
    // Always read the actual owned primary clip (NEVER bot.GetAmmoInClip() while holding Knife!)
    const int pri_clip = (pri_id != Weapon::Invalid) ? bot.ammo_in_clip_[pri_id] : 0;
    const int sec_idx = bot.GetBestOwnedPistolIndex ();
    const int sec_clip = (sec_idx > 0 && sec_idx < tab.size<int32_t> ()) ? bot.ammo_in_clip_[tab[sec_idx].id] : 0;
    const bool scoped = (bot.pev->fov > 1.0f && bot.pev->fov < 89.0f);
    const bool spawn_rollout = (game.Time () - game_state.GetRoundStartTime ()) < 5.5f;
    const bool bhop_knife_req = HumanMovement::WantsBhopKnife (slot);
    const bool corner_near = (g_approaching_corner_dist[u_sw] <= 235.0f) || g_pm_req_predraw[u_sw] ||
                             ((bot.states_ & Sense::HearingEnemy) != 0);
    const bool approaching_corner = (!spawn_rollout && !bhop_knife_req) || corner_near;
    // v9.2: Allow mid-round Knife-out BHOP flow (e.g. ParkourKnifeFlow) on safe clear lanes; instant gun draw at corners!
    const bool safe_sprint = (spawn_rollout || bhop_knife_req) && !enemy_vis &&
                             !(bot.states_ & Sense::HearingEnemy) &&
                             !corner_near && !bot.has_progress_bar_ && !bot.in_bomb_zone_ &&
                             (spawn_rollout ? !bots.EnemySpotted () : true);
    const bool traveling = safe_sprint && (bot.pev->velocity.length2d () > 110.0f);
    const auto pol_sw = g_brain.activePolicy (slot);
    rbcc::DynamicAimTuning dyn_sw {};
    dyn_sw.awpMaxFireSpeed = pol_sw.awpMaxFireSpeed;
    dyn_sw.awpDeagleSwitchDist = pol_sw.awpDeagleSwitchDist;
    dyn_sw.awpQuickSwitchDelay = pol_sw.awpQuickSwitchDelay;
    dyn_sw.rifleSprayDist = pol_sw.rifleSprayDist;
    dyn_sw.rifleTapDist = pol_sw.rifleTapDist;
    const auto sw_dec = g_pro_switch[u_sw].evaluate (
      game.Time (), cur_w, wmask, pri_clip, sec_clip, bot.reload_data_.is_reloading,
      enemy_vis, enemy_dist, scoped, 0u, rbcc::AimStyle::Awper, traveling,
      HumanMovement::WantsBhopKnife (slot), approaching_corner, &dyn_sw, safe_sprint,
      static_cast<uint32_t> (slot + 1) * 2654435761u);
    if (sw_dec.shouldSwitch && sw_dec.targetWeapon != 0u) {
      const Weapon target_w = static_cast<Weapon> (sw_dec.targetWeapon);
      if (bot.current_weapon_ != target_w) {
        bot.SelectWeaponById (target_w);
        if (sw_dec.cancelReload) bot.reload_data_.Clear ();
        bot.fire_pause_ = 0.0f;
        bot.shoot_time_ = 0.0f;
      }
      return true;
    }
    if (sw_dec.holdingSecondary && (bot.current_weapon_ == Weapon::Knife ||
        rbcc::ProWeaponSwitchController::isSecondaryWeapon (cur_w))) {
      return true;
    }
  }
#endif

  if (bot.current_weapon_ == Weapon::AWP && bot.HasSecondaryWeapon () && enemy_vis) {
    const float dyn_deagle_dist = g_brain.activePolicy (slot).awpDeagleSwitchDist;
    const bool need_deagle = (bot.GetAmmoInClip () <= 0) ||
      (bot.last_fired_timer_.less_than (1.30f) && enemy_dist < dyn_deagle_dist);
    if (need_deagle) {
      const auto &tab = conf.GetWeapons ();
      const int sec_idx = bot.GetBestOwnedPistolIndex ();
      if (sec_idx > 0 && sec_idx < tab.size<int32_t> () && bot.ammo_in_clip_[tab[sec_idx].id] > 0) {
        bot.SelectWeaponById (tab[sec_idx].id);
        bot.reload_data_.Clear ();
        bot.fire_pause_ = 0.0f;
        bot.shoot_time_ = 0.0f;
        return true;
      }
    }
  }

  if (choice == rbcc::aibo5::AutonomousWeaponChoice::KeepCurrent) {
    if (bot.current_weapon_ != Weapon::Knife && bot.current_weapon_ != Weapon::C4 &&
        bot.current_weapon_ != Weapon::Explosive && bot.current_weapon_ != Weapon::Flashbang &&
        bot.current_weapon_ != Weapon::Smoke && bot.GetAmmoInClip () > 0) {
      return true;
    }
    return false;
  }
  if (choice == rbcc::aibo5::AutonomousWeaponChoice::Primary && bot.HasPrimaryWeapon ()) {
    const auto &tab = conf.GetWeapons ();
    const int pri_idx = bot.GetBestOwnedWeaponIndex ();
    if (pri_idx > 0 && pri_idx < tab.size<int32_t> () && human_policy::Usable (tab[pri_idx].id)) {
      const Weapon pri_id = tab[pri_idx].id;
      const bool clip_ready = bot.ammo_in_clip_[pri_id] > 0;
      const bool safe_reload_ready = !enemy_vis && bot.GetAmmo (pri_id) > 0;
      if (clip_ready || safe_reload_ready) {
        if (bot.current_weapon_ != pri_id) {
          bot.SelectWeaponById (pri_id);
          bot.fire_pause_ = 0.0f;
          bot.shoot_time_ = 0.0f;
        }
        if (clip_ready) bot.reload_data_.Clear ();
        return true;
      }
    }
  }
  if (choice == rbcc::aibo5::AutonomousWeaponChoice::Secondary && bot.HasSecondaryWeapon ()) {
    const auto &tab = conf.GetWeapons ();
    const int sec_idx = bot.GetBestOwnedPistolIndex ();
    if (sec_idx > 0 && sec_idx < tab.size<int32_t> () && human_policy::Usable (tab[sec_idx].id) &&
        bot.ammo_in_clip_[tab[sec_idx].id] > 0) {
      if (bot.current_weapon_ != tab[sec_idx].id) {
        bot.SelectWeaponById (tab[sec_idx].id);
        bot.fire_pause_ = 0.0f;
        bot.shoot_time_ = 0.0f;
      }
      bot.reload_data_.Clear ();
      return true;
    }
  }
  if (choice == rbcc::aibo5::AutonomousWeaponChoice::Knife) {
    // Only pull Knife in close combat when out of firearm options (never mid-round while holding loaded gun)
    const bool close_duel = enemy_vis && bot.pev->origin.distance (bot.enemy_->v.origin) <= 86.0f &&
                            !bot.HasAnotherWeaponWithAmmoInClip (Weapon::Knife);
    if (close_duel) {
      if (bot.current_weapon_ != Weapon::Knife) bot.SelectWeaponById (Weapon::Knife);
      bot.reload_data_.Clear ();
      return true;
    }
  }
  return false;
}

bool HumanAutonomous::ShouldCrouchJump (const Bot &bot) {
  if (!Unshackled () || !bot.is_alive_) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers || !g_has_decision[static_cast<size_t> (slot)]) return false;
  return g_decisions[static_cast<size_t> (slot)].motor.crouchJumpProb > 0.48f;
}

bool HumanAutonomous::ExpressiveEnabled () {
  return Unshackled () && cv_autonomous_expressive.ptr && cv_autonomous_expressive.As<bool> ();
}

ystl::String HumanAutonomous::GenerateSelfChosenName () {
  if (cv_autonomous_expressive.ptr && cv_autonomous_expressive.As<bool> ()) {
    const std::string chosen = g_brain.generateSelfChosenName ();
    if (!chosen.empty ()) return ystl::String (chosen.c_str ());
  }
  std::vector<std::string> active;
  for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) {
    auto e = game.PlayerOfIndex (i);
    if (e && !e->free && (e->v.flags & FL_CLIENT) && !e->v.netname.str ().empty ()) {
      active.emplace_back (e->v.netname.chars ());
    }
  }
  const std::string gen = g_nickname_engine.generateUnique (g_lobby_seed, active);
  return ystl::String (gen.c_str ());
}

void HumanAutonomous::ObserveHumanNickname (ystl::StringRef name) {
  if (name.empty ()) return;
  const std::string s (name.chars (), name.size ());
  g_brain.observeHumanName (s);
  g_nickname_engine.observePlayer (s);
}

void HumanAutonomous::ObserveHumanChat (ystl::StringRef text) {
  if (text.empty ()) return;
  const std::string raw (text.chars (), text.size ());
  g_brain.observeHumanChat (raw);
  std::string sima_reply;
  if (g_sima_chat.interpret (game.Time (), raw, sima_reply) && !sima_reply.empty () && cv_chat) {
    for (const auto &b : bots) {
      if (b.is_alive_ && HumanAutonomous::Detail::CanQueueChat (b)) {
        HumanAutonomous::Detail::CommitQueuedChat (
          const_cast<Bot &> (b), ystl::String (sima_reply.c_str ()), true, game.Time (), 2.5f);
        break;
      }
    }
  }
}

void HumanAutonomous::Start (const char *map, uint32_t environment, const char *data_dir) {
  g_sima_improver.reset ();
  g_sima_chat.reset ();
  for (auto &fl : g_sima_fluid) fl.reset ();
  g_crouch_commit_until.fill (0.0f);
  g_started = true;
  g_has_decision.fill (false);
  g_fake_started.fill (0.0f);
  g_round_site_node.fill (kInvalidNodeIndex);
  g_committed_goal.fill (kInvalidNodeIndex);
  g_committed_until.fill (0.0f);
  g_duck_start.fill (0.0f);
  g_next_duck.fill (0.0f);
  g_hide_node.fill (kInvalidNodeIndex);
  g_hide_until.fill (0.0f);
  g_hide_cooldown.fill (0.0f);
  g_has_hide_watch.fill (false);
  g_sniper_node.fill (kInvalidNodeIndex);
  g_sniper_until.fill (0.0f);
  g_prev_committed_goal.fill (kInvalidNodeIndex);
  for (auto &row : g_recent_goals) row.fill (kInvalidNodeIndex);
  for (auto &row : g_recent_goal_times) row.fill (-100.0f);
  g_recent_goal_cursor.fill (0u);
  for (auto &p : g_last_goal_start_pos) p.clear ();
  g_hold_goal_node.fill (kInvalidNodeIndex);
  g_hold_goal_until.fill (0.0f);
  g_hold_goal_started.fill (0.0f);
  g_hold_goal_cooldown.fill (0.0f);
  for (auto &w : g_hold_goal_watch) w.clear ();
  g_has_hold_goal_watch.fill (false);
  g_hold_last_health.fill (100.0f);
  g_next_auto_utility.fill (0.0f);
  g_goal_best_dist.fill (1e9f);
  g_goal_progress_at.fill (0.0f);
  g_c4_last_goal.fill (kInvalidNodeIndex);
  g_c4_best_dist.fill (1e9f);
  g_c4_progress_at.fill (0.0f);
  g_hide_travel_until.fill (0.0f);
  g_hide_arrived.fill (false);
  g_sniper_travel_until.fill (0.0f);
  g_sniper_arrived.fill (false);
  g_sniper_cooldown.fill (0.0f);
  g_retake_node.fill (kInvalidNodeIndex);
  g_retake_guard_node.fill (kInvalidNodeIndex);
  g_retake_staged.fill (false);
  g_retake_ready.fill (false);
  g_retake_util_thrown.fill (false);
  g_retake_sync_start = -1.0f;
  g_retake_go_signal = false;
  g_smooth_preaim.fill (0.0f);
  g_corner_peek_yaw.fill (0.0f);
  g_corner_peek_target.fill (0.0f);
  g_corner_peek_next.fill (0.0f);
  g_approaching_corner_dist.fill (9999.0f);
  g_pie_slice_anchor.fill (ystl::Vector {});
  g_has_pie_slice.fill (false);
  g_next_pie_probe.fill (0.0f);
  g_knife_anim_until.fill (0.0f);
  g_knife_anim_stab.fill (false);
  g_next_idle_expr.fill (0.0f);
  g_last_idle_kind.fill (0u);
  const std::string map_str = map ? map : "unknown";
  g_current_map_name = map_str;
  g_team_visits[0].clear ();
  g_team_visits[1].clear ();
  g_brain.startMap (map_str, environment);
  g_pro_move.resetAll ();
#if !defined(YSTL_TESTS)
  for (auto &sw : g_pro_switch) sw.reset ();
#endif
  g_last_awp_shot_at.fill (-100.0f);
  g_pm_req_knife.fill (false);
  g_pm_req_predraw.fill (false);
  g_pm_req_fastscope.fill (false);

  if (data_dir && *data_dir) {
    std::filesystem::path base (data_dir);
    if (base.has_extension ()) base = base.parent_path ();
    g_brain_path = (base / "aibo5_autonomous.brain").string ();
    std::string err;
    g_brain.load (g_brain_path, err);
  }
}

void HumanAutonomous::Stop () {
  if (!g_started) return;
  Save ();
  g_started = false;
  g_has_decision.fill (false);
}

bool HumanAutonomous::Save () {
  if (!g_started || g_brain_path.empty () || !g_brain.dirty ()) return false;
  std::error_code ec;
  std::filesystem::create_directories (std::filesystem::path (g_brain_path).parent_path (), ec);
  if (ec) return false;
  std::string err;
  return g_brain.save (g_brain_path, err);
}

bool HumanAutonomous::Dirty () {
  return g_started && g_brain.dirty ();
}

void HumanAutonomous::NewRound (unsigned round_number) {
  g_sima_improver.onNewRound ();
  g_sima_chat.reset ();
  for (auto &fl : g_sima_fluid) fl.reset ();
  g_crouch_commit_until.fill (0.0f);
  if (!Enabled ()) return;
  g_has_decision.fill (false);
  g_fake_started.fill (0.0f);
  g_round_site_node.fill (kInvalidNodeIndex);
  g_committed_goal.fill (kInvalidNodeIndex);
  g_committed_until.fill (0.0f);
  g_duck_start.fill (0.0f);
  g_next_duck.fill (0.0f);
  g_hide_node.fill (kInvalidNodeIndex);
  g_hide_until.fill (0.0f);
  g_hide_cooldown.fill (0.0f);
  g_has_hide_watch.fill (false);
  g_sniper_node.fill (kInvalidNodeIndex);
  g_sniper_until.fill (0.0f);
  g_prev_committed_goal.fill (kInvalidNodeIndex);
  for (auto &row : g_recent_goals) row.fill (kInvalidNodeIndex);
  for (auto &row : g_recent_goal_times) row.fill (-100.0f);
  g_recent_goal_cursor.fill (0u);
  for (auto &p : g_last_goal_start_pos) p.clear ();
  g_hold_goal_node.fill (kInvalidNodeIndex);
  g_hold_goal_until.fill (0.0f);
  g_hold_goal_started.fill (0.0f);
  g_hold_goal_cooldown.fill (0.0f);
  for (auto &w : g_hold_goal_watch) w.clear ();
  g_has_hold_goal_watch.fill (false);
  g_hold_last_health.fill (100.0f);
  g_next_auto_utility.fill (0.0f);
  g_goal_best_dist.fill (1e9f);
  g_goal_progress_at.fill (0.0f);
  g_c4_last_goal.fill (kInvalidNodeIndex);
  g_c4_best_dist.fill (1e9f);
  g_c4_progress_at.fill (0.0f);
  g_hide_travel_until.fill (0.0f);
  g_hide_arrived.fill (false);
  g_sniper_travel_until.fill (0.0f);
  g_sniper_arrived.fill (false);
  g_sniper_cooldown.fill (0.0f);
  g_retake_node.fill (kInvalidNodeIndex);
  g_retake_guard_node.fill (kInvalidNodeIndex);
  g_retake_staged.fill (false);
  g_retake_ready.fill (false);
  g_retake_util_thrown.fill (false);
  g_retake_sync_start = -1.0f;
  g_retake_go_signal = false;
  g_smooth_preaim.fill (0.0f);
  g_corner_peek_yaw.fill (0.0f);
  g_corner_peek_target.fill (0.0f);
  g_corner_peek_next.fill (0.0f);
  g_approaching_corner_dist.fill (9999.0f);
  g_pie_slice_anchor.fill (ystl::Vector {});
  g_has_pie_slice.fill (false);
  g_next_pie_probe.fill (0.0f);
  g_knife_anim_until.fill (0.0f);
  g_knife_anim_stab.fill (false);
  g_next_idle_expr.fill (0.0f);
  g_last_idle_kind.fill (0u);
  g_last_kill_time.fill (-999.0f);
  g_round_end_sprayed.fill (false);
  g_deagle_cjump_next.fill (0.0f);
  g_bomb_planted_at = -1.0f;
  if (round_number % 3u == 0u) {
    for (auto &tv : g_team_visits) {
      for (auto &c : tv) c /= 2u;
    }
  }
  g_brain.newRound (static_cast<uint32_t> (round_number));
  g_pro_move.onRoundStart ();
#if !defined(YSTL_TESTS)
  for (auto &sw : g_pro_switch) sw.reset ();
#endif
  g_last_awp_shot_at.fill (-100.0f);
  g_pm_req_knife.fill (false);
  g_pm_req_predraw.fill (false);
  g_pm_req_fastscope.fill (false);
  for (auto &hn : g_hybrid_nav) hn.reset ();
}

void HumanAutonomous::ResetBot (Bot &bot) {
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return;
  const size_t u = static_cast<size_t> (slot);
  g_has_decision[u] = false;
  g_pro_move.resetSlot (slot, static_cast<uint32_t> (slot + 1) * 2654435761u);
  if (slot >= 0 && slot < kGameMaxPlayers) {
#if !defined(YSTL_TESTS)
    g_pro_switch[static_cast<size_t> (slot)].reset ();
#endif
    g_last_awp_shot_at[static_cast<size_t> (slot)] = -100.0f;
    g_pm_req_knife[static_cast<size_t> (slot)] = false;
    g_pm_req_predraw[static_cast<size_t> (slot)] = false;
    g_pm_req_fastscope[static_cast<size_t> (slot)] = false;
  }
  g_fake_started[u] = 0.0f;
  g_round_site_node[u] = kInvalidNodeIndex;
  g_committed_goal[u] = kInvalidNodeIndex;
  g_committed_until[u] = 0.0f;
  g_duck_start[u] = 0.0f;
  g_next_duck[u] = 0.0f;
  g_hide_node[u] = kInvalidNodeIndex;
  g_hide_until[u] = 0.0f;
  g_hide_cooldown[u] = 0.0f;
  g_has_hide_watch[u] = false;
  g_sniper_node[u] = kInvalidNodeIndex;
  g_sniper_until[u] = 0.0f;
  g_prev_committed_goal[u] = kInvalidNodeIndex;
  g_recent_goals[u].fill (kInvalidNodeIndex);
  g_recent_goal_times[u].fill (-100.0f);
  g_recent_goal_cursor[u] = 0u;
  g_last_goal_start_pos[u].clear ();
  g_hold_goal_node[u] = kInvalidNodeIndex;
  g_hold_goal_until[u] = 0.0f;
  g_hold_goal_started[u] = 0.0f;
  g_hold_goal_cooldown[u] = 0.0f;
  g_hold_goal_watch[u].clear ();
  g_has_hold_goal_watch[u] = false;
  g_hold_last_health[u] = 100.0f;
  g_next_auto_utility[u] = 0.0f;
  g_goal_best_dist[u] = 1e9f;
  g_c4_last_goal[u] = kInvalidNodeIndex;
  g_c4_best_dist[u] = 1e9f;
  g_c4_progress_at[u] = 0.0f;
  g_goal_progress_at[u] = 0.0f;
  g_hide_travel_until[u] = 0.0f;
  g_hide_arrived[u] = false;
  g_sniper_travel_until[u] = 0.0f;
  g_sniper_arrived[u] = false;
  g_sniper_cooldown[u] = 0.0f;
  g_retake_node[u] = kInvalidNodeIndex;
  g_retake_guard_node[u] = kInvalidNodeIndex;
  g_retake_staged[u] = false;
  g_retake_ready[u] = false;
  g_retake_util_thrown[u] = false;
  g_smooth_preaim[u] = 0.0f;
  g_corner_peek_yaw[u] = 0.0f;
  g_corner_peek_target[u] = 0.0f;
  g_corner_peek_next[u] = 0.0f;
  g_approaching_corner_dist[u] = 9999.0f;
  g_pie_slice_anchor[u].clear ();
  g_has_pie_slice[u] = false;
  g_next_pie_probe[u] = 0.0f;
  g_knife_anim_until[u] = 0.0f;
  g_knife_anim_stab[u] = false;
  g_next_idle_expr[u] = 0.0f;
  g_last_idle_kind[u] = 0u;
  g_hybrid_nav[u].reset ();
  g_brain.resetBot (slot);
}

void HumanAutonomous::BeforeThink (Bot &bot) {
  if (!Enabled () || !bot.is_alive_) return;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return;
  RecordTeamNodeVisit (bot);
  const auto obs = BuildObservation (bot, (bot.states_ & Sense::HearingEnemy) != 0, true);
  g_decisions[static_cast<size_t> (slot)] = g_brain.think (slot, obs, Unshackled ());
  g_has_decision[static_cast<size_t> (slot)] = true;
  auto &dec = g_decisions[static_cast<size_t> (slot)];
  // Unified chat pipeline: route AutonomousChatEngine output through HumanChat's queue,
  // typing delay, combat/defuse deferral, deduplication ring, and shared global cooldown.
  if (ExpressiveEnabled () && !dec.autonomousChat.empty ()) {
    EnqueueAutonomousChat (bot, dec.autonomousChat, dec.autonomousChatTeamOnly);
    dec.autonomousChat.clear ();
  } else if (!dec.autonomousChat.empty ()) {
    dec.autonomousChat.clear ();
  }
}

bool HumanAutonomous::IsHiding (const Bot &bot) {
  if (!Unshackled () || !bot.is_alive_) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return false;
  const size_t u = static_cast<size_t> (slot);
  const float now = game.Time ();
  return graph.Exists (g_hide_node[u]) && game.IsNullEntity (bot.enemy_) &&
    ((!g_hide_arrived[u] && now < g_hide_travel_until[u]) || (g_hide_arrived[u] && now < g_hide_until[u]));
}

bool HumanAutonomous::IsHoldingTacticalSpot (const Bot &bot) {
  if (!Unshackled () || !bot.is_alive_ || !game.IsNullEntity (bot.enemy_)) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return false;
  const size_t u = static_cast<size_t> (slot);
  const float now = game.Time ();
  const bool hide_hold = graph.Exists (g_hide_node[u]) && g_hide_arrived[u] && now < g_hide_until[u];
  const bool snipe_hold = graph.Exists (g_sniper_node[u]) && g_sniper_arrived[u] && now < g_sniper_until[u];
  const bool goal_hold = graph.Exists (g_hold_goal_node[u]) && now < g_hold_goal_until[u];
  const bool retake_hold = bot.team_ == Team::CT && game_state.IsBombPlanted () && g_retake_ready[u] && !g_retake_go_signal;
  return hide_hold || snipe_hold || goal_hold || retake_hold;
}

bool HumanAutonomous::GetHoldLookTarget (const Bot &bot, ystl::Vector &out_look_pt) {
  if (!Unshackled () || !bot.is_alive_ || !game.IsNullEntity (bot.enemy_)) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return false;
  const size_t u = static_cast<size_t> (slot);
  const float now = game.Time ();
  const ystl::Vector eyes = bot.GetEyesPos ();

  if ((bot.states_ & Sense::HearingEnemy) != 0 && !bot.last_enemy_origin_.empty () &&
      bot.pev->origin.distance (bot.last_enemy_origin_) < 950.0f) {
    out_look_pt = ystl::Vector (bot.last_enemy_origin_.x, bot.last_enemy_origin_.y, bot.last_enemy_origin_.z + 18.0f);
    return true;
  }

  const bool hide_hold = graph.Exists (g_hide_node[u]) && g_hide_arrived[u] && now < g_hide_until[u];
  const bool snipe_hold = graph.Exists (g_sniper_node[u]) && g_sniper_arrived[u] && now < g_sniper_until[u];
  const bool goal_hold = graph.Exists (g_hold_goal_node[u]) && now < g_hold_goal_until[u];
  const bool retake_hold = bot.team_ == Team::CT && game_state.IsBombPlanted () && g_retake_ready[u] && !g_retake_go_signal;

  ystl::Vector ang {};
  bool has_ang = false;
  bool sniper = false;
  if (snipe_hold && g_has_sniper_watch[u]) {
    ang = g_sniper_watch[u];
    has_ang = true;
    sniper = true;
  } else if (hide_hold && g_has_hide_watch[u]) {
    ang = g_hide_watch[u];
    has_ang = true;
  } else if (goal_hold && g_has_hold_goal_watch[u]) {
    ang = g_hold_goal_watch[u];
    has_ang = true;
  } else if (retake_hold && !game_state.GetBombOrigin ().empty ()) {
    out_look_pt = game_state.GetBombOrigin () + ystl::Vector (0.0f, 0.0f, 20.0f);
    return true;
  }

  if (!has_ang) return false;
  const float sway = (sniper ? 1.0f : 5.0f) * std::sin (now * 1.15f + static_cast<float> (slot) * 1.7f);
  const ystl::Vector look_ang (ang.x, WrapAngle180 (ang.y + sway), 0.0f);
  out_look_pt = eyes + look_ang.forward () * 520.0f;
  return true;
}

void HumanAutonomous::NotifyGoalBlocked (Bot &bot) {
  if (!Enabled () || !bot.is_alive_) return;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return;
  const size_t u = static_cast<size_t> (slot);
  const float now = game.Time ();
  if (graph.Exists (g_committed_goal[u])) {
    PushRecentGoal (slot, g_committed_goal[u], now);
    g_committed_goal[u] = kInvalidNodeIndex;
    g_committed_until[u] = 0.0f;
  }
  if (graph.Exists (bot.Task ()->data)) {
    PushRecentGoal (slot, bot.Task ()->data, now);
  }
  g_hold_goal_node[u] = kInvalidNodeIndex;
  g_hold_goal_until[u] = 0.0f;
  g_hide_node[u] = kInvalidNodeIndex;
  g_hide_until[u] = 0.0f;
  g_assignments[u].goal_reached = true;
  bot.ClearSearchNodes ();
  bot.current_node_index_ = kInvalidNodeIndex;
  bot.FindValidNode ();
  bot.path_enqueue_timer_.invalidate ();
}

bool HumanAutonomous::IsPlayingKnifeAnim (const Bot &bot) {
  if (!ExpressiveEnabled () || !bot.is_alive_) return false;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return false;
  const size_t u = static_cast<size_t> (slot);
  return bot.current_weapon_ == Weapon::Knife && game.IsNullEntity (bot.enemy_) && game.Time () < g_knife_anim_until[u];
}

int HumanAutonomous::RetakeGoalNode (Bot &bot) {
  if (!Unshackled () || !bot.is_alive_ || bot.team_ != Team::CT) return kInvalidNodeIndex;
  if (!game.MapIs (MapFlags::Demolition) || !game_state.IsBombPlanted () || game_state.GetBombOrigin ().empty ()) return kInvalidNodeIndex;
  if (ShouldSaveWeapon (bot)) return kInvalidNodeIndex;

  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers) return kInvalidNodeIndex;
  const size_t u = static_cast<size_t> (slot);
  const float now = game.Time ();
  bot.bomb_known_ = true;
  bots.SetBombKnown (Team::CT);
  const ystl::Vector bomb = game_state.GetBombOrigin ();
  const float bomb_elapsed = (g_bomb_planted_at >= 0.0f) ? std::max (0.0f, now - g_bomb_planted_at) : 0.0f;

  g_hide_node[u] = kInvalidNodeIndex;
  g_hide_arrived[u] = false;
  g_hide_until[u] = 0.0f;
  g_sniper_node[u] = kInvalidNodeIndex;
  g_sniper_arrived[u] = false;
  g_sniper_until[u] = 0.0f;

  int ct_rank = 0;
  int alive_cts = 0;
  int ready_cts = 0;
  int best_defuser_slot = -1;
  float best_defuser_score = 1e9f;
  bool any_ct_close_or_fighting = false;
  for (const auto &mate : bots) {
    if (!mate.is_alive_ || mate.team_ != Team::CT) continue;
    ++alive_cts;
    const int ms = mate.Index ();
    if (ms < slot) ++ct_rank;
    if (ms >= 0 && ms < kGameMaxPlayers && g_retake_ready[static_cast<size_t> (ms)]) ++ready_cts;
    const float md = mate.pev->origin.distance (bomb);
    if (md < 380.0f || (!game.IsNullEntity (mate.enemy_) && md < 680.0f)) any_ct_close_or_fighting = true;
    const float def_score = md - (mate.has_defuser_ ? 220.0f : 0.0f);
    if (def_score < best_defuser_score) {
      best_defuser_score = def_score;
      best_defuser_slot = ms;
    }
  }
  const int lane = ct_rank % 3;

  if (!g_retake_go_signal) {
    const int need_ready = std::min (alive_cts, 2);
    const bool sync_ready = (ready_cts >= need_ready && need_ready > 0);
    const bool sync_timeout = (g_retake_sync_start > 0.0f && (now - g_retake_sync_start) >= 2.4f);
    const bool anyone_defusing_now = bot.IsBombDefusing (bomb);
    if (sync_ready || sync_timeout || bomb_elapsed >= 17.0f || any_ct_close_or_fighting || anyone_defusing_now || alive_cts <= 1) {
      g_retake_go_signal = true;
    }
  }

  if (g_retake_go_signal || g_retake_staged[u] || bot.pev->origin.distance (bomb) < 380.0f) {
    g_retake_staged[u] = true;
    g_retake_node[u] = kInvalidNodeIndex;

    const bool someone_defusing = bot.IsBombDefusing (bomb);
    const bool is_primary_defuser = (slot == best_defuser_slot);
    const float dist_to_bomb = bot.pev->origin.distance (bomb);

    if ((someone_defusing && !bot.has_progress_bar_ && bot.GetTaskId () != TaskId::DefuseBomb) ||
        (!is_primary_defuser && alive_cts >= 2 && dist_to_bomb < 480.0f && !bot.has_progress_bar_)) {
      if (!graph.Exists (g_retake_guard_node[u]) || graph[g_retake_guard_node[u]].origin.distance (bomb) > 950.0f) {
        g_retake_guard_node[u] = bot.FindDefendNode (bomb);
      }
      if (graph.Exists (g_retake_guard_node[u])) return g_retake_guard_node[u];
    }
    if ((is_primary_defuser || !someone_defusing) && dist_to_bomb < 135.0f && !bot.has_progress_bar_ &&
        bot.GetTaskId () != TaskId::DefuseBomb && game.IsNullEntity (bot.enemy_)) {
      bot.StartTask (TaskId::DefuseBomb, TaskPri::kDefuseBomb, kInvalidNodeIndex, 0.0f, true);
    }
    int bomb_node = graph.GetNearest (bomb, 420.0f);
    if (!graph.Exists (bomb_node)) bomb_node = graph.GetNearestNoBuckets (bomb, kInfiniteDistance);
    if (graph.Exists (bomb_node)) return bomb_node;
    return kInvalidNodeIndex;
  }

  int stage_node = g_retake_node[u];
  if (!graph.Exists (stage_node)) {
    // Pure emergent 3-lane CT retake staging (zero hardcoded map coordinates):
    // Score candidate perimeter nodes at 380-980u from bomb using angular 3-lane dispersion,
    // AutonomousBrain post-plant spatial Q-values, natural cover geometry, and teammate separation.
    const float base_angle = std::atan2 (bot.pev->origin.y - bomb.y, bot.pev->origin.x - bomb.x);
    const float lane_angle = base_angle + static_cast<float> (lane - 1) * (2.0f * 3.14159265f / 3.0f);
    const ystl::Vector lane_dir (std::cos (lane_angle), std::sin (lane_angle), 0.0f);
    rbcc::aibo5::GoalVec retake_intent {};
    retake_intent.fill (0.5f);
    if (g_has_decision[u]) retake_intent = g_decisions[u].goal.intent;

    const int total_nodes = graph.Length ();
    const int scan_step = std::max (1, total_nodes / 240);
    float best_stage_score = -1e9f;
    for (int i = (slot % scan_step); i < total_nodes; i += scan_step) {
      if (!graph.Exists (i) || mode_walls.IsNodeBlocked (graph[i].origin)) continue;
      const auto flags = graph[i].flags;
      if (has_flag (flags, NodeFlag::Ladder | NodeFlag::DoubleJump | NodeFlag::Lift | NodeFlag::TerroristOnly)) continue;
      const ystl::Vector &npos = graph[i].origin;
      const float db = npos.distance (bomb);
      if (db < 380.0f || db > 980.0f) continue;

      ystl::Vector rel = npos - bomb;
      rel.z = 0.0f;
      const float rlen = rel.length2d ();
      if (rlen < 1.0f) continue;
      const float align = (rel.x * lane_dir.x + rel.y * lane_dir.y) / rlen;

      float score = align * 2.10f + g_brain.evaluateTacticalNode (i, 1u, 3u, retake_intent) * 1.85f;
      score += 0.85f * (1.0f - std::fabs (db - 640.0f) / 400.0f);
      if (has_flag (flags, NodeFlag::Camp | NodeFlag::Crouch)) score += 0.40f;

      for (const auto &mate : bots) {
        if (&mate == &bot || !mate.is_alive_ || mate.team_ != Team::CT) continue;
        const int ms = mate.Index ();
        if (ms >= 0 && ms < kGameMaxPlayers && graph.Exists (g_retake_node[static_cast<size_t> (ms)])) {
          const float sep = npos.distance (graph[g_retake_node[static_cast<size_t> (ms)]].origin);
          if (sep < 360.0f) score -= 2.20f * (1.0f - sep / 360.0f);
        }
      }
      if (score > best_stage_score) {
        best_stage_score = score;
        stage_node = i;
      }
    }
    if (!graph.Exists (stage_node)) {
      const ystl::Vector probe (bomb.x + lane_dir.x * 640.0f, bomb.y + lane_dir.y * 640.0f, bomb.z);
      stage_node = graph.GetNearest (probe, 520.0f);
      if (!graph.Exists (stage_node)) stage_node = graph.GetNearestNoBuckets (probe, kInfiniteDistance);
    }
    if (graph.Exists (stage_node)) g_retake_node[u] = stage_node;
  }

  if (graph.Exists (stage_node)) {
    const float dist_stage = bot.pev->origin.distance (graph[stage_node].origin);
    if (!g_retake_util_thrown[u] && dist_stage < 380.0f && game.IsNullEntity (bot.enemy_) &&
        !bot.is_using_grenade_ && !bot.reload_data_.is_reloading && !bot.IsOnLadder () && !bot.IsInWater () &&
        bot.GetTaskId () == TaskId::Normal) {
      const bool has_flash = has_flag (bot.pev->weapons, ystl::bit (Weapon::Flashbang)) && !bot.IsWeaponRestricted (Weapon::Flashbang);
      const bool has_smoke = has_flag (bot.pev->weapons, ystl::bit (Weapon::Smoke)) && !bot.IsWeaponRestricted (Weapon::Smoke);
      const bool has_he = has_flag (bot.pev->weapons, ystl::bit (Weapon::Explosive)) && !bot.IsWeaponRestricted (Weapon::Explosive);
      if (has_flash || has_smoke || has_he) {
        bot.throw_ = bomb + ystl::Vector (0.0f, 0.0f, 24.0f);
        if (has_flash) {
          bot.states_ |= Sense::ThrowFlashbang;
          bot.StartTask (TaskId::ThrowFlashbang, TaskPri::kThrow, kInvalidNodeIndex, now + 3.5f, false);
        } else if (has_smoke) {
          bot.states_ |= Sense::ThrowSmoke;
          bot.StartTask (TaskId::ThrowSmoke, TaskPri::kThrow, kInvalidNodeIndex, now + 3.5f, false);
        } else {
          bot.states_ |= Sense::ThrowExplosive;
          bot.StartTask (TaskId::ThrowExplosive, TaskPri::kThrow, kInvalidNodeIndex, now + 3.5f, false);
        }
        g_retake_util_thrown[u] = true;
      }
    }
    if (dist_stage < 220.0f) {
      g_retake_ready[u] = true;
      if (g_retake_sync_start < 0.0f) g_retake_sync_start = now;
    }
    return stage_node;
  }
  return kInvalidNodeIndex;
}

int HumanAutonomous::AutonomousGoalNode (Bot &bot) {
  if (!Enabled () || !bot.is_alive_) return kInvalidNodeIndex;
  const int slot = bot.Index ();
  if (slot < 0 || slot >= kGameMaxPlayers || !g_has_decision[static_cast<size_t> (slot)]) return kInvalidNodeIndex;
  if (bot.is_vip_ || bot.has_hostage_) return kInvalidNodeIndex;

  const bool saving = ShouldSaveWeapon (bot);
  if (!saving) {
    if (bot.HasBombTask ()) return kInvalidNodeIndex;
    if (game.MapIs (MapFlags::Demolition) && !game_state.IsRoundOver ()) {
      if (bot.team_ == Team::Terrorist && bot.has_c4_ && !game_state.IsBombPlanted ()) return kInvalidNodeIndex;
      if (bot.team_ == Team::CT && game_state.IsBombPlanted ()) return kInvalidNodeIndex;
    }
  }

  const size_t u = static_cast<size_t> (slot);
  const float now = game.Time ();
  const auto &dec = g_decisions[u];
  const float round_elapsed = std::max (0.0f, now - game_state.GetRoundStartTime ());

  if (!game.IsNullEntity (bot.enemy_)) {
    g_hide_until[u] = 0.0f;
    g_hide_travel_until[u] = 0.0f;
    g_hide_arrived[u] = false;
    g_hide_node[u] = kInvalidNodeIndex;
    g_sniper_until[u] = 0.0f;
    g_sniper_travel_until[u] = 0.0f;
    g_sniper_arrived[u] = false;
    g_sniper_node[u] = kInvalidNodeIndex;
    g_hold_goal_until[u] = 0.0f;
    g_hold_goal_node[u] = kInvalidNodeIndex;
  }

  if (bot.pev->health + 1.0f < g_hold_last_health[u] ||
      (bot.team_ == Team::CT && game_state.IsBombPlanted ()) ||
      bot.has_c4_) {
    g_hold_goal_until[u] = 0.0f;
    g_hold_goal_node[u] = kInvalidNodeIndex;
  }
  g_hold_last_health[u] = bot.pev->health;

  if (graph.Exists (g_hide_node[u])) {
    const float hdist = bot.pev->origin.distance (graph[g_hide_node[u]].origin);
    if (!g_hide_arrived[u] && hdist < 88.0f) {
      g_hide_arrived[u] = true;
      const float hold_sec = std::clamp (dec.hideDuration > 0.5f ? (dec.hideDuration + 2.0f) : 6.5f, 5.5f, 9.5f);
      g_hide_until[u] = now + hold_sec;
      g_hide_cooldown[u] = g_hide_until[u] + 15.0f;
    }
    if ((!g_hide_arrived[u] && now < g_hide_travel_until[u]) || (g_hide_arrived[u] && now < g_hide_until[u])) {
      return g_hide_node[u];
    }
    PushRecentGoal (slot, g_hide_node[u], now);
    g_hide_node[u] = kInvalidNodeIndex;
    g_hide_arrived[u] = false;
    g_hide_cooldown[u] = std::max (g_hide_cooldown[u], now + 14.0f);
  }

  if (graph.Exists (g_sniper_node[u])) {
    const float sdist = bot.pev->origin.distance (graph[g_sniper_node[u]].origin);
    if (!g_sniper_arrived[u] && sdist < 92.0f) {
      g_sniper_arrived[u] = true;
      g_sniper_until[u] = now + (bot.UsesSniper () ? 13.5f : 8.5f);
      g_sniper_cooldown[u] = g_sniper_until[u] + 18.0f;
    }
    if ((!g_sniper_arrived[u] && now < g_sniper_travel_until[u]) || (g_sniper_arrived[u] && now < g_sniper_until[u])) {
      return g_sniper_node[u];
    }
    PushRecentGoal (slot, g_sniper_node[u], now);
    g_sniper_node[u] = kInvalidNodeIndex;
    g_sniper_arrived[u] = false;
    g_sniper_cooldown[u] = std::max (g_sniper_cooldown[u], now + 16.0f);
  }

  if (graph.Exists (g_hold_goal_node[u])) {
    if (now < g_hold_goal_until[u]) {
      return g_hold_goal_node[u];
    }
    PushRecentGoal (slot, g_hold_goal_node[u], now);
    g_hold_goal_node[u] = kInvalidNodeIndex;
    g_committed_goal[u] = kInvalidNodeIndex;
    g_hold_goal_cooldown[u] = now + 4.5f;
  }

  // Helper: reject mid-push 180-deg U-turns behind the bot's travel direction or toward rear when enemy heard ahead
  auto is_u_turn_node = [&] (int cand_node) -> bool {
    if (!graph.Exists (cand_node)) return true;
    const ystl::Vector vel2d (bot.pev->velocity.x, bot.pev->velocity.y, 0.0f);
    if (vel2d.length_sq () < 60.0f * 60.0f) return false;
    const ystl::Vector to_cand = graph[cand_node].origin - bot.pev->origin;
    const float d2 = to_cand.x * to_cand.x + to_cand.y * to_cand.y;
    if (d2 < 120.0f * 120.0f) return false;
    const float dot = (vel2d.x * to_cand.x + vel2d.y * to_cand.y) / (std::sqrt (vel2d.length_sq ()) * std::sqrt (d2));
    return dot < -0.25f; // > 104 deg behind current push direction = U-turn!
  };

  // Pure Emergent Sniper Vantage (never hijack an active forward push with a 180-deg rear node)
  if (!bot.has_c4_ && !saving && bot.UsesSniper () && now >= g_sniper_cooldown[u] && game.IsNullEntity (bot.enemy_) &&
      (bot.states_ & Sense::HearingEnemy) == 0 &&
      (dec.goal.intent[6] > 0.45f || dec.goal.intent[1] > 0.55f || round_elapsed < 24.0f)) {
    ystl::Vector watch_ang {};
    bool has_watch = false;
    const int sn = SelectEmergentHoldNode (bot, dec, true, watch_ang, has_watch);
    if (graph.Exists (sn) && !is_u_turn_node (sn)) {
      g_sniper_node[u] = sn;
      g_sniper_watch[u] = watch_ang;
      g_has_sniper_watch[u] = has_watch;
      g_sniper_arrived[u] = false;
      g_sniper_travel_until[u] = now + 24.0f;
      g_sniper_until[u] = 0.0f;
      g_committed_goal[u] = sn;
      g_committed_until[u] = now + 24.0f;
      g_goal_best_dist[u] = bot.pev->origin.distance (graph[sn].origin);
      g_goal_progress_at[u] = now;
      return sn;
    }
  }

  // Pure Emergent Tactical Ambush / Cover Hold (zero open-area camping, purely brain-triggered)
  const bool brain_hide = !saving && !bot.has_c4_ && (
    dec.shouldHide ||
    (bot.team_ == Team::Terrorist && game_state.IsBombPlanted () && dec.goal.intent[6] > 0.58f) ||
    (bot.pev->health < 45.0f && (bot.states_ & Sense::HearingEnemy) != 0));
  // Never trigger a mid-push 180-deg retreat/hide when actively pushing forward or hearing an enemy ahead
  const bool active_forward_push = graph.Exists (g_committed_goal[u]) && now < g_committed_until[u] &&
                                   bot.pev->origin.distance (graph[g_committed_goal[u]].origin) > 160.0f;
  if (brain_hide && !active_forward_push && (bot.states_ & Sense::HearingEnemy) == 0 &&
      now >= g_hide_cooldown[u] && game.IsNullEntity (bot.enemy_)) {
    ystl::Vector watch_ang {};
    bool has_watch = false;
    const int hide_n = SelectEmergentHoldNode (bot, dec, false, watch_ang, has_watch);
    if (graph.Exists (hide_n) && !is_u_turn_node (hide_n)) {
      g_hide_node[u] = hide_n;
      g_hide_watch[u] = watch_ang;
      g_has_hide_watch[u] = has_watch;
      g_hide_arrived[u] = false;
      g_hide_travel_until[u] = now + 22.0f;
      g_hide_until[u] = 0.0f;
      g_hide_cooldown[u] = now + 26.0f;
      g_committed_goal[u] = hide_n;
      g_committed_until[u] = now + 22.0f;
      g_goal_best_dist[u] = bot.pev->origin.distance (graph[hide_n].origin);
      g_goal_progress_at[u] = now;
      return hide_n;
    }
  }

  if (graph.Exists (g_committed_goal[u]) && now < g_committed_until[u]) {
    const float cdist = bot.pev->origin.distance (graph[g_committed_goal[u]].origin);
    if (cdist < g_goal_best_dist[u] - 32.0f) {
      g_goal_best_dist[u] = cdist;
      g_goal_progress_at[u] = now;
    }
    const bool making_progress = (now - g_goal_progress_at[u]) < 4.5f;
    if (cdist > 125.0f && making_progress) {
      return g_committed_goal[u];
    }
    if (cdist <= 125.0f && !saving && !bot.has_c4_ && now >= g_hold_goal_cooldown[u] && game.IsNullEntity (bot.enemy_)) {
      const auto pol = g_brain.activePolicy (slot);
      float hold_dur = 0.0f;
      if (bot.team_ == Team::CT && !game_state.IsBombPlanted ()) {
        hold_dur = ClampF (3.2f + 4.4f * pol.holdAnglePatience + 1.2f * dec.goal.intent[6], 3.2f, 8.0f);
        if (bots.EnemySpotted () && !bot.last_enemy_origin_.empty () &&
            bot.pev->origin.distance (bot.last_enemy_origin_) > 1150.0f) {
          hold_dur = 1.4f;
        }
      } else if (bot.team_ == Team::Terrorist && game_state.IsBombPlanted ()) {
        hold_dur = ClampF (4.4f + 4.6f * pol.holdAnglePatience, 4.5f, 9.2f);
      } else if (dec.goal.intent[6] > 0.50f || dec.goal.intent[2] > 0.58f || (bot.states_ & Sense::HearingEnemy) != 0) {
        hold_dur = ClampF (1.6f + 2.2f * pol.holdAnglePatience, 1.8f, 4.0f);
      }
      if (hold_dur > 0.0f) {
        g_hold_goal_node[u] = g_committed_goal[u];
        g_hold_goal_started[u] = now;
        g_hold_goal_until[u] = now + hold_dur;
        g_hold_last_health[u] = bot.pev->health;
        g_has_hold_goal_watch[u] = ComputeEmergentWatchAngles (bot, g_hold_goal_node[u], g_hold_goal_watch[u]);
        return g_hold_goal_node[u];
      }
    }
    PushRecentGoal (slot, g_committed_goal[u], now);
    g_committed_goal[u] = kInvalidNodeIndex;
  }

  int node = kInvalidNodeIndex;
  if (saving) {
    node = graph.GetNearest (ToEngineVec (dec.goal.targetAnchor), 512.0f);
  }
  if (!graph.Exists (node) || bot.pev->origin.distance (graph[node].origin) < 500.0f) {
    node = PickMapObjectiveNode (bot);
  }
  if (graph.Exists (node)) {
    g_last_goal_start_pos[u] = bot.pev->origin;
    g_committed_goal[u] = node;
    g_committed_until[u] = now + 22.0f;
    g_goal_best_dist[u] = bot.pev->origin.distance (graph[node].origin);
    g_goal_progress_at[u] = now;
    return node;
  }
  return kInvalidNodeIndex;
}


inline rbcc::Vec ToCopycatVec (const ystl::Vector &v) noexcept { return { v.x, v.y, v.z }; }

rbcc::pro_move::WeaponMoveClass ClassifyWeaponForMovement (const Bot &bot) {
  const Weapon w = bot.current_weapon_;
  if (w == Weapon::Knife) return rbcc::pro_move::WeaponMoveClass::Knife;
  if (w == Weapon::AWP || w == Weapon::Scout || w == Weapon::G3SG1 || w == Weapon::SG550) {
    return rbcc::pro_move::WeaponMoveClass::Sniper;
  }
  if (w == Weapon::Deagle) return rbcc::pro_move::WeaponMoveClass::Deagle;
  if (w == Weapon::USP || w == Weapon::Glock18 || w == Weapon::P228 || w == Weapon::Elite || w == Weapon::FiveSeven) {
    return rbcc::pro_move::WeaponMoveClass::Pistol;
  }
  if (w == Weapon::AK47 || w == Weapon::M4A1 || w == Weapon::AUG || w == Weapon::SG552 || w == Weapon::Galil || w == Weapon::Famas) {
    return rbcc::pro_move::WeaponMoveClass::Rifle;
  }
  if (w == Weapon::C4 || w == Weapon::Flashbang || w == Weapon::Explosive || w == Weapon::Smoke) {
    return rbcc::pro_move::WeaponMoveClass::Utility;
  }
  return rbcc::pro_move::WeaponMoveClass::SmgShotgun;
}

rbcc::pro_move::MovementSensor BuildMovementSensor (Bot &bot, const HumanCommand &cmd,
                                                    const ystl::Vector &desired, bool combat_visible,
                                                    const rbcc::aibo5::AutonomousDecision &dec) {
  rbcc::pro_move::MovementSensor s {};
  const int slot = bot.Index ();
  const size_t u = (slot >= 0 && slot < kGameMaxPlayers) ? static_cast<size_t> (slot) : 0u;
  s.now = game.Time ();
  s.dt = (cmd.msec > 0) ? (static_cast<float> (cmd.msec) * 0.001f) : 0.01f;

  s.origin = ToCopycatVec (bot.pev->origin);
  s.velocity = ToCopycatVec (bot.pev->velocity);
  s.viewYaw = bot.pev->v_angle.y;
  s.viewPitch = bot.pev->v_angle.x;
  s.wishYaw = desired.y;
  s.maxSpeed = std::max (bot.pev->maxspeed, 210.0f);
  s.gravity = 800.0f;
  s.airAccelerate = 10.0f;

  s.onGround = (bot.pev->flags & FL_ONGROUND) != 0;
  s.ducking = (bot.pev->flags & FL_DUCKING) != 0;
  s.inWater = HumanAutonomous::Detail::IsInWater (bot);
  s.onLadder = HumanAutonomous::Detail::IsOnLadder (bot);
  s.narrowSpace = HumanAutonomous::Detail::IsInNarrowPlace (bot);
  s.hasProgressBar = bot.has_progress_bar_;
  s.hasBombTask = HumanAutonomous::Detail::HasBombTask (bot);
  s.holdingSpot = HumanAutonomous::IsHoldingTacticalSpot (bot);
  s.reloading = HumanAutonomous::Detail::IsReloading (bot);
  s.health = std::max (0.0f, bot.pev->health);

  s.weaponClass = ClassifyWeaponForMovement (bot);
  s.forbidDuelJump = (bot.current_weapon_ == Weapon::AWP ||
                      bot.current_weapon_ == Weapon::AK47 ||
                      bot.current_weapon_ == Weapon::M4A1);
  s.allowDeagleCrouchJump = (bot.current_weapon_ == Weapon::Deagle);

  // Real GoldSrc geometry probes (fast, minimal trace budget)
  const ystl::Vector origin = bot.pev->origin;
  const float feet_z_off = s.ducking ? 18.0f : 36.0f;
  const ystl::Vector feet (origin.x, origin.y, origin.z - feet_z_off);

  // Horizontal travel direction (from velocity or wishYaw)
  const float spd2d = bot.pev->velocity.length2d ();
  const float travel_yaw = (spd2d > 40.0f)
    ? (std::atan2 (bot.pev->velocity.y, bot.pev->velocity.x) * (180.0f / 3.14159265f))
    : desired.y;
  const float tr_rad = travel_yaw * (3.14159265f / 180.0f);
  const ystl::Vector fwd_dir (std::cos (tr_rad), std::sin (tr_rad), 0.0f);
  const ystl::Vector right_dir (std::sin (tr_rad), -std::cos (tr_rad), 0.0f);

  // 1. Height above ground when airborne (drives Jump Bug, Edge Bug, Bhop Drop, Precision Landing)
  if (!s.onGround) {
    TraceResult tr_down {};
    engfuncs.pfnTraceLine (feet, feet + ystl::Vector (0.0f, 0.0f, -512.0f), 1, bot.Ent (), &tr_down);
    s.heightAboveGround = tr_down.flFraction * 512.0f;

    // Edge Bug lip probe when falling fast (vz < -400 u/s)
    if (bot.pev->velocity.z < -400.0f && s.heightAboveGround > 10.0f && s.heightAboveGround < 110.0f) {
      const ystl::Vector probes[4] = {
        feet + fwd_dir * 34.0f,
        feet + right_dir * 34.0f,
        feet - right_dir * 34.0f,
        feet - fwd_dir * 34.0f
      };
      for (int p = 0; p < 4; ++p) {
        TraceResult tr_lip {};
        engfuncs.pfnTraceLine (probes[p], probes[p] + ystl::Vector (0.0f, 0.0f, -120.0f), 1, bot.Ent (), &tr_lip);
        const float lip_h = tr_lip.flFraction * 120.0f;
        if (!tr_lip.fStartSolid && lip_h + 18.0f < s.heightAboveGround && lip_h <= 88.0f) {
          s.hasEdgeBugLip = true;
          s.edgeBugTarget = ToCopycatVec (tr_lip.vecEndPos);
          break;
        }
      }
    }
  } else {
    s.heightAboveGround = 0.0f;
  }

  // 2. Ladder geometry probe when on ladder
  if (s.onLadder) {
    TraceResult tr_top {};
    engfuncs.pfnTraceLine (origin + fwd_dir * 26.0f + ystl::Vector (0.0f, 0.0f, 44.0f),
                           origin + fwd_dir * 26.0f + ystl::Vector (0.0f, 0.0f, 4.0f), 1, bot.Ent (), &tr_top);
    if (!tr_top.fStartSolid && tr_top.flFraction < 0.95f) {
      s.ladderTopDist = std::fabs (tr_top.vecEndPos.z - feet.z);
    }
    TraceResult tr_lad {};
    engfuncs.pfnTraceLine (origin, origin + fwd_dir * 36.0f, 1, bot.Ent (), &tr_lad);
    if (tr_lad.flFraction < 1.0f) {
      s.ladderNormal = ToCopycatVec (tr_lad.vecPlaneNormal);
    }
  }

  // 3. Lateral wall / corner probes at waist height (drives Wall Strafing & all Corner Peeks)
  {
    TraceResult tr_l {}, tr_r {};
    const ystl::Vector waist (origin.x, origin.y, origin.z);
    engfuncs.pfnTraceLine (waist, waist - right_dir * 160.0f, 1, bot.Ent (), &tr_l);
    engfuncs.pfnTraceLine (waist, waist + right_dir * 160.0f, 1, bot.Ent (), &tr_r);
    s.leftWallDist = tr_l.flFraction * 160.0f;
    s.rightWallDist = tr_r.flFraction * 160.0f;
    if (s.leftWallDist < s.rightWallDist && s.leftWallDist < 48.0f) {
      s.wallNormal = ToCopycatVec (tr_l.vecPlaneNormal);
    } else if (s.rightWallDist < 48.0f) {
      s.wallNormal = ToCopycatVec (tr_r.vecPlaneNormal);
    }

    // Corner detection: wall close on one side (<= 72u), open forward past the corner
    const bool left_wall = (s.leftWallDist <= 72.0f && s.rightWallDist >= 96.0f);
    const bool right_wall = (s.rightWallDist <= 72.0f && s.leftWallDist >= 96.0f);
    if (left_wall || right_wall) {
      const ystl::Vector peek_side = left_wall ? right_dir : (right_dir * -1.0f);
      TraceResult tr_open {};
      engfuncs.pfnTraceLine (waist + peek_side * 46.0f, waist + peek_side * 46.0f + fwd_dir * 260.0f, 1, bot.Ent (), &tr_open);
      if (!tr_open.fStartSolid && tr_open.flFraction > 0.65f) {
        s.nearCorner = true;
        s.cornerCoverSide = left_wall ? -1 : 1;
        s.distToCover = left_wall ? s.leftWallDist : s.rightWallDist;
      }
    }
  }

  // 4. Forward ledge, drop, gap, and obstacle probes when grounded & moving OR pressing forward against a wall/crate
  const bool pushing_forward = (spd2d > 45.0f) || (cmd.forward > 20.0f) || ((cmd.buttons & IN_FORWARD) != 0);
  if (s.onGround && !s.onLadder && pushing_forward) {
    // Overhead clearance
    TraceResult tr_up {};
    engfuncs.pfnTraceLine (origin + ystl::Vector (0.0f, 0.0f, 36.0f),
                           origin + ystl::Vector (0.0f, 0.0f, 164.0f), 1, bot.Ent (), &tr_up);
    s.headClearance = tr_up.flFraction * 128.0f;

    // Probe direction: prefer NavMesh destination vector when pushing against a wall/window at low speed
    ystl::Vector probe_dir = fwd_dir;
    const ystl::Vector to_dest = HumanAutonomous::Detail::DestOrigin (bot) - origin;
    const float dest_dist2d = to_dest.length2d ();
    if (dest_dist2d > 4.0f && dest_dist2d < 256.0f) {
      probe_dir = ystl::Vector (to_dest.x / dest_dist2d, to_dest.y / dest_dist2d, 0.0f);
    }

    // Obstacle step/crate/window height ahead (check knee 22u, mid 40u, window opening 64u & 72u)
    TraceResult tr_low {}, tr_high64 {}, tr_high72 {};
    engfuncs.pfnTraceLine (feet + ystl::Vector (0.0f, 0.0f, 22.0f),
                           feet + ystl::Vector (0.0f, 0.0f, 22.0f) + probe_dir * 44.0f, 1, bot.Ent (), &tr_low);
    if (tr_low.flFraction < 0.90f && !tr_low.fStartSolid) {
      engfuncs.pfnTraceLine (feet + ystl::Vector (0.0f, 0.0f, 64.0f),
                             feet + ystl::Vector (0.0f, 0.0f, 64.0f) + probe_dir * 48.0f, 1, bot.Ent (), &tr_high64);
      engfuncs.pfnTraceLine (feet + ystl::Vector (0.0f, 0.0f, 72.0f),
                             feet + ystl::Vector (0.0f, 0.0f, 72.0f) + probe_dir * 48.0f, 1, bot.Ent (), &tr_high72);
      if (tr_high64.flFraction > 0.85f || tr_high72.flFraction > 0.85f) {
        TraceResult tr_mid {};
        engfuncs.pfnTraceLine (feet + ystl::Vector (0.0f, 0.0f, 40.0f),
                               feet + ystl::Vector (0.0f, 0.0f, 40.0f) + probe_dir * 46.0f, 1, bot.Ent (), &tr_mid);
        s.obstacleHeightAhead = (tr_mid.flFraction < 0.90f) ? 48.0f : 26.0f;
      }
    }
    // Also inspect NavMesh goal vertical rise (goal_dz) for window/ledge climbs when close to target
    const float goal_dz = HumanAutonomous::Detail::DestOrigin (bot).z - origin.z;
    if (dest_dist2d < 130.0f && goal_dz >= 18.0f && goal_dz <= 68.0f) {
      s.obstacleHeightAhead = std::max (s.obstacleHeightAhead, goal_dz);
    }

    if (spd2d > 45.0f) {
    // Ledge / drop ahead probe at 24u and 68u ahead
    const float ahead_dists[2] = { 24.0f, 68.0f };
    for (int k = 0; k < 2; ++k) {
      const ystl::Vector probe = feet + fwd_dir * ahead_dists[k] + ystl::Vector (0.0f, 0.0f, 6.0f);
      TraceResult tr_drop {};
      engfuncs.pfnTraceLine (probe, probe + ystl::Vector (0.0f, 0.0f, -240.0f), 1, bot.Ent (), &tr_drop);
      const float depth = tr_drop.flFraction * 240.0f - 6.0f;
      if (depth >= 40.0f) {
        s.distToLedgeAhead = ahead_dists[k];
        s.dropHeightAhead = depth;
        // Probe far side of gap (~150u past ledge) to distinguish LongJump gap vs simple drop
        const ystl::Vector far_probe = feet + fwd_dir * (ahead_dists[k] + 148.0f) + ystl::Vector (0.0f, 0.0f, 8.0f);
        TraceResult tr_far {};
        engfuncs.pfnTraceLine (far_probe, far_probe + ystl::Vector (0.0f, 0.0f, -64.0f), 1, bot.Ent (), &tr_far);
        if (!tr_far.fStartSolid && tr_far.flFraction < 0.80f) {
          s.gapWidthAhead = 132.0f;
        }
        break;
      }
    }
    }
  }

  // 5. Combat & Tactical context
  s.enemyVisible = combat_visible;
  s.hearingEnemy = HumanAutonomous::Detail::HearingEnemy (bot);
  s.lastEnemyPos = ToCopycatVec (bot.last_enemy_origin_);
  if (!game.IsNullEntity (bot.enemy_) && game.IsAliveEntity (bot.enemy_)) {
    s.enemyPos = ToCopycatVec (bot.enemy_->v.origin);
    s.enemyDist = origin.distance (bot.enemy_->v.origin);
    const int ew = bot.enemy_->v.weapons;
    s.enemySniperSuspected = (ew & (1 << static_cast<int> (Weapon::AWP))) != 0 || (ew & (1 << static_cast<int> (Weapon::Scout))) != 0;
    s.enemyFlashedOrVuln = (bot.enemy_->v.maxspeed <= 160.0f);
  } else {
    s.enemyDist = origin.distance (bot.last_enemy_origin_);
  }
  s.enemySuspectedNear = s.hearingEnemy || (s.enemyDist < 850.0f && bot.last_enemy_origin_.length_sq () > 1.0f);
  s.enemyRecentlyMissedOrReload = (!combat_visible && s.hearingEnemy && s.enemyDist < 620.0f);

  // 6. AutonomousBrain personality, mastery & intent
  const auto &mast = g_brain.mastery ();
  s.skillMastery = std::clamp (0.45f * mast.movementMastery + 0.35f * g_brain.telemetry ().overallMastery + 0.20f * mast.tacticalMastery, 0.20f, 1.0f);
  const auto &ident = g_brain.botIdentity (slot);
  s.aggression = std::clamp (ident.aggressionTrait, 0.0f, 1.0f);
  s.caution = std::clamp (1.0f - ident.aggressionTrait * 0.65f, 0.15f, 0.95f);
  const bool ct_retaking = (bot.team_ == Team::CT && game_state.IsBombPlanted () && !HumanAutonomous::ShouldSaveWeapon (bot));
  s.urgency = ct_retaking ? 0.85f : (game_state.IsBombPlanted () ? 0.72f : 0.45f);
  s.stealthIntent = ct_retaking ? 0.0f : std::clamp (dec.motor.walkProb * (s.enemySuspectedNear ? 1.0f : 0.65f), 0.0f, 1.0f);
  s.brainStrafeBias = dec.motor.strafeBias;
  s.brainForwardBias = dec.motor.forwardBias;
  s.brainCrouchProb = dec.motor.crouchProb;
  s.brainDoubleDuckProb = dec.motor.doubleDuckProb;
  s.botSeed = static_cast<uint32_t> (u + 1u) * 2654435761u;

  s.baseForward = cmd.forward;
  s.baseSide = cmd.side;
  s.baseJump = (cmd.buttons & IN_JUMP) != 0;
  s.baseDuck = (cmd.buttons & IN_DUCK) != 0;
  s.wantsToFire = combat_visible && ((cmd.buttons & IN_ATTACK) != 0 || !HumanAutonomous::Detail::IsReloading (bot));
  s.inBurstPause = combat_visible && HumanAimCoach::InBurstPause (bot);
  s.aimErrorDeg = combat_visible ? HumanAimCoach::CurrentAimError (bot) : 0.0f;
  s.justGotKill = !combat_visible && (s.now - g_last_kill_time[u] >= 0.0f && s.now - g_last_kill_time[u] <= 0.38f);

  // Apex Kinetic & Pro AWPer sensor context
  const float since_awp = s.now - g_last_awp_shot_at[u];
  s.justFiredSniper = (since_awp >= 0.0f && since_awp <= 0.85f);
  s.hasSniperInInventory = ((bot.pev->weapons & (1 << static_cast<int> (Weapon::AWP))) != 0) ||
                           ((bot.pev->weapons & (1 << static_cast<int> (Weapon::Scout))) != 0);
  s.approachingCombatCorner = (g_approaching_corner_dist[u] <= 265.0f) ||
                              (s.nearCorner && (s.enemySuspectedNear || s.hearingEnemy)) ||
                              (!combat_visible && s.enemyDist < 680.0f && bot.last_enemy_origin_.length_sq () > 1.0f);
  const ystl::Vector dest_vec = HumanAutonomous::Detail::DestOrigin (bot) - origin;
  const float dest_d2d = dest_vec.length2d ();
  const float dest_dz = dest_vec.z;
  s.onStairs = s.onGround && !s.narrowSpace && spd2d > 105.0f &&
               dest_d2d > 24.0f && dest_d2d < 220.0f && dest_dz >= 10.0f && dest_dz <= 42.0f &&
               s.obstacleHeightAhead < 38.0f;
  s.bhopChainAllowed = !combat_visible && !s.enemySuspectedNear && !s.hearingEnemy &&
                       s.stealthIntent < 0.35f && !s.narrowSpace && dest_d2d > 220.0f &&
                       s.weaponClass == rbcc::pro_move::WeaponMoveClass::Knife &&
                       !s.approachingCombatCorner;
  return s;
}

void ApplyProMovementCommand (Bot &bot, HumanCommand &cmd, ystl::Vector &desired,
                              bool combat_visible, const rbcc::pro_move::MovementCommand &mc) {
  if (mc.overrideForward) cmd.forward = mc.forward;
  if (mc.overrideSide) cmd.side = mc.side;
  if (mc.up != 0.0f) cmd.up = mc.up;
  if (mc.pressJump) {
    cmd.buttons |= IN_JUMP;
    HumanAutonomous::Detail::SetJumpTime (bot, game.Time ());
  }
  if (mc.clearJump) cmd.buttons &= static_cast<uint16_t> (~IN_JUMP);
  if (mc.pressDuck) cmd.buttons |= IN_DUCK;
  if (mc.clearDuck && !(bot.Index () >= 0 && bot.Index () < kGameMaxPlayers && game.Time () < g_crouch_commit_until[static_cast<size_t> (bot.Index ())])) cmd.buttons &= static_cast<uint16_t> (~IN_DUCK);
  if (mc.holdFireForAccuracy) cmd.buttons &= static_cast<uint16_t> (~IN_ATTACK);
  const int pm_slot = bot.Index ();
  if (pm_slot >= 0 && pm_slot < kGameMaxPlayers) {
    const size_t u_pm = static_cast<size_t> (pm_slot);
    g_pm_req_knife[u_pm] = mc.requestKnifeForBhop;
    g_pm_req_predraw[u_pm] = mc.requestPrimaryPreDraw;
    g_pm_req_fastscope[u_pm] = mc.requestFastScope;


  }
  if (!combat_visible) {
    if (mc.applyYawDelta) desired.y = WrapAngle180 (desired.y + mc.yawDelta);
    if (mc.applyPitchDelta) desired.x = std::clamp (desired.x + mc.pitchDelta, -85.0f, 85.0f);
  }
}

void HumanAutonomous::ApplyMotor (Bot &, HumanCommand &, ystl::Vector &, bool) {
  // All live bot movement & camera execution is consolidated inside src/human_movement.cpp (HumanMovement::Update).
}

void HumanAutonomous::ObserveDamage (edict_t *victim, edict_t *attacker, int health, int armor) {
  if (!Enabled () || !victim) return;
  const float dmg = static_cast<float> (std::clamp (health, 0, 100)) + static_cast<float> (std::clamp (armor, 0, 100)) * 0.25f;
  if (dmg <= 0.0f) return;

  const int vs = EntitySlot (victim);
  const int as = EntitySlot (attacker);
  if (vs >= 0 && bots[victim]) {
    const auto obs = BuildObservation (*bots[victim]);
    g_brain.observeDamage (vs, EntityToken (attacker), 0.0f, dmg, &obs);
    const bool has_att = attacker && !game.IsNullEntity (attacker);
    g_sima_improver.observeDamageTaken ({ victim->v.origin.x, victim->v.origin.y, victim->v.origin.z }, has_att ? rbcc::sima::Vec3 { attacker->v.origin.x, attacker->v.origin.y, attacker->v.origin.z } : rbcc::sima::Vec3 {}, dmg, has_att);
  }
  if (as >= 0 && as != vs && attacker && bots[attacker]) {
    const auto obs = BuildObservation (*bots[attacker]);
    const bool friendly = game.GetPlayerTeam (attacker) == game.GetPlayerTeam (victim);
    g_brain.observeDamage (as, EntityToken (victim), friendly ? -dmg * 2.0f : dmg, 0.0f, &obs);
  }
}

void HumanAutonomous::ObserveDeath (edict_t *killer, edict_t *victim) {
  if (!Enabled ()) return;
  const int vs = EntitySlot (victim);
  const int ks = EntitySlot (killer);
  if (victim && !game.IsNullEntity (victim) && bots[victim]) {
    const bool has_k = killer && !game.IsNullEntity (killer) && killer != victim;
    PureNav::AddAreaRisk (victim->v.origin.x, victim->v.origin.y, victim->v.origin.z, 1.0f);
    g_sima_improver.observeDeath (
      { victim->v.origin.x, victim->v.origin.y, victim->v.origin.z },
      has_k ? rbcc::sima::Vec3 { killer->v.origin.x, killer->v.origin.y, killer->v.origin.z } : rbcc::sima::Vec3 {},
      has_k);
  }
  if (killer && !game.IsNullEntity (killer) && killer != victim && bots[killer]) {
    g_sima_improver.observeKill ({ killer->v.origin.x, killer->v.origin.y, killer->v.origin.z });
    PureNav::AddAreaRisk (killer->v.origin.x, killer->v.origin.y, killer->v.origin.z, -0.35f);
  }
  if (vs >= 0 && victim && bots[victim]) {
    const auto obs = BuildObservation (*bots[victim]);
    g_brain.observeKillOrDeath (vs, EntityToken (killer), false, &obs);
  }
  if (ks >= 0 && ks != vs && killer && bots[killer]) {
    const bool friendly = victim && game.GetPlayerTeam (killer) == game.GetPlayerTeam (victim);
    if (!friendly) {
      g_last_kill_time[static_cast<size_t> (ks)] = game.Time ();
      Bot *kbot = bots[killer];
      bool other_vis = false;
      if (kbot) {
        for (int ci = 0; ci < std::min (game.MaxClients (), kGameMaxPlayers); ++ci) {
          edict_t *cand = game.PlayerOfIndex (ci);
          if (!IsAliveClient (cand) || cand == killer || cand == victim) continue;
          if (!game.Is (GameFlags::FreeForAll) && game.GetPlayerTeam (cand) == kbot->team_) continue;
          ystl::Vector vp {};
          if (HumanCopycat::VisualPoint (killer, cand, vp)) { other_vis = true; break; }
        }
#if !defined(YSTL_TESTS)
        if (ks >= 0 && ks < kGameMaxPlayers) {
          const int cur_clip = kbot->GetAmmoInClip ();
          g_pro_switch[static_cast<size_t> (ks)].onKillConfirmed (
            game.Time (), static_cast<unsigned> (kbot->current_weapon_),
            static_cast<uint32_t> (kbot->pev->weapons), cur_clip, other_vis,
            static_cast<uint32_t> (ks + 1) * 2654435761u);
        }
#endif
      }
      const auto obs = BuildObservation (*kbot);
      g_brain.observeKillOrDeath (ks, EntityToken (victim), true, &obs);
    }
  }
}

void HumanAutonomous::ObserveRoundEnd (Team winner) {
  if (!Enabled () || (winner != Team::CT && winner != Team::Terrorist)) return;
  std::array<uint8_t, rbcc::aibo5::kMaxBots> teams {};
  std::array<bool, rbcc::aibo5::kMaxBots> active {};
  for (const auto &b : bots) {
    const int s = b.Index ();
    if (s >= 0 && static_cast<size_t> (s) < rbcc::aibo5::kMaxBots) {
      teams[static_cast<size_t> (s)] = (b.team_ == Team::CT) ? 1u : 0u;
      active[static_cast<size_t> (s)] = true;
    }
  }
  g_brain.observeRoundEnd (winner == Team::CT ? 1u : 0u, teams, active);
  PureNav::DecayAllRisk (0.85f);
}

void HumanAutonomous::Status () {
  const auto t = g_brain.telemetry ();
  game.Print ("[AiBo 6.0.0 FINAL Pure AutonomousBrain] enabled=%d unshackled=%d expressive=%d goals=%u strategies=%u world_steps=%u rollouts=%u pred_err=%.3f",
    Enabled () ? 1 : 0, Unshackled () ? 1 : 0, ExpressiveEnabled () ? 1 : 0, t.goalsGenerated, static_cast<unsigned> (t.synthesizedStrategies),
    t.worldModelSteps, t.worldRollouts, static_cast<double> (t.worldPredError));
  game.Print ("[AiBo 6.0.0 FINAL Skills & Meta-RL] discovered=%u promoted=%u mutations=%u rl_updates=%u meta_updates=%u lr=%.4f temp=%.2f",
    static_cast<unsigned> (t.discoveredSkills), static_cast<unsigned> (t.promotedSkills), t.skillMutations,
    t.rlUpdates, t.metaUpdates, static_cast<double> (t.metaLearningRate), static_cast<double> (t.metaExplorationTemp));
  game.Print ("[AiBo 6.0.0 FINAL Memory, Spatial & Co-Evo] episodes=%u opponents=%u maps=%u nodes=%u sightlines=%u t_ema=%.2f ct_ema=%.2f evals=%u regret=%.3f last_cause=%s",
    static_cast<unsigned> (t.episodicMemories), static_cast<unsigned> (t.trackedOpponents), static_cast<unsigned> (t.knownMaps),
    static_cast<unsigned> (t.learnedMapNodes), static_cast<unsigned> (t.learnedSightlines),
    static_cast<double> (t.tWinRateEma), static_cast<double> (t.ctWinRateEma),
    t.selfEvaluations, static_cast<double> (t.avgRegret),
    rbcc::aibo5::failureCauseName (t.lastFailureCause));
  game.Print ("[AiBo 6.0.0 FINAL Lifelong Mastery] overall=%.1f%% aim=%.1f%% recoil=%.1f%% react=%.1f%% move=%.1f%% tactic=%.1f%% xp=%.0f rounds=%u",
    static_cast<double> (t.overallMastery * 100.0f), static_cast<double> (t.aimMastery * 100.0f),
    static_cast<double> (t.recoilMastery * 100.0f), static_cast<double> (t.reactionMastery * 100.0f),
    static_cast<double> (t.movementMastery * 100.0f), static_cast<double> (t.tacticalMastery * 100.0f),
    static_cast<double> (t.combatXp), t.roundsMastered);
  game.Print ("[AiBo 6.0.0 FINAL Identity, Chat, Weapon & Affordances] self_names=%u auto_chats=%u human_learned=%u aff_updates=%u sprays=%u weapon_rl=%u",
    t.selfChosenNames, t.autonomousChats, t.humanChatsLearned, t.affordanceUpdates, t.autonomousSprays, t.weaponUpdates);
  const auto pm = g_pro_move.aggregateStats ();
  game.Print ("[AiBo 6.0.0 FINAL Pro Movement] unique_techs=%u air_sync=%.1f%% counter_strafes=%u peeks=%u edge_bugs=%u jump_bugs=%u silent_ticks=%u",
    pm.uniqueTechniquesUsed (), static_cast<double> (pm.avgAirStrafeSync () * 100.0f),
    pm.counterStrafeStops, pm.peekSequences, pm.edgeBugTriggers, pm.jumpBugTriggers, pm.silentWalkTicks);
  game.Print ("[AiBo 6.0.0 FINAL PureNav3D+SIMA2+DoorVision+BHOP] nav_areas=%u legacy_graph=DISABLED",
    static_cast<unsigned> (PureNav::AreaCount ()));
}

// ============================================================================
// SECTION B: HumanCopycat — Unified Runtime Entry Points (Zero Legacy Overlap)
// ============================================================================
bool HumanCopycat::Enabled () {
  return cv_human_copycat.ptr && cv_human_copycat.As<bool> ();
}

float HumanCopycat::OpponentAggression (Team) {
  return 0.0f;
}

bool HumanCopycat::SmokeCover (const ystl::Vector &point) {
  for (const auto &c : g_clouds)
    if (c.detonated && c.expires > game.Time () && point.distance_sq (c.origin + ystl::Vector (0.0f, 0.0f, 24.0f)) < 150.0f * 150.0f)
      return true;
  for (const auto &g : game_state.GetActiveGrenades ())
    if (g.kind == GrenadeKind::Smoke && !g.origin.empty () && point.distance_sq (g.origin + ystl::Vector (0.0f, 0.0f, 24.0f)) < 150.0f * 150.0f)
      return true;
  return false;
}

bool HumanCopycat::VisualPoint (edict_t *observer, edict_t *target, ystl::Vector &point, bool headFirst) {
  point.clear ();
  if (!IsAliveClient (observer) || !IsAliveClient (target) || observer == target) return false;
  const int slot = EntitySlot (observer);
  if (slot >= 0 && HumanMovement::IsBlinded (slot)) return false;
  if (auto bot = bots[observer]; bot && !bot->blind_timer_.elapsed ()) return false;
  if ((target->v.effects & EF_NODRAW) || target->v.renderfx == kRenderFxExplode ||
      (target->v.rendermode != kRenderNormal && target->v.renderamt < 30.0f)) return false;
  const auto eyes = observer->v.origin + observer->v.view_ofs;
  const float fov = observer->v.fov > 1.0f ? observer->v.fov : 90.0f;
  const bool duck = (target->v.flags & FL_DUCKING) != 0;
  float offsets[] = { duck ? 4.0f : 10.0f, duck ? 12.0f : 25.0f, duck ? -12.0f : -24.0f };
  if (headFirst) std::swap (offsets[0], offsets[1]);
  for (auto z : offsets) {
    const auto candidate = target->v.origin + ystl::Vector (0.0f, 0.0f, z);
    const auto a = (candidate - eyes).angles ();
    if (std::fabs (rbcc::angleDelta (a.y, observer->v.v_angle.y)) > fov * 0.5f ||
        std::fabs (rbcc::angleDelta (-a.x, observer->v.v_angle.x)) > fov * 0.42f) continue;
    if (SmokeBlocks (eyes, candidate) || !ClearLine (observer, candidate, target)) continue;
    point = candidate;
    return true;
  }
  return false;
}

bool HumanCopycat::HasWitness (Team team, edict_t *target) {
  for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) {
    auto e = game.PlayerOfIndex (i);
    ystl::Vector point {};
    if (IsAliveClient (e) && game.GetPlayerTeam (e) == team && VisualPoint (e, target, point)) return true;
  }
  return false;
}

void HumanCopycat::LevelStart () {
  HumanChat::Reset ();
  LevelStop ();
  g_next_projectiles = 0.0f;
  g_current_map_name = game.GetMapName ();
  if (g_current_map_name.empty () || g_current_map_name.size () > 63u ||
      g_current_map_name.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos) return;
  g_bsp_hash = rbcc::hashBytes (g_current_map_name.data (), g_current_map_name.size ());
  const std::string file = "maps/" + g_current_map_name + ".bsp";
  int length = 0;
  auto bytes = engfuncs.pfnLoadFileForMe (const_cast<char *> (file.c_str ()), &length);
  if (bytes) {
    if (length > 0) g_bsp_hash = rbcc::hashBytes (bytes, static_cast<size_t> (length), g_bsp_hash);
    engfuncs.pfnFreeFile (bytes);
  }
  g_level_ready = true;
  g_lobby_seed = static_cast<uint32_t> (ystl::rg (1, 0x7fffffff)) ^ g_bsp_hash;
  g_next_join = 0.0f;
  g_next_leave = 0.0f;
  g_lobby_arrivals = 0u;
  g_lobby_departures = 0u;
  LoadUnifiedEnvironment ();
  g_round_number = 0u;
  g_route_seed = 1u;
  for (auto &a : g_assignments) a = SplitAssignment {};
  for (auto &t : g_split_teams) t = TeamSplitState {};
  std::memset (g_native_visits, 0, sizeof g_native_visits);
  std::fill (std::begin (g_last_native_node), std::end (g_last_native_node), -1);
  NewRound ();
  if (!g_commands_registered) {
    game.RegisterEngineCommand ("aibo_human_status", &HumanCopycat::Status);
    game.RegisterEngineCommand ("aibo_human_save", &HumanCopycat::Save);
    game.RegisterEngineCommand ("aibo_human_reload", &HumanCopycat::Reload);
    game.RegisterEngineCommand ("aibo_learning_status", &HumanCopycat::LearningStatus);
    game.RegisterEngineCommand ("aibo_chat_status", &HumanChat::Status);
    game.RegisterEngineCommand ("aibo_human_aim_status", &HumanAimCoach::Status);
    game.RegisterEngineCommand ("aibo_autonomous_status", &HumanAutonomous::Status);
    g_commands_registered = true;
  }
  if (cv_debug.As<int> () > 0) {
    game.Print ("[AiBo 6.0.0 FINAL Unified AutonomousBrain] Single unified brain active (all overlapping subsystems merged). single_dll=%d", cv_single_dll_mode.As<int> ());
  }
}

void HumanCopycat::LevelStop () {
  Save ();
  HumanAutonomous::Stop ();
  HumanAimCoach::Stop ();
  g_level_ready = false;
  ResetRuntimeActors ();
}

void HumanCopycat::Save () {
  if (!g_level_ready) return;
  if (HumanAimCoach::Dirty ()) HumanAimCoach::Save ();
  if (HumanAutonomous::Dirty ()) HumanAutonomous::Save ();
}

void HumanCopycat::Reload () {
  if (!g_level_ready) return;
  Save ();
  if (!HumanAimCoach::Dirty () && !HumanAutonomous::Dirty ()) LoadUnifiedEnvironment ();
}

void HumanCopycat::Frame () {
  if (!g_level_ready) return;
  if (game.Time () >= g_next_projectiles) {
    ScanSmokeProjectiles ();
    g_next_projectiles = game.Time () + 0.1f;
  }
  if (game.Time () >= g_next_environment) {
    g_next_environment = game.Time () + 1.0f;
    if (ComputeEnvironmentFingerprint () != g_environment) {
      Save ();
      if (!HumanAimCoach::Dirty () && !HumanAutonomous::Dirty ()) LoadUnifiedEnvironment ();
    }
  }
  if (game.Time () >= g_next_save) {
    Save ();
    g_next_save = game.Time () + cv_human_autosave.As<float> ();
  }
}

void HumanCopycat::Record (const edict_t *player, const usercmd_t *cmd) {
  const int n = EntitySlot (player);
  if (n < 0 || !cmd) return;
  auto e = const_cast<edict_t *> (player);
  if ((e->v.flags & FL_FAKECLIENT) || bots[e]) return;
  const int user_id = engfuncs.pfnGetPlayerUserId (e);
  auto &ma = g_motor_actors[static_cast<size_t> (n)];
  if (ma.serial != e->serialnumber || ma.user_id != user_id) {
    const float blind_until = ma.blind_until;
    ma = MotorActor {};
    ma.blind_until = blind_until;
    ma.serial = e->serialnumber;
    ma.user_id = user_id;
  }
  if (!g_level_ready || !Enabled () || !IsAliveClient (e) ||
      game_state.IsRoundOver () || e->v.maxspeed < 10.0f || e->v.movetype == MOVETYPE_NOCLIP) return;
  auto frame = SnapshotEntity (e, true, HumanAimCoach::Enabled () ? 8192.0f : 2048.0f);
  frame.angles = ToCoreVec (cmd->viewangles);
  frame.forward = cmd->forwardmove;
  frame.side = cmd->sidemove;
  frame.up = cmd->upmove;
  frame.buttons = cmd->buttons;
  frame.impulse = cmd->impulse;
  frame.msec = cmd->msec;
  g_death_seen[static_cast<size_t> (n)] = false;
  if (frame.context.visible) {
    const auto a = (ToEngineVec (frame.context.enemy) - (e->v.origin + e->v.view_ofs)).angles ();
    frame.context.enemyYaw = rbcc::angleDelta (a.y, cmd->viewangles.y);
    frame.context.enemyPitch = rbcc::angleDelta (-a.x, cmd->viewangles.x);
  }
  HumanAimCoach::RecordHuman (e, frame);
}

void HumanCopycat::Blind (edict_t *e, float seconds) {
  HumanMovement::Blind (e, seconds);
}

void HumanCopycat::ResetBot (Bot &bot) {
  const int n = bot.Index ();
  if (n < 0 || n >= kGameMaxPlayers) return;
  g_motor_actors[static_cast<size_t> (n)] = MotorActor {};
  g_death_seen[static_cast<size_t> (n)] = false;
  HumanMovement::ResetBot (bot);
  HumanAimCoach::ResetBot (bot);
  HumanAutonomous::ResetBot (bot);
  bot.pending_generated_chat_.clear ();
  bot.next_generated_chat_ = 0.0f;
}

void HumanCopycat::BeforeThink (Bot &bot) {
  if (!Enabled ()) return;
  HumanAutonomous::BeforeThink (bot);
  const int index = bot.Index ();
  if (index >= 0 && index < kGameMaxPlayers && graph.Exists (bot.current_node_index_) &&
      g_last_native_node[index] != bot.current_node_index_ && (bot.team_ == Team::CT || bot.team_ == Team::Terrorist)) {
    auto &used = g_native_visits[static_cast<size_t> (bot.team_)][static_cast<size_t> (bot.current_node_index_)];
    if (used < 1000u) ++used;
    g_last_native_node[index] = bot.current_node_index_;
  }
  const bool auto_save = HumanAutonomous::ShouldSaveWeapon (bot);
  if (game.MapIs (MapFlags::Demolition) && !game_state.IsRoundOver () && IsAliveClient (bot.Ent ()) && !auto_save) {
    if (bot.team_ == Team::Terrorist && bot.has_c4_ && !game_state.IsBombPlanted ()) {
      const auto tid = bot.GetTaskId ();
      if (tid == TaskId::Camp || tid == TaskId::Hide || tid == TaskId::Pause) {
        bot.ClearTask (tid);
      }
      if (bot.in_bomb_zone_ && !bot.has_progress_bar_ && bot.GetTaskId () != TaskId::PlantBomb && game.IsNullEntity (bot.enemy_)) {
        bot.StartTask (TaskId::PlantBomb, TaskPri::kPlantBomb, kInvalidNodeIndex, 0.0f, true);
      }
    } else if (bot.team_ == Team::CT && game_state.IsBombPlanted () && !game_state.GetBombOrigin ().empty ()) {
      bot.bomb_known_ = true;
      bots.SetBombKnown (Team::CT);
      const auto tid = bot.GetTaskId ();
      const bool keep_retake_task = (tid == TaskId::Normal || tid == TaskId::DefuseBomb ||
        tid == TaskId::EscapeFromBomb || tid == TaskId::ThrowFlashbang ||
        tid == TaskId::ThrowSmoke || tid == TaskId::ThrowExplosive);
      if (!keep_retake_task && !bot.has_progress_bar_) {
        bot.ClearTask (tid);
      }
    }
  } else if (auto_save) {
    const auto tid = bot.GetTaskId ();
    if (tid == TaskId::DefuseBomb || tid == TaskId::PlantBomb || tid == TaskId::Camp) bot.ClearTask (tid);
  }
  if (HumanAutonomous::ShouldPreemptLegacyTask (bot) && !HumanAutonomous::IsHiding (bot) && game.IsNullEntity (bot.enemy_)) {
    const auto tid = bot.GetTaskId ();
    if (tid == TaskId::Camp || tid == TaskId::Pause || tid == TaskId::Hide) bot.ClearTask (tid);
  }
  if (bot.GetTaskId () == TaskId::Normal) {
    const bool bomb_priority = game.MapIs (MapFlags::Demolition) && !game_state.IsRoundOver () && !auto_save &&
      ((bot.team_ == Team::Terrorist && bot.has_c4_ && !game_state.IsBombPlanted ()) ||
       (bot.team_ == Team::CT && game_state.IsBombPlanted ()));
    int goal = kInvalidNodeIndex;
    if (bomb_priority) {
      if (bot.team_ == Team::CT && game_state.IsBombPlanted ()) {
        goal = HumanAutonomous::RetakeGoalNode (bot);
      }
      if (!graph.Exists (goal)) goal = StrategicGoal (bot);
    } else {
      goal = HumanAutonomous::AutonomousGoalNode (bot);
      if (!graph.Exists (goal)) goal = StrategicGoal (bot);
    }
    if (graph.Exists (goal) && goal != bot.Task ()->data && (bomb_priority || game.IsNullEntity (bot.enemy_))) {
      bot.ClearSearchNodes ();
      bot.Task ()->data = goal;
      bot.chosen_goal_index_ = goal;
      bot.prev_goal_index_ = goal;
      if (bomb_priority) bot.bomb_search_overridden_ = true;
      bot.path_enqueue_timer_.invalidate ();
    }
  }
  ystl::Vector point {};
  if (!game.IsNullEntity (bot.enemy_) && !VisualPoint (bot.Ent (), bot.enemy_, point)) {
    bot.enemy_ = nullptr;
    bot.enemy_origin_.clear ();
    bot.enemy_parts_ = Visibility::None;
    bot.states_ &= ~Sense::SeeingEnemy;
    bot.aim_flags_ &= ~AimFlags::Enemy;
    bot.wants_to_fire_ = false;
  }
  if (game.IsNullEntity (bot.enemy_) && HumanAutonomous::Unshackled () && bot.is_alive_ &&
      !game_state.IsRoundOver () && bot.buying_finished_ && !bot.IsKnifeMode () &&
      bot.GetTaskId () == TaskId::Normal && !bot.is_using_grenade_ && !bot.reload_data_.is_reloading &&
      !bot.HasBombTask () && !bot.has_progress_bar_ && !bot.IsOnLadder () && !bot.IsInWater () &&
      !(bot.has_c4_ && bot.in_bomb_zone_) && !has_flag (bot.states_, Sense::SeeingEnemy) &&
      bot.blind_timer_.elapsed ()) {
    const int slot = bot.Index ();
    const float now = game.Time ();
    if (slot >= 0 && slot < kGameMaxPlayers &&
        now - game_state.GetRoundStartTime () >= 6.5f &&
        now >= g_next_auto_utility[static_cast<size_t> (slot)]) {
      const size_t u = static_cast<size_t> (slot);
      const bool has_flash = has_flag (bot.pev->weapons, ystl::bit (Weapon::Flashbang)) && !bot.IsWeaponRestricted (Weapon::Flashbang);
      const bool has_he = has_flag (bot.pev->weapons, ystl::bit (Weapon::Explosive)) && !bot.IsWeaponRestricted (Weapon::Explosive);
      bool ally_throwing = false;
      if (has_flash || has_he) {
        for (const auto &mate : bots) {
          if (&mate != &bot && mate.is_alive_ && mate.team_ == bot.team_ && mate.is_using_grenade_ &&
              mate.pev->origin.distance_sq (bot.pev->origin) < 360.0f * 360.0f) {
            ally_throwing = true;
            break;
          }
        }
      }
      if ((has_flash || has_he) && !ally_throwing) {
        const ystl::Vector eyes = bot.GetEyesPos ();
        ystl::Vector raw_target {};
        bool have_target = false;
        Weapon first_w = Weapon::Flashbang;
        Weapon second_w = Weapon::Explosive;

        const bool recent_contact = ((bot.states_ & (Sense::HearingEnemy | Sense::SuspectEnemy)) != 0) ||
          (bot.see_enemy_timer_.started () && bot.see_enemy_timer_.elapsed_time () >= 0.55f && bot.see_enemy_timer_.elapsed_time () <= 9.5f);
        if (recent_contact && !bot.last_enemy_origin_.empty ()) {
          const float dist = bot.pev->origin.distance (bot.last_enemy_origin_);
          if (dist >= 260.0f && dist <= 1300.0f && std::fabs (bot.last_enemy_origin_.z - bot.pev->origin.z) <= 380.0f) {
            TraceResult tr_occ {};
            engfuncs.pfnTraceLine (eyes, bot.last_enemy_origin_ + ystl::Vector (0.0f, 0.0f, 20.0f), 1, bot.Ent (), &tr_occ);
            if (!tr_occ.fStartSolid && tr_occ.flFraction < 0.92f) {
              raw_target = bot.last_enemy_origin_;
              have_target = true;
              first_w = has_he ? Weapon::Explosive : Weapon::Flashbang;
              second_w = has_he ? Weapon::Flashbang : Weapon::Explosive;
            }
          }
        } else if (g_has_decision[u]) {
          const auto &dec = g_decisions[u];
          const bool want_util = dec.motor.requestUtility || dec.goal.intent[4] > 0.54f ||
            (dec.goal.intent[0] > 0.62f && !HumanAutonomous::IsHoldingTacticalSpot (bot));
          if (want_util) {
            if (graph.Exists (bot.current_node_index_) && bot.path_walk_.HasNext () && bot.path_walk_.HasNextX2 ()) {
              const ystl::Vector n1 = bot.path_origin_;
              const ystl::Vector n2 = graph[bot.path_walk_.Next ()].origin;
              const ystl::Vector n3 = graph[bot.path_walk_.NextX2 ()].origin;
              const float d1 = eyes.distance (n1);
              if (d1 >= 110.0f && d1 <= 420.0f) {
                TraceResult tr1 {};
                engfuncs.pfnTraceLine (eyes, n1 + ystl::Vector (0.0f, 0.0f, 18.0f), 1, bot.Ent (), &tr1);
                if (!tr1.fStartSolid && tr1.flFraction >= 0.90f) {
                  const ystl::Vector dir1 = (n2 - n1).normalize2d ();
                  const ystl::Vector dir2 = (n3 - n2).normalize2d ();
                  if (dir1.length_sq2d () > 0.1f && dir2.length_sq2d () > 0.1f && (dir1 | dir2) < 0.927f) {
                    const ystl::Vector cand = (eyes.distance (n2) >= 280.0f && eyes.distance (n2) <= 980.0f) ? n2 : n3;
                    const float cd = eyes.distance (cand);
                    if (cd >= 280.0f && cd <= 980.0f) {
                      TraceResult tr_c {};
                      engfuncs.pfnTraceLine (eyes, cand + ystl::Vector (0.0f, 0.0f, 18.0f), 1, bot.Ent (), &tr_c);
                      if (!tr_c.fStartSolid && tr_c.flFraction < 0.90f) {
                        raw_target = cand;
                        have_target = true;
                        first_w = has_flash ? Weapon::Flashbang : Weapon::Explosive;
                        second_w = has_flash ? Weapon::Explosive : Weapon::Flashbang;
                      }
                    }
                  }
                }
              }
            }
            if (!have_target && graph.Exists (bot.current_node_index_)) {
              rbcc::Vec learned_pt {};
              float sight_conf = 0.0f;
              const uint8_t team_u8 = (bot.team_ == Team::CT) ? 1u : 0u;
              if (g_brain.queryLearnedThreatPoint (bot.current_node_index_, ToCoreVec (bot.pev->origin), team_u8, learned_pt, sight_conf) && sight_conf >= 0.22f) {
                const ystl::Vector lp = ToEngineVec (learned_pt);
                const float ld = bot.pev->origin.distance (lp);
                if (ld >= 320.0f && ld <= 1050.0f) {
                  const ystl::Vector to_lp = (lp - eyes).normalize ();
                  if ((to_lp | bot.pev->v_angle.forward ()) >= 0.50f) {
                    TraceResult tr_l {};
                    engfuncs.pfnTraceLine (eyes, lp, 1, bot.Ent (), &tr_l);
                    if (!tr_l.fStartSolid && tr_l.flFraction < 0.92f) {
                      raw_target = lp;
                      have_target = true;
                      first_w = has_flash ? Weapon::Flashbang : ((has_he && sight_conf >= 0.30f) ? Weapon::Explosive : Weapon::Flashbang);
                      second_w = (first_w == Weapon::Flashbang) ? Weapon::Explosive : Weapon::Flashbang;
                    }
                  }
                }
              }
            }
          }
        }

        if (have_target) {
          const Weapon tries[2] = { first_w, second_w };
          for (int k = 0; k < 2; ++k) {
            const Weapon chosen = tries[k];
            if (chosen == Weapon::Flashbang && !has_flash) continue;
            if (chosen == Weapon::Explosive && !has_he) continue;
            ystl::Vector target = raw_target;
            if (chosen == Weapon::Flashbang) target.z += 44.0f;
            const ystl::Vector fwd_t = (target - eyes).normalize ();
            TraceResult tr_clr {};
            engfuncs.pfnTraceLine (eyes, eyes + fwd_t * 120.0f, 1, bot.Ent (), &tr_clr);
            if (tr_clr.fStartSolid || tr_clr.flFraction < 0.75f) continue;
            if (!bot.IsGrenadeTargetSafe (chosen, target)) continue;
            if (bot.CalcThrow (eyes, target).length_sq () <= 100.0f &&
                bot.CalcToss (bot.pev->origin, target).length_sq () <= 100.0f) continue;
            bot.throw_ = target;
            bot.states_ |= (chosen == Weapon::Flashbang ? Sense::ThrowFlashbang : Sense::ThrowExplosive);
            bot.StartTask (chosen == Weapon::Flashbang ? TaskId::ThrowFlashbang : TaskId::ThrowExplosive,
                           TaskPri::kThrow, kInvalidNodeIndex, now + 3.6f, false);
            g_next_auto_utility[u] = now + 12.0f + static_cast<float> (u % 4u) * 1.25f;
            break;
          }
        }
      }
    }
  }
}

void HumanCopycat::NewRound () {
  if (!Enabled ()) return;
  g_death_seen.fill (false);
  g_round_finished = false;
  ++g_round_number;
  g_route_seed = static_cast<uint32_t> (ystl::rg (1, 0x7fffffff)) ^ (g_round_number * 2654435761u);
  for (auto &a : g_assignments) { a.previous = a.role; a.role = a.goal = a.middle = -1; a.middle_done = false; a.goal_reached = false; }
  for (auto &p : g_split_teams) p = TeamSplitState {};
  for (auto &team : g_native_visits) for (auto &n : team) n = static_cast<uint16_t> (n * 3u / 4u);
  std::fill (std::begin (g_last_native_node), std::end (g_last_native_node), -1);
  HumanChat::NewRound ();
  HumanAutonomous::NewRound (g_round_number);
  HumanMovement::NewRound ();
}

bool HumanCopycat::SpreadActive () {
  return Enabled () && cv_human_spread.ptr && cv_human_spread.As<bool> () && game.MapIs (MapFlags::Demolition) &&
    !game_state.IsBombPlanted () && !game_state.IsRoundOver () &&
    game.Time () - game_state.GetRoundStartTime () < cv_human_spread_seconds.As<float> ();
}

int HumanCopycat::StrategicGoal (Bot &bot) {
  if (bot.is_vip_ || bot.has_hostage_ || cv_debug_goal.As<int> () >= 0 ||
      !IsAliveClient (bot.Ent ()) || bot.HasBombTask () || game_state.IsRoundOver ()) return kInvalidNodeIndex;
  if (game.MapIs (MapFlags::Demolition)) {
    if (bot.team_ == Team::CT) {
      if (game_state.IsBombPlanted () && !game_state.GetBombOrigin ().empty ()) {
        const ystl::Vector target_origin = game_state.GetBombOrigin ();
        if (bot.IsBombDefusing (target_origin) && bot.pev->origin.distance_sq (target_origin) <= ystl::sqrf (950.0f)) {
          const int guard_node = bot.FindDefendNode (target_origin);
          if (graph.Exists (guard_node)) return guard_node;
        }
        const int near_goal = graph.GetNearest (target_origin, 420.0f, NodeFlag::Goal);
        if (graph.Exists (near_goal)) return near_goal;
        const int near_node = graph.GetNearest (target_origin, 512.0f);
        if (graph.Exists (near_node)) return near_node;
      }
    }
    if (bot.team_ == Team::Terrorist && !game_state.IsBombPlanted ()) {
      if (bot.has_c4_) {
        if (bot.in_bomb_zone_) {
          const int zone_goal = graph.GetNearest (bot.pev->origin, 1024.0f, NodeFlag::Goal);
          if (graph.Exists (zone_goal)) return zone_goal;
        }
        EnsureBombSiteSplit (Team::Terrorist);
        const int n = bot.Index ();
        if (n >= 0 && n < kGameMaxPlayers && graph.Exists (g_assignments[static_cast<size_t> (n)].goal)) {
          const size_t cu = static_cast<size_t> (n);
          int cur_goal = g_assignments[cu].goal;
          const float now_c4 = game.Time ();
          const float dist_g = bot.pev->origin.distance (graph[cur_goal].origin);
          if (g_c4_last_goal[cu] != cur_goal || g_c4_progress_at[cu] <= 0.0f || now_c4 < g_c4_progress_at[cu]) {
            g_c4_last_goal[cu] = cur_goal;
            g_c4_best_dist[cu] = dist_g;
            g_c4_progress_at[cu] = now_c4;
          } else if (dist_g < g_c4_best_dist[cu] - 48.0f) {
            g_c4_best_dist[cu] = dist_g;
            g_c4_progress_at[cu] = now_c4;
          } else if (now_c4 - g_c4_progress_at[cu] > 4.5f && dist_g > 180.0f) {
            // v9.2 Anti-loop: switch to an alternate Bombsite Goal node if stalled/looping!
            int alt_goal = kInvalidNodeIndex;
            float best_alt_d2 = 0.0f;
            for (int gi = 0; gi < graph.Length (); ++gi) {
              if (!has_flag (graph[gi].flags, NodeFlag::Goal)) continue;
              const float sep2 = graph[gi].origin.distance_sq (graph[cur_goal].origin);
              if (sep2 > 450.0f * 450.0f && sep2 > best_alt_d2) {
                best_alt_d2 = sep2;
                alt_goal = gi;
              }
            }
            if (graph.Exists (alt_goal)) {
              g_assignments[cu].goal = alt_goal;
              g_c4_last_goal[cu] = alt_goal;
              g_c4_best_dist[cu] = bot.pev->origin.distance (graph[alt_goal].origin);
              g_c4_progress_at[cu] = now_c4;
              return alt_goal;
            }
            g_c4_progress_at[cu] = now_c4;
          }
          return cur_goal;
        }
        const int fallback_goal = graph.GetNearestNoBuckets (bot.pev->origin, kInfiniteDistance, NodeFlag::Goal);
        if (graph.Exists (fallback_goal)) {
          if (n >= 0 && n < kGameMaxPlayers) {
            g_assignments[static_cast<size_t> (n)].role = 0;
            g_assignments[static_cast<size_t> (n)].goal = fallback_goal;
          }
          return fallback_goal;
        }
      } else {
        Bot *carrier = nullptr;
        for (auto &mate : bots) {
          if (&mate != &bot && mate.is_alive_ && mate.team_ == Team::Terrorist && mate.has_c4_) {
            carrier = &mate;
            break;
          }
        }
        if (carrier != nullptr) {
          if (carrier->in_bomb_zone_ || carrier->GetTaskId () == TaskId::PlantBomb || carrier->has_progress_bar_) {
            if (bot.pev->origin.distance_sq (carrier->pev->origin) <= 1800.0f * 1800.0f) {
              const int guard_node = bot.FindDefendNode (carrier->pev->origin);
              if (graph.Exists (guard_node)) return guard_node;
              const int near_carrier = graph.GetNearest (carrier->pev->origin, 512.0f);
              if (graph.Exists (near_carrier)) return near_carrier;
            }
          }
          unsigned closer = 0;
          const float own_d = bot.pev->origin.distance_sq (carrier->pev->origin);
          for (const auto &mate : bots) {
            if (&mate != &bot && &mate != carrier && mate.is_alive_ && mate.team_ == Team::Terrorist) {
              const float md = mate.pev->origin.distance_sq (carrier->pev->origin);
              if (md + 1.0f < own_d || (std::fabs (md - own_d) <= 1.0f && mate.Index () < bot.Index ())) ++closer;
            }
          }
          if (closer < 2u && own_d > 620.0f * 620.0f) {
            EnsureBombSiteSplit (Team::Terrorist);
            const int c_idx = carrier->Index ();
            if (c_idx >= 0 && c_idx < kGameMaxPlayers && graph.Exists (g_assignments[static_cast<size_t> (c_idx)].goal)) {
              return g_assignments[static_cast<size_t> (c_idx)].goal;
            }
            if (graph.Exists (carrier->Task ()->data)) return carrier->Task ()->data;
            const int near_carrier = graph.GetNearest (carrier->pev->origin, 512.0f);
            if (graph.Exists (near_carrier)) return near_carrier;
          }
        }
      }
    }
  }
  if (!SpreadActive ()) return kInvalidNodeIndex;
  EnsureBombSiteSplit (game.GetPlayerTeam (bot.Ent ()));
  const int n = bot.Index ();
  if (n < 0 || n >= kGameMaxPlayers) return kInvalidNodeIndex;
  auto &a = g_assignments[static_cast<size_t> (n)];
  if (a.role < 0 || !graph.Exists (a.goal) || a.goal_reached) return kInvalidNodeIndex;
  if (!bot.has_c4_ && a.role == 2 && graph.Exists (a.middle) && !a.middle_done) {
    if (bot.pev->origin.distance_sq (graph[a.middle].origin) > 110.0f * 110.0f &&
        game.Time () - game_state.GetRoundStartTime () < 35.0f) return a.middle;
    a.middle_done = true;
  }
  if (bot.pev->origin.distance_sq (graph[a.goal].origin) <= 155.0f * 155.0f) {
    a.goal_reached = true;
    PushRecentGoal (n, a.goal, game.Time ());
    return kInvalidNodeIndex;
  }
  return a.goal;
}

bool HumanCopycat::MayAssist (const Bot &bot, const ystl::Vector &origin) {
  if (!SpreadActive ()) return true;
  unsigned nearer = 0;
  const float own = bot.pev->origin.distance_sq (origin);
  for (const auto &mate : bots) {
    if (&mate != &bot && IsAliveClient (mate.Ent ()) && game.GetPlayerTeam (mate.Ent ()) == bot.team_ &&
        (mate.pev->origin.distance_sq (origin) + 1.0f < own ||
         (std::fabs (mate.pev->origin.distance_sq (origin) - own) < 1.0f && mate.Index () < bot.Index ()))) {
      ++nearer;
    }
  }
  return nearer < 2u;
}

float HumanCopycat::RouteWeight (Team team, int node) {
  if (!Enabled () || !cv_human_route_variety || node < 0 || node >= 4096 || (team != Team::CT && team != Team::Terrorist)) return 1.0f;
  uint32_t h = g_route_seed ^ static_cast<uint32_t> (node) * 2246822519u ^ static_cast<uint32_t> (team) * 3266489917u;
  h = rbcc::hashBytes (&h, sizeof h);
  return 0.8f + static_cast<float> (h & 65535u) * (0.55f / 65535.0f) +
    std::min (static_cast<float> (g_native_visits[static_cast<size_t> (team)][static_cast<size_t> (node)]) * 0.12f, 1.2f);
}

bool HumanCopycat::NavigatingHuman (const Bot &) { return false; }
bool HumanCopycat::Navigate (Bot &, HumanCommand &, ystl::Vector &) { return false; }

void HumanCopycat::Finalize (Bot &bot, HumanCommand &cmd) {
  if (!Enabled ()) return;
  HumanMovement::Update (bot, cmd);
  ++g_commands;
}

unsigned HumanCopycat::RoundNumber () { return g_round_number; }

void HumanCopycat::Status () {
  const auto m = BuildAimSkillModel ();
  game.Print ("[AiBo 6.0.0 FINAL Unified AutonomousBrain] loadout=AK47/M4A1,AWP,Deagle,USP,Glock18 roster_lock=%d chat=%d generated=%d awp_share=%d%%",
    cv_human_roster_lock.As<int> (), cv_chat.As<int> (), cv_human_generative_chat.As<int> (), cv_human_awp_percent.As<int> ());
  game.Print ("[AiBo 6.0.0 FINAL] round=%u commands=%llu reaction=%.0fms turn=%.0fdeg/s error=%.2fdeg",
    g_round_number, static_cast<unsigned long long> (g_commands),
    static_cast<double> (m.reactionMs), static_cast<double> (m.turnRate), static_cast<double> (m.aimError));
  HumanChat::Status ();
  HumanAimCoach::Status ();
  HumanAutonomous::Status ();
  HumanMovement::Status ();
  if (g_started) {
    const auto &sp = g_brain.selfPolicy ();
    const auto mp = sp.meanPolicy ();
    game.Print ("[AiBo 6.0.0 FINAL Self-Tuning Brain] gen=%u evals=%u sigma=%.3f awp(settle=%.0fms lead=%.0fms deagle<%.0fu maxspd=%.0f) rifle(spray<%.0fu tap>%.0fu hs=%.0f%%) explore=%.2f",
      sp.generations (), sp.totalEvaluations (), static_cast<double> (sp.sigma ()),
      static_cast<double> (mp.awpSettleSec * 1000.0f), static_cast<double> (mp.awpVelocityLead * 1000.0f),
      static_cast<double> (mp.awpDeagleSwitchDist), static_cast<double> (mp.awpMaxFireSpeed),
      static_cast<double> (mp.rifleSprayDist), static_cast<double> (mp.rifleTapDist),
      static_cast<double> (mp.headshotBias * 100.0f), static_cast<double> (mp.explorationCuriosity));
  }
}

void HumanCopycat::LearningDamage (edict_t *victim, edict_t *attacker, int health, int armor) {
  if (g_round_finished || !victim) return;
  if (attacker && !(attacker->v.flags & FL_CLIENT) && attacker->v.owner) attacker = attacker->v.owner;
  HumanAutonomous::ObserveDamage (victim, attacker, health, armor);
}

void HumanCopycat::LearningDeath (edict_t *killer, edict_t *victim) {
  if (g_round_finished) return;
  const int v = EntitySlot (victim);
  if (v < 0 || g_death_seen[static_cast<size_t> (v)]) return;
  g_death_seen[static_cast<size_t> (v)] = true;
  HumanAutonomous::ObserveDeath (killer, victim);
}

void HumanCopycat::LearningRoundEnd (Team winner) {
  if (g_round_finished || (winner != Team::CT && winner != Team::Terrorist)) return;
  g_round_finished = true;
  HumanAutonomous::ObserveRoundEnd (winner);
}

void HumanCopycat::LearningStatus () {
  HumanAutonomous::Status ();
}

// ============================================================================
// SECTION C: HumanAimCoach — Unified Adaptive Aim & Shot Discipline
// ============================================================================
bool HumanAimCoach::Enabled () {
  return g_aim_ready && HumanCopycat::Enabled () && (cv_human_aim_adaptive || cv_human_aim_level.As<float> () >= 0.0f);
}

void HumanAimCoach::Start (const char *map, uint32_t env, const char *path) {
  Stop ();
  g_aim_map_name = map ? map : "unknown";
  g_aim_environment = env;
  const std::string base = path ? path : "";
  g_aim_data_path = base.size () >= 5u ? (base.substr (0, base.size () - 5u) + ".haim") : (base + ".haim");
  g_aim_ready = true;
  g_aim_death_time.fill (-100.0f);
  g_aim_death_serial.fill (-1);
  std::string error;
  std::error_code ec;
  if (cv_human_aim_save && !g_aim_knowledge.load (g_aim_data_path, g_aim_map_name, g_aim_environment, error) &&
      std::filesystem::exists (g_aim_data_path, ec)) {
    game.Print ("[HUMAN AIM] Ignored data: %s", error.c_str ());
  }
}

void HumanAimCoach::Stop () {
  if (g_aim_ready) Save ();
  g_aim_ready = false;
  g_aim_knowledge.clear ();
  for (auto &a : g_aim_observers) a = AimObserver {};
  for (auto &a : g_aim_shooters) a = AimShooter {};
}

bool HumanAimCoach::Dirty () {
  return g_aim_ready && cv_human_aim_save && g_aim_knowledge.dirty ();
}

bool HumanAimCoach::Save () {
  if (!Dirty ()) return true;
  std::error_code ec;
  std::filesystem::create_directories (std::filesystem::path (g_aim_data_path).parent_path (), ec);
  std::string error;
  if (ec || !g_aim_knowledge.save (g_aim_data_path, g_aim_map_name, g_aim_environment, error)) {
    game.Print ("[HUMAN AIM] Save failed: %s", ec ? ec.message ().c_str () : error.c_str ());
    return false;
  }
  return true;
}

void HumanAimCoach::ResetBot (Bot &b) {
  if (!g_aim_ready) return;
  const auto level = GetAimShooter (b).skill;
  g_aim_shooters[static_cast<size_t> (b.Index ())] = AimShooter {};
  GetAimShooter (b).skill = level;
  g_aim_observers[static_cast<size_t> (b.Index ())] = AimObserver {};
}

void HumanAimCoach::RecordHuman (edict_t *human, const rbcc::Frame &frame) {
  if (!Enabled () || !IsRealHuman (human) || EntitySlot (human) < 0 || !rbcc::validFrame (frame)) return;
  auto &a = GetAimObserver (human);
  a.frame = frame;
  a.command = game.Time ();
  if (frame.weapon) a.weapon = frame.weapon;
  if (frame.context.visible && (frame.buttons & rbcc::Attack)) {
    const auto eye = human->v.origin + human->v.view_ofs;
    const ystl::Vector angle (frame.angles.x + frame.punch.x, frame.angles.y + frame.punch.y, 0.0f);
    TraceResult sight {};
    engfuncs.pfnTraceLine (eye, eye + angle.forward () * 8192.0f, 0, human, &sight);
    ystl::Vector point {};
    if (EntitySlot (sight.pHit) >= 0 && game.GetPlayerTeam (sight.pHit) != game.GetPlayerTeam (human) &&
        HumanCopycat::VisualPoint (human, sight.pHit, point)) {
      const auto look = (point - eye).angles ();
      a.frame.context.targetToken = EntityToken (sight.pHit);
      a.frame.context.enemy = ToCoreVec (point);
      a.frame.context.enemyDistance = point.distance (eye);
      a.frame.context.enemyYaw = rbcc::angleDelta (look.y, frame.angles.y);
      a.frame.context.enemyPitch = rbcc::angleDelta (-look.x, frame.angles.x);
    }
  }
  if (a.target != a.frame.context.targetToken) {
    a.target = a.frame.context.targetToken;
    a.acquired = game.Time ();
    a.reaction = false;
  }
}

void HumanAimCoach::WeaponUpdate (edict_t *e, int active, unsigned w, int clip) {
  if (!Enabled () || EntitySlot (e) < 0 || !e || e->free || w >= 31u || w == 0u || clip < 0 || clip > 100 || !(e->v.flags & FL_CLIENT))
    return;
  auto &a = GetAimObserver (e);
  if (active) a.weapon = w;
  const int previous = a.clips[w];
  const bool shot = active && a.known[w] && previous > clip && previous - clip <= 6;
  a.clips[w] = clip;
  a.known[w] = true;
  if (!shot || rbcc::isUtility (w) || w == 6u || w == 29u) return;
  const unsigned count = static_cast<unsigned> (previous - clip);
  const float now = game.Time ();
  if (auto b = bots[e]) {
    auto &s = GetAimShooter (*b);
    s.discipline.confirmed (now, w, count);
    s.variation = NextAimRandom (s);
    s.lastShot = now;
    if (s.wallActive) {
      s.wallShots += count;
      if (s.wallShots >= 4u) s.wallResume = now + 0.8f;
    }
    if (auto p = g_aim_knowledge.edit (s.profile)) {
      for (unsigned i = 0; i < count; ++i)
        p->shot (s.lastError, (e->v.flags & FL_ONGROUND) && e->v.velocity.length2d () < 45.0f);
    }
    a.shot = now;
    a.credited = false;
    a.shotTarget = s.contact.token;
    a.shotDistance = s.contact.token ? b->pev->origin.distance (s.contact.point) : 500.0f;
    a.shotRifleSpray = (w == 28u || w == 22u) && s.discipline.fired () >= 3u;
    if (g_started) {
      g_brain.observeCombatShot (b->Index (), false, false, a.shotDistance, a.shotRifleSpray);
    }
  } else if (IsRealHuman (e) && now - a.command < 0.25f && a.frame.context.visible && a.frame.context.targetToken) {
    if (auto p = g_aim_knowledge.edit (a.profile)) {
      const float error = std::hypot (a.frame.context.enemyYaw - a.frame.punch.y, a.frame.context.enemyPitch - a.frame.punch.x);
      for (unsigned i = 0; i < count; ++i)
        p->shot (error, (a.frame.state & rbcc::Ground) && a.frame.velocity.length () < 45.0f);
      if (!a.reaction) {
        p->reaction ((now - a.acquired) * 1000.0f);
        a.reaction = true;
      }
      a.shot = now;
      a.shotTarget = a.frame.context.targetToken;
      a.credited = false;
    }
  }
  if (a.pendingTarget == a.shotTarget && now - a.pending < 0.2f && !a.credited) {
    if (auto p = g_aim_knowledge.edit (a.profile)) p->hit ();
    if (g_started) {
      if (auto b = bots[e]) g_brain.observeCombatShot (b->Index (), true, a.pendingHead, a.shotDistance, a.shotRifleSpray);
    }
    a.credited = true;
  }
  if (a.pendingKill && a.pendingTarget == a.shotTarget && now - a.pending < 0.2f) {
    if (auto p = g_aim_knowledge.edit (a.profile)) p->duel (true, a.pendingHead);
    if (auto p = g_aim_knowledge.edit (a.pendingVictim)) p->duel (false);
    a.pendingKill = false;
  }
}

void HumanAimCoach::NotifyBotShot (Bot &, unsigned) {}
bool HumanAimCoach::HoldingSecondary (const Bot &) { return false; }

void HumanAimCoach::Damage (edict_t *victim, edict_t *attacker, int damage, int bits) {
  if (!Enabled () || !(bits & (1 << 1)) || damage <= 0 || EntitySlot (victim) < 0 || EntitySlot (attacker) < 0 ||
      victim == attacker || game.GetPlayerTeam (victim) == game.GetPlayerTeam (attacker))
    return;
  auto &a = GetAimObserver (attacker);
  const float now = game.Time ();
  const auto token = EntityToken (victim);
  if (now - a.shot < 0.7f && a.shotTarget == token && !a.credited) {
    if (auto p = g_aim_knowledge.edit (a.profile)) p->hit ();
    if (g_started) {
      if (auto b = bots[attacker]) g_brain.observeCombatShot (b->Index (), true, false, a.shotDistance, a.shotRifleSpray);
    }
    a.credited = true;
  } else if (now - a.shot > 0.02f) {
    a.pending = now;
    a.pendingTarget = token;
  }
}

void HumanAimCoach::Death (edict_t *killer, edict_t *victim, bool head) {
  if (!Enabled () || EntitySlot (victim) < 0 || EntitySlot (killer) < 0 || killer == victim ||
      game.GetPlayerTeam (killer) == game.GetPlayerTeam (victim))
    return;
  const int v = EntitySlot (victim);
  if (g_aim_death_serial[static_cast<size_t> (v)] == victim->serialnumber &&
      game.Time () - g_aim_death_time[static_cast<size_t> (v)] < 0.1f)
    return;
  g_aim_death_serial[static_cast<size_t> (v)] = victim->serialnumber;
  g_aim_death_time[static_cast<size_t> (v)] = game.Time ();
  auto &a = GetAimObserver (killer);
  if (game.Time () - a.shot < 0.7f && a.shotTarget == EntityToken (victim)) {
    if (auto p = g_aim_knowledge.edit (a.profile)) p->duel (true, head);
    if (auto p = g_aim_knowledge.edit (GetAimObserver (victim).profile)) p->duel (false);
    if (g_started && head) {
      if (auto b = bots[killer]) g_brain.observeCombatShot (b->Index (), true, true, a.shotDistance, a.shotRifleSpray);
    }
  } else if (a.weapon != 0u && a.weapon != 6u && a.weapon != 29u && !rbcc::isUtility (a.weapon)) {
    a.pending = game.Time ();
    a.pendingTarget = EntityToken (victim);
    a.pendingKill = true;
    a.pendingHead = head;
    a.pendingVictim = GetAimObserver (victim).profile;
  }
}

float HumanAimCoach::Update (Bot &b, edict_t *opponent) {
  if (!Enabled ()) return 0.0f;
  auto &a = GetAimShooter (b);
  const float now = game.Time ();
  const float manual = cv_human_aim_level.As<float> ();
  if (manual >= 0.0f) {
    a.skill.value = std::clamp (manual * 0.01f, 0.0f, 1.0f);
    return Level (b);
  }
  if (now < a.update) return Level (b);
  const float dt = a.update > 0.0f ? std::clamp (now - a.update + 0.5f, 0.0f, 2.0f) : 0.5f;
  a.update = now + 0.5f;
  float sum = 0.0f, weight = 0.0f, confidence = 0.0f;
  bool activeHuman = false;
  auto add = [&] (edict_t *e, bool includeTeam) {
    if (!IsRealHuman (e)) return;
    const auto team = game.GetPlayerTeam (e);
    if (team != Team::CT && team != Team::Terrorist) return;
    activeHuman = true;
    if (!includeTeam && team == b.team_) return;
    const auto p = g_aim_knowledge.get (AimProfileId (e, false));
    if (!p) return;
    const float c = p->confidence ();
    if (c <= 0.0f) return;
    sum += p->estimate () * c;
    weight += c;
    confidence = std::max (confidence, c);
  };
  if (IsRealHuman (opponent)) add (opponent, false);
  if (weight <= 0.0f)
    for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) add (game.PlayerOfIndex (i), false);
  if (weight <= 0.0f)
    for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) add (game.PlayerOfIndex (i), true);
  if (!activeHuman) {
    const float brain_aim = g_started ? g_brain.mastery ().aimMastery : a.practice;
    a.skill.update (dt, 0.50f * a.practice + 0.50f * brain_aim, 1.0f);
  } else {
    a.skill.update (dt, weight > 0.0f ? sum / weight : 0.0f, confidence);
  }
  return Level (b);
}

float HumanAimCoach::Level (const Bot &b) {
  return Enabled () ? g_aim_shooters[static_cast<size_t> (b.Index ())].skill.value * human_policy::RankPower (b.Ent ()) : 0.0f;
}

float HumanAimCoach::Practice (const Bot &b) {
  return Enabled () ? g_aim_shooters[static_cast<size_t> (b.Index ())].practice : 0.0f;
}

bool HumanAimCoach::PreferHead (Bot &b, uint32_t token) {
  auto &a = GetAimShooter (b);
  if (!Enabled () || Level (b) <= 0.0f || !cv_human_aim_techniques) return false;
  if (b.current_weapon_ == Weapon::AWP || b.current_weapon_ == Weapon::Scout ||
      a.discipline.fired () >= 2u || b.pev->punchangle.length2d () > 0.65f) {
    a.head = false;
    return false;
  }
  if (a.headTarget != token || game.Time () > a.headUntil) {
    a.headTarget = token;
    a.headUntil = game.Time () + 1.2f;
    float base_chance = g_started ? g_brain.activePolicy (b.Index ()).headshotBias : 0.18f;
    if (a.style == rbcc::AimStyle::Precision) base_chance *= 1.25f;
    else if (a.style == rbcc::AimStyle::Spray) base_chance *= 0.72f;
    else if (a.style == rbcc::AimStyle::Awper) base_chance *= 0.65f;
    const float chance = base_chance * Level (b);
    a.head = static_cast<float> (NextAimRandom (a) % 1000u) < chance * 1000.0f;
  }
  return a.head;
}

void HumanAimCoach::Seen (Bot &b, uint32_t token, const ystl::Vector &point) {
  if (!Enabled ()) return;
  auto &a = GetAimShooter (b);
  a.contact = { point, token, game.Time (), game.Time (), false };
}

void HumanAimCoach::Heard (Bot &b, edict_t *source, const ystl::Vector &point, float started) {
  if (!Enabled () || EntitySlot (source) < 0 || game.Time () - started > 1.0f || started > game.Time ()) return;
  auto &a = GetAimShooter (b);
  if (a.contact.heard && a.contact.token == EntityToken (source) && a.contact.event >= started) return;
  if (!a.contact.heard && game.Time () - a.contact.time < 0.25f) return;
  const float error = std::clamp (point.distance (b.pev->origin) * 0.04f, 12.0f, 100.0f);
  auto guess = point;
  guess.x += (static_cast<float> (NextAimRandom (a) % 2001u) * 0.001f - 1.0f) * error;
  guess.y += (static_cast<float> (NextAimRandom (a) % 2001u) * 0.001f - 1.0f) * error;
  guess.z += 8.0f;
  a.contact = { guess, EntityToken (source), started, started, true };
}

bool HumanAimCoach::Wallbang (Bot &b, ystl::Vector &point, uint32_t &token) {
  auto &a = GetAimShooter (b);
  a.wallActive = false;
  if (!Enabled () || !cv_human_aim_wallbang || Level (b) < 0.35f || !cv_human_aim_techniques ||
      game.Time () < a.wallResume || !IsLiveAimToken (a.contact, b.team_))
    return false;
  // AWP strictly forbidden from wall-scoping / wallbanging through walls
  if (b.current_weapon_ == Weapon::AWP) return false;
  if (a.contact.heard) return false;
  const float age = game.Time () - a.contact.time;
  const float max_wb_age = 1.1f;
  if (age < 0.0f || age > max_wb_age) return false;
  if (game.Time () - a.wallWindow > 1.5f) {
    a.wallWindow = game.Time ();
    a.wallShots = 0u;
  }
  if (a.wallShots >= 4u || !WallPenetrable (b, a.contact.point)) return false;
  point = a.contact.point;
  token = a.contact.token;
  a.wallActive = true;
  return true;
}

bool HumanAimCoach::InBurstPause (const Bot &b) {
  if (!Enabled ()) return false;
  const int s = b.Index ();
  if (s < 0 || s >= kGameMaxPlayers) return false;
  return g_aim_shooters[static_cast<size_t> (s)].discipline.inRest (game.Time ());
}

float HumanAimCoach::CurrentAimError (const Bot &b) {
  if (!Enabled ()) return 0.0f;
  const int s = b.Index ();
  if (s < 0 || s >= kGameMaxPlayers) return 0.0f;
  return g_aim_shooters[static_cast<size_t> (s)].lastError;
}

void HumanAimCoach::Prepare (Bot &b, HumanCommand &cmd, ystl::Vector &desired, bool visible, bool wall, bool available, bool motor) {
  if (!Enabled ()) return;
  auto &a = GetAimShooter (b);
  const float level = Level (b), now = game.Time ();
  const int aim_slot = b.Index ();
  if (b.current_weapon_ == Weapon::AWP) {
    // Strict single-owner AWP scope control:
    // - NEVER walk while scoped
    // - NEVER scope at walls / doors / pre-aim spots / wallbangs
    // - ONLY instant 1x fast-scope when an enemy is directly visible (never 2x zoom)
    cmd.buttons &= static_cast<uint16_t> (~IN_ATTACK2);
    const float spd2d = b.pev->velocity.length2d ();
    const float eff_fov = (b.pev->fov <= 1.0f) ? 90.0f : b.pev->fov;
    const bool is_scoped_fov = (eff_fov < 89.0f);
    const bool is_zoom2_fov = (eff_fov < 25.0f);
    const bool has_direct_enemy = available && visible && level > 0.0f && cv_human_aim_techniques &&
                                  !game.IsNullEntity (b.enemy_) && game.IsAliveEntity (b.enemy_);
    const float contact_dist = has_direct_enemy
      ? b.pev->origin.distance (b.enemy_->v.origin)
      : ((a.contact.token != 0u) ? b.pev->origin.distance (a.contact.point) : 9999.0f);

    // Forward wall-raycheck so AWP never scopes into a wall/door/obstacle
    const auto eyes = b.GetEyesPos ();
    const auto fwd = b.pev->v_angle.forward ();
    TraceResult tr_wall {};
    engfuncs.pfnTraceLine (eyes, eyes + fwd * 460.0f, 1, b.Ent (), &tr_wall);
    const float fwd_clear = (tr_wall.fStartSolid || tr_wall.fAllSolid) ? 0.0f : (tr_wall.flFraction * 460.0f);
    const bool wall_blocked = !has_direct_enemy || (fwd_clear < 120.0f && contact_dist > fwd_clear + 48.0f);
    const bool point_blank_noscope = has_direct_enemy && contact_dist <= 170.0f && spd2d <= 24.0f;
    const bool want_scope_1x = has_direct_enemy && !point_blank_noscope && !wall_blocked;

    if (!is_scoped_fov) {
      a.scopedSince = -1.0f;
      if (want_scope_1x && now >= a.zoomNext) {
        cmd.buttons |= IN_ATTACK2;
        a.zoomNext = now + 0.32f;
        b.zoom_check_timer_.start (0.32f);
      }
    } else {
      if (a.scopedSince < 0.0f) a.scopedSince = now;
      if (!want_scope_1x || is_zoom2_fov) {
        // Strictly forbid walking while scoped: halt movement until unscoped
        if (!want_scope_1x) {
          cmd.forward = 0.0f;
          cmd.side = 0.0f;
          cmd.buttons &= static_cast<uint16_t> (~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT));
        }
        if (now >= a.zoomNext) {
          cmd.buttons |= IN_ATTACK2;
          // Cycle cleanly out of 1x -> 2x -> unscope as fast as GoldSrc allows
          const float unscope_cd = is_zoom2_fov ? 0.35f : 0.31f;
          a.zoomNext = now + unscope_cd;
          b.zoom_check_timer_.start (unscope_cd);
        }
      } else {
        // Hold 1x zoom while enemy is directly visible; never advance to 2x zoom
        b.zoom_check_timer_.start (0.35f);
      }
    }
  }
  if (!available || level <= 0.0f || !cv_human_aim_techniques) {
    a.wallActive = false;
    return;
  }
  if (!visible && !wall && !motor && cv_human_aim_preaim && b.GetTaskId () != TaskId::Camp && b.GetTaskId () != TaskId::Hide) {
    const auto eyes = b.GetEyesPos ();
    bool can_preaim_contact = false;
    if (a.contact.token && !a.contact.heard && now - a.contact.time < 1.8f) {
      TraceResult tr {};
      engfuncs.pfnTraceLine (eyes, a.contact.point, 1, b.Ent (), &tr);
      can_preaim_contact = !tr.fAllSolid && !tr.fStartSolid && tr.flFraction >= 0.92f;
    }
    if (can_preaim_contact) {
      const auto angle = (a.contact.point - eyes).angles ();
      desired.x = desired.x + (-angle.x - desired.x) * level;
      desired.y = angle.y;
    } else if (!(aim_slot >= 0 && aim_slot < kGameMaxPlayers && g_sima_fluid_active[static_cast<size_t> (aim_slot)]) &&
               !b.look_at_.empty () && std::fabs (b.look_at_.z - b.pev->origin.z) < 80.0f) {
      auto point = b.look_at_;
      point.z = eyes.z;
      const auto angle = (point - eyes).angles ();
      desired.x = desired.x + (-angle.x - desired.x) * level;
    }
  }
  // Horizon pitch lock (±8°) for AWP while moving or right after a kill so crosshair never dips toward corpses/floor
  if (b.current_weapon_ == Weapon::AWP && !visible && !wall && !b.IsOnLadder () && !b.IsInWater ()) {
    const bool recent_kill = (aim_slot >= 0 && aim_slot < kGameMaxPlayers) &&
                             (now - g_last_kill_time[static_cast<size_t> (aim_slot)] <= 2.5f);
    if (b.pev->velocity.length2d () > 25.0f || recent_kill) {
      desired.x = ClampF (desired.x, -8.0f, 8.0f);
    }
  }
}

bool HumanAimCoach::Finish (Bot &b, HumanCommand &cmd, bool visible, bool wall, bool available, bool allows, float distance) {
  if (!Enabled ()) return allows;
  auto &a = GetAimShooter (b);
  const unsigned w = static_cast<unsigned> (b.current_weapon_);
  const auto target = (visible || wall) ? a.contact.token : 0u;
  if (available && visible) {
    if (auto p = g_aim_knowledge.edit (a.profile)) {
      p->practiceSeconds = std::min (10000000.0f, p->practiceSeconds + static_cast<float> (cmd.msec) * 0.001f);
      a.practice = std::min (p->practiceSeconds / 3600.0f, 1.0f) * 0.5f +
                   std::min (static_cast<float> (p->tracking) / 3000.0f, 1.0f) *
                     std::min (static_cast<float> (p->hits + 1u) / static_cast<float> (p->shots + 2u) * 2.0f, 1.0f) * 0.5f;
    }
  }
  const auto wish = (a.contact.point - b.GetEyesPos ()).angles ();
  a.lastError = std::hypot (rbcc::angleDelta (-wish.x, cmd.angles.x + b.pev->punchangle.x),
                            rbcc::angleDelta (wish.y, cmd.angles.y + b.pev->punchangle.y));
  if (Level (b) <= 0.0f || !cv_human_aim_techniques) return allows;
  const int cslot = b.Index ();
  const auto pol = g_started ? g_brain.activePolicy (cslot) : rbcc::aibo5::SelfTuningPolicy {};
  rbcc::DynamicAimTuning dyn {};
  dyn.awpMaxFireSpeed = pol.awpMaxFireSpeed;
  dyn.awpDeagleSwitchDist = pol.awpDeagleSwitchDist;
  dyn.awpQuickSwitchDelay = pol.awpQuickSwitchDelay;
  dyn.rifleSprayDist = pol.rifleSprayDist;
  dyn.rifleTapDist = pol.rifleTapDist;
  const auto plan = rbcc::shootingPlan (w, distance, Level (b), a.style, a.variation, &dyn);
  // Movement counter-strafe braking is exclusively owned by HumanMovement (src/human_movement.cpp).
  const float now_cf = game.Time ();
  (void) now_cf;
  const float awp_settle = pol.awpSettleSec;
  const bool is_scoped_fov = (b.pev->fov > 1.0f && b.pev->fov < 89.0f);
  if (is_scoped_fov && a.scopedSince < 0.0f) a.scopedSince = game.Time ();
  const bool scope = is_scoped_fov && (game.Time () - a.scopedSince >= awp_settle);
  const bool awp_pointblank_noscope = (w == 18u && visible && distance <= 170.0f && b.IsOnFloor () && b.pev->velocity.length2d () <= 24.0f);
  const bool deagle_crouch_jump_shot = (w == 26u && !b.IsOnFloor () && (cmd.buttons & IN_DUCK) != 0);
  const bool grounded_for_shot = b.IsOnFloor () || deagle_crouch_jump_shot;
  const float eff_speed = deagle_crouch_jump_shot ? std::min (b.pev->velocity.length2d (), plan.maxSpeed * 0.9f) : b.pev->velocity.length2d ();
  bool fire = a.discipline.allow (game.Time (), target, w, available && allows, grounded_for_shot, scope, eff_speed, a.lastError, plan, awp_pointblank_noscope);
  if (fire && w == 18u) {
    // Dynamic distance-scaled torso hitbox tolerance for crisp Kingz0r Fast-Zoom & close/mid flicks
    const float hitbox_rad = (distance <= 450.0f || wall) ? 11.5f : 7.5f;
    const float max_deg = (distance <= 450.0f) ? 1.85f : 0.65f;
    const float awp_max_err = std::clamp (std::atan2 (hitbox_rad, std::max (120.0f, distance)) * 57.2957795f, 0.18f, max_deg);
    if (a.lastError > awp_max_err) fire = false;
  }
  if (a.lastWeapon != w) {
    a.lastWeapon = w;
    a.discipline.reset ();
  }
  if (wall && (!TeamRayClear (b, a.contact.point) || !WallPenetrable (b, a.contact.point))) fire = false;
  const bool is_semi_pistol = (w == 26u || w == 16u || w == 17u);
  if (fire && is_semi_pistol && (b.old_buttons_ & IN_ATTACK) != 0) fire = false;
  if (fire) {
    cmd.buttons |= IN_ATTACK;
    if (w == 18u) {
      const int fslot = b.Index ();
      if (fslot >= 0 && fslot < kGameMaxPlayers) {
        const size_t u_f = static_cast<size_t> (fslot);
        g_last_awp_shot_at[u_f] = game.Time ();
        HumanMovement::OnBotShot (fslot, w);
#if !defined(YSTL_TESTS)
        g_pro_switch[u_f].onShotFired (
          game.Time (), w, b.GetAmmoInClip () - 1, 1u, visible, distance, a.style, &dyn);
#endif
      }
    }
  } else {
    cmd.buttons &= static_cast<uint16_t> (~IN_ATTACK);
  }
  return fire;
}

void HumanAimCoach::Status () {
  game.Print ("[AiBo 6.0.0 FINAL Unified Aim] enabled=%d manual=%.0f profiles=%u; physical mouse simulator active",
    Enabled () ? 1 : 0, static_cast<double> (cv_human_aim_level.As<float> ()), static_cast<unsigned> (g_aim_knowledge.size ()));
  for (const auto &b : bots) {
    const auto &a = g_aim_shooters[static_cast<size_t> (b.Index ())];
    game.Print ("[AiBo 6.0.0 FINAL Aim] %s level=%.1f%% practice=%.2f mode=%u confirmed_burst=%u", b.pev->netname.chars (),
      static_cast<double> (Level (b) * 100.0f), static_cast<double> (a.practice), static_cast<unsigned> (a.discipline.plan ().mode),
      a.discipline.fired ());
  }
  for (int i = 0; i < std::min (game.MaxClients (), kGameMaxPlayers); ++i) {
    auto e = game.PlayerOfIndex (i);
    if (!IsRealHuman (e)) continue;
    if (const auto p = g_aim_knowledge.get (AimProfileId (e, false))) {
      game.Print ("[HUMAN AIM] human %s shots=%u hits=%u confidence=%.2f estimated=%.2f", e->v.netname.chars (),
        p->shots, p->hits, static_cast<double> (p->confidence ()), static_cast<double> (p->estimate ()));
    }
  }
}

// ============================================================================
// SECTION D: HumanChat — Unified English LLM Dialogue (Zero Dead Code / Overlap)
// ============================================================================
void HumanChat::Reset () {
  for (auto &hash : g_chat_history) hash = 0u;
  g_chat_history_cursor = 0u;
  g_chat_global_next = 0.0f;
  g_chat_ambient_next = game.Time () + 4.0f;
  g_chat_ambient_last = -1;
  for (auto &s : g_dialogue) s = DialogueActor {};
  g_conversation = ChatConversation {};
  g_generated_lines = 0u;
  g_conversation_replies = 0u;
}

const char *HumanChat::Language (const Bot &) {
  return "en";
}

void HumanChat::NewRound () {
  g_conversation = ChatConversation {};
}

bool HumanChat::Generate (Bot &bot, Chat event, ystl::String &out, ystl::StringRef incoming) {
  out.clear ();
  if (!cv_chat || !cv_human_generative_chat) return false;
  return ComposeModernDialogue (bot, event, out, incoming);
}

bool HumanChat::Queue (Bot &bot, Chat event, bool team, ystl::StringRef incoming) {
  if (!cv_chat || !cv_human_generative_chat || bot.is_creature_ || !bot.pending_generated_chat_.empty () ||
      game.Time () < bot.next_generated_chat_) return false;
  if (!Generate (bot, event, bot.pending_generated_chat_, incoming)) return false;
  bot.pending_generated_team_ = team;
  const float delay = 0.8f + static_cast<float> (bot.pending_generated_chat_.size ()) * bot.rg (0.025f, 0.055f);
  bot.pending_generated_time_ = game.Time () + delay;
  bot.next_generated_chat_ = game.Time () + delay + cv_human_chat_interval.As<float> () + bot.rg (0.0f, 5.0f);
  return true;
}

void HumanChat::Poll (Bot &bot) {
  if (cv_chat && cv_human_generative_chat && cv_human_chat_catalogue && cv_human_chat_conversation && g_conversation.sender >= 0) {
    Bot *sender = bots.FindBotByIndex (g_conversation.sender);
    if (!sender || sender->Ent ()->serialnumber != g_conversation.serial || sender->pev->netname.str ().hash () != g_conversation.name ||
        game.Time () > g_conversation.expires || sender->is_alive_ != g_conversation.alive || sender->team_ != g_conversation.team) {
      g_conversation = ChatConversation {};
    } else if (game.Time () >= g_conversation.ready) {
      Bot *responder = nullptr;
      int rank = 10000;
      for (auto &candidate : bots) {
        if (&candidate == sender || candidate.is_alive_ != g_conversation.alive || candidate.not_started_ || candidate.is_creature_ ||
            (g_conversation.team_only && candidate.team_ != g_conversation.team) || !candidate.pending_generated_chat_.empty () ||
            game.Time () < candidate.next_generated_chat_ || candidate.has_progress_bar_ || candidate.is_using_grenade_ ||
            has_flag (candidate.states_, Sense::SeeingEnemy)) continue;
        const int score = candidate.Index () + (std::string (Language (candidate)) == Language (*sender) ? 100 : 0);
        if (score < rank) { responder = &candidate; rank = score; }
      }
      if (responder == &bot) {
        auto topic = g_conversation.topic;
        if (topic == rbcc::DialogueIntent::Kill || topic == rbcc::DialogueIntent::TopFragger) topic = rbcc::DialogueIntent::Praise;
        if (topic == rbcc::DialogueIntent::Dead || topic == rbcc::DialogueIntent::Apology ||
            topic == rbcc::DialogueIntent::Angry || topic == rbcc::DialogueIntent::Brave ||
            topic == rbcc::DialogueIntent::Ambition || topic == rbcc::DialogueIntent::Boost) topic = rbcc::DialogueIntent::Plan;
        if (topic == rbcc::DialogueIntent::Explore) topic = rbcc::DialogueIntent::Rotate;
        if (topic == rbcc::DialogueIntent::Afraid || topic == rbcc::DialogueIntent::Cautious) topic = rbcc::DialogueIntent::Hold;
        if (ComposeModernDialogue (bot, Chat::NoKeyword, bot.pending_generated_chat_, {}, true, topic)) {
          bot.pending_generated_team_ = g_conversation.team_only;
          bot.pending_generated_time_ = game.Time () + 1.0f + static_cast<float> (bot.pending_generated_chat_.size ()) * 0.02f;
          bot.next_generated_chat_ = bot.pending_generated_time_ + cv_human_chat_interval.As<float> ();
          g_conversation = ChatConversation {};
        }
      }
    }
  }
  if (cv_chat && cv_human_generative_chat && game.Time () >= g_chat_ambient_next) {
    Bot *speaker = nullptr;
    int best = kGameMaxPlayers + 1;
    for (auto &candidate : bots) {
      if (!candidate.is_alive_ || candidate.not_started_ || candidate.is_creature_ ||
          !candidate.pending_generated_chat_.empty () || game.Time () < candidate.next_generated_chat_ ||
          candidate.has_progress_bar_ || candidate.is_using_grenade_ || has_flag (candidate.states_, Sense::SeeingEnemy)) continue;
      const int order = (candidate.Index () - g_chat_ambient_last + kGameMaxPlayers - 1) % kGameMaxPlayers;
      if (order < best) { speaker = &candidate; best = order; }
    }
    if (speaker == &bot && Queue (bot, bot.generated_greeted_ ? Chat::NoKeyword : Chat::Hello, false)) {
      bot.generated_greeted_ = true;
      g_chat_ambient_last = bot.Index ();
      g_chat_ambient_next = game.Time () + bot.rg (10.0f, 18.0f);
    }
  }
  if (bot.pending_generated_chat_.empty ()) return;
  if (cv_human_chat_catalogue) {
    const auto &state = GetDialogueState (bot);
    if (state.generated == rbcc::DialogueIntent::TopFragger && !IsTopFraggerLive (bot)) {
      bot.pending_generated_chat_.clear ();
      return;
    }
    if (state.reply) {
      const auto source = bots.FindBotByIndex (state.reply_sender);
      if (state.scope_alive != bot.is_alive_ || state.scope_team != bot.team_ || !source ||
          source->Ent ()->serialnumber != state.reply_serial || source->is_alive_ != state.scope_alive ||
          source->pev->netname.str ().hash () != state.reply_name || source->team_ != state.reply_team) {
        bot.pending_generated_chat_.clear ();
        return;
      }
    }
  }
  if (!cv_chat || !cv_human_generative_chat || bot.is_creature_ || game.Time () > bot.pending_generated_time_ + 10.0f) {
    bot.pending_generated_chat_.clear ();
    return;
  }
  if (game.Time () < bot.pending_generated_time_ || game.Time () < g_chat_global_next) return;
  if (bot.is_alive_ && (bot.has_progress_bar_ || bot.is_using_grenade_ || has_flag (bot.states_, Sense::SeeingEnemy))) return;
  bot.SendToChatDirect (bot.pending_generated_chat_, bot.pending_generated_team_);
  if (cv_human_chat_catalogue) {
    const auto &s = GetDialogueState (bot);
    if (s.reply) ++g_conversation_replies;
    if (s.may_reply && !s.reply && cv_human_chat_conversation && g_conversation.sender < 0) {
      g_conversation.sender = bot.Index ();
      g_conversation.serial = bot.Ent ()->serialnumber;
      g_conversation.name = bot.pev->netname.str ().hash ();
      g_conversation.team = bot.team_;
      g_conversation.team_only = bot.pending_generated_team_;
      g_conversation.alive = bot.is_alive_;
      g_conversation.topic = s.generated;
      g_conversation.ready = game.Time () + 1.5f;
      g_conversation.expires = game.Time () + 18.0f;
      g_chat_ambient_next = std::max (g_chat_ambient_next, game.Time () + 12.0f);
    }
  }
  bot.pending_generated_chat_.clear ();
  bot.last_chat_timer_.start ();
  bots.MarkLastChatTime ();
  g_chat_global_next = game.Time () + std::max (3.0f, cv_final_chat_gap.As<float> ());
}

void HumanChat::Status () {
  game.Print ("[AiBo 6.0.0 FINAL Unified Dialogue LLM] vocab=%zu trained=%u online_updates=%u generated_lines=%u tokens=%u replies=%u",
    rbcc::englishLLM ().vocabSize (), rbcc::englishLLM ().trainedSentences (), rbcc::englishLLM ().onlineUpdates (),
    g_generated_lines, rbcc::englishLLM ().generatedTokens (), g_conversation_replies);
}

// ============================================================================
// SECTION E: HumanExplore — Retired Legacy Overlay (Zero Overlap Stubs)
// ============================================================================
void HumanExplore::Cancel (Bot &, float) {}
void HumanExplore::Start (const char *, uint32_t, const char *) {}
void HumanExplore::Stop () {}
bool HumanExplore::Save () { return true; }
bool HumanExplore::Dirty () { return false; }
void HumanExplore::Reset (int) {}
void HumanExplore::NewRound () {}
bool HumanExplore::Scout (const Bot &) { return false; }
bool HumanExplore::Active (const Bot &) { return false; }
void HumanExplore::Frame () {}
void HumanExplore::ReinforceNear (const ystl::Vector &, Team, float) {}
void HumanExplore::Status () {
  game.Print ("[AiBo 6.0.0 FINAL] Legacy HumanExplore retired; 4096-node AutonomousBrain exploration active.");
}
bool HumanExplore::Walkable (Bot &b, const ystl::Vector &a, const ystl::Vector &c) {
  TraceResult tr {};
  engfuncs.pfnTraceHull (a + ystl::Vector (0.0f, 0.0f, 36.0f), c + ystl::Vector (0.0f, 0.0f, 36.0f), 1, human_hull, b.Ent (), &tr);
  return !tr.fAllSolid && !tr.fStartSolid && tr.flFraction >= 0.999f;
}

// ============================================================================
// SECTION F: HumanArena — Unified Lobby/Internet Mode + Retired Legacy Stubs
// ============================================================================
bool HumanArena::Enabled () { return false; }
void HumanArena::Start (const char *, uint32_t, const char *) {}
void HumanArena::Stop () {}
bool HumanArena::Save () { return true; }
bool HumanArena::Dirty () { return false; }
void HumanArena::NewRound () {}
void HumanArena::ResetBot (Bot &) {}
void HumanArena::Tune (Bot &) {}
void HumanArena::BeforeThink (Bot &) {}
bool HumanArena::Fresh (const Bot &, const ystl::Vector &) { return true; }
float HumanArena::PlaceBias (const Bot &, const ystl::Vector &) { return 0.0f; }
void HumanArena::Visit (Bot &, const ystl::Vector &, int) {}
bool HumanArena::PatrolMode (const Bot &) { return false; }
int HumanArena::PatrolRegion (const ystl::Vector &) { return -1; }
bool HumanArena::PatrolDuty (const Bot &) { return false; }
bool HumanArena::PatrolActive (const Bot &) { return false; }
int HumanArena::PatrolGoal (Bot &) { return kInvalidNodeIndex; }
int HumanArena::Goal (Bot &) { return kInvalidNodeIndex; }
bool HumanArena::AutonomousOverride (Bot &) { return false; }
float HumanArena::AutonomyRatio (const Bot &) { return HumanAutonomous::Enabled () ? 1.0f : 0.0f; }
const char *HumanArena::Curriculum (const Bot &) { return ""; }
void HumanArena::ChampionDNA (std::array<float, 5> &abcdEtaOut, float &tauScaleOut) {
  abcdEtaOut.fill (0.0f);
  tauScaleOut = 1.0f;
}
uint32_t HumanArena::EvoGenerations () { return 0u; }
bool HumanArena::Camp (Bot &, bool) { return false; }
float HumanArena::SniperWatch (Bot &, const ystl::Vector &, ystl::Vector &) { return 0.0f; }
bool HumanArena::ObjectiveSmoke (Bot &, bool) { return false; }
int HumanArena::Mood (const Bot &) { return 0; }
bool HumanArena::Top (const Bot &b) { return IsTopFraggerLive (b); }
int HumanArena::Rank (const Bot &b) { return ComputeLiveRank (b); }
float HumanArena::Risk (const Bot &) { return 0.5f; }
const char *HumanArena::Strategy (const Bot &) { return ""; }
const char *HumanArena::Directive (const Bot &) { return ""; }
const char *HumanArena::Role (const Bot &) { return ""; }
int HumanArena::Streak (const Bot &) { return 0; }
void HumanArena::EpisodicContext (const Bot &, ystl::String &opponent, ystl::String &area, bool &revenge, bool &headshot) {
  opponent.clear ();
  area.clear ();
  revenge = false;
  headshot = false;
}
void HumanArena::NoteHeadshot (edict_t *, edict_t *) {}
void HumanArena::RoundEnd (Team) {}
void HumanArena::Damage (edict_t *, edict_t *, int) {}
void HumanArena::Death (edict_t *, edict_t *) {}
bool HumanArena::Boosting (const Bot &) { return false; }
bool HumanArena::VantageHolding (Bot &) { return false; }
void HumanArena::CancelBoost (int) {}
bool HumanArena::TryBoost (Bot &) { return false; }
bool HumanArena::Motor (Bot &, HumanCommand &, ystl::Vector &, bool) { return false; }

// Unique Internet Mode Lobby Simulation (retained & unified cleanly)
bool HumanArena::LobbyEnabled () {
  return cv_final_lobby.ptr && cv_final_lobby.As<bool> ();
}

int HumanArena::Capacity () {
  return rbcc::finalCapacity (game.MaxClients (), bots.GetHumansCount (), cv_autovacate_keep_slots.As<int> ());
}

bool HumanArena::ReadyToJoin () {
  if (!LobbyEnabled ()) return true;
  return game.Time () >= g_next_join;
}

int HumanArena::LobbyTarget (int desired, int current) {
  if (!LobbyEnabled ()) return std::min (desired, Capacity ());
  g_internet_sim.configure (cv_internet_min_interval.As<float> (), cv_internet_max_interval.As<float> (), cv_internet_max_bots.As<int> ());
  const int min_initial = std::min (Capacity (), rbcc::kInternetModeMinInitialBots);
  if (desired > 0) desired = std::max (desired, min_initial);
  desired = std::clamp (desired, 0, Capacity ());
  const int hard_cap_desired = desired;
  if (cv_internet_mode) {
    desired = g_internet_sim.stepTarget (game.Time (), desired, current, bots.GetHumansCount (), game.MaxClients (), g_lobby_seed);
  }
  // Do not kick bots mid-round for Internet Mode fluctuation unless round is over or a dead bot exists
  if (desired < current && current <= hard_cap_desired && !game_state.IsRoundOver ()) {
    bool has_dead_bot = false;
    for (const auto &bot_it : bots) {
      if (!bot_it.is_alive_) {
        has_dead_bot = true;
        break;
      }
    }
    if (!has_dead_bot) {
      desired = current;
    }
  }
  if (current < min_initial && desired > current) return desired;
  if (current > desired) return desired;
  return ReadyToJoin () ? desired : std::min (desired, current);
}

bool HumanArena::MayLeave (const Bot &b) {
  // Never disconnect a bot in the middle of active play while it is alive in a live round!
  if (b.is_alive_ && !game_state.IsRoundOver ()) return false;
  if (b.has_progress_bar_ || b.has_c4_) return false;
  if (!LobbyEnabled ()) return true;
  const int min_initial = std::min (Capacity (), rbcc::kInternetModeMinInitialBots);
  if (!g_internet_sim.initialFillDone () || bots.GetBotCount () <= min_initial) return false;
  return game.Time () >= g_next_leave;
}

void HumanArena::Leaving (Bot &) {
  if (!LobbyEnabled ()) return;
  ++g_lobby_departures;
  g_internet_sim.configure (cv_internet_min_interval.As<float> (), cv_internet_max_interval.As<float> (), cv_internet_max_bots.As<int> ());
  g_internet_sim.recordLeave (game.Time (), g_lobby_seed);
  const float min_i = cv_internet_min_interval.As<float> ();
  const float max_i = std::max (min_i, cv_internet_max_interval.As<float> ());
  g_next_join = std::max (g_next_join, game.Time () + LobbyRand (min_i, max_i));
  g_next_leave = game.Time () + LobbyRand (min_i, max_i);
}

void HumanArena::Joined (Bot &) {
  if (!LobbyEnabled ()) return;
  ++g_lobby_arrivals;
  g_internet_sim.configure (cv_internet_min_interval.As<float> (), cv_internet_max_interval.As<float> (), cv_internet_max_bots.As<int> ());
  g_internet_sim.recordJoin (game.Time (), g_lobby_seed);
  const float min_i = cv_internet_min_interval.As<float> ();
  const float max_i = std::max (min_i, cv_internet_max_interval.As<float> ());
  const int min_initial = std::min (Capacity (), rbcc::kInternetModeMinInitialBots);
  if (g_internet_sim.initialFillDone () && bots.GetBotCount () >= min_initial &&
      bots.GetBotCount () >= std::max (min_initial, std::min (cv_quota.As<int> (), Capacity ()) - 1)) {
    g_next_join = game.Time () + LobbyRand (min_i, max_i);
  } else {
    g_next_join = game.Time () + 0.05f;
    g_next_leave = std::max (g_next_leave, game.Time () + LobbyRand (min_i, max_i));
  }
}

ystl::String HumanArena::GenerateUniqueNickname () {
  return HumanAutonomous::GenerateSelfChosenName ();
}

void HumanArena::ObserveHumanNickname (ystl::StringRef name) {
  HumanAutonomous::ObserveHumanNickname (name);
}

void HumanArena::Status () {
  game.Print ("[AiBo 6.0.0 FINAL Unified Lobby] internet_mode=%d bots=%d humans=%d capacity=%d arrivals=%u departures=%u nick_gen=%u",
    LobbyEnabled () ? 1 : 0, bots.GetBotCount (), bots.GetHumansCount (), Capacity (),
    g_lobby_arrivals, g_lobby_departures, g_nickname_engine.generatedCount ());
}

} // namespace bot
#endif
