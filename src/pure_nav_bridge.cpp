#include "pure_nav_bridge.h"

#if defined(YSTL_TESTS)

namespace bot {

namespace {
aibo::NavMesh g_pure_nav_mesh;
}

bool PureNav::LoadOrGenerate(const char*, const char*) { return false; }
bool PureNav::RegenerateCurrentMap(Graph&) { return false; }
bool PureNav::SaveCurrentMap() { return false; }
bool PureNav::ProjectToGraph(Graph&) { return false; }
const aibo::NavMesh& PureNav::Mesh() { return g_pure_nav_mesh; }
aibo::NavMesh& PureNav::MutableMesh() { return g_pure_nav_mesh; }
bool PureNav::IsLoaded() { return !g_pure_nav_mesh.empty(); }
size_t PureNav::AreaCount() { return g_pure_nav_mesh.areaCount(); }
void PureNav::AddAreaRisk(float, float, float, float) {}
void PureNav::DecayAllRisk(float) {}

} // namespace bot

#else

#include "aibo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bot {

namespace {

aibo::NavMesh g_pure_nav_mesh;
std::string g_loaded_game_dir;
std::string g_loaded_nav_dir;
std::string g_loaded_map_name;

std::string ResolveGameDir(const char* game_dir) {
  if (game_dir && game_dir[0] != '\0') {
    return std::string(game_dir);
  }
  char buf[260]{};
  if (engfuncs.pfnGetGameDir) {
    engfuncs.pfnGetGameDir(buf);
  }
  return buf[0] != '\0' ? std::string(buf) : std::string("cstrike");
}

// Resolves canonical cstrike/addons/AiBo/nav directory using AiBo 6.0.3's Storage::GetRunningPath()
std::string ResolveNavDir(const std::string& game_dir) {
  const auto running = bstor.GetRunningPath();
  if (!running.empty()) {
    std::filesystem::path p(running.chars());
    p /= "nav";
    return p.string();
  }
  std::filesystem::path fallback(game_dir);
  fallback /= "addons";
  fallback /= "AiBo";
  fallback /= "nav";
  return fallback.string();
}

aibo::WorldQuery MakeNavWorldQuery() {
  aibo::WorldQuery q;
  q.isHullClear = [](const aibo::Vec3& a, const aibo::Vec3& b, bool duck) -> bool {
    if (!engfuncs.pfnTraceHull) return true;
    TraceResult tr{};
    const ystl::Vector va(a.x, a.y, a.z);
    const ystl::Vector vb(b.x, b.y, b.z);
    engfuncs.pfnTraceHull(va, vb, 1 /* ignore_monsters */, duck ? 3 /* head_hull */ : 1 /* human_hull */, nullptr, &tr);
    return tr.flFraction >= 0.99f && !tr.fStartSolid && !tr.fAllSolid;
  };
  q.findFloor = [](const aibo::Vec3& probe, float& out_floor_z, bool& out_crouch_only) -> bool {
    if (!engfuncs.pfnTraceHull) return false;
    TraceResult tr{};
    const ystl::Vector bot(probe.x, probe.y, probe.z - 128.0f);
    const ystl::Vector top_high(probe.x, probe.y, probe.z + 48.0f);
    engfuncs.pfnTraceHull(top_high, bot, 1 /* ignore_monsters */, 1 /* human_hull */, nullptr, &tr);
    if (tr.fStartSolid || tr.fAllSolid) {
      // Retry standing hull slightly lower for low ceilings (72-88u)
      const ystl::Vector top_low(probe.x, probe.y, probe.z + 24.0f);
      engfuncs.pfnTraceHull(top_low, bot, 1 /* ignore_monsters */, 1 /* human_hull */, nullptr, &tr);
    }
    if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f) {
      // v9.2: Retry standing hull above flat walkable crates (48-62u, e.g. de_dust2 B Site green/wood crates)
      const ystl::Vector top_step(probe.x, probe.y, probe.z + 78.0f);
      TraceResult tr_step{};
      engfuncs.pfnTraceHull(top_step, bot, 1 /* ignore_monsters */, 1 /* human_hull */, nullptr, &tr_step);
      const float step_fz = tr_step.vecEndPos.z - 36.0f;
      if (!tr_step.fStartSolid && !tr_step.fAllSolid && tr_step.flFraction < 1.0f &&
          tr_step.vecPlaneNormal.z >= 0.85f && step_fz <= probe.z + 44.0f) {
        tr = tr_step;
      }
    }
    if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f) {
      const ystl::Vector top_crouch(probe.x, probe.y, probe.z + 28.0f);
      engfuncs.pfnTraceHull(top_crouch, bot, 1 /* ignore_monsters */, 3 /* head_hull */, nullptr, &tr);
      if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f) {
        // v9.2: High crouch-window step-up probe (flat sills up to 62u, e.g. de_dust2 B Window)
        const ystl::Vector top_crouch_hi(probe.x, probe.y, probe.z + 60.0f);
        TraceResult tr_chi{};
        engfuncs.pfnTraceHull(top_crouch_hi, bot, 1 /* ignore_monsters */, 3 /* head_hull */, nullptr, &tr_chi);
        const float chi_fz = tr_chi.vecEndPos.z - 18.0f;
        if (tr_chi.fStartSolid || tr_chi.fAllSolid || tr_chi.flFraction >= 1.0f ||
            tr_chi.vecPlaneNormal.z < 0.85f || chi_fz > probe.z + 44.0f) {
          return false;
        }
        tr = tr_chi;
      }
      out_crouch_only = true;
    } else {
      out_crouch_only = false;
    }
    if (tr.vecPlaneNormal.z < 0.7f) return false;
    // GoldSrc pfnTraceHull returns the hull center (human_hull: +36u, head_hull: +18u above floor)
    out_floor_z = tr.vecEndPos.z - (out_crouch_only ? 18.0f : 36.0f);
    return true;
  };
  return q;
}

struct ObjectiveBox {
  aibo::Vec3 min_pt{};
  aibo::Vec3 max_pt{};
  aibo::Vec3 center{};
  uint32_t flag{aibo::NAV_NONE};
  bool is_brush{false};
};

std::vector<ObjectiveBox> CollectMapObjectives() {
  std::vector<ObjectiveBox> objs;
  int bomb_idx = 0;

  auto gather = [&](const char* classname, uint32_t base_flag, bool is_bomb) {
    game.SearchEntities("classname", classname, [&](edict_t* e) {
      if (game.IsNullEntity(e)) return EntitySearchResult::Continue;
      const ystl::Vector origin = game.GetEntityOrigin(e);
      const ystl::Vector bmin = e->v.absmin;
      const ystl::Vector bmax = e->v.absmax;
      const bool has_box = (bmax.x - bmin.x) > 8.0f && (bmax.y - bmin.y) > 8.0f;

      uint32_t f = base_flag;
      if (is_bomb) {
        f = (bomb_idx == 0) ? aibo::NAV_BOMBSITE_A : aibo::NAV_BOMBSITE_B;
        ++bomb_idx;
      }

      ObjectiveBox ob;
      ob.flag = f;
      ob.is_brush = has_box;
      if (has_box) {
        ob.min_pt = {bmin.x, bmin.y, bmin.z};
        ob.max_pt = {bmax.x, bmax.y, bmax.z};
        ob.center = {0.5f * (bmin.x + bmax.x), 0.5f * (bmin.y + bmax.y), 0.5f * (bmin.z + bmax.z)};
      } else {
        ob.center = {origin.x, origin.y, origin.z};
        ob.min_pt = {origin.x - 48.0f, origin.y - 48.0f, origin.z - 64.0f};
        ob.max_pt = {origin.x + 48.0f, origin.y + 48.0f, origin.z + 64.0f};
      }
      objs.push_back(ob);
      return EntitySearchResult::Continue;
    });
  };

  gather("func_bomb_target", aibo::NAV_BOMBSITE_A, true);
  gather("info_bomb_target", aibo::NAV_BOMBSITE_A, true);
  gather("hostage_entity", aibo::NAV_HOSTAGE, false);
  gather("monster_scientist", aibo::NAV_HOSTAGE, false);
  gather("func_hostage_rescue", aibo::NAV_RESCUE, false);
  gather("info_hostage_rescue", aibo::NAV_RESCUE, false);
  gather("func_vip_safetyzone", aibo::NAV_RESCUE, false);
  gather("func_escapezone", aibo::NAV_RESCUE, false);
  gather("info_player_start", aibo::NAV_CT_SPAWN, false);
  gather("info_player_deathmatch", aibo::NAV_T_SPAWN, false);

  return objs;
}

std::vector<aibo::NavSeed> CollectMapSeeds() {
  std::vector<aibo::NavSeed> seeds;
  const auto objs = CollectMapObjectives();
  seeds.reserve(objs.size() * 4u);

  for (const auto& ob : objs) {
    seeds.push_back({ob.center, ob.flag});
    // For brush volumes (func_bomb_target, rescue zones), sample a 3x3 grid across absmin..absmax
    // so crates/obstacles in the exact center of a bombsite never cause a missed bombsite seed!
    if (ob.is_brush && (ob.flag & (aibo::NAV_BOMBSITE_A | aibo::NAV_BOMBSITE_B | aibo::NAV_RESCUE))) {
      for (int ix = 0; ix < 3; ++ix) {
        const float tx = 0.2f + 0.3f * static_cast<float>(ix);
        const float px = ob.min_pt.x + (ob.max_pt.x - ob.min_pt.x) * tx;
        for (int iy = 0; iy < 3; ++iy) {
          const float ty = 0.2f + 0.3f * static_cast<float>(iy);
          const float py = ob.min_pt.y + (ob.max_pt.y - ob.min_pt.y) * ty;
          const float pz = ob.min_pt.z + 24.0f;
          seeds.push_back({{px, py, pz}, ob.flag});
        }
      }
    }
  }
  return seeds;
}

bool IsPointStrictlyInsideBombBox(const aibo::Vec3& floor_pt, const ObjectiveBox& ob) {
  const float half_x = 0.5f * (ob.max_pt.x - ob.min_pt.x);
  const float half_y = 0.5f * (ob.max_pt.y - ob.min_pt.y);
  const float inset_x = ob.is_brush ? std::min(16.0f, std::max(0.0f, half_x * 0.30f)) : 0.0f;
  const float inset_y = ob.is_brush ? std::min(16.0f, std::max(0.0f, half_y * 0.30f)) : 0.0f;

  if (floor_pt.x < ob.min_pt.x + inset_x || floor_pt.x > ob.max_pt.x - inset_x) return false;
  if (floor_pt.y < ob.min_pt.y + inset_y || floor_pt.y > ob.max_pt.y - inset_y) return false;

  // floor_pt.z is the true floor Z (standing player spans [floor_pt.z, floor_pt.z + 72]).
  // Require the floor to lie inside the bombsite's vertical trigger band so upper/lower floors
  // (e.g. de_nuke A/B, elevated rafters, underpasses) are never mis-tagged as bombsite goals.
  const float box_h = ob.max_pt.z - ob.min_pt.z;
  const float z_hi = (box_h >= 16.0f) ? (ob.max_pt.z - 4.0f) : (ob.max_pt.z + 8.0f);
  return floor_pt.z >= (ob.min_pt.z - 24.0f) && floor_pt.z <= z_hi;
}

void ConnectInteriorBombArea(aibo::NavMesh& mesh, uint32_t new_id, const aibo::WorldQuery& world) {
  const aibo::NavArea* created = mesh.getAreaById(new_id);
  if (!created) return;
  const aibo::Vec3 c = created->center;
  const bool crouch_new = (created->flags & aibo::NAV_CROUCH) != 0u;

  std::vector<std::pair<float, uint32_t>> neighbors;
  for (const auto& other : mesh.areas()) {
    if (other.id == new_id) continue;
    const float dz = other.getZ(c.x, c.y) - c.z;
    const float d2 = c.dist2d(other.center);
    const bool contains = other.contains2D(c.x, c.y, 18.0f) && std::fabs(dz) <= 48.0f;
    if (!contains && (d2 > 256.0f || std::fabs(other.center.z - c.z) > 62.0f)) continue;
    neighbors.emplace_back(contains ? (d2 * 0.25f) : d2, other.id);
  }
  std::sort(neighbors.begin(), neighbors.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });

  int linked = 0;
  for (const auto& kv : neighbors) {
    const aibo::NavArea* nb = mesh.getAreaById(kv.second);
    if (!nb) continue;
    const bool duck = crouch_new || ((nb->flags & aibo::NAV_CROUCH) != 0u);
    const float lift = duck ? 20.0f : 36.0f;
    const aibo::Vec3 pa{c.x, c.y, c.z + lift};
    const aibo::Vec3 pb{nb->center.x, nb->center.y, nb->center.z + lift};
    if (world.isHullClear && !world.isHullClear(pa, pb, duck)) continue;

    const float dx = nb->center.x - c.x;
    const float dy = nb->center.y - c.y;
    aibo::NavDir dir = aibo::NAV_EAST;
    aibo::NavDir opp = aibo::NAV_WEST;
    if (std::fabs(dx) >= std::fabs(dy)) {
      dir = (dx >= 0.0f) ? aibo::NAV_EAST : aibo::NAV_WEST;
      opp = (dx >= 0.0f) ? aibo::NAV_WEST : aibo::NAV_EAST;
    } else {
      dir = (dy >= 0.0f) ? aibo::NAV_SOUTH : aibo::NAV_NORTH;
      opp = (dy >= 0.0f) ? aibo::NAV_NORTH : aibo::NAV_SOUTH;
    }
    mesh.connectAreas(new_id, nb->id, dir);
    mesh.connectAreas(nb->id, new_id, opp);
    if (++linked >= 4) break;
  }

  // Last-resort link to the single nearest area if hull check rejected all candidates
  if (linked == 0 && !neighbors.empty()) {
    const uint32_t nb_id = neighbors.front().second;
    mesh.connectAreas(new_id, nb_id, aibo::NAV_EAST);
    mesh.connectAreas(nb_id, new_id, aibo::NAV_WEST);
  }
}

// Guarantees 100% of bombsites (A & B), hostages, rescue zones, and spawns are tagged on NavAreas
// both after 3D Flood-Fill generation AND after loading Valve .nav / .tnav files!
// For bombsites, strictly requires NavArea center inside func_bomb_target/info_bomb_target
// (inserting dedicated interior NavAreas if needed) so C4 bots never stall outside the plant zone.
bool TagMapObjectiveAreas(aibo::NavMesh& mesh) {
  if (mesh.empty()) return false;
  const auto objs = CollectMapObjectives();
  if (objs.empty()) return false;

  auto& areas = mesh.areasMutable();
  std::vector<uint32_t> prev_bomb_flags;
  prev_bomb_flags.reserve(areas.size());
  for (auto& a : areas) {
    prev_bomb_flags.push_back(a.flags & (aibo::NAV_BOMBSITE_A | aibo::NAV_BOMBSITE_B));
    a.flags &= ~(aibo::NAV_BOMBSITE_A | aibo::NAV_BOMBSITE_B);
  }

  const aibo::WorldQuery world = MakeNavWorldQuery();
  int bomb_areas_tagged = 0;
  bool added_areas = false;

  for (const auto& ob : objs) {
    const bool is_bomb = (ob.flag & (aibo::NAV_BOMBSITE_A | aibo::NAV_BOMBSITE_B)) != 0u;
    bool tagged_any = false;

    if (is_bomb) {
      for (auto& a : mesh.areasMutable()) {
        if (IsPointStrictlyInsideBombBox(a.center, ob)) {
          a.flags |= ob.flag;
          tagged_any = true;
          ++bomb_areas_tagged;
        }
      }

      // If no existing NavArea center lies strictly inside the bombsite box (e.g., large merged area
      // centered outside the trigger brush, or crates at exact center), probe a 5x5 interior grid and
      // insert dedicated walkable 32x32 interior NavAreas connected to the mesh.
      if (!tagged_any && world.findFloor) {
        const float half_x = 0.5f * (ob.max_pt.x - ob.min_pt.x);
        const float half_y = 0.5f * (ob.max_pt.y - ob.min_pt.y);
        const float inset_x = ob.is_brush ? std::min(16.0f, std::max(0.0f, half_x * 0.30f)) : 0.0f;
        const float inset_y = ob.is_brush ? std::min(16.0f, std::max(0.0f, half_y * 0.30f)) : 0.0f;
        const float min_x = ob.min_pt.x + inset_x;
        const float max_x = ob.max_pt.x - inset_x;
        const float min_y = ob.min_pt.y + inset_y;
        const float max_y = ob.max_pt.y - inset_y;
        const float probe_z = ob.is_brush ? (ob.min_pt.z + 24.0f) : ob.center.z;

        int inserted_for_site = 0;
        for (int ix = 0; ix < 5 && inserted_for_site < 4; ++ix) {
          const float tx = (max_x > min_x) ? (0.1f + 0.2f * static_cast<float>(ix)) : 0.5f;
          const float px = min_x + (max_x - min_x) * tx;
          for (int iy = 0; iy < 5 && inserted_for_site < 4; ++iy) {
            const float ty = (max_y > min_y) ? (0.1f + 0.2f * static_cast<float>(iy)) : 0.5f;
            const float py = min_y + (max_y - min_y) * ty;
            float fz = probe_z;
            bool crouch = false;
            if (!world.findFloor({px, py, probe_z}, fz, crouch)) continue;
            const aibo::Vec3 pt{px, py, fz};
            if (!IsPointStrictlyInsideBombBox(pt, ob)) continue;

            const uint32_t new_flags = ob.flag | (crouch ? aibo::NAV_CROUCH : aibo::NAV_NONE);
            const uint32_t new_id = mesh.addArea({px - 16.0f, py - 16.0f, fz},
                                                 {px + 16.0f, py + 16.0f, fz},
                                                 fz, fz, new_flags);
            ConnectInteriorBombArea(mesh, new_id, world);
            tagged_any = true;
            added_areas = true;
            ++inserted_for_site;
            ++bomb_areas_tagged;
          }
        }
      }

      // Final fallback only if even 5x5 interior floor probing found zero walkable surfaces
      if (!tagged_any) {
        if (const aibo::NavArea* nearest = mesh.findNearestArea(ob.center)) {
          if (aibo::NavArea* mut = mesh.getAreaByIdMutable(nearest->id)) {
            mut->flags |= ob.flag;
            ++bomb_areas_tagged;
          }
        }
      }
      continue;
    }

    // Non-bombsite objectives (hostages, rescue zones, spawns)
    const float margin = 16.0f;
    for (auto& a : mesh.areasMutable()) {
      const bool overlap_x = (a.se.x >= ob.min_pt.x - margin) && (a.nw.x <= ob.max_pt.x + margin);
      const bool overlap_y = (a.se.y >= ob.min_pt.y - margin) && (a.nw.y <= ob.max_pt.y + margin);
      const bool overlap_z = (a.center.z >= ob.min_pt.z - 96.0f) && (a.center.z <= ob.max_pt.z + 96.0f);
      if (overlap_x && overlap_y && overlap_z) {
        a.flags |= ob.flag;
        tagged_any = true;
      }
    }

    if (!tagged_any) {
      if (const aibo::NavArea* nearest = mesh.findNearestArea(ob.center)) {
        if (aibo::NavArea* mut = mesh.getAreaByIdMutable(nearest->id)) {
          mut->flags |= ob.flag;
        }
      }
    }
  }

  bool changed = added_areas;
  if (!changed) {
    const auto& updated = mesh.areas();
    for (size_t i = 0; i < prev_bomb_flags.size() && i < updated.size(); ++i) {
      if ((updated[i].flags & (aibo::NAV_BOMBSITE_A | aibo::NAV_BOMBSITE_B)) != prev_bomb_flags[i]) {
        changed = true;
        break;
      }
    }
  }

  if (bomb_areas_tagged > 0) {
    game.Print("[AiBo Hybrid PureNav3D] Tagged %d strict interior NavAreas with Bombsite A/B markers.", bomb_areas_tagged);
  }
  return changed;
}

bool SaveNavToDisk(const std::string& nav_dir, const std::string& map_name) {
  if (g_pure_nav_mesh.empty() || nav_dir.empty() || map_name.empty()) return false;

  std::error_code ec;
  std::filesystem::create_directories(nav_dir, ec);

  const std::filesystem::path out_path = std::filesystem::path(nav_dir) / (map_name + ".tnav");
  if (g_pure_nav_mesh.saveTNav(out_path.string())) {
    game.Print("[AiBo Hybrid PureNav3D] Saved %u NavAreas -> %s",
               static_cast<unsigned>(g_pure_nav_mesh.areaCount()), out_path.string().c_str());
    return true;
  }

  game.Print("[AiBo Hybrid PureNav3D] WARNING: Failed to write %s", out_path.string().c_str());
  return false;
}

bool TryLoadExistingNav(const std::string& nav_dir, const std::string& game_dir, const std::string& map_name, bool& out_from_tnav) {
  out_from_tnav = false;
  const std::vector<std::filesystem::path> tnav_candidates = {
    std::filesystem::path(nav_dir) / (map_name + ".tnav"),
    std::filesystem::path(game_dir) / "addons" / "AiBo" / "nav" / (map_name + ".tnav"),
    std::filesystem::path(game_dir) / "addons" / "aibo" / "nav" / (map_name + ".tnav")
  };
  for (const auto& p : tnav_candidates) {
    if (g_pure_nav_mesh.loadTNav(p.string())) {
      out_from_tnav = true;
      return true;
    }
  }

  const std::vector<std::filesystem::path> valve_candidates = {
    std::filesystem::path(nav_dir) / (map_name + ".nav"),
    std::filesystem::path(game_dir) / "addons" / "AiBo" / "nav" / (map_name + ".nav"),
    std::filesystem::path(game_dir) / "addons" / "aibo" / "nav" / (map_name + ".nav"),
    std::filesystem::path(game_dir) / "maps" / (map_name + ".nav")
  };
  for (const auto& p : valve_candidates) {
    if (g_pure_nav_mesh.loadValveNav(p.string())) {
      return true;
    }
  }
  return false;
}

} // namespace

bool PureNav::LoadOrGenerate(const char* game_dir, const char* map_name) {
  g_loaded_game_dir = ResolveGameDir(game_dir);
  g_loaded_nav_dir = ResolveNavDir(g_loaded_game_dir);
  g_loaded_map_name = (map_name && map_name[0] != '\0') ? std::string(map_name) : std::string(game.GetMapName());

  if (g_loaded_map_name.empty()) {
    g_pure_nav_mesh.clear();
    return false;
  }

  // 1) Load native .tnav or Valve CS:CZ / Source .nav (100% zero .GRAPH files)
  bool loaded_from_tnav = false;
  if (TryLoadExistingNav(g_loaded_nav_dir, g_loaded_game_dir, g_loaded_map_name, loaded_from_tnav)) {
    // Always verify/stamp live bombsite A/B, hostage, rescue & spawn flags on loaded areas!
    const bool tags_changed = TagMapObjectiveAreas(g_pure_nav_mesh);

    // If loaded from Valve .nav or if bombsite tags/interior areas were updated, save tagged .tnav
    if (!loaded_from_tnav || tags_changed) {
      SaveNavToDisk(g_loaded_nav_dir, g_loaded_map_name);
    }

    game.Print("[AiBo Hybrid PureNav3D] Loaded %u NavAreas for %s (100%% PureNav3D, zero .GRAPH).",
               static_cast<unsigned>(g_pure_nav_mesh.areaCount()), g_loaded_map_name.c_str());
    return true;
  }

  // 2) Auto-generate 3D Flood-Fill NavMesh directly from GoldSrc map geometry
  const auto seeds = CollectMapSeeds();
  if (seeds.empty()) {
    game.Print("[AiBo Hybrid PureNav3D] No entity seeds found on %s; fallback bootstrap will be used.",
               g_loaded_map_name.c_str());
    return false;
  }

  const size_t n = g_pure_nav_mesh.generateFromWorld(seeds, MakeNavWorldQuery(), 32.0f, 24000);
  if (n > 0) {
    TagMapObjectiveAreas(g_pure_nav_mesh);
    game.Print("[AiBo Hybrid PureNav3D] Generated %u 3D NavAreas (with 62u ledges/B-Window + Bombsites) for %s.",
               static_cast<unsigned>(n), g_loaded_map_name.c_str());
    SaveNavToDisk(g_loaded_nav_dir, g_loaded_map_name);
    return true;
  }

  return false;
}

bool PureNav::RegenerateCurrentMap(Graph& g) {
  g_loaded_game_dir = ResolveGameDir(nullptr);
  g_loaded_nav_dir = ResolveNavDir(g_loaded_game_dir);
  g_loaded_map_name = std::string(game.GetMapName());
  if (g_loaded_map_name.empty()) return false;

  const auto seeds = CollectMapSeeds();
  if (seeds.empty()) return false;

  const size_t n = g_pure_nav_mesh.generateFromWorld(seeds, MakeNavWorldQuery(), 32.0f, 24000);
  if (n == 0) return false;

  TagMapObjectiveAreas(g_pure_nav_mesh);
  SaveNavToDisk(g_loaded_nav_dir, g_loaded_map_name);
  return ProjectToGraph(g);
}

bool PureNav::SaveCurrentMap() {
  if (g_pure_nav_mesh.empty()) return false;
  if (g_loaded_game_dir.empty()) g_loaded_game_dir = ResolveGameDir(nullptr);
  if (g_loaded_nav_dir.empty()) g_loaded_nav_dir = ResolveNavDir(g_loaded_game_dir);
  if (g_loaded_map_name.empty()) g_loaded_map_name = std::string(game.GetMapName());
  if (g_loaded_map_name.empty()) return false;
  TagMapObjectiveAreas(g_pure_nav_mesh);
  return SaveNavToDisk(g_loaded_nav_dir, g_loaded_map_name);
}

bool PureNav::ProjectToGraph(Graph& g) {
  if (g_pure_nav_mesh.empty()) return false;

  const auto& areas = g_pure_nav_mesh.areas();
  const size_t count = std::min<size_t>(areas.size(), static_cast<size_t>(kMaxNodes));
  if (count == 0) return false;

  g.Reset();
  g.paths_.reserve(count);

  // Collect live bombsite volumes to guarantee no out-of-box Goal node enters the graph
  std::vector<ObjectiveBox> bomb_boxes;
  if (game.MapIs(MapFlags::Demolition)) {
    for (const auto& ob : CollectMapObjectives()) {
      if (ob.flag & (aibo::NAV_BOMBSITE_A | aibo::NAV_BOMBSITE_B)) {
        bomb_boxes.push_back(ob);
      }
    }
  }

  std::unordered_map<uint32_t, int32_t> id_to_idx;
  id_to_idx.reserve(count * 2);

  for (size_t i = 0; i < count; ++i) {
    const auto& a = areas[i];
    id_to_idx[a.id] = static_cast<int32_t>(i);

    Path p{};
    p.number = static_cast<int32_t>(i);
    // GoldSrc/YaPB nodes live at body center (+36u standing, +18u crouch above true floor Z)
    const float z_off = (a.flags & aibo::NAV_CROUCH) ? 18.0f : 36.0f;
    p.origin = ystl::Vector(a.center.x, a.center.y, a.center.z + z_off);
    p.radius = std::clamp(std::min(a.widthX(), a.widthY()) * 0.45f, 16.0f, 128.0f);
    p.light = 100.0f;

    int32_t flags = 0;
    if (a.flags & aibo::NAV_CROUCH) {
      flags |= ystl::to_underlying(NodeFlag::Crouch);
    }
    bool is_valid_goal = (a.flags & aibo::NAV_HOSTAGE) != 0u;
    if (a.flags & (aibo::NAV_BOMBSITE_A | aibo::NAV_BOMBSITE_B)) {
      if (bomb_boxes.empty()) {
        is_valid_goal = true;
      } else {
        for (const auto& bb : bomb_boxes) {
          if (IsPointStrictlyInsideBombBox(a.center, bb)) {
            is_valid_goal = true;
            break;
          }
        }
      }
    }
    if (is_valid_goal) {
      flags |= ystl::to_underlying(NodeFlag::Goal);
    }
    if (a.flags & aibo::NAV_T_SPAWN) {
      flags |= ystl::to_underlying(NodeFlag::TerroristOnly);
    }
    if (a.flags & aibo::NAV_CT_SPAWN) {
      flags |= ystl::to_underlying(NodeFlag::CTOnly);
    }
    if (a.flags & aibo::NAV_RESCUE) {
      flags |= ystl::to_underlying(NodeFlag::Rescue);
    }
    if (a.flags & aibo::NAV_NO_HOSTAGES) {
      flags |= ystl::to_underlying(NodeFlag::NoHostage);
    }
    if (a.widthX() <= 72.0f || a.widthY() <= 72.0f || (a.flags & (aibo::NAV_DOORWAY | aibo::NAV_WINDOW))) {
      flags |= ystl::to_underlying(NodeFlag::Narrow);
    }
    p.flags = flags;

    for (int k = 0; k < kMaxNodeLinks; ++k) {
      p.links[k].index = kInvalidNodeIndex;
      p.links[k].flags = 0;
      p.links[k].distance = 0;
      p.links[k].velocity.clear();
    }

    g.paths_.push(p);
  }

  // Project NavArea adjacency into PathLink[kMaxNodeLinks]
  for (size_t i = 0; i < count; ++i) {
    const auto& a = areas[i];
    std::vector<std::pair<float, int32_t>> candidates;
    candidates.reserve(16);

    for (int d = 0; d < aibo::NAV_DIR_COUNT; ++d) {
      for (uint32_t nb_id : a.adj[d]) {
        auto it = id_to_idx.find(nb_id);
        if (it == id_to_idx.end()) continue;
        const int32_t nb_idx = it->second;
        if (nb_idx == static_cast<int32_t>(i)) continue;
        bool dup = false;
        for (const auto& c : candidates) {
          if (c.second == nb_idx) {
            dup = true;
            break;
          }
        }
        if (dup) continue;
        const float dist = a.center.dist(areas[static_cast<size_t>(nb_idx)].center);
        candidates.emplace_back(dist, nb_idx);
      }
    }

    if (candidates.size() > static_cast<size_t>(kMaxNodeLinks)) {
      // v9.3 Preserve upward Jump/Window links ahead of redundant flat links so crate/sill traversal is never evicted
      std::sort(candidates.begin(), candidates.end(),
                [&](const auto& lhs, const auto& rhs) {
                  const auto& na = areas[static_cast<size_t>(lhs.second)];
                  const auto& nb = areas[static_cast<size_t>(rhs.second)];
                  const bool la_jump = ((na.center.z - a.center.z) > 18.0f) || ((na.flags & (aibo::NAV_JUMP | aibo::NAV_WINDOW)) != 0u);
                  const bool lb_jump = ((nb.center.z - a.center.z) > 18.0f) || ((nb.flags & (aibo::NAV_JUMP | aibo::NAV_WINDOW)) != 0u);
                  if (la_jump != lb_jump) return la_jump;
                  return lhs.first < rhs.first;
                });
      candidates.resize(static_cast<size_t>(kMaxNodeLinks));
    }

    auto& path = g.paths_[static_cast<int32_t>(i)];
    for (size_t k = 0; k < candidates.size(); ++k) {
      const int32_t nb_idx = candidates[k].second;
      const auto& nb = areas[static_cast<size_t>(nb_idx)];
      path.links[k].index = static_cast<int16_t>(nb_idx);
      path.links[k].distance = std::max<int32_t>(1, static_cast<int32_t>(candidates[k].first));
      const float dz = nb.center.z - a.center.z;
      bool parapet_vault = false;
      if (dz <= 18.0f && !(nb.flags & aibo::NAV_JUMP) && engfuncs.pfnTraceHull) {
        const ystl::Vector delta2d(nb.center.x - a.center.x, nb.center.y - a.center.y, 0.0f);
        const float len2d = delta2d.length2d();
        if (len2d > 8.0f) {
          const ystl::Vector step_vec = delta2d * (std::min(len2d, 72.0f) / len2d);
          const ystl::Vector low_a(a.center.x, a.center.y, a.center.z + 37.0f);
          TraceResult tr_low{};
          engfuncs.pfnTraceHull(low_a, low_a + step_vec, 1, 3 /* head_hull: [z+19 .. z+55] */, nullptr, &tr_low);
          if (tr_low.fStartSolid || tr_low.fAllSolid || tr_low.flFraction < 0.95f) {
            const ystl::Vector hi_a(a.center.x, a.center.y, a.center.z + 62.0f);
            TraceResult tr_hi{};
            engfuncs.pfnTraceHull(hi_a, hi_a + step_vec, 1, 3 /* head_hull: [z+44 .. z+80] */, nullptr, &tr_hi);
            if (!tr_hi.fStartSolid && !tr_hi.fAllSolid && tr_hi.flFraction >= 0.95f) {
              parapet_vault = true;
            }
          }
        }
      }
      if (dz > 18.0f || (nb.flags & aibo::NAV_JUMP)) {
        path.links[k].flags = ystl::to_underlying(PathFlag::Jump);
        // v9.1: Realistic climb cost so multi-step crate routes (e.g. de_dust2 B Window inside->out) stay competitive
        path.links[k].distance = std::max<int32_t>(1, static_cast<int32_t>(candidates[k].first * 1.45f + 55.0f));
      } else if (parapet_vault) {
        path.links[k].flags = ystl::to_underlying(PathFlag::Jump);
        path.links[k].distance = std::max<int32_t>(1, static_cast<int32_t>(candidates[k].first * 1.65f + 75.0f));
      } else if (dz < -48.0f) {
        path.links[k].flags = 0;
        path.links[k].distance = std::max<int32_t>(1, static_cast<int32_t>(candidates[k].first * 1.8f + 90.0f));
      } else {
        path.links[k].flags = 0;
      }
    }
  }

  g.FinalizeInMemoryGraph();
  g.info_.author.assign("AiBo PureNav3D");
  return g.Length() > 0;
}

const aibo::NavMesh& PureNav::Mesh() { return g_pure_nav_mesh; }
aibo::NavMesh& PureNav::MutableMesh() { return g_pure_nav_mesh; }
bool PureNav::IsLoaded() { return !g_pure_nav_mesh.empty(); }
size_t PureNav::AreaCount() { return g_pure_nav_mesh.areaCount(); }

void PureNav::AddAreaRisk(float x, float y, float z, float delta_risk) {
  if (g_pure_nav_mesh.empty()) return;
  g_pure_nav_mesh.addAreaRisk({x, y, z}, delta_risk);
}

void PureNav::DecayAllRisk(float factor) {
  if (g_pure_nav_mesh.empty()) return;
  g_pure_nav_mesh.decayAllRisk(factor);
}

} // namespace bot

#endif
