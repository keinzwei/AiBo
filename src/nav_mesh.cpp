#include "nav_mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace aibo {

namespace {

inline float clampf(float v, float lo, float hi) noexcept {
  return v < lo ? lo : (v > hi ? hi : v);
}

inline float triArea2D(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
  // Positive when (a -> b -> c) turns counter-clockwise (left), negative when clockwise (right)
  const float ax = b.x - a.x;
  const float ay = b.y - a.y;
  const float bx = c.x - a.x;
  const float by = c.y - a.y;
  return ax * by - ay * bx;
}

template <typename T>
bool readPod(std::ifstream& in, T& out) {
  return static_cast<bool>(in.read(reinterpret_cast<char*>(&out), sizeof(T)));
}

template <typename T>
bool writePod(std::ofstream& out, const T& val) {
  return static_cast<bool>(out.write(reinterpret_cast<const char*>(&val), sizeof(T)));
}

struct GridKey {
  int gx;
  int gy;
  int gz;
  bool operator==(const GridKey& o) const noexcept {
    return gx == o.gx && gy == o.gy && gz == o.gz;
  }
};

struct GridKeyHash {
  size_t operator()(const GridKey& k) const noexcept {
    size_t h1 = std::hash<int>{}(k.gx);
    size_t h2 = std::hash<int>{}(k.gy);
    size_t h3 = std::hash<int>{}(k.gz);
    return h1 ^ (h2 * 2654435761u) ^ (h3 * 40503u);
  }
};

struct FloodCell {
  int gx{0};
  int gy{0};
  float z{0.0f};
  uint32_t flags{NAV_NONE};
  bool merged{false};
};

} // namespace

float NavArea::getZ(float x, float y) const noexcept {
  const float dx = se.x - nw.x;
  const float dy = se.y - nw.y;
  const float u = dx > 1e-4f ? clampf((x - nw.x) / dx, 0.0f, 1.0f) : 0.5f;
  const float v = dy > 1e-4f ? clampf((y - nw.y) / dy, 0.0f, 1.0f) : 0.5f;
  const float z_top = nw.z + (ne_z - nw.z) * u;
  const float z_bot = sw_z + (se.z - sw_z) * u;
  return z_top + (z_bot - z_top) * v;
}

bool NavArea::contains2D(float x, float y, float margin) const noexcept {
  return x >= (nw.x - margin) && x <= (se.x + margin) &&
         y >= (nw.y - margin) && y <= (se.y + margin);
}

Vec3 NavArea::clampPoint(const Vec3& p, float inset) const noexcept {
  const float ix = std::min(inset, std::max(0.0f, widthX() * 0.45f));
  const float iy = std::min(inset, std::max(0.0f, widthY() * 0.45f));
  const float cx = clampf(p.x, nw.x + ix, se.x - ix);
  const float cy = clampf(p.y, nw.y + iy, se.y - iy);
  return {cx, cy, getZ(cx, cy)};
}

void NavMesh::clear() {
  areas_.clear();
  places_.clear();
  next_id_ = 1;
}

int NavMesh::indexOfId(uint32_t id) const noexcept {
  for (size_t i = 0; i < areas_.size(); ++i) {
    if (areas_[i].id == id) return static_cast<int>(i);
  }
  return -1;
}

uint32_t NavMesh::addArea(const Vec3& nw, const Vec3& se, float ne_z, float sw_z, uint32_t flags) {
  NavArea a;
  a.id = next_id_++;
  a.nw = {std::min(nw.x, se.x), std::min(nw.y, se.y), nw.z};
  a.se = {std::max(nw.x, se.x), std::max(nw.y, se.y), se.z};
  a.ne_z = ne_z;
  a.sw_z = sw_z;
  a.flags = flags;
  a.center = {
    0.5f * (a.nw.x + a.se.x),
    0.5f * (a.nw.y + a.se.y),
    0.25f * (a.nw.z + a.se.z + a.ne_z + a.sw_z)
  };
  areas_.push_back(std::move(a));
  return areas_.back().id;
}

bool NavMesh::connectAreas(uint32_t from_id, uint32_t to_id, NavDir dir) {
  if (from_id == to_id || dir >= NAV_DIR_COUNT) return false;
  NavArea* src = getAreaByIdMutable(from_id);
  if (!src || !getAreaById(to_id)) return false;
  auto& list = src->adj[dir];
  if (std::find(list.begin(), list.end(), to_id) == list.end()) {
    list.push_back(to_id);
  }
  return true;
}

void NavMesh::autoConnectTouchingAreas(float max_step_up, float max_drop_down, const WorldQuery* world) {
  constexpr float kEdgeEps = 6.0f;
  constexpr float kMinOverlap = 16.0f; // v9.1: allow narrow 32u crate ledges & window sills to connect cleanly

  auto isPortalPassable3D = [&](const Vec3& p_from, const Vec3& p_to, float dz, bool crouch) -> bool {
    if (!world || !world->isHullClear) return true;
    const float lift = (dz > 18.0f) ? (dz + (crouch ? 19.0f : 22.0f)) : (crouch ? 20.0f : 36.0f);
    const Vec3 a3{p_from.x, p_from.y, p_from.z + lift};
    const Vec3 b3{p_to.x, p_to.y, p_to.z + (crouch ? 19.0f : 36.0f)};
    if (world->isHullClear(a3, b3, crouch || dz > 18.0f)) return true;
    // v9.1: Retry with head_hull at destination crouch height (+19u) for low-lintel crouch windows (e.g. de_dust2 B Window)
    if (dz > 18.0f) {
      const Vec3 a_win{p_from.x, p_from.y, p_to.z + 19.0f};
      const Vec3 b_win{p_to.x, p_to.y, p_to.z + 19.0f};
      if (world->isHullClear(a_win, b_win, true)) return true;
    }
    if (dz <= 18.0f) {
      const float top_z = std::max(p_from.z, p_to.z) + 58.0f;
      if (world->isHullClear({p_from.x, p_from.y, top_z}, {p_to.x, p_to.y, top_z}, true)) return true;
    }
    return false;
  };

  for (size_t i = 0; i < areas_.size(); ++i) {
    for (size_t j = 0; j < areas_.size(); ++j) {
      if (i == j) continue;
      const NavArea& a = areas_[i];
      const NavArea& b = areas_[j];
      const bool crouch = ((a.flags | b.flags) & NAV_CROUCH) != 0u;

      // Check East (+X)
      if (std::fabs(a.se.x - b.nw.x) <= kEdgeEps) {
        const float y0 = std::max(a.nw.y, b.nw.y);
        const float y1 = std::min(a.se.y, b.se.y);
        if (y1 - y0 >= kMinOverlap) {
          const float ym = 0.5f * (y0 + y1);
          const float za = a.getZ(a.se.x - 16.0f, ym);
          const float zb = b.getZ(b.nw.x + 16.0f, ym);
          const float dz = zb - za;
          if (dz <= max_step_up && dz >= -max_drop_down &&
              isPortalPassable3D({a.se.x - 16.0f, ym, za}, {b.nw.x + 16.0f, ym, zb}, dz, crouch)) {
            connectAreas(a.id, b.id, NAV_EAST);
          }
        }
      }
      // Check West (-X)
      if (std::fabs(a.nw.x - b.se.x) <= kEdgeEps) {
        const float y0 = std::max(a.nw.y, b.nw.y);
        const float y1 = std::min(a.se.y, b.se.y);
        if (y1 - y0 >= kMinOverlap) {
          const float ym = 0.5f * (y0 + y1);
          const float za = a.getZ(a.nw.x + 16.0f, ym);
          const float zb = b.getZ(b.se.x - 16.0f, ym);
          const float dz = zb - za;
          if (dz <= max_step_up && dz >= -max_drop_down &&
              isPortalPassable3D({a.nw.x + 16.0f, ym, za}, {b.se.x - 16.0f, ym, zb}, dz, crouch)) {
            connectAreas(a.id, b.id, NAV_WEST);
          }
        }
      }
      // Check South (+Y)
      if (std::fabs(a.se.y - b.nw.y) <= kEdgeEps) {
        const float x0 = std::max(a.nw.x, b.nw.x);
        const float x1 = std::min(a.se.x, b.se.x);
        if (x1 - x0 >= kMinOverlap) {
          const float xm = 0.5f * (x0 + x1);
          const float za = a.getZ(xm, a.se.y - 16.0f);
          const float zb = b.getZ(xm, b.nw.y + 16.0f);
          const float dz = zb - za;
          if (dz <= max_step_up && dz >= -max_drop_down &&
              isPortalPassable3D({xm, a.se.y - 16.0f, za}, {xm, b.nw.y + 16.0f, zb}, dz, crouch)) {
            connectAreas(a.id, b.id, NAV_SOUTH);
          }
        }
      }
      // Check North (-Y)
      if (std::fabs(a.nw.y - b.se.y) <= kEdgeEps) {
        const float x0 = std::max(a.nw.x, b.nw.x);
        const float x1 = std::min(a.se.x, b.se.x);
        if (x1 - x0 >= kMinOverlap) {
          const float xm = 0.5f * (x0 + x1);
          const float za = a.getZ(xm, a.nw.y + 16.0f);
          const float zb = b.getZ(xm, b.se.y - 16.0f);
          const float dz = zb - za;
          if (dz <= max_step_up && dz >= -max_drop_down &&
              isPortalPassable3D({xm, a.nw.y + 16.0f, za}, {xm, b.se.y - 16.0f, zb}, dz, crouch)) {
            connectAreas(a.id, b.id, NAV_NORTH);
          }
        }
      }
    }
  }
}

bool NavMesh::saveTNav(const std::string& path) const {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;

  const uint32_t magic = kTNavMagic;
  const uint32_t version = kTNavVersion;
  const uint32_t count = static_cast<uint32_t>(areas_.size());
  if (!writePod(out, magic) || !writePod(out, version) || !writePod(out, count)) {
    return false;
  }

  for (const auto& a : areas_) {
    writePod(out, a.id);
    writePod(out, a.nw.x);
    writePod(out, a.nw.y);
    writePod(out, a.nw.z);
    writePod(out, a.se.x);
    writePod(out, a.se.y);
    writePod(out, a.se.z);
    writePod(out, a.ne_z);
    writePod(out, a.sw_z);
    writePod(out, a.flags);
    writePod(out, a.place_id);
    for (int d = 0; d < NAV_DIR_COUNT; ++d) {
      const uint16_t n = static_cast<uint16_t>(a.adj[d].size());
      writePod(out, n);
      for (uint32_t tid : a.adj[d]) {
        writePod(out, tid);
      }
    }
  }
  return static_cast<bool>(out);
}

bool NavMesh::loadTNav(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;

  uint32_t magic = 0, version = 0, count = 0;
  if (!readPod(in, magic) || !readPod(in, version) || !readPod(in, count)) return false;
  if (magic != kTNavMagic || version != kTNavVersion || count > 65536u) return false;

  clear();
  areas_.reserve(count);
  uint32_t max_id = 0;
  for (uint32_t i = 0; i < count; ++i) {
    NavArea a;
    if (!readPod(in, a.id) ||
        !readPod(in, a.nw.x) || !readPod(in, a.nw.y) || !readPod(in, a.nw.z) ||
        !readPod(in, a.se.x) || !readPod(in, a.se.y) || !readPod(in, a.se.z) ||
        !readPod(in, a.ne_z) || !readPod(in, a.sw_z) ||
        !readPod(in, a.flags) || !readPod(in, a.place_id)) {
      clear();
      return false;
    }
    a.center = {
      0.5f * (a.nw.x + a.se.x),
      0.5f * (a.nw.y + a.se.y),
      0.25f * (a.nw.z + a.se.z + a.ne_z + a.sw_z)
    };
    for (int d = 0; d < NAV_DIR_COUNT; ++d) {
      uint16_t n = 0;
      if (!readPod(in, n)) {
        clear();
        return false;
      }
      a.adj[d].resize(n);
      for (uint16_t k = 0; k < n; ++k) {
        if (!readPod(in, a.adj[d][k])) {
          clear();
          return false;
        }
      }
    }
    max_id = std::max(max_id, a.id);
    areas_.push_back(std::move(a));
  }
  next_id_ = max_id + 1;
  return !areas_.empty();
}

bool NavMesh::loadValveNav(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;

  uint32_t magic = 0, version = 0;
  if (!readPod(in, magic) || !readPod(in, version)) return false;
  if (magic != kValveNavMagic || version < 1u || version > 16u) return false;

  if (version >= 10u) {
    uint32_t sub_version = 0;
    if (!readPod(in, sub_version)) return false;
  }
  if (version >= 4u) {
    uint32_t bsp_size = 0;
    if (!readPod(in, bsp_size)) return false;
  }
  if (version >= 14u) {
    uint8_t is_analyzed = 0;
    if (!readPod(in, is_analyzed)) return false;
  }

  clear();

  // Place dictionary (version >= 5)
  if (version >= 5u) {
    uint16_t place_count = 0;
    if (!readPod(in, place_count)) return false;
    places_.reserve(place_count);
    for (uint16_t i = 0; i < place_count; ++i) {
      uint16_t len = 0;
      if (!readPod(in, len)) return false;
      std::string name(len, '\0');
      if (len > 0 && !in.read(name.data(), len)) return false;
      while (!name.empty() && name.back() == '\0') name.pop_back();
      places_.push_back(std::move(name));
    }
    if (version > 11u) {
      uint8_t has_unnamed = 0;
      if (!readPod(in, has_unnamed)) return false;
    }
  }

  uint32_t area_count = 0;
  if (!readPod(in, area_count) || area_count == 0u || area_count > 65536u) {
    clear();
    return false;
  }

  areas_.reserve(area_count);
  uint32_t max_id = 0;

  for (uint32_t i = 0; i < area_count; ++i) {
    NavArea a;
    if (!readPod(in, a.id)) { clear(); return false; }

    if (version <= 8u) {
      uint8_t flags8 = 0;
      if (!readPod(in, flags8)) { clear(); return false; }
      a.flags = flags8;
    } else if (version < 13u) {
      uint16_t flags16 = 0;
      if (!readPod(in, flags16)) { clear(); return false; }
      a.flags = flags16;
    } else {
      if (!readPod(in, a.flags)) { clear(); return false; }
    }

    if (!readPod(in, a.nw.x) || !readPod(in, a.nw.y) || !readPod(in, a.nw.z) ||
        !readPod(in, a.se.x) || !readPod(in, a.se.y) || !readPod(in, a.se.z) ||
        !readPod(in, a.ne_z) || !readPod(in, a.sw_z)) {
      clear();
      return false;
    }

    a.center = {
      0.5f * (a.nw.x + a.se.x),
      0.5f * (a.nw.y + a.se.y),
      0.25f * (a.nw.z + a.se.z + a.ne_z + a.sw_z)
    };

    // Directional connections
    for (int d = 0; d < NAV_DIR_COUNT; ++d) {
      uint32_t conn_count = 0;
      if (!readPod(in, conn_count) || conn_count > 2048u) { clear(); return false; }
      a.adj[d].resize(conn_count);
      for (uint32_t k = 0; k < conn_count; ++k) {
        if (!readPod(in, a.adj[d][k])) { clear(); return false; }
      }
    }

    // Hiding spots (skip cleanly)
    uint8_t hiding_count = 0;
    if (!readPod(in, hiding_count)) { clear(); return false; }
    for (uint8_t h = 0; h < hiding_count; ++h) {
      uint32_t hid = 0;
      float hx = 0, hy = 0, hz = 0;
      uint8_t hflags = 0;
      if (!readPod(in, hid) || !readPod(in, hx) || !readPod(in, hy) || !readPod(in, hz) || !readPod(in, hflags)) {
        clear();
        return false;
      }
    }

    // Approach areas (v1-v14)
    if (version < 15u) {
      uint8_t approach_count = 0;
      if (!readPod(in, approach_count)) { clear(); return false; }
      for (uint8_t ap = 0; ap < approach_count; ++ap) {
        uint32_t here = 0, prev = 0, next = 0;
        uint8_t prev_how = 0, next_how = 0;
        if (!readPod(in, here) || !readPod(in, prev) || !readPod(in, prev_how) ||
            !readPod(in, next) || !readPod(in, next_how)) {
          clear();
          return false;
        }
      }
    }

    // Encounter paths
    uint32_t enc_count = 0;
    if (!readPod(in, enc_count) || enc_count > 8192u) { clear(); return false; }
    for (uint32_t e = 0; e < enc_count; ++e) {
      uint32_t from_id = 0, to_id = 0;
      uint8_t from_dir = 0, to_dir = 0, spot_count = 0;
      if (!readPod(in, from_id) || !readPod(in, from_dir) ||
          !readPod(in, to_id) || !readPod(in, to_dir) || !readPod(in, spot_count)) {
        clear();
        return false;
      }
      for (uint8_t s = 0; s < spot_count; ++s) {
        uint32_t order_id = 0;
        uint8_t t = 0;
        if (!readPod(in, order_id) || !readPod(in, t)) { clear(); return false; }
      }
    }

    // Place ID (version >= 5)
    if (version >= 5u) {
      if (!readPod(in, a.place_id)) { clear(); return false; }
    }

    // Ladder connections (version >= 7)
    if (version >= 7u) {
      for (int ld = 0; ld < 2; ++ld) {
        uint32_t lc = 0;
        if (!readPod(in, lc) || lc > 512u) { clear(); return false; }
        in.seekg(static_cast<std::streamoff>(lc * sizeof(uint32_t)), std::ios::cur);
      }
    }

    // Earliest occupy times (version >= 8)
    if (version >= 8u) {
      float occ[2]{};
      if (!readPod(in, occ[0]) || !readPod(in, occ[1])) { clear(); return false; }
    }

    // Light intensities (version >= 11)
    if (version >= 11u) {
      float lights[4]{};
      if (!in.read(reinterpret_cast<char*>(lights), sizeof(lights))) { clear(); return false; }
    }

    // Visible areas (version >= 16)
    if (version >= 16u) {
      uint32_t vis_count = 0;
      if (!readPod(in, vis_count)) { clear(); return false; }
      in.seekg(static_cast<std::streamoff>(vis_count * (sizeof(uint32_t) + sizeof(uint8_t))), std::ios::cur);
      uint32_t inherit_id = 0;
      if (!readPod(in, inherit_id)) { clear(); return false; }
    }

    max_id = std::max(max_id, a.id);
    areas_.push_back(std::move(a));
  }

  next_id_ = max_id + 1;
  return !areas_.empty();
}

bool NavMesh::loadMapNav(const std::string& base_dir, const std::string& map_name) {
  // 1) Prefer fast native .tnav
  if (loadTNav(base_dir + "/addons/aibo/nav/" + map_name + ".tnav")) return true;
  // 2) Fallback to Valve CS:CZ / Source .nav in addons/aibo/nav or maps/
  if (loadValveNav(base_dir + "/addons/aibo/nav/" + map_name + ".nav")) return true;
  if (loadValveNav(base_dir + "/maps/" + map_name + ".nav")) return true;
  return false;
}

size_t NavMesh::generateFromWorld(const std::vector<NavSeed>& seeds,
                                  const WorldQuery& world,
                                  float cell_size,
                                  size_t max_cells) {
  clear();
  if (seeds.empty() || !world.findFloor || !world.isHullClear || cell_size < 16.0f) return 0;

  std::unordered_map<GridKey, FloodCell, GridKeyHash> cells;
  std::queue<GridKey> q;

  auto quantizeZ = [](float z) -> int {
    return static_cast<int>(std::floor(z / 48.0f));
  };

  for (const auto& seed : seeds) {
    float fz = seed.pos.z;
    bool crouch = false;
    if (!world.findFloor(seed.pos, fz, crouch)) continue;
    const int gx = static_cast<int>(std::floor(seed.pos.x / cell_size));
    const int gy = static_cast<int>(std::floor(seed.pos.y / cell_size));
    const GridKey key{gx, gy, quantizeZ(fz)};
    auto it = cells.find(key);
    if (it == cells.end()) {
      FloodCell fc;
      fc.gx = gx;
      fc.gy = gy;
      fc.z = fz;
      fc.flags = seed.tag_flags | (crouch ? NAV_CROUCH : NAV_NONE);
      cells.emplace(key, fc);
      q.push(key);
    } else {
      it->second.flags |= seed.tag_flags;
    }
  }

  static constexpr int kDx[4] = {0, 1, 0, -1};
  static constexpr int kDy[4] = {-1, 0, 1, 0};

  while (!q.empty() && cells.size() < max_cells) {
    const GridKey cur_key = q.front();
    q.pop();
    const FloodCell cur = cells[cur_key];
    const Vec3 cur_pos{
      (cur.gx + 0.5f) * cell_size,
      (cur.gy + 0.5f) * cell_size,
      cur.z + 36.0f
    };

    for (int d = 0; d < 4; ++d) {
      const int nx = cur.gx + kDx[d];
      const int ny = cur.gy + kDy[d];
      const Vec3 probe{(nx + 0.5f) * cell_size, (ny + 0.5f) * cell_size, cur.z + 18.0f};
      float nfz = 0.0f;
      bool crouch = false;
      if (!world.findFloor(probe, nfz, crouch)) continue;
      const float dz = nfz - cur.z;
      if (dz > 62.0f || dz < -96.0f) continue;

      const bool needs_jump = (dz > 18.0f);
      const Vec3 lifted_start{cur_pos.x, cur_pos.y, cur.z + (needs_jump ? (dz + (crouch ? 19.0f : 22.0f)) : (crouch ? 20.0f : 36.0f))};
      const Vec3 nxt_pos{probe.x, probe.y, nfz + (crouch ? 19.0f : 36.0f)};
      bool step_clear = world.isHullClear(lifted_start, nxt_pos, crouch || needs_jump);
      if (!step_clear && needs_jump) {
        // v9.1: Crouch-window lintel fallback (head_hull cleanly entering window sill at nfz + 19u)
        const Vec3 win_start{cur_pos.x, cur_pos.y, nfz + 19.0f};
        const Vec3 win_end{probe.x, probe.y, nfz + 19.0f};
        step_clear = world.isHullClear(win_start, win_end, true);
      }
      if (!step_clear) continue;

      const GridKey nkey{nx, ny, quantizeZ(nfz)};
      if (cells.find(nkey) == cells.end()) {
        FloodCell fc;
        fc.gx = nx;
        fc.gy = ny;
        fc.z = nfz;
        fc.flags = (crouch ? NAV_CROUCH : NAV_NONE) | (needs_jump ? NAV_JUMP : NAV_NONE);
        cells.emplace(nkey, fc);
        q.push(nkey);
        if (cells.size() >= max_cells) break;
      }
    }
  }

  // Greedy maximal rectangle merging per Z-layer for ultra-clean NavAreas
  std::vector<GridKey> sorted_keys;
  sorted_keys.reserve(cells.size());
  for (const auto& kv : cells) sorted_keys.push_back(kv.first);
  std::sort(sorted_keys.begin(), sorted_keys.end(), [](const GridKey& a, const GridKey& b) {
    if (a.gz != b.gz) return a.gz < b.gz;
    if (a.gy != b.gy) return a.gy < b.gy;
    return a.gx < b.gx;
  });

  constexpr float kMaxMergeDz = 8.0f;
  constexpr int kMaxRectCells = 6; // Keep areas crisp for tactical cover/risk resolution

  for (const auto& k : sorted_keys) {
    auto it = cells.find(k);
    if (it == cells.end() || it->second.merged) continue;

    const float base_z = it->second.z;
    const uint32_t base_flags = it->second.flags;

    // Expand +X
    int max_x = k.gx;
    while (max_x - k.gx + 1 < kMaxRectCells) {
      auto nxt = cells.find({max_x + 1, k.gy, k.gz});
      if (nxt == cells.end() || nxt->second.merged ||
          std::fabs(nxt->second.z - base_z) > kMaxMergeDz ||
          nxt->second.flags != base_flags) {
        break;
      }
      const Vec3 pa{(max_x + 0.5f) * cell_size, (k.gy + 0.5f) * cell_size, base_z + 36.0f};
      const Vec3 pb{(max_x + 1.5f) * cell_size, (k.gy + 0.5f) * cell_size, nxt->second.z + 36.0f};
      if (!world.isHullClear(pa, pb, (base_flags & NAV_CROUCH) != 0u)) break;
      ++max_x;
    }

    // Expand +Y across [k.gx, max_x]
    int max_y = k.gy;
    while (max_y - k.gy + 1 < kMaxRectCells) {
      bool row_ok = true;
      for (int x = k.gx; x <= max_x; ++x) {
        auto nxt = cells.find({x, max_y + 1, k.gz});
        if (nxt == cells.end() || nxt->second.merged ||
            std::fabs(nxt->second.z - base_z) > kMaxMergeDz ||
            nxt->second.flags != base_flags) {
          row_ok = false;
          break;
        }
        const Vec3 pa{(x + 0.5f) * cell_size, (max_y + 0.5f) * cell_size, base_z + 36.0f};
        const Vec3 pb{(x + 0.5f) * cell_size, (max_y + 1.5f) * cell_size, nxt->second.z + 36.0f};
        if (!world.isHullClear(pa, pb, (base_flags & NAV_CROUCH) != 0u)) {
          row_ok = false;
          break;
        }
      }
      if (!row_ok) break;
      ++max_y;
    }

    float z_sum = 0.0f;
    int z_cnt = 0;
    for (int y = k.gy; y <= max_y; ++y) {
      for (int x = k.gx; x <= max_x; ++x) {
        auto& c = cells[{x, y, k.gz}];
        c.merged = true;
        z_sum += c.z;
        ++z_cnt;
      }
    }
    const float avg_z = z_cnt > 0 ? (z_sum / static_cast<float>(z_cnt)) : base_z;
    const Vec3 nw{k.gx * cell_size, k.gy * cell_size, avg_z};
    const Vec3 se{(max_x + 1) * cell_size, (max_y + 1) * cell_size, avg_z};
    addArea(nw, se, avg_z, avg_z, base_flags);
  }

  autoConnectTouchingAreas(62.0f, 96.0f, &world);
  return areas_.size();
}

const NavArea* NavMesh::getAreaById(uint32_t id) const noexcept {
  const int idx = indexOfId(id);
  return idx >= 0 ? &areas_[static_cast<size_t>(idx)] : nullptr;
}

NavArea* NavMesh::getAreaByIdMutable(uint32_t id) noexcept {
  const int idx = indexOfId(id);
  return idx >= 0 ? &areas_[static_cast<size_t>(idx)] : nullptr;
}

const NavArea* NavMesh::findAreaAt(const Vec3& pos, float z_tolerance) const noexcept {
  const NavArea* best = nullptr;
  float best_dz = std::numeric_limits<float>::max();
  for (const auto& a : areas_) {
    if (!a.contains2D(pos.x, pos.y, 2.0f)) continue;
    const float dz = std::fabs(a.getZ(pos.x, pos.y) - pos.z);
    if (dz <= z_tolerance && dz < best_dz) {
      best_dz = dz;
      best = &a;
    }
  }
  return best;
}

const NavArea* NavMesh::findNearestArea(const Vec3& pos) const noexcept {
  if (const NavArea* exact = findAreaAt(pos, 128.0f)) return exact;
  const NavArea* best = nullptr;
  float best_d2 = std::numeric_limits<float>::max();
  for (const auto& a : areas_) {
    const Vec3 c = a.clampPoint(pos, 0.0f);
    const float d2 = (c - pos).lengthSq();
    if (d2 < best_d2) {
      best_d2 = d2;
      best = &a;
    }
  }
  return best;
}

const NavArea* NavMesh::findTaggedArea(uint32_t flag_mask, const Vec3& near_pos) const noexcept {
  const NavArea* best = nullptr;
  float best_d2 = std::numeric_limits<float>::max();
  for (const auto& a : areas_) {
    if ((a.flags & flag_mask) == 0u) continue;
    const float d2 = (a.center - near_pos).lengthSq();
    if (d2 < best_d2) {
      best_d2 = d2;
      best = &a;
    }
  }
  return best;
}

void NavMesh::addAreaRisk(const Vec3& pos, float delta_risk) {
  if (const NavArea* a = findNearestArea(pos)) {
    if (NavArea* m = getAreaByIdMutable(a->id)) {
      m->tactical_risk = clampf(m->tactical_risk + delta_risk, 0.0f, 5.0f);
    }
  }
}

void NavMesh::decayAllRisk(float factor) {
  for (auto& a : areas_) {
    a.tactical_risk *= factor;
    if (a.tactical_risk < 0.02f) a.tactical_risk = 0.0f;
  }
}

bool NavMesh::computePortal(const NavArea& a, const NavArea& b, float inset, NavPortal& out_portal) noexcept {
  constexpr float kEps = 12.0f;
  Vec3 p0{}, p1{};
  bool found = false;

  // Vertical shared edge (East/West)
  if (std::fabs(a.se.x - b.nw.x) <= kEps || std::fabs(a.nw.x - b.se.x) <= kEps) {
    const float x = (std::fabs(a.se.x - b.nw.x) <= kEps) ? 0.5f * (a.se.x + b.nw.x)
                                                         : 0.5f * (a.nw.x + b.se.x);
    const float y_lo = std::max(a.nw.y, b.nw.y);
    const float y_hi = std::min(a.se.y, b.se.y);
    if (y_hi > y_lo) {
      const float margin = std::min(inset, (y_hi - y_lo) * 0.42f);
      const float ya = y_lo + margin;
      const float yb = y_hi - margin;
      p0 = {x, ya, 0.5f * (a.getZ(x, ya) + b.getZ(x, ya))};
      p1 = {x, yb, 0.5f * (a.getZ(x, yb) + b.getZ(x, yb))};
      found = true;
    }
  }

  // Horizontal shared edge (North/South)
  if (!found && (std::fabs(a.se.y - b.nw.y) <= kEps || std::fabs(a.nw.y - b.se.y) <= kEps)) {
    const float y = (std::fabs(a.se.y - b.nw.y) <= kEps) ? 0.5f * (a.se.y + b.nw.y)
                                                         : 0.5f * (a.nw.y + b.se.y);
    const float x_lo = std::max(a.nw.x, b.nw.x);
    const float x_hi = std::min(a.se.x, b.se.x);
    if (x_hi > x_lo) {
      const float margin = std::min(inset, (x_hi - x_lo) * 0.42f);
      const float xa = x_lo + margin;
      const float xb = x_hi - margin;
      p0 = {xa, y, 0.5f * (a.getZ(xa, y) + b.getZ(xa, y))};
      p1 = {xb, y, 0.5f * (a.getZ(xb, y) + b.getZ(xb, y))};
      found = true;
    }
  }

  if (!found) {
    // Fallback for jump/drop or slight gap: connect closest midpoints
    const Vec3 mid = (a.center + b.center) * 0.5f;
    p0 = mid;
    p1 = mid;
  }

  // Order (left, right) relative to vector a.center -> b.center
  // In standard 2D (X right, Y up), triArea2D(a.center, b.center, left) > 0
  if (triArea2D(a.center, b.center, p0) >= triArea2D(a.center, b.center, p1)) {
    out_portal.left = p0;
    out_portal.right = p1;
  } else {
    out_portal.left = p1;
    out_portal.right = p0;
  }
  out_portal.from_area = a.id;
  out_portal.to_area = b.id;
  return true;
}

std::vector<Vec3> NavMesh::funnelStringPull(const Vec3& start,
                                            const Vec3& goal,
                                            const std::vector<NavPortal>& portals) {
  std::vector<Vec3> path;
  path.push_back(start);

  if (portals.empty()) {
    if (start.dist2d(goal) > 2.0f) path.push_back(goal);
    return path;
  }

  // Build augmented portal list with start and goal degenerate portals
  std::vector<Vec3> lefts;
  std::vector<Vec3> rights;
  lefts.reserve(portals.size() + 2);
  rights.reserve(portals.size() + 2);

  lefts.push_back(start);
  rights.push_back(start);
  for (const auto& p : portals) {
    lefts.push_back(p.left);
    rights.push_back(p.right);
  }
  lefts.push_back(goal);
  rights.push_back(goal);

  Vec3 portal_apex = start;
  Vec3 portal_left = lefts[0];
  Vec3 portal_right = rights[0];
  size_t apex_idx = 0;
  size_t left_idx = 0;
  size_t right_idx = 0;

  const size_t n = lefts.size();
  for (size_t i = 1; i < n; ++i) {
    const Vec3& left = lefts[i];
    const Vec3& right = rights[i];

    // Update right vertex (remember: right is clockwise => triArea2D(apex, right_old, right_new) >= 0 tightens)
    if (triArea2D(portal_apex, portal_right, right) >= 0.0f) {
      if ((portal_apex - portal_right).length2dSq() < 1e-4f ||
          triArea2D(portal_apex, portal_left, right) < 0.0f) {
        portal_right = right;
        right_idx = i;
      } else {
        // Right crossed over left -> left becomes new apex
        if (path.back().dist2d(portal_left) > 4.0f) path.push_back(portal_left);
        portal_apex = portal_left;
        apex_idx = left_idx;
        portal_left = portal_apex;
        portal_right = portal_apex;
        left_idx = apex_idx;
        right_idx = apex_idx;
        i = apex_idx;
        continue;
      }
    }

    // Update left vertex (left is CCW => triArea2D(apex, left_old, left_new) <= 0 tightens)
    if (triArea2D(portal_apex, portal_left, left) <= 0.0f) {
      if ((portal_apex - portal_left).length2dSq() < 1e-4f ||
          triArea2D(portal_apex, portal_right, left) > 0.0f) {
        portal_left = left;
        left_idx = i;
      } else {
        // Left crossed over right -> right becomes new apex
        if (path.back().dist2d(portal_right) > 4.0f) path.push_back(portal_right);
        portal_apex = portal_right;
        apex_idx = right_idx;
        portal_left = portal_apex;
        portal_right = portal_apex;
        left_idx = apex_idx;
        right_idx = apex_idx;
        i = apex_idx;
        continue;
      }
    }
  }

  if (path.back().dist2d(goal) > 2.0f) {
    path.push_back(goal);
  }
  return path;
}

NavPath NavMesh::computePath(const Vec3& start, const Vec3& goal, float hull_inset) const {
  NavPath result;
  if (areas_.empty()) return result;

  const NavArea* start_area = findNearestArea(start);
  const NavArea* goal_area = findNearestArea(goal);
  if (!start_area || !goal_area) return result;

  if (start_area->id == goal_area->id) {
    result.area_ids.push_back(start_area->id);
    result.waypoints = {start, goal};
    result.valid = true;
    return result;
  }

  struct OpenNode {
    uint32_t id;
    float f;
    bool operator>(const OpenNode& o) const noexcept { return f > o.f; }
  };

  std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;
  std::unordered_map<uint32_t, float> g_score;
  std::unordered_map<uint32_t, uint32_t> came_from;
  std::unordered_set<uint32_t> closed;

  g_score[start_area->id] = 0.0f;
  open.push({start_area->id, start_area->center.dist(goal_area->center)});

  bool reached = false;
  while (!open.empty()) {
    const uint32_t cur_id = open.top().id;
    open.pop();
    if (closed.count(cur_id)) continue;
    closed.insert(cur_id);

    if (cur_id == goal_area->id) {
      reached = true;
      break;
    }

    const NavArea* cur = getAreaById(cur_id);
    if (!cur) continue;
    const float cur_g = g_score[cur_id];

    for (int d = 0; d < NAV_DIR_COUNT; ++d) {
      for (uint32_t nid : cur->adj[d]) {
        if (closed.count(nid)) continue;
        const NavArea* nb = getAreaById(nid);
        if (!nb) continue;

        float step_cost = cur->center.dist(nb->center);
        const float dz = nb->center.z - cur->center.z;
        if (dz > 18.0f || (nb->flags & NAV_JUMP)) {
          step_cost = step_cost * 1.45f + 55.0f;
        } else if (dz < -48.0f) {
          step_cost = step_cost * 1.8f + 90.0f;
        }
        // SIMA-2 tactical risk & crouch/avoid weighting
        if (nb->flags & NAV_AVOID) step_cost *= 2.2f;
        if (nb->flags & NAV_CROUCH) step_cost *= 1.15f;
        step_cost += nb->tactical_risk * 220.0f;

        const float tentative_g = cur_g + step_cost;
        auto it = g_score.find(nid);
        if (it == g_score.end() || tentative_g < it->second) {
          g_score[nid] = tentative_g;
          came_from[nid] = cur_id;
          const float h = nb->center.dist(goal_area->center);
          open.push({nid, tentative_g + h});
        }
      }
    }
  }

  if (!reached) return result;

  // Reconstruct area sequence
  uint32_t trace = goal_area->id;
  while (trace != start_area->id) {
    result.area_ids.push_back(trace);
    trace = came_from[trace];
  }
  result.area_ids.push_back(start_area->id);
  std::reverse(result.area_ids.begin(), result.area_ids.end());

  // Compute portals & Funnel String-Pulling
  result.portals.reserve(result.area_ids.size() - 1);
  for (size_t i = 0; i + 1 < result.area_ids.size(); ++i) {
    const NavArea* a = getAreaById(result.area_ids[i]);
    const NavArea* b = getAreaById(result.area_ids[i + 1]);
    if (!a || !b) continue;
    NavPortal portal;
    computePortal(*a, *b, hull_inset, portal);
    result.portals.push_back(portal);
  }

  const Vec3 clamped_start = start_area->clampPoint(start, hull_inset * 0.5f);
  const Vec3 clamped_goal = goal_area->clampPoint(goal, hull_inset * 0.5f);
  result.waypoints = funnelStringPull(clamped_start, clamped_goal, result.portals);
  result.valid = !result.waypoints.empty();
  return result;
}

} // namespace aibo
