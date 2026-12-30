#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace aibo {

struct Vec3 {
  float x{0.0f};
  float y{0.0f};
  float z{0.0f};

  constexpr Vec3() noexcept = default;
  constexpr Vec3(float ix, float iy, float iz) noexcept : x(ix), y(iy), z(iz) {}

  Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator-() const noexcept { return {-x, -y, -z}; }
  Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
  Vec3& operator+=(const Vec3& o) noexcept {
    x += o.x;
    y += o.y;
    z += o.z;
    return *this;
  }

  float dot2d(const Vec3& o) const noexcept { return x * o.x + y * o.y; }
  float lengthSq() const noexcept { return x * x + y * y + z * z; }
  float length() const noexcept { return std::sqrt(lengthSq()); }
  float length2dSq() const noexcept { return x * x + y * y; }
  float length2d() const noexcept { return std::sqrt(length2dSq()); }
  float dist(const Vec3& o) const noexcept { return (*this - o).length(); }
  float dist2d(const Vec3& o) const noexcept { return (*this - o).length2d(); }

  Vec3 normalized2d() const noexcept {
    const float l = length2d();
    return l > 1e-4f ? Vec3{x / l, y / l, 0.0f} : Vec3{};
  }
};

// Direction indices matching Valve CS:CZ / Source .nav specification
enum NavDir : uint8_t {
  NAV_NORTH = 0, // -Y
  NAV_EAST  = 1, // +X
  NAV_SOUTH = 2, // +Y
  NAV_WEST  = 3, // -X
  NAV_DIR_COUNT = 4
};

// Area attribute bitmask (superset of Valve .nav attributes + tactical tags)
enum NavAreaFlags : uint32_t {
  NAV_NONE        = 0u,
  NAV_CROUCH      = 1u << 0,
  NAV_JUMP        = 1u << 1,
  NAV_PRECISE     = 1u << 2,
  NAV_NO_JUMP     = 1u << 3,
  NAV_STOP        = 1u << 4,
  NAV_RUN         = 1u << 5,
  NAV_WALK        = 1u << 6,
  NAV_AVOID       = 1u << 7,
  NAV_TRANSIENT   = 1u << 8,
  NAV_DONT_HIDE   = 1u << 9,
  NAV_STAND       = 1u << 10,
  NAV_NO_HOSTAGES = 1u << 11,
  NAV_BOMBSITE_A  = 1u << 16,
  NAV_BOMBSITE_B  = 1u << 17,
  NAV_CT_SPAWN    = 1u << 18,
  NAV_T_SPAWN     = 1u << 19,
  NAV_HOSTAGE     = 1u << 20,
  NAV_DOORWAY     = 1u << 21,
  NAV_WINDOW      = 1u << 22,
  NAV_RESCUE      = 1u << 23
};

struct NavPortal {
  Vec3 left{};
  Vec3 right{};
  uint32_t from_area{0};
  uint32_t to_area{0};
};

struct NavArea {
  uint32_t id{0};
  Vec3 nw{};         // min X, min Y, z_nw
  Vec3 se{};         // max X, max Y, z_se
  float ne_z{0.0f};  // Z at (se.x, nw.y)
  float sw_z{0.0f};  // Z at (nw.x, se.y)
  Vec3 center{};
  uint32_t flags{NAV_NONE};
  uint16_t place_id{0};
  std::vector<uint32_t> adj[NAV_DIR_COUNT];
  float tactical_risk{0.0f}; // Updated by SIMA-2 RoundSelfImprover

  float widthX() const noexcept { return se.x - nw.x; }
  float widthY() const noexcept { return se.y - nw.y; }

  // Bilinear interpolated floor Z inside the area
  float getZ(float x, float y) const noexcept;
  bool contains2D(float x, float y, float margin = 0.0f) const noexcept;
  Vec3 clampPoint(const Vec3& p, float inset = 18.0f) const noexcept;
};

struct NavPath {
  std::vector<uint32_t> area_ids;
  std::vector<NavPortal> portals;
  std::vector<Vec3> waypoints; // Smooth Funnel string-pulled apex points
  bool valid{false};
};

// Abstract world-query interface so NavMesh works both inside HLDS and in headless unit tests
struct WorldQuery {
  // Returns true if a standing/crouching player hull can move unobstructed from `a` to `b`
  std::function<bool(const Vec3& a, const Vec3& b, bool duck)> isHullClear;
  // Drops a vertical trace from (x, y, z + 36) down to (x, y, z - 96); returns true + floor_z if walkable
  std::function<bool(const Vec3& probe, float& out_floor_z, bool& out_crouch_only)> findFloor;
};

struct NavSeed {
  Vec3 pos{};
  uint32_t tag_flags{NAV_NONE};
};

class NavMesh {
public:
  static constexpr uint32_t kTNavMagic     = 0x56414E54u; // "TNAV"
  static constexpr uint32_t kTNavVersion   = 5u; // v9.2: 24k cells + flat crate/sill B-Window connectivity
  static constexpr uint32_t kValveNavMagic = 0xFEEDFACEu;

  void clear();
  bool empty() const noexcept { return areas_.empty(); }
  size_t areaCount() const noexcept { return areas_.size(); }
  const std::vector<NavArea>& areas() const noexcept { return areas_; }
  std::vector<NavArea>& areasMutable() noexcept { return areas_; }

  // Add area manually (used by generator and unit tests)
  uint32_t addArea(const Vec3& nw, const Vec3& se, float ne_z, float sw_z, uint32_t flags = NAV_NONE);
  bool connectAreas(uint32_t from_id, uint32_t to_id, NavDir dir);
  void autoConnectTouchingAreas(float max_step_up = 62.0f, float max_drop_down = 96.0f, const WorldQuery* world = nullptr);

  // Native Valve .nav (v1-v16) parser & compact .tnav binary I/O
  bool loadValveNav(const std::string& path);
  bool loadTNav(const std::string& path);
  bool saveTNav(const std::string& path) const;
  bool loadMapNav(const std::string& base_dir, const std::string& map_name);

  // Automatic 3D Flood-Fill NavMesh Generator (replaces legacy .GRAPH waypoint graphs 100%)
  size_t generateFromWorld(const std::vector<NavSeed>& seeds,
                           const WorldQuery& world,
                           float cell_size = 32.0f,
                           size_t max_cells = 12000);

  // Spatial lookup
  const NavArea* getAreaById(uint32_t id) const noexcept;
  NavArea* getAreaByIdMutable(uint32_t id) noexcept;
  const NavArea* findAreaAt(const Vec3& pos, float z_tolerance = 96.0f) const noexcept;
  const NavArea* findNearestArea(const Vec3& pos) const noexcept;
  const NavArea* findTaggedArea(uint32_t flag_mask, const Vec3& near_pos) const noexcept;

  // Risk feedback from SIMA-2 RoundSelfImprover
  void addAreaRisk(const Vec3& pos, float delta_risk);
  void decayAllRisk(float factor = 0.85f);

  // Area-based A* + 2D/3D Simple Stupid Funnel String-Pulling
  NavPath computePath(const Vec3& start, const Vec3& goal, float hull_inset = 18.0f) const;

  // Shared portal edge between two adjacent areas
  static bool computePortal(const NavArea& a, const NavArea& b, float inset, NavPortal& out_portal) noexcept;

  // Standalone Funnel String-Pulling over portals
  static std::vector<Vec3> funnelStringPull(const Vec3& start,
                                            const Vec3& goal,
                                            const std::vector<NavPortal>& portals);

private:
  int indexOfId(uint32_t id) const noexcept;
  std::vector<NavArea> areas_;
  std::vector<std::string> places_;
  uint32_t next_id_{1};
};

} // namespace aibo
