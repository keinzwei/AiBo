#pragma once
// AiBo 6.0.3 Hybrid — PureNav3D Bridge (100% Legacy .GRAPH Replacement)
// Replaces legacy .graph waypoint loading/analysis with AiBo 7.0.3's PureNav3D
// (.tnav / Valve .nav / automatic 3D Flood-Fill NavMesh generator) while
// projecting NavAreas live into in-memory Graph nodes so all AiBo 6.0.3
// subsystems (buying, C4 plant/defuse, hostage, combat, aim, tasks) work
// seamlessly with zero .graph files.

#include "nav_mesh.h"
#include <cstddef>

namespace ystl {
template <typename T> class Vec3D;
using Vector = Vec3D<float>;
} // namespace ystl

namespace bot {

class Graph;

class PureNav final {
public:
  // Loads addons/aibo/nav/<map>.tnav or Valve .nav, or runs 3D Flood-Fill NavMesh
  // generation from map entities (spawns, bombsites, hostages, rescue) and saves .tnav.
  static bool LoadOrGenerate(const char* game_dir, const char* map_name);

  // Forces fresh 3D Flood-Fill NavMesh regeneration for the active map and saves .tnav.
  static bool RegenerateCurrentMap(Graph& g);

  // Saves current PureNav3D mesh to addons/aibo/nav/<map>.tnav.
  static bool SaveCurrentMap();

  // Projects the loaded PureNav3D NavAreas 100% into Graph::paths_[] in memory
  // (building buckets, PointType tables, visibility, planner, practice) with zero .graph files.
  static bool ProjectToGraph(Graph& g);

  // Access the authoritative PureNav3D mesh for Funnel string-pulling & SIMA-2 navigation.
  static const aibo::NavMesh& Mesh();
  static aibo::NavMesh& MutableMesh();
  static bool IsLoaded();
  static size_t AreaCount();

  // SIMA-2 RoundSelfImprover tactical risk feedback on NavMesh areas.
  static void AddAreaRisk(float x, float y, float z, float delta_risk);
  static void DecayAllRisk(float factor = 0.85f);
};

} // namespace bot
