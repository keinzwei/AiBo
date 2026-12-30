#if defined(YSTL_TESTS)
// GPL-2.0-or-later. No spread, damage, position, velocity or weapon timer writes.
#include "copycat_aim.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#endif
namespace rbcc {
namespace {
float bounded (float v, float lo, float hi) {
  return std::isfinite (v) ? std::clamp (v, lo, hi) : lo;
}
float unit (float v) {
  return bounded (v, 0, 1);
}
bool validMap (const std::string &s) {
  return !s.empty () && s.size () <= 63 &&
         s.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}
void put (std::vector<uint8_t> &b, uint32_t n) {
  for (unsigned i = 0; i < 4; ++i)
    b.push_back (static_cast<uint8_t> (n >> (8 * i)));
}
void real (std::vector<uint8_t> &b, float v) {
  uint32_t n;
  std::memcpy (&n, &v, 4);
  put (b, n);
}
uint32_t read32 (const std::vector<uint8_t> &b, size_t &p) {
  uint32_t n = 0;
  for (unsigned i = 0; i < 4; ++i)
    n |= static_cast<uint32_t> (b[p++]) << (8 * i);
  return n;
}
float number (const std::vector<uint8_t> &b, size_t &p) {
  const auto n = read32 (b, p);
  float v;
  std::memcpy (&v, &n, 4);
  return v;
}
}
void AimEvidence::shot (float degrees, bool stationary) {
  if (!std::isfinite (degrees))
    return;
  if (shots >= 600) {
    shots /= 2;
    hits /= 2;
    kills /= 2;
    headKills /= 2;
    deaths /= 2;
  }
  ++shots;
  ++tracking;
  const float gain = tracking < 12 ? 1.0f / static_cast<float> (tracking) : 0.08f;
  error += (bounded (degrees, 0, 30) - error) * gain;
  stopped += ((stationary ? 1.0f : 0.0f) - stopped) * gain;
  tracking = std::min (tracking, 1000000u);
}
void AimEvidence::hit () {
  if (hits < shots)
    ++hits;
}
void AimEvidence::reaction (float ms) {
  if (!std::isfinite (ms) || ms < 100 || ms > 1500)
    return;
  ++reactions;
  reactionMs += (ms - reactionMs) * (reactions < 10 ? 1.0f / static_cast<float> (reactions) : 0.1f);
  reactions = std::min (reactions, 1000000u);
}
void AimEvidence::duel (bool won, bool head) {
  if (won) {
    kills = std::min (kills + 1u, 1000000u);
    if (head)
      headKills = std::min (headKills + 1u, kills);
  }
  else
    deaths = std::min (deaths + 1u, 1000000u);
}
float AimEvidence::confidence () const {
  const auto encounters = std::max (reactions, kills + deaths);
  if (shots < 20 || encounters < 2)
    return 0;
  return std::min (static_cast<float> (shots) / 80.0f, 1.0f) * std::min (static_cast<float> (encounters) / 6.0f, 1.0f);
}
float AimEvidence::estimate () const {
  const float accuracy = (static_cast<float> (hits) + 2) / (static_cast<float> (shots) + 10);
  const float heads = (static_cast<float> (headKills) + 1) / (static_cast<float> (kills) + 5);
  float quality = 0.40f * unit ((accuracy - 0.16f) / 0.43f) + 0.15f * unit ((heads - 0.12f) / 0.5f) + 0.20f * unit ((650 - reactionMs) / 460) +
                  0.15f * unit ((5.0f - error) / 4.5f) + 0.10f * unit ((stopped - 0.2f) / 0.8f);
  if (kills + deaths >= 6)
    quality = quality * 0.85f + unit ((static_cast<float> (kills) + 1) / (static_cast<float> (kills + deaths) + 2)) * 0.15f;
  return unit (quality);
}
void AimKnowledge::clear () {
  people_.clear ();
  dirty_ = false;
}
AimEvidence *AimKnowledge::edit (uint32_t id) {
  if (!id || (!people_.count (id) && people_.size () >= MaxProfiles))
    return nullptr;
  dirty_ = true;
  return &people_[id];
}
const AimEvidence *AimKnowledge::get (uint32_t id) const {
  const auto i = people_.find (id);
  return i == people_.end () ? nullptr : &i->second;
}
bool AimKnowledge::save (const std::string &path, const std::string &map, uint32_t env, std::string &error) {
  error.clear ();
  if (!validMap (map)) {
    error = "invalid aim map";
    return false;
  }
  std::vector<uint8_t> b { 'H', 'C', 'A', 'I', 'M', '0', '0', '1' };
  put (b, env);
  put (b, static_cast<uint32_t> (map.size ()));
  b.insert (b.end (), map.begin (), map.end ());
  put (b, static_cast<uint32_t> (people_.size ()));
  for (const auto &[id, s] : people_) {
    put (b, id);
    for (auto n : { s.shots, s.hits, s.kills, s.headKills, s.deaths, s.reactions, s.tracking })
      put (b, n);
    real (b, s.reactionMs);
    real (b, s.error);
    real (b, s.stopped);
    real (b, s.practiceSeconds);
  }
  put (b, hashBytes (b.data (), b.size ()));
  const auto temp = path + ".tmp";
  auto f = std::fopen (temp.c_str (), "wb");
  if (!f) {
    error = "cannot open aim temp";
    return false;
  }
  bool ok = std::fwrite (b.data (), 1, b.size (), f) == b.size ();
  if (std::fflush (f))
    ok = false;
  if (std::fclose (f))
    ok = false;
  if (ok) {
#ifdef _WIN32
    ok = MoveFileExA (temp.c_str (), path.c_str (), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    ok = std::rename (temp.c_str (), path.c_str ()) == 0;
#endif
  }
  if (!ok) {
    std::remove (temp.c_str ());
    error = "aim save failed; previous file retained";
    return false;
  }
  dirty_ = false;
  return true;
}
bool AimKnowledge::load (const std::string &path, const std::string &map, uint32_t env, std::string &error) {
  error.clear ();
  auto f = std::fopen (path.c_str (), "rb");
  if (!f) {
    error = "aim data not found";
    return false;
  }
  std::vector<uint8_t> b (8192);
  const auto size = std::fread (b.data (), 1, b.size (), f);
  const bool io = std::ferror (f) != 0;
  std::fclose (f);
  auto fail = [&] () {
    error = "invalid aim data; active memory retained";
    return false;
  };
  if (io || size < 24 || size >= b.size () || !validMap (map))
    return fail ();
  b.resize (size);
  size_t tail = size - 4;
  if (std::memcmp (b.data (), "HCAIM001", 8) || read32 (b, tail) != hashBytes (b.data (), size - 4))
    return fail ();
  size_t pos = 8;
  const auto stored = read32 (b, pos), len = read32 (b, pos);
  if (stored != env || len != map.size () || 24 + len > size || std::memcmp (b.data () + pos, map.data (), len))
    return fail ();
  pos += len;
  const auto count = read32 (b, pos);
  if (count > MaxProfiles || size != 24 + len + count * 48)
    return fail ();
  AimKnowledge next;
  for (unsigned i = 0; i < count; ++i) {
    const auto id = read32 (b, pos);
    if (!id || next.people_.count (id))
      return fail ();
    AimEvidence s;
    s.shots = read32 (b, pos);
    s.hits = read32 (b, pos);
    s.kills = read32 (b, pos);
    s.headKills = read32 (b, pos);
    s.deaths = read32 (b, pos);
    s.reactions = read32 (b, pos);
    s.tracking = read32 (b, pos);
    s.reactionMs = number (b, pos);
    s.error = number (b, pos);
    s.stopped = number (b, pos);
    s.practiceSeconds = number (b, pos);
    if (s.shots > 1000000 || s.hits > s.shots || s.kills > 1000000 || s.headKills > s.kills || s.deaths > 1000000 || s.reactions > 1000000 ||
        s.tracking > 1000000 || !std::isfinite (s.reactionMs) || s.reactionMs < 100 || s.reactionMs > 1500 || !std::isfinite (s.error) ||
        s.error < 0 || s.error > 30 || !std::isfinite (s.stopped) || s.stopped < 0 || s.stopped > 1 || !std::isfinite (s.practiceSeconds) ||
        s.practiceSeconds < 0 || s.practiceSeconds > 10000000)
      return fail ();
    next.people_[id] = s;
  }
  people_.swap (next.people_);
  dirty_ = false;
  return true;
}
void AdaptiveAimLevel::update (float dt, float target, float certainty) {
  if (!std::isfinite (dt) || !std::isfinite (target) || !std::isfinite (certainty) || dt <= 0)
    return;
  dt = std::min (dt, 2.0f);
  target = unit (target) * unit (certainty);
  if (std::fabs (target - value) < 0.04f)
    return;
  const float step = (target > value ? 0.02f : 0.008f) * dt;
  value = unit (value + std::clamp (target - value, -step, step));
}
ShotPlan shootingPlan (unsigned w, float distance, float level, AimStyle style, uint32_t variation, const DynamicAimTuning *dyn) {
  ShotPlan p;
  level = unit (level);
  const bool pistol = w == 16 || w == 17 || w == 26;
  const float awp_spd = dyn ? dyn->awpMaxFireSpeed : 12.0f;
  if (w == 18)
    return { ShotMode::Sniper, 1, 1.45f, awp_spd, 0.75f };
  if (pistol)
    return { ShotMode::Tap, 1, w == 26 ? 0.23f : 0.16f, distance > 700 ? 30.0f : 65.0f, 2.5f };
  if (distance > 850) {
    if (level > 0.8f && style == AimStyle::Precision && variation % 3 == 0)
      return { ShotMode::Burst, 4 + (variation / 3) % 3, 0.32f, 22, 2.1f };
    return { ShotMode::Tap, 1, 0.23f, 26, 1.6f };
  }
  if (distance < 300 || (style == AimStyle::Spray && distance < 600 && level > 0.5f))
    return { ShotMode::Spray, 12 + variation % 9, 0.20f, distance < 220 ? 90.0f : 38.0f, distance < 220 ? 10.0f : 6.0f };
  p = { ShotMode::Burst, 2 + variation % 4, 0.16f, 35, 3.7f };
  return p;
}
SkillModel expertModel (const SkillModel &base, float level) {
  auto m = base;
  level = unit (level);
  if (level <= 0)
    return m;
  m.turnRate = base.turnRate + (std::max (base.turnRate, 520.0f) - base.turnRate) * level;
  m.reactionMs = base.reactionMs + (std::min (base.reactionMs, 155.0f) - base.reactionMs) * level;
  m.aimError = std::max (0.10f, base.aimError * (1 - 0.82f * level));
  for (unsigned i = 0; i < 31; ++i) {
    m.recoil[i] = base.recoil[i] + (0.98f - base.recoil[i]) * level;
    m.recoilSamples[i] = std::max (m.recoilSamples[i], 1u);
  }
  return m;
}
void ShotDiscipline::reset () {
  *this = ShotDiscipline {};
}
void ShotDiscipline::confirmed (float now, unsigned w, unsigned bullets) {
  if (!std::isfinite (now) || !bullets)
    return;
  if (w == 18)
    awpUntil_ = std::max (awpUntil_, now + 1.45f);
  if (engaged_ && w == weapon_)
    fired_ = std::min (fired_ + std::min (bullets, 6u), 100u);
}
bool ShotDiscipline::allow (
  float now, uint32_t target, unsigned w, bool request, bool ground, bool scoped, float speed, float recoil, const ShotPlan &plan,
  bool allowPointBlankNoScope) {
  if (!std::isfinite (now) || !std::isfinite (speed) || !std::isfinite (recoil))
    return false;
  if (w != weapon_ || target != target_) {
    const bool spray_transfer =
      (w == weapon_ && (w == 28u || w == 22u) && target != 0u && target_ != 0u &&
       engaged_ && plan_.mode == ShotMode::Spray && (now - started_) < 1.55f);
    weapon_ = w;
    target_ = target;
    if (spray_transfer) {
      // Legends multi-target AK/M4 spray transfer: keep firing smoothly onto 2nd enemy without pausing
      rest_ = false;
      restUntil_ = 0;
      plan_.bullets = std::min (fired_ + 10u, 28u);
    } else {
      fired_ = 0;
      engaged_ = false;
      rest_ = false;
      restUntil_ = 0;
    }
  }
  if (!request || !target) {
    if (!target)
      engaged_ = false;
    return false;
  }
  if (now < restUntil_ || (w == 18 && now < awpUntil_))
    return false;
  const bool awp_ok_unscoped = (w == 18 && allowPointBlankNoScope && speed <= 24.0f);
  if (!ground || speed > (engaged_ ? plan_.maxSpeed : plan.maxSpeed) || (w == 18 && !scoped && !awp_ok_unscoped))
    return false;
  if (rest_) {
    rest_ = false;
    engaged_ = false;
    fired_ = 0;
  }
  if (!engaged_) {
    plan_ = plan;
    fired_ = 0;
    started_ = now;
    engaged_ = true;
  }
  const float timeout = plan_.mode == ShotMode::Spray ? 1.8f : (plan_.mode == ShotMode::Burst ? 0.8f : 0.3f);
  if (fired_ >= plan_.bullets || now - started_ > timeout || (fired_ > 0 && recoil > plan_.recoilLimit)) {
    rest_ = true;
    restUntil_ = now + plan_.pause;
    return false;
  }
  return true;
}
PenetrationBudget penetrationBudget (unsigned w) {
  switch (w) {
  case 28:
    return { 39, 5000, 1 };
  case 22:
  case 15:
    return { 35, 4000, 1 };
  case 18:
    return { 45, 8000, 2 };
  case 26:
    return { 30, 1000, 1 };
  default:
    return {};
  }
}
float materialPower (char m) {
  switch (m) {
  case 'M':
    return 0.15f;
  case 'C':
    return 0.25f;
  case 'G':
  case 'V':
    return 0.5f;
  case 'T':
    return 0.65f;
  case 'P':
    return 0.4f;
  default:
    return 1;
  }
}
bool plausibleWall (unsigned w, char material, float thickness, float distance) {
  const auto p = penetrationBudget (w);
  return std::isfinite (thickness) && std::isfinite (distance) && thickness > 0 && distance >= 0 && distance < p.range && p.walls > 0 &&
         thickness <= p.power * materialPower (material);
}
} // namespace rbcc
#else
// GPL-2.0-or-later. No spread, damage, position, velocity or weapon timer writes.
#include "copycat_aim.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#endif
namespace rbcc {
namespace {
float bounded (float v, float lo, float hi) {
  return std::isfinite (v) ? std::clamp (v, lo, hi) : lo;
}
float unit (float v) {
  return bounded (v, 0, 1);
}
bool validMap (const std::string &s) {
  return !s.empty () && s.size () <= 63 &&
         s.find_first_not_of ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}
void put (std::vector<uint8_t> &b, uint32_t n) {
  for (unsigned i = 0; i < 4; ++i)
    b.push_back (static_cast<uint8_t> (n >> (8 * i)));
}
void real (std::vector<uint8_t> &b, float v) {
  uint32_t n;
  std::memcpy (&n, &v, 4);
  put (b, n);
}
uint32_t read32 (const std::vector<uint8_t> &b, size_t &p) {
  uint32_t n = 0;
  for (unsigned i = 0; i < 4; ++i)
    n |= static_cast<uint32_t> (b[p++]) << (8 * i);
  return n;
}
float number (const std::vector<uint8_t> &b, size_t &p) {
  const auto n = read32 (b, p);
  float v;
  std::memcpy (&v, &n, 4);
  return v;
}
}
void AimEvidence::shot (float degrees, bool stationary) {
  if (!std::isfinite (degrees))
    return;
  if (shots >= 600) {
    shots /= 2;
    hits /= 2;
    kills /= 2;
    headKills /= 2;
    deaths /= 2;
  }
  ++shots;
  ++tracking;
  const float gain = tracking < 12 ? 1.0f / static_cast<float> (tracking) : 0.08f;
  error += (bounded (degrees, 0, 30) - error) * gain;
  stopped += ((stationary ? 1.0f : 0.0f) - stopped) * gain;
  tracking = std::min (tracking, 1000000u);
}
void AimEvidence::hit () {
  if (hits < shots)
    ++hits;
}
void AimEvidence::reaction (float ms) {
  if (!std::isfinite (ms) || ms < 100 || ms > 1500)
    return;
  ++reactions;
  reactionMs += (ms - reactionMs) * (reactions < 10 ? 1.0f / static_cast<float> (reactions) : 0.1f);
  reactions = std::min (reactions, 1000000u);
}
void AimEvidence::duel (bool won, bool head) {
  if (won) {
    kills = std::min (kills + 1u, 1000000u);
    if (head)
      headKills = std::min (headKills + 1u, kills);
  }
  else
    deaths = std::min (deaths + 1u, 1000000u);
}
float AimEvidence::confidence () const {
  const auto encounters = std::max (reactions, kills + deaths);
  if (shots < 20 || encounters < 2)
    return 0;
  return std::min (static_cast<float> (shots) / 80.0f, 1.0f) * std::min (static_cast<float> (encounters) / 6.0f, 1.0f);
}
float AimEvidence::estimate () const {
  const float accuracy = (static_cast<float> (hits) + 2) / (static_cast<float> (shots) + 10);
  const float heads = (static_cast<float> (headKills) + 1) / (static_cast<float> (kills) + 5);
  float quality = 0.40f * unit ((accuracy - 0.16f) / 0.43f) + 0.15f * unit ((heads - 0.12f) / 0.5f) + 0.20f * unit ((650 - reactionMs) / 460) +
                  0.15f * unit ((5.0f - error) / 4.5f) + 0.10f * unit ((stopped - 0.2f) / 0.8f);
  if (kills + deaths >= 6)
    quality = quality * 0.85f + unit ((static_cast<float> (kills) + 1) / (static_cast<float> (kills + deaths) + 2)) * 0.15f;
  return unit (quality);
}
void AimKnowledge::clear () {
  people_.clear ();
  dirty_ = false;
}
AimEvidence *AimKnowledge::edit (uint32_t id) {
  if (!id || (!people_.count (id) && people_.size () >= MaxProfiles))
    return nullptr;
  dirty_ = true;
  return &people_[id];
}
const AimEvidence *AimKnowledge::get (uint32_t id) const {
  const auto i = people_.find (id);
  return i == people_.end () ? nullptr : &i->second;
}
bool AimKnowledge::save (const std::string &path, const std::string &map, uint32_t env, std::string &error) {
  error.clear ();
  if (!validMap (map)) {
    error = "invalid aim map";
    return false;
  }
  std::vector<uint8_t> b { 'H', 'C', 'A', 'I', 'M', '0', '0', '1' };
  put (b, env);
  put (b, static_cast<uint32_t> (map.size ()));
  b.insert (b.end (), map.begin (), map.end ());
  put (b, static_cast<uint32_t> (people_.size ()));
  for (const auto &[id, s] : people_) {
    put (b, id);
    for (auto n : { s.shots, s.hits, s.kills, s.headKills, s.deaths, s.reactions, s.tracking })
      put (b, n);
    real (b, s.reactionMs);
    real (b, s.error);
    real (b, s.stopped);
    real (b, s.practiceSeconds);
  }
  put (b, hashBytes (b.data (), b.size ()));
  const auto temp = path + ".tmp";
  auto f = std::fopen (temp.c_str (), "wb");
  if (!f) {
    error = "cannot open aim temp";
    return false;
  }
  bool ok = std::fwrite (b.data (), 1, b.size (), f) == b.size ();
  if (std::fflush (f))
    ok = false;
  if (std::fclose (f))
    ok = false;
  if (ok) {
#ifdef _WIN32
    ok = MoveFileExA (temp.c_str (), path.c_str (), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    ok = std::rename (temp.c_str (), path.c_str ()) == 0;
#endif
  }
  if (!ok) {
    std::remove (temp.c_str ());
    error = "aim save failed; previous file retained";
    return false;
  }
  dirty_ = false;
  return true;
}
bool AimKnowledge::load (const std::string &path, const std::string &map, uint32_t env, std::string &error) {
  error.clear ();
  auto f = std::fopen (path.c_str (), "rb");
  if (!f) {
    error = "aim data not found";
    return false;
  }
  std::vector<uint8_t> b (8192);
  const auto size = std::fread (b.data (), 1, b.size (), f);
  const bool io = std::ferror (f) != 0;
  std::fclose (f);
  auto fail = [&] () {
    error = "invalid aim data; active memory retained";
    return false;
  };
  if (io || size < 24 || size >= b.size () || !validMap (map))
    return fail ();
  b.resize (size);
  size_t tail = size - 4;
  if (std::memcmp (b.data (), "HCAIM001", 8) || read32 (b, tail) != hashBytes (b.data (), size - 4))
    return fail ();
  size_t pos = 8;
  const auto stored = read32 (b, pos), len = read32 (b, pos);
  if (stored != env || len != map.size () || 24 + len > size || std::memcmp (b.data () + pos, map.data (), len))
    return fail ();
  pos += len;
  const auto count = read32 (b, pos);
  if (count > MaxProfiles || size != 24 + len + count * 48)
    return fail ();
  AimKnowledge next;
  for (unsigned i = 0; i < count; ++i) {
    const auto id = read32 (b, pos);
    if (!id || next.people_.count (id))
      return fail ();
    AimEvidence s;
    s.shots = read32 (b, pos);
    s.hits = read32 (b, pos);
    s.kills = read32 (b, pos);
    s.headKills = read32 (b, pos);
    s.deaths = read32 (b, pos);
    s.reactions = read32 (b, pos);
    s.tracking = read32 (b, pos);
    s.reactionMs = number (b, pos);
    s.error = number (b, pos);
    s.stopped = number (b, pos);
    s.practiceSeconds = number (b, pos);
    if (s.shots > 1000000 || s.hits > s.shots || s.kills > 1000000 || s.headKills > s.kills || s.deaths > 1000000 || s.reactions > 1000000 ||
        s.tracking > 1000000 || !std::isfinite (s.reactionMs) || s.reactionMs < 100 || s.reactionMs > 1500 || !std::isfinite (s.error) ||
        s.error < 0 || s.error > 30 || !std::isfinite (s.stopped) || s.stopped < 0 || s.stopped > 1 || !std::isfinite (s.practiceSeconds) ||
        s.practiceSeconds < 0 || s.practiceSeconds > 10000000)
      return fail ();
    next.people_[id] = s;
  }
  people_.swap (next.people_);
  dirty_ = false;
  return true;
}
void AdaptiveAimLevel::update (float dt, float target, float certainty) {
  if (!std::isfinite (dt) || !std::isfinite (target) || !std::isfinite (certainty) || dt <= 0)
    return;
  dt = std::min (dt, 2.0f);
  target = unit (target) * unit (certainty);
  if (std::fabs (target - value) < 0.04f)
    return;
  const float step = (target > value ? 0.02f : 0.008f) * dt;
  value = unit (value + std::clamp (target - value, -step, step));
}
ShotPlan shootingPlan (unsigned w, float distance, float level, AimStyle style, uint32_t variation, const DynamicAimTuning *dyn) {
  ShotPlan p;
  level = unit (level);
  const bool pistol = w == 16 || w == 17 || w == 26;
  const float awp_spd = dyn ? dyn->awpMaxFireSpeed : 14.0f;
  const float tap_dist = dyn ? dyn->rifleTapDist : 950.0f;
  const float spray_dist = dyn ? dyn->rifleSprayDist : 620.0f;
  if (w == 18)
    return { ShotMode::Sniper, 1, 1.45f, awp_spd, 1.25f };
  if (pistol) {
    // Enhancement #10: f0rest Deagle distance-based accuracy reset rhythm (0.22s close, 0.33s mid, 0.37s far)
    const float pauseSec = (w == 26u) ? deagleResetPause (distance) : 0.11f;
    return { ShotMode::Tap, 1, pauseSec, distance > 750 ? 55.0f : (distance < 320 ? 160.0f : 115.0f), 2.8f };
  }
  const uint8_t personalStyle = dyn ? dyn->sprayStyle : 0u;
  const float sBulScale = dyn ? std::clamp (dyn->sprayBulletScale, 0.50f, 1.90f) : 1.0f;
  const float bBulScale = dyn ? std::clamp (dyn->burstBulletScale, 0.55f, 1.60f) : 1.0f;
  const float pScale = dyn ? std::clamp (dyn->pauseScale, 0.65f, 1.45f) : 1.0f;
  const float rScale = dyn ? std::clamp (dyn->recoilLimitScale, 0.65f, 1.60f) : 1.0f;
  const bool ak_or_m4 = (w == 28 || w == 22);
  if (ak_or_m4) {
    // Individual SprayStyle 1: OneTapHeadhunter (f0rest/ScreaM crisp 1-2 taps even at mid-range)
    if (personalStyle == 1u && distance >= std::min (spray_dist, 340.0f)) {
      const unsigned tapB = (distance < 520.0f && (variation % 3u == 0u)) ? 2u : 1u;
      return { ShotMode::Tap, tapB, 0.145f * pScale, 26.0f, 1.75f * rScale };
    }
    // Individual SprayStyle 2: ControlledBurst (disciplined 3-5 round bursts across mid-range)
    if (personalStyle == 2u && distance >= std::min (spray_dist * 0.72f, 360.0f) && distance <= tap_dist * 1.10f) {
      const unsigned bCnt = std::max (2u, static_cast<unsigned> (std::lround ((3.0f + static_cast<float> (variation % 3u)) * bBulScale)));
      return { ShotMode::Burst, bCnt, 0.14f * pScale, 30.0f, 4.8f * rScale };
    }
    if (distance > tap_dist) {
      if (level > 0.8f && style == AimStyle::Precision && variation % 3 == 0) {
        const unsigned bCnt = std::max (2u, static_cast<unsigned> (std::lround ((3.0f + static_cast<float> ((variation / 3u) % 2u)) * bBulScale)));
        return { ShotMode::Burst, bCnt, 0.24f * pScale, 22.0f, 1.9f * rScale };
      }
      return { ShotMode::Tap, (variation % 3u == 0u) ? 2u : 1u, 0.16f * pScale, 24.0f, 1.5f * rScale };
    }
    // Individual SprayStyle 3 (CrouchSprayCommit) & 5 (AggressivePressure) commit eagerly to sprays
    const float effSprayDist = (personalStyle == 3u) ? (spray_dist * 1.15f)
                             : ((personalStyle == 5u) ? (spray_dist * 1.08f) : spray_dist);
    if (distance < effSprayDist) {
      const unsigned sCnt = std::clamp (static_cast<unsigned> (std::lround ((14.0f + static_cast<float> (variation % 9u)) * sBulScale)), 7u, 28u);
      const float moveSpd = (personalStyle == 5u && distance < 320.0f) ? 120.0f : (distance < 240.0f ? 95.0f : 46.0f);
      return { ShotMode::Spray, sCnt, 0.14f * pScale, moveSpd, (distance < 280.0f ? 12.5f : 9.0f) * rScale };
    }
    const unsigned bCnt = std::max (2u, static_cast<unsigned> (std::lround ((3.0f + static_cast<float> ((variation + 1u) % 2u)) * bBulScale)));
    return { ShotMode::Burst, bCnt, 0.13f * pScale, 32.0f, 4.6f * rScale };
  }
  if (distance > 850) {
    if (level > 0.8f && style == AimStyle::Precision && variation % 3 == 0)
      return { ShotMode::Burst, 4 + (variation / 3) % 3, 0.32f, 22, 2.1f };
    return { ShotMode::Tap, 1, 0.23f, 26, 1.6f };
  }
  if (distance < 300 || (style == AimStyle::Spray && distance < 650 && level > 0.4f))
    return { ShotMode::Spray, 12 + variation % 10, 0.18f, distance < 240 ? 92.0f : 44.0f, distance < 280 ? 12.0f : 6.0f };
  p = { ShotMode::Burst, 2u + variation % 4, 0.16f, 35, 3.7f };
  return p;
}
SkillModel expertModel (const SkillModel &base, float level) {
  auto m = base;
  level = unit (level);
  if (level <= 0)
    return m;
  m.turnRate = base.turnRate + (std::max (base.turnRate, 920.0f) - base.turnRate) * level;
  m.reactionMs = base.reactionMs + (std::min (base.reactionMs, 95.0f) - base.reactionMs) * level;
  m.aimError = std::max (0.18f, base.aimError * (1 - 0.80f * level));
  for (unsigned i = 0; i < 31; ++i) {
    m.recoil[i] = base.recoil[i] + (1.0f - base.recoil[i]) * level;
    m.recoilSamples[i] = std::max (m.recoilSamples[i], 1u);
  }
  return m;
}
void ShotDiscipline::reset () {
  *this = ShotDiscipline {};
}
void ShotDiscipline::confirmed (float now, unsigned w, unsigned bullets) {
  if (!std::isfinite (now) || !bullets)
    return;
  if (w == 18)
    awpUntil_ = std::max (awpUntil_, now + 1.45f);
  if (engaged_ && w == weapon_)
    fired_ = std::min (fired_ + std::min (bullets, 6u), 100u);
}
bool ShotDiscipline::allow (
  float now, uint32_t target, unsigned w, bool request, bool ground, bool scoped, float speed, float recoil, const ShotPlan &plan,
  bool allowPointBlankNoScope) {
  if (!std::isfinite (now) || !std::isfinite (speed) || !std::isfinite (recoil))
    return false;
  if (w != weapon_ || target != target_) {
    const bool spray_transfer =
      (w == weapon_ && (w == 28u || w == 22u) && target != 0u && target_ != 0u &&
       engaged_ && plan_.mode == ShotMode::Spray && (now - started_) < 1.55f);
    weapon_ = w;
    target_ = target;
    if (spray_transfer) {
      // Legends multi-target AK/M4 spray transfer: keep firing smoothly onto 2nd enemy without pausing
      rest_ = false;
      restUntil_ = 0;
      plan_.bullets = std::min (fired_ + 10u, 28u);
    } else {
      fired_ = 0;
      engaged_ = false;
      rest_ = false;
      restUntil_ = 0;
    }
  }
  if (!request || !target) {
    if (!target)
      engaged_ = false;
    return false;
  }
  if (now < restUntil_ || (w == 18 && now < awpUntil_))
    return false;
  const bool awp_ok_unscoped = (w == 18 && allowPointBlankNoScope && speed <= 24.0f);
  if (!ground || speed > (engaged_ ? plan_.maxSpeed : plan.maxSpeed) || (w == 18 && !scoped && !awp_ok_unscoped))
    return false;
  if (rest_) {
    rest_ = false;
    engaged_ = false;
    fired_ = 0;
  }
  if (!engaged_) {
    plan_ = plan;
    fired_ = 0;
    started_ = now;
    engaged_ = true;
  }
  const float timeout = plan_.mode == ShotMode::Spray ? 1.8f : (plan_.mode == ShotMode::Burst ? 0.8f : 0.3f);
  const bool tap_waiting_deploy = ((plan_.mode == ShotMode::Tap || plan_.mode == ShotMode::Sniper) && fired_ == 0);
  if (fired_ >= plan_.bullets || (!tap_waiting_deploy && now - started_ > timeout) || (fired_ > 0 && recoil > plan_.recoilLimit)) {
    rest_ = true;
    restUntil_ = now + plan_.pause;
    return false;
  }
  return true;
}

void ProWeaponSwitchController::reset () {
  *this = ProWeaponSwitchController {};
}

unsigned ProWeaponSwitchController::selectBestSecondary (uint32_t weaponsMask) {
  if (weaponsMask & (1u << kWeaponDeagle))  return kWeaponDeagle;
  if (weaponsMask & (1u << kWeaponUSP))     return kWeaponUSP;
  if (weaponsMask & (1u << kWeaponGlock18)) return kWeaponGlock18;
  return 0u;
}

unsigned ProWeaponSwitchController::selectBestPrimary (uint32_t weaponsMask) {
  if (weaponsMask & (1u << kWeaponAWP))  return kWeaponAWP;
  if (weaponsMask & (1u << kWeaponAK47)) return kWeaponAK47;
  if (weaponsMask & (1u << kWeaponM4A1)) return kWeaponM4A1;
  return 0u;
}

void ProWeaponSwitchController::onShotFired (
    float now, unsigned w, int remainingPrimaryClip, unsigned firedInBurst,
    bool enemyVisible, float enemyDistance, AimStyle style, const DynamicAimTuning *dyn) {
  if (!std::isfinite (now)) return;
  if (w == kWeaponAWP) {
    lastPrimaryWeapon_ = kWeaponAWP;
    lastPrimaryShot_ = now;
    const float qq_delay = dyn ? dyn->awpQuickSwitchDelay : (style == AimStyle::Awper ? 0.085f : 0.115f);
    const float deagle_dist = dyn ? dyn->awpDeagleSwitchDist : 420.0f;
    switchAt_ = now + qq_delay;
    const bool closeThreat = (enemyVisible && enemyDistance < deagle_dist) || remainingPrimaryClip <= 0;
    activeReason_ = closeThreat ? SwitchReason::AwpPostShotQuickSwitch : SwitchReason::AwpPostShotKnifeQuickSwitch;
  }
  else if (w == kWeaponAK47 || w == kWeaponM4A1) {
    lastPrimaryWeapon_ = w;
    lastPrimaryShot_ = now;
    if (enemyVisible && enemyDistance < 850.0f) {
      if (remainingPrimaryClip <= 3) {
        switchAt_ = now + 0.05f;
        activeReason_ = SwitchReason::RifleEmptyOrLowClipCombat;
      }
      else if (firedInBurst >= 7u && remainingPrimaryClip <= 8 && enemyDistance < 600.0f) {
        switchAt_ = now + 0.07f;
        activeReason_ = SwitchReason::RifleSprayRecoilFinisher;
      }
    }
  }
}

void ProWeaponSwitchController::onKillConfirmed (
    float now, unsigned currentWeapon, uint32_t weaponsMask,
    int primaryClip, bool otherEnemyVisible, uint32_t seed) {
  if (!std::isfinite (now) || otherEnemyVisible || !isPrimaryWeapon (currentWeapon) || primaryClip < 4) return;
  if (switchAt_ >= 0.0f && activeReason_ == SwitchReason::PostKillQuickSwitch) return;
  uint32_t h = seed ^ (static_cast<uint32_t> (std::max (0.0f, now) * 100.0f) * 2654435761u);
  h ^= h >> 15;
  h *= 2246822519u;
  h ^= h >> 13;
  const unsigned pct = h % 100u;
  const unsigned threshold = (currentWeapon == kWeaponAWP) ? 88u : 52u;
  if (pct < threshold) {
    lastPrimaryWeapon_ = currentWeapon;
    switchAt_ = now + 0.11f;
    activeReason_ = SwitchReason::PostKillQuickSwitch;
    (void) weaponsMask;
  }
}

WeaponSwitchDecision ProWeaponSwitchController::evaluate (
    float now, unsigned currentWeapon, uint32_t weaponsMask,
    int primaryClip, int secondaryClip, bool isReloading,
    bool enemyVisible, float enemyDistance, bool isScoped,
    unsigned firedInBurst, AimStyle style, bool isTravelingToSpot,
    bool preferKnifeForBhop, bool approachingCombatCorner,
    const DynamicAimTuning *dyn, bool safeForKnifeSprint, uint32_t botSeed) {
  WeaponSwitchDecision out {};
  if (!std::isfinite (now)) return out;
  // Never yank an equipped CS 1.6 grenade/utility or C4 back to a firearm during mobility/pre-corner checks.
  if (currentWeapon == 4u || currentWeapon == 6u || currentWeapon == 9u || currentWeapon == 25u) {
    holdingSecondary_ = false;
    returnAt_ = -1.0f;
    switchAt_ = -1.0f;
    mobilitySprintEndAt_ = -1.0f;
    activeMobilityWeapon_ = 0u;
    activeReason_ = SwitchReason::None;
    return out;
  }
  const float deagle_dist = dyn ? dyn->awpDeagleSwitchDist : 420.0f;

  const unsigned sec = selectBestSecondary (weaponsMask);
  unsigned pri = selectBestPrimary (weaponsMask);
  if (lastPrimaryWeapon_ != 0u && (weaponsMask & (1u << lastPrimaryWeapon_))) {
    pri = lastPrimaryWeapon_;
  }

  // 0. Highest-priority pre-corner / threat return-to-primary when holding Knife or Secondary during mobility or Q-Q
  if (!isPrimaryWeapon (currentWeapon) && pri != 0u && primaryClip > 0 &&
      (activeReason_ == SwitchReason::RifleMobilitySprint ||
       activeReason_ == SwitchReason::AwpTravelWithDeagle ||
       activeReason_ == SwitchReason::AwpBhopKnifeMobility ||
       activeReason_ == SwitchReason::PostKillQuickSwitch)) {
    const bool awpCloseDefense = (pri == kWeaponAWP && enemyVisible && enemyDistance < deagle_dist && sec != 0u && secondaryClip > 0);
    if ((enemyVisible || approachingCombatCorner) && !awpCloseDefense) {
      holdingSecondary_ = false;
      returnAt_ = -1.0f;
      switchAt_ = -1.0f;
      mobilitySprintEndAt_ = -1.0f;
      activeMobilityWeapon_ = 0u;
      const SwitchReason rsn = approachingCombatCorner && !enemyVisible
        ? SwitchReason::PreCornerPrimaryDraw
        : SwitchReason::ReturnToPrimary;
      activeReason_ = rsn;
      ++returnToPrimarySwitches_;
      out = { true, pri, rsn, false, false };
      return out;
    }
  }

  // 1. Currently holding a Primary weapon (AWP, AK-47, or M4A1)
  if (isPrimaryWeapon (currentWeapon)) {
    lastPrimaryWeapon_ = currentWeapon;

    // 1.00 Post-Kill Q-Q quick-switch habit (matches reference video 00:08.75-00:09.87)
    if (activeReason_ == SwitchReason::PostKillQuickSwitch && switchAt_ >= 0.0f && now >= switchAt_) {
      if (enemyVisible || approachingCombatCorner) {
        switchAt_ = -1.0f;
        activeReason_ = SwitchReason::None;
      } else {
        const unsigned swapW = (sec != 0u && secondaryClip > 0) ? sec : kWeaponKnife;
        switchAt_ = -1.0f;
        holdingSecondary_ = true;
        activeSecondary_ = swapW;
        activeReason_ = SwitchReason::PostKillQuickSwitch;
        const float holdDur = 0.20f + static_cast<float> ((botSeed ^ static_cast<uint32_t> (now * 31.0f)) % 7u) * 0.01f;
        returnAt_ = now + holdDur;
        drawReadyAt_ = now + 0.05f;
        if (currentWeapon == kWeaponAWP) {
          if (swapW == kWeaponKnife) ++awpToKnifeSwitches_;
          else ++awpToSecondarySwitches_;
        } else {
          ++rifleToSecondarySwitches_;
        }
        out = { true, swapW, SwitchReason::PostKillQuickSwitch, false, true };
        return out;
      }
    }

    // 1.00b v9.3 Unified ParkourKnifeFlow / BHOP Knife Mobility for ALL primaries (AWP, AK-47, M4A1, etc.)
    // Eliminates RifleMobilitySprint 5.5s cooldown & 28% pistol pick when bot's BHOP brain wants knife speed-build
    if (preferKnifeForBhop && !enemyVisible && !isReloading && !approachingCombatCorner &&
        (currentWeapon == kWeaponAWP || primaryClip >= 6)) {
      switchAt_ = -1.0f;
      returnAt_ = -1.0f;
      holdingSecondary_ = true;
      activeSecondary_ = kWeaponKnife;
      activeReason_ = SwitchReason::AwpBhopKnifeMobility;
      drawReadyAt_ = now + 0.05f;
      if (currentWeapon == kWeaponAWP) ++awpToKnifeSwitches_;
      else ++rifleToSecondarySwitches_;
      out = { true, kWeaponKnife, SwitchReason::AwpBhopKnifeMobility, false, true };
      return out;
    }

    // 1.01 Safe-corridor Rifle (AK-47/M4A1) Knife/Pistol mobility sprint (reference video 00:04.5, 00:22.25, 00:25.50)
    if ((currentWeapon == kWeaponAK47 || currentWeapon == kWeaponM4A1) &&
        safeForKnifeSprint && !approachingCombatCorner && !enemyVisible && !isReloading &&
        primaryClip >= 12 && now >= mobilityCooldownUntil_) {
      uint32_t h = botSeed ^ (static_cast<uint32_t> (std::max (0.0f, now) * 17.0f) * 2654435761u);
      h ^= h >> 13;
      const bool pickPistol = (sec != 0u && secondaryClip > 0) && ((h % 100u) >= 72u);
      const unsigned mobW = pickPistol ? sec : kWeaponKnife;
      const float dur = 1.25f + static_cast<float> ((h >> 8u) % 111u) * 0.01f;
      holdingSecondary_ = true;
      activeSecondary_ = mobW;
      activeMobilityWeapon_ = mobW;
      activeReason_ = SwitchReason::RifleMobilitySprint;
      mobilitySprintEndAt_ = now + dur;
      returnAt_ = mobilitySprintEndAt_;
      mobilityCooldownUntil_ = now + 5.5f + static_cast<float> (botSeed % 5u) * 0.9f;
      drawReadyAt_ = now + 0.05f;
      ++rifleToSecondarySwitches_;
      out = { true, mobW, SwitchReason::RifleMobilitySprint, false, true };
      return out;
    }

    // 1.0 Pro AWPer Instant Post-Shot Knife Quick-Switch (3-1/Q) & Bhop Knife Mobility (works even if secondary empty)
    if (currentWeapon == kWeaponAWP) {
      if (switchAt_ >= 0.0f && now >= switchAt_) {
        const bool closeThreat = (enemyVisible && enemyDistance < deagle_dist && sec != 0u && secondaryClip > 0) ||
                                 (primaryClip <= 0 && sec != 0u && secondaryClip > 0);
        if (!closeThreat) {
          switchAt_ = -1.0f;
          holdingSecondary_ = true;
          activeSecondary_ = kWeaponKnife;
          activeReason_ = SwitchReason::AwpPostShotKnifeQuickSwitch;
          returnAt_ = now + (preferKnifeForBhop ? 0.78f : (style == AimStyle::Awper ? 0.22f : 0.42f));
          drawReadyAt_ = now + 0.05f;
          ++awpToKnifeSwitches_;
          out = { true, kWeaponKnife, SwitchReason::AwpPostShotKnifeQuickSwitch, false, true };
          return out;
        }
      }
      if (preferKnifeForBhop && !enemyVisible && !isReloading && !approachingCombatCorner) {
        switchAt_ = -1.0f;
        returnAt_ = -1.0f;
        holdingSecondary_ = true;
        activeSecondary_ = kWeaponKnife;
        activeReason_ = SwitchReason::AwpBhopKnifeMobility;
        drawReadyAt_ = now + 0.05f;
        ++awpToKnifeSwitches_;
        out = { true, kWeaponKnife, SwitchReason::AwpBhopKnifeMobility, false, true };
        return out;
      }
    }

    if (sec != 0u && secondaryClip > 0) {
      // 1A. Reloading primary when an enemy appears -> cancel reload and switch to Secondary immediately
      if (isReloading && enemyVisible) {
        switchAt_ = -1.0f;
        holdingSecondary_ = true;
        activeSecondary_ = sec;
        activeReason_ = SwitchReason::ReloadInterruptedByEnemy;
        returnAt_ = now + 1.15f;
        drawReadyAt_ = now + 0.10f;
        if (currentWeapon == kWeaponAWP) ++awpToSecondarySwitches_;
        else ++rifleToSecondarySwitches_;
        out = { true, sec, SwitchReason::ReloadInterruptedByEnemy, true, true };
        return out;
      }

      // 1B. Scheduled post-shot quick-switch ready
      if (switchAt_ >= 0.0f && now >= switchAt_) {
        switchAt_ = -1.0f;
        holdingSecondary_ = true;
        activeSecondary_ = sec;
        if (currentWeapon == kWeaponAWP) {
          const bool fightWithDeagle = (enemyVisible && enemyDistance < deagle_dist) || primaryClip <= 0;
          returnAt_ = now + (fightWithDeagle ? 1.25f : (style == AimStyle::Awper ? 0.12f : 0.16f));
          drawReadyAt_ = now + (style == AimStyle::Awper ? 0.08f : 0.11f);
          activeReason_ = SwitchReason::AwpPostShotQuickSwitch;
          ++awpToSecondarySwitches_;
          out = { true, sec, SwitchReason::AwpPostShotQuickSwitch, false, true };
          return out;
        }
        else {
          returnAt_ = now + 1.10f;
          drawReadyAt_ = now + 0.09f;
          if (activeReason_ == SwitchReason::None) activeReason_ = SwitchReason::RifleEmptyOrLowClipCombat;
          ++rifleToSecondarySwitches_;
          out = { true, sec, activeReason_, true, true };
          return out;
        }
      }

      // 1C. Direct AWP close-quarters defense: ONLY switch if clip empty OR AWP is mid-bolt-cycle (<1.30s since shot)!
      // When AWP is loaded & ready, keep AWP for Kingz0r 1-frame Fast-Zoom / Point-Blank Snap-Shot!
      if (currentWeapon == kWeaponAWP && enemyVisible) {
        if (primaryClip <= 0 || (enemyDistance < deagle_dist && (now - lastPrimaryShot_ < 1.30f))) {
          switchAt_ = -1.0f;
          holdingSecondary_ = true;
          activeSecondary_ = sec;
          activeReason_ = SwitchReason::AwpCloseQuartersDefense;
          returnAt_ = now + 1.25f;
          drawReadyAt_ = now + 0.09f;
          ++awpToSecondarySwitches_;
          out = { true, sec, SwitchReason::AwpCloseQuartersDefense, true, true };
          return out;
        }
      }

      // 1D. Pro AWP Mobility: while safely running clear corridors without approaching a corner, switch AWP -> Deagle (250 u/s)
      if (currentWeapon == kWeaponAWP && !enemyVisible && !isReloading && isTravelingToSpot &&
          safeForKnifeSprint && !approachingCombatCorner) {
        switchAt_ = -1.0f;
        returnAt_ = -1.0f;
        holdingSecondary_ = true;
        activeSecondary_ = sec;
        activeReason_ = SwitchReason::AwpTravelWithDeagle;
        drawReadyAt_ = now + 0.08f;
        ++awpToSecondarySwitches_;
        out = { true, sec, SwitchReason::AwpTravelWithDeagle, false, true };
        return out;
      }

      // 1E. Direct AK-47 / M4A1 combat triggers -> switch from Primary rifle to Secondary pistol
      if ((currentWeapon == kWeaponAK47 || currentWeapon == kWeaponM4A1) && enemyVisible) {
        if (primaryClip <= 3 && enemyDistance < 850.0f) {
          switchAt_ = -1.0f;
          holdingSecondary_ = true;
          activeSecondary_ = sec;
          activeReason_ = SwitchReason::RifleEmptyOrLowClipCombat;
          returnAt_ = now + 1.15f;
          drawReadyAt_ = now + 0.09f;
          ++rifleToSecondarySwitches_;
          out = { true, sec, SwitchReason::RifleEmptyOrLowClipCombat, true, true };
          return out;
        }
        if (firedInBurst >= 7u && primaryClip <= 8 && enemyDistance < 600.0f) {
          switchAt_ = -1.0f;
          holdingSecondary_ = true;
          activeSecondary_ = sec;
          activeReason_ = SwitchReason::RifleSprayRecoilFinisher;
          returnAt_ = now + 1.05f;
          drawReadyAt_ = now + 0.09f;
          ++rifleToSecondarySwitches_;
          out = { true, sec, SwitchReason::RifleSprayRecoilFinisher, true, true };
          return out;
        }
      }
    }
  }

  // 2.00 Currently holding Knife/Secondary for RifleMobilitySprint or PostKillQuickSwitch
  if ((activeReason_ == SwitchReason::RifleMobilitySprint || activeReason_ == SwitchReason::PostKillQuickSwitch) &&
      holdingSecondary_ && pri != 0u && primaryClip > 0) {
    const bool expireMobility = (activeReason_ == SwitchReason::RifleMobilitySprint) &&
                                (!safeForKnifeSprint || (mobilitySprintEndAt_ >= 0.0f && now >= mobilitySprintEndAt_));
    const bool expireQQ = (activeReason_ == SwitchReason::PostKillQuickSwitch) &&
                          (returnAt_ >= 0.0f && now >= returnAt_);
    if (expireMobility || expireQQ || (activeReason_ == SwitchReason::RifleMobilitySprint && isReloading)) {
      holdingSecondary_ = false;
      returnAt_ = -1.0f;
      switchAt_ = -1.0f;
      mobilitySprintEndAt_ = -1.0f;
      activeMobilityWeapon_ = 0u;
      const SwitchReason rsn = (activeReason_ == SwitchReason::RifleMobilitySprint)
        ? SwitchReason::PreCornerPrimaryDraw
        : SwitchReason::ReturnToPrimary;
      activeReason_ = rsn;
      ++returnToPrimarySwitches_;
      out = { true, pri, rsn, false, false };
      return out;
    }
    out.holdingSecondary = true;
    return out;
  }

  // 2.0 Currently holding Knife during Pro AWPer Bhop Mobility or Post-Shot Knife Quick-Switch
  if (currentWeapon == kWeaponKnife && pri == kWeaponAWP && primaryClip > 0 &&
      (activeReason_ == SwitchReason::AwpPostShotKnifeQuickSwitch ||
       activeReason_ == SwitchReason::AwpBhopKnifeMobility ||
       approachingCombatCorner)) {
    if (enemyVisible) {
      if (enemyDistance < deagle_dist && sec != 0u && secondaryClip > 0) {
        activeReason_ = SwitchReason::AwpCloseQuartersDefense;
        activeSecondary_ = sec;
        holdingSecondary_ = true;
        returnAt_ = now + 1.25f;
        ++awpToSecondarySwitches_;
        out = { true, sec, SwitchReason::AwpCloseQuartersDefense, false, true };
        return out;
      }
      holdingSecondary_ = false;
      returnAt_ = -1.0f;
      switchAt_ = -1.0f;
      activeReason_ = SwitchReason::ReturnToPrimary;
      ++returnToPrimarySwitches_;
      out = { true, kWeaponAWP, SwitchReason::ReturnToPrimary, false, false };
      return out;
    }
    if (approachingCombatCorner) {
      // Mid-Air / Pre-Peek AWP Draw so deploy completes right on touchdown!
      holdingSecondary_ = false;
      returnAt_ = -1.0f;
      switchAt_ = -1.0f;
      activeReason_ = SwitchReason::AwpMidAirPreDraw;
      ++returnToPrimarySwitches_;
      out = { true, kWeaponAWP, SwitchReason::AwpMidAirPreDraw, false, false };
      return out;
    }
    if (activeReason_ == SwitchReason::AwpPostShotKnifeQuickSwitch && returnAt_ >= 0.0f && now >= returnAt_ && !preferKnifeForBhop) {
      holdingSecondary_ = false;
      returnAt_ = -1.0f;
      switchAt_ = -1.0f;
      activeReason_ = SwitchReason::ReturnToPrimary;
      ++returnToPrimarySwitches_;
      out = { true, kWeaponAWP, SwitchReason::ReturnToPrimary, false, false };
      return out;
    }
    if (activeReason_ == SwitchReason::AwpBhopKnifeMobility && !preferKnifeForBhop && !isTravelingToSpot) {
      holdingSecondary_ = false;
      returnAt_ = -1.0f;
      switchAt_ = -1.0f;
      activeReason_ = SwitchReason::ReturnToPrimary;
      ++returnToPrimarySwitches_;
      out = { true, kWeaponAWP, SwitchReason::ReturnToPrimary, false, false };
      return out;
    }
    out.holdingSecondary = true;
    return out;
  }

  // 2. Currently holding a Secondary weapon (Deagle, USP, or Glock18) or in active secondary switch window
  if (isSecondaryWeapon (currentWeapon) || holdingSecondary_) {
    if (pri != 0u && primaryClip > 0) {
      // Secondary magazine empty while primary has ammo -> immediately switch back to Primary
      if (secondaryClip <= 0) {
        holdingSecondary_ = false;
        returnAt_ = -1.0f;
        switchAt_ = -1.0f;
        activeReason_ = SwitchReason::ReturnToPrimary;
        ++returnToPrimarySwitches_;
        out = { true, pri, SwitchReason::ReturnToPrimary, false, false };
        return out;
      }

      // Handle AWP Travel-With-Deagle state: keep Deagle while moving to spot, switch to AWP upon arrival at spot!
      if (pri == kWeaponAWP && activeReason_ == SwitchReason::AwpTravelWithDeagle) {
        if (enemyVisible) {
          if (enemyDistance < 420.0f) {
            // Close-quarters surprise while running with Deagle -> fight with Deagle!
            activeReason_ = SwitchReason::AwpCloseQuartersDefense;
            returnAt_ = now + 1.25f;
            out.holdingSecondary = true;
            return out;
          }
          // Medium/long-range enemy spotted -> immediately draw AWP!
          holdingSecondary_ = false;
          returnAt_ = -1.0f;
          switchAt_ = -1.0f;
          activeReason_ = SwitchReason::ReturnToPrimary;
          ++returnToPrimarySwitches_;
          out = { true, kWeaponAWP, SwitchReason::ReturnToPrimary, false, false };
          return out;
        }
        if (isTravelingToSpot) {
          // Still running toward spot -> keep holding Deagle for light & fast footsteps (250 u/s)
          holdingSecondary_ = true;
          out.holdingSecondary = true;
          return out;
        }
        // Arrived at spot! Switch from Deagle to AWP immediately!
        holdingSecondary_ = false;
        returnAt_ = -1.0f;
        switchAt_ = -1.0f;
        activeReason_ = SwitchReason::ReturnToPrimary;
        ++returnToPrimarySwitches_;
        out = { true, kWeaponAWP, SwitchReason::ReturnToPrimary, false, false };
        return out;
      }

      // Keep secondary active while fighting a close/mid-range visible enemy if AWP is on cooldown/unsuited or rifle clip is critically low
      if (enemyVisible && secondaryClip > 0) {
        if (pri == kWeaponAWP && (enemyDistance < 420.0f || (now - lastPrimaryShot_ < 1.20f && enemyDistance < 900.0f))) {
          returnAt_ = std::max (returnAt_, now + 0.30f);
        } else if (pri == kWeaponAWP && enemyDistance >= 420.0f && (now - lastPrimaryShot_ >= 1.20f)) {
          // Legends clutch re-AWP: bolt-cycle complete at mid/long range -> snap back to AWP for final quick-scope!
          returnAt_ = now;
        }
        else if ((pri == kWeaponAK47 || pri == kWeaponM4A1) && primaryClip <= 3 && enemyDistance < 800.0f) {
          returnAt_ = std::max (returnAt_, now + 0.45f);
        }
      }

      // If AWP bot finished post-shot quick-switch and is now traveling to reposition with no enemy visible, transition to AwpTravelWithDeagle
      if (pri == kWeaponAWP && !enemyVisible && isTravelingToSpot && returnAt_ >= 0.0f && now >= returnAt_) {
        returnAt_ = -1.0f;
        holdingSecondary_ = true;
        activeReason_ = SwitchReason::AwpTravelWithDeagle;
        out.holdingSecondary = true;
        return out;
      }

      if (returnAt_ >= 0.0f && now >= returnAt_) {
        holdingSecondary_ = false;
        returnAt_ = -1.0f;
        switchAt_ = -1.0f;
        activeReason_ = SwitchReason::ReturnToPrimary;
        ++returnToPrimarySwitches_;
        out = { true, pri, SwitchReason::ReturnToPrimary, false, false };
        return out;
      }
    }
    out.holdingSecondary = holdingSecondary_;
  }
  return out;
}

PenetrationBudget penetrationBudget (unsigned w) {
  switch (w) {
  case 28:
    return { 39, 5000, 1 };
  case 22:
  case 15:
    return { 35, 4000, 1 };
  case 18:
    return { 45, 8000, 2 };
  case 26:
    return { 30, 1000, 1 };
  default:
    return {};
  }
}
float materialPower (char m) {
  switch (m) {
  case 'M':
    return 0.15f;
  case 'C':
    return 0.25f;
  case 'G':
  case 'V':
    return 0.5f;
  case 'T':
    return 0.65f;
  case 'P':
    return 0.4f;
  default:
    return 1;
  }
}
bool plausibleWall (unsigned w, char material, float thickness, float distance) {
  const auto p = penetrationBudget (w);
  return std::isfinite (thickness) && std::isfinite (distance) && thickness > 0 && distance >= 0 && distance < p.range && p.walls > 0 &&
         thickness <= p.power * materialPower (material);
}
float deagleResetPause (float distance) {
  if (!std::isfinite (distance) || distance < 360.0f) return 0.22f;
  if (distance <= 820.0f) return 0.33f;
  return 0.37f;
}

Vec computeAwpVelocityLead (const Vec &selfOrigin, const Vec &targetOrigin, const Vec &targetVel, float leadTimeSec) {
  const float dx = targetOrigin.x - selfOrigin.x;
  const float dy = targetOrigin.y - selfOrigin.y;
  const float dist2d = std::hypot (dx, dy);
  if (!std::isfinite (dist2d) || dist2d < 16.0f) return Vec (0.0f, 0.0f, 0.0f);
  // Lateral unit vector perpendicular to sightline
  const float rx = -dy / dist2d;
  const float ry =  dx / dist2d;
  const float lateralSpeed = targetVel.x * rx + targetVel.y * ry;
  const float t = std::clamp (std::isfinite (leadTimeSec) ? leadTimeSec : 0.045f, 0.01f, 0.10f);
  const float lead = std::clamp (lateralSpeed * t, -kMaxAwpVelocityLead, kMaxAwpVelocityLead);
  return Vec (rx * lead, ry * lead, 0.0f);
}

float holdingAngleReactionGap (unsigned weapon) {
  if (weapon == 18u || weapon == 3u || weapon == 13u || weapon == 24u) return kNeoHoldGapAwp;   // +28u AWP / Sniper
  if (weapon == 28u || weapon == 22u || weapon == 8u || weapon == 27u || weapon == 14u || weapon == 15u) return kNeoHoldGapRifle; // +20u Rifle
  return 16.0f;
}

Vec computeHoldingAngleGapOffset (unsigned weapon, const Vec &selfOrigin, const Vec &cornerPoint, float peekSign) {
  const float dx = cornerPoint.x - selfOrigin.x;
  const float dy = cornerPoint.y - selfOrigin.y;
  const float dist2d = std::hypot (dx, dy);
  if (!std::isfinite (dist2d) || dist2d < 16.0f) return Vec (0.0f, 0.0f, 0.0f);
  const float rx = -dy / dist2d;
  const float ry =  dx / dist2d;
  const float sign = (peekSign >= 0.0f) ? 1.0f : -1.0f;
  const float gap = holdingAngleReactionGap (weapon);
  return Vec (rx * (sign * gap), ry * (sign * gap), 0.0f);
}

} // namespace rbcc
#endif
