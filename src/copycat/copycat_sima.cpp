#include "copycat_sima.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace rbcc::sima {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kDegToRad = kPi / 180.0f;

float wrap180 (float a) {
  if (!std::isfinite (a)) return 0.0f;
  a = std::fmod (a + 180.0f, 360.0f);
  if (a < 0.0f) a += 360.0f;
  return a - 180.0f;
}

float angleDiff (float from, float to) {
  return wrap180 (to - from);
}

std::string toLower (const std::string &in) {
  std::string out;
  out.reserve (in.size ());
  for (unsigned char c : in) {
    out.push_back (static_cast<char> (std::tolower (c)));
  }
  return out;
}

bool hasWord (const std::string &hay, const char *needle) {
  const std::string n (needle);
  if (n.empty ()) return false;
  size_t pos = hay.find (n);
  while (pos != std::string::npos) {
    const bool leftOk = (pos == 0u) || !std::isalnum (static_cast<unsigned char> (hay[pos - 1u]));
    const bool rightOk = (pos + n.size () >= hay.size ()) || !std::isalnum (static_cast<unsigned char> (hay[pos + n.size ()]));
    if (leftOk && rightOk) return true;
    pos = hay.find (n, pos + 1u);
  }
  return false;
}

bool hasSubstr (const std::string &hay, const char *needle) {
  return hay.find (needle) != std::string::npos;
}

} // namespace

// ---------------------------------------------------------------------------
// 1. TeamChatReasoner
// ---------------------------------------------------------------------------
void TeamChatReasoner::reset () {
  directive_ = TeamDirective {};
}

void TeamChatReasoner::expireIfNeeded (float now) {
  if (directive_.goal != DirectiveGoal::None && now > directive_.expiresAt) {
    directive_ = TeamDirective {};
  }
}

const TeamDirective &TeamChatReasoner::current (float now) const {
  if (directive_.active (now)) return directive_;
  return empty_;
}

bool TeamChatReasoner::interpret (float now, const std::string &text, std::string &replyOut) {
  replyOut.clear ();
  if (text.empty () || !std::isfinite (now)) return false;

  const std::string low = toLower (text);

  TeamDirective next {};
  bool matched = false;

  // Detect tempo / stealth / aggression modifiers (English + Indonesian)
  const bool wantSlow = hasWord (low, "slow") || hasWord (low, "walk") || hasWord (low, "shift") ||
                        hasWord (low, "quiet") || hasWord (low, "pelan") || hasSubstr (low, "jangan berisik") ||
                        hasWord (low, "stealth") || hasWord (low, "santai");
  const bool wantFast = hasWord (low, "rush") || hasWord (low, "fast") || hasWord (low, "push") ||
                        hasWord (low, "gas") || hasWord (low, "cepat") || hasWord (low, "maju") ||
                        hasWord (low, "gaskeun");
  const bool wantHold = hasWord (low, "hold") || hasWord (low, "stay") || hasWord (low, "wait") ||
                        hasWord (low, "tahan") || hasWord (low, "jaga") || hasSubstr (low, "jangan peek") ||
                        hasSubstr (low, "dont peek") || hasSubstr (low, "don't peek");
  const bool wantSupport = hasWord (low, "cover") || hasWord (low, "backup") || hasWord (low, "follow") ||
                           hasWord (low, "regroup") || hasWord (low, "bantu") || hasWord (low, "ikut") ||
                           hasWord (low, "tolong");
  const bool wantSave = hasWord (low, "save") || hasWord (low, "mundur") || hasWord (low, "fallback") ||
                        hasWord (low, "retreat");

  // Detect site / map callout
  const bool siteA = hasWord (low, "a") || hasSubstr (low, "site a") || hasSubstr (low, "long a") ||
                     hasSubstr (low, "short a") || hasSubstr (low, "ke a") || hasSubstr (low, "go a");
  const bool siteB = hasWord (low, "b") || hasSubstr (low, "site b") || hasSubstr (low, "tunnels") ||
                     hasSubstr (low, "ke b") || hasSubstr (low, "go b");
  const bool siteMid = hasWord (low, "mid") || hasWord (low, "middle") || hasWord (low, "tengah") ||
                       hasWord (low, "short") || hasWord (low, "catwalk");

  const bool wantFlash = hasWord (low, "flash") || hasWord (low, "popflash");
  const bool wantSmoke = hasWord (low, "smoke") || hasWord (low, "asap");

  if (wantSave) {
    next.goal = DirectiveGoal::FallbackSave;
    next.stealthBias = 0.75f;
    matched = true;
    replyOut = "Copy, falling back and playing safe.";
  } else if (siteA && (wantFast || wantSlow || wantHold || hasSubstr (low, "go a") || hasSubstr (low, "ke a") || hasSubstr (low, "site a"))) {
    next.goal = DirectiveGoal::AttackA;
    matched = true;
    replyOut = wantSlow ? "Copy, working A slow and slicing angles."
                        : (wantHold ? "Roger, holding A angles." : "Roger, pushing A now.");
  } else if (siteB && (wantFast || wantSlow || wantHold || hasSubstr (low, "go b") || hasSubstr (low, "ke b") || hasSubstr (low, "site b"))) {
    next.goal = DirectiveGoal::AttackB;
    matched = true;
    replyOut = wantSlow ? "Copy, creeping into B quietly."
                        : (wantHold ? "Roger, locking down B site." : "Roger, executing B fast.");
  } else if (siteMid) {
    next.goal = DirectiveGoal::ControlMid;
    matched = true;
    replyOut = wantHold ? "Copy, holding Mid control." : "Roger, taking Mid control.";
  } else if (wantHold) {
    next.goal = DirectiveGoal::HoldAngle;
    next.holdPosition = true;
    next.stealthBias = 0.70f;
    matched = true;
    replyOut = "Copy, holding angle and not overpeeking.";
  } else if (wantSupport) {
    next.goal = DirectiveGoal::SupportHuman;
    matched = true;
    replyOut = "On my way, covering your angle.";
  } else if (wantSlow || wantFast || wantFlash || wantSmoke) {
    next.goal = wantFast ? DirectiveGoal::ControlMid : DirectiveGoal::HoldAngle;
    matched = true;
    replyOut = wantSlow ? "Copy, walking quiet and checking corners."
                        : "Roger, speeding up the push.";
  }

  if (!matched) return false;

  next.issuedAt = now;
  next.expiresAt = now + 28.0f;
  if (wantSlow) next.stealthBias = std::max (next.stealthBias, 0.90f);
  if (wantFast) next.aggressionBias = 0.92f;
  if (wantHold) next.holdPosition = true;
  next.requestFlash = wantFlash;
  next.requestSmoke = wantSmoke;

  directive_ = next;
  return true;
}

// ---------------------------------------------------------------------------
// 2. RoundSelfImprover
// ---------------------------------------------------------------------------
void RoundSelfImprover::reset () {
  table_.fill (SpatialLesson {});
  totalDeaths_ = 0u;
  totalKills_ = 0u;
  roundsObserved_ = 0u;
}

void RoundSelfImprover::onNewRound () {
  ++roundsObserved_;
  // Exponential decay each round so bots stay adaptive when enemies change setups
  for (auto &cell : table_) {
    if (!cell.occupied) continue;
    cell.dangerScore *= 0.88f;
    cell.masteryScore *= 0.92f;
    if (cell.dangerScore < 0.03f && cell.masteryScore < 0.03f) {
      cell = SpatialLesson {};
    }
  }
}

uint32_t RoundSelfImprover::hashCell (int32_t cx, int32_t cy) {
  uint32_t h = static_cast<uint32_t> (cx) * 73856093u ^ static_cast<uint32_t> (cy) * 19349663u;
  h ^= h >> 13;
  return h & static_cast<uint32_t> (kTableSize - 1u);
}

SpatialLesson *RoundSelfImprover::findOrCreate (int32_t cx, int32_t cy) {
  const uint32_t start = hashCell (cx, cy);
  SpatialLesson *evict = &table_[start];
  for (size_t i = 0; i < kTableSize; ++i) {
    auto &slot = table_[(start + i) & (kTableSize - 1u)];
    if (!slot.occupied) {
      slot.occupied = true;
      slot.cellX = cx;
      slot.cellY = cy;
      return &slot;
    }
    if (slot.cellX == cx && slot.cellY == cy) return &slot;
    if (slot.dangerScore + slot.masteryScore < evict->dangerScore + evict->masteryScore) {
      evict = &slot;
    }
  }
  *evict = SpatialLesson {};
  evict->occupied = true;
  evict->cellX = cx;
  evict->cellY = cy;
  return evict;
}

const SpatialLesson *RoundSelfImprover::find (int32_t cx, int32_t cy) const {
  const uint32_t start = hashCell (cx, cy);
  for (size_t i = 0; i < kTableSize; ++i) {
    const auto &slot = table_[(start + i) & (kTableSize - 1u)];
    if (!slot.occupied) return nullptr;
    if (slot.cellX == cx && slot.cellY == cy) return &slot;
  }
  return nullptr;
}

void RoundSelfImprover::observeDeath (const Vec3 &victimPos, const Vec3 &killerPos, bool hasKillerPos) {
  const int32_t cx = static_cast<int32_t> (std::floor (victimPos.x / kCellSize));
  const int32_t cy = static_cast<int32_t> (std::floor (victimPos.y / kCellSize));
  auto *cell = findOrCreate (cx, cy);
  cell->deaths = static_cast<uint16_t> (std::min<uint32_t> (cell->deaths + 1u, 65000u));
  cell->dangerScore = std::min (1.0f, cell->dangerScore + 0.42f);
  if (hasKillerPos) {
    const float dx = killerPos.x - victimPos.x;
    const float dy = killerPos.y - victimPos.y;
    if (dx * dx + dy * dy > 16.0f) {
      const float yaw = std::atan2 (dy, dx) * kRadToDeg;
      cell->threatYaw = cell->hasThreatYaw
        ? wrap180 (cell->threatYaw + angleDiff (cell->threatYaw, yaw) * 0.65f)
        : yaw;
      cell->hasThreatYaw = true;
    }
  }
  ++totalDeaths_;
}

void RoundSelfImprover::observeDamageTaken (const Vec3 &victimPos, const Vec3 &attackerPos, float dmg, bool hasAttackerPos) {
  if (dmg <= 5.0f) return;
  const int32_t cx = static_cast<int32_t> (std::floor (victimPos.x / kCellSize));
  const int32_t cy = static_cast<int32_t> (std::floor (victimPos.y / kCellSize));
  auto *cell = findOrCreate (cx, cy);
  cell->dangerScore = std::min (1.0f, cell->dangerScore + std::clamp (dmg / 250.0f, 0.05f, 0.28f));
  if (hasAttackerPos) {
    const float dx = attackerPos.x - victimPos.x;
    const float dy = attackerPos.y - victimPos.y;
    if (dx * dx + dy * dy > 16.0f) {
      const float yaw = std::atan2 (dy, dx) * kRadToDeg;
      cell->threatYaw = cell->hasThreatYaw
        ? wrap180 (cell->threatYaw + angleDiff (cell->threatYaw, yaw) * 0.45f)
        : yaw;
      cell->hasThreatYaw = true;
    }
  }
}

void RoundSelfImprover::observeKill (const Vec3 &killerPos) {
  const int32_t cx = static_cast<int32_t> (std::floor (killerPos.x / kCellSize));
  const int32_t cy = static_cast<int32_t> (std::floor (killerPos.y / kCellSize));
  auto *cell = findOrCreate (cx, cy);
  cell->kills = static_cast<uint16_t> (std::min<uint32_t> (cell->kills + 1u, 65000u));
  cell->masteryScore = std::min (1.0f, cell->masteryScore + 0.35f);
  cell->dangerScore = std::max (0.0f, cell->dangerScore - 0.12f);
  ++totalKills_;
}

SpatialAdvice RoundSelfImprover::query (const Vec3 &pos) const {
  SpatialAdvice out {};
  const int32_t cx = static_cast<int32_t> (std::floor (pos.x / kCellSize));
  const int32_t cy = static_cast<int32_t> (std::floor (pos.y / kCellSize));

  // Query 3x3 neighborhood so bot senses danger BEFORE stepping directly into the lethal pixel
  float bestDanger = 0.0f;
  float bestMastery = 0.0f;
  for (int32_t ox = -1; ox <= 1; ++ox) {
    for (int32_t oy = -1; oy <= 1; ++oy) {
      const auto *cell = find (cx + ox, cy + oy);
      if (!cell) continue;
      const float weight = (ox == 0 && oy == 0) ? 1.0f : 0.65f;
      const float d = cell->dangerScore * weight;
      const float m = cell->masteryScore * weight;
      if (d > bestDanger) {
        bestDanger = d;
        if (cell->hasThreatYaw) {
          out.hasThreatYaw = true;
          out.threatYaw = cell->threatYaw;
        }
      }
      if (m > bestMastery) bestMastery = m;
    }
  }

  out.danger = bestDanger;
  out.mastery = bestMastery;
  out.cautionPieSlice = (bestDanger >= 0.45f);
  out.suggestedStealth = (bestDanger >= 0.55f) ? std::min (0.85f, bestDanger) : 0.0f;
  return out;
}

// ---------------------------------------------------------------------------
// 3. FluidLocomotionEngine (Spline + 3D Obstacle Avoidance + Pie-Slicing)
// ---------------------------------------------------------------------------
void FluidLocomotionEngine::reset () {
  smoothYaw_ = 0.0f;
  smoothPitch_ = 0.0f;
  smoothFwd_ = 0.0f;
  smoothSide_ = 0.0f;
  initialized_ = false;
}

FluidCommand FluidLocomotionEngine::update (const FluidSensor &s) {
  FluidCommand out {};
  if (s.combatVisible || s.holdingSpot || !s.onGround || s.narrowSpace) {
    initialized_ = false;
    return out;
  }

  const float dt = std::clamp (s.dt, 0.002f, 0.05f);
  const float dx1 = s.currentTarget.x - s.pos.x;
  const float dy1 = s.currentTarget.y - s.pos.y;
  const float dist1 = std::hypot (dx1, dy1);
  if (dist1 < 8.0f && !s.hasNextTarget) return out;

  // 1. Straight-Corridor Lock + Spline Corner-Cutting only on genuine turns (>= 20 deg)
  float goalX = s.currentTarget.x;
  float goalY = s.currentTarget.y;
  const float yawToCur = std::atan2 (dy1, dx1) * kRadToDeg;
  bool genuineTurn = false;
  if (s.hasNextTarget && dist1 < 140.0f) {
    const float segDx = s.nextTarget.x - s.currentTarget.x;
    const float segDy = s.nextTarget.y - s.currentTarget.y;
    if (segDx * segDx + segDy * segDy > 256.0f) {
      const float segYaw = std::atan2 (segDy, segDx) * kRadToDeg;
      genuineTurn = std::fabs (angleDiff (yawToCur, segYaw)) >= 20.0f;
      if (genuineTurn) {
        const float t = std::clamp (1.0f - (dist1 / 140.0f), 0.0f, 0.65f);
        const float blend = t * t * (3.0f - 2.0f * t);
        goalX = s.currentTarget.x + segDx * blend;
        goalY = s.currentTarget.y + segDy * blend;
      }
    }
  }

  const float gdx = goalX - s.pos.x;
  const float gdy = goalY - s.pos.y;
  const float gDist = std::hypot (gdx, gdy);
  if (gDist < 4.0f) return out;

  const float goalYaw = std::atan2 (gdy, gdx) * kRadToDeg;

  // 2. Ultra-Tight 3D Obstacle Avoidance: ONLY nudge when scraping < 30u from a wall or center is blocked
  auto closePressure = [] (float frac) -> float {
    const float c = std::clamp (frac, 0.0f, 1.0f);
    return (c < 0.30f) ? ((0.30f - c) / 0.30f) : 0.0f;
  };
  const float leftPressure = closePressure (s.feelerLeft20) * 0.85f + closePressure (s.feelerLeft45) * 0.25f;
  const float rightPressure = closePressure (s.feelerRight20) * 0.85f + closePressure (s.feelerRight45) * 0.25f;
  const float centerBlocked = (s.feelerCenter < 0.35f) ? ((0.35f - std::clamp (s.feelerCenter, 0.0f, 0.35f)) / 0.35f) : 0.0f;

  // On straight runs with balanced corridor walls, keep avoidYawOffset = 0 (zero S-curve drifting!)
  const float corridorDamp = (leftPressure > 0.02f && rightPressure > 0.02f) ? 0.15f : 1.0f;
  const float diff = rightPressure - leftPressure;
  float avoidYawOffset = (std::fabs (diff) > 0.15f) ? (diff * 18.0f * corridorDamp) : 0.0f;
  if (centerBlocked > 0.15f) {
    const float escapeDir = (leftPressure <= rightPressure) ? 1.0f : -1.0f;
    avoidYawOffset += escapeDir * centerBlocked * 30.0f;
  }
  const float moveYaw = wrap180 (goalYaw + std::clamp (avoidYawOffset, -36.0f, 36.0f));

  // 3. Organic Look-Ahead & Caution Pie-Slicing Camera
  float targetLookYaw = goalYaw;
  if (s.advice.cautionPieSlice && s.advice.hasThreatYaw) {
    // Self-improvement: smoothly pre-aim toward historically lethal angle as we approach the corner!
    const float dThreat = angleDiff (goalYaw, s.advice.threatYaw);
    if (std::fabs (dThreat) < 95.0f) {
      targetLookYaw = wrap180 (goalYaw + dThreat * 0.78f);
    }
  } else if (genuineTurn && s.hasNextTarget && dist1 < 180.0f) {
    // Natural human pie-slicing: eyes lead the body into the upcoming corridor
    const float nextYaw = std::atan2 (s.nextTarget.y - s.pos.y, s.nextTarget.x - s.pos.x) * kRadToDeg;
    const float lead = std::clamp (1.0f - (dist1 / 220.0f), 0.0f, 1.0f) * 0.65f;
    targetLookYaw = wrap180 (goalYaw + angleDiff (goalYaw, nextYaw) * lead);
  }

  const float targetLookPitch = std::clamp (s.viewPitch * 0.35f, -14.0f, 14.0f);

  if (!initialized_) {
    smoothYaw_ = s.viewYaw;
    smoothPitch_ = s.viewPitch;
    smoothFwd_ = s.maxSpeed;
    smoothSide_ = 0.0f;
    initialized_ = true;
  }

  // Critically-damped smooth eye rotation with 1.2 deg deadband (zero micro-oscillation)
  const float yawAlpha = 1.0f - std::exp (-dt * 14.0f);
  const float dYaw = angleDiff (smoothYaw_, targetLookYaw);
  if (std::fabs (dYaw) > 1.2f) {
    smoothYaw_ = wrap180 (smoothYaw_ + dYaw * yawAlpha);
  }
  smoothPitch_ = smoothPitch_ + (targetLookPitch - smoothPitch_) * yawAlpha;

  // 4. Direct Zero-Phase-Lag Projection onto Bot View Frame (eliminates 2nd-order S/Z footwork lag!)
  const float relRad = angleDiff (s.viewYaw, moveYaw) * kDegToRad;
  const bool wantStealth = (s.directive.stealthBias >= 0.65f) ||
                           (s.advice.suggestedStealth >= 0.60f && s.directive.aggressionBias < 0.65f);
  const float targetSpeed = wantStealth ? std::min (s.maxSpeed * 0.50f, 128.0f) : s.maxSpeed;

  const float rawFwd = std::cos (relRad) * targetSpeed;
  // In GoldSrc, positive side moves RIGHT, which corresponds to -sin(relYaw) when +yaw is LEFT
  const float rawSide = -std::sin (relRad) * targetSpeed;

  // Crisp single-stage projection with deadzone on tiny lateral drift so legs run straight in corridors
  smoothFwd_ = rawFwd;
  smoothSide_ = (std::fabs (rawSide) < 12.0f) ? 0.0f : rawSide;

  out.active = true;
  out.forward = std::clamp (smoothFwd_, -s.maxSpeed, s.maxSpeed);
  out.side = std::clamp (smoothSide_, -s.maxSpeed, s.maxSpeed);
  out.applyLook = true;
  out.desiredYaw = smoothYaw_;
  out.desiredPitch = smoothPitch_;
  out.walkStealth = wantStealth;
  return out;
}

} // namespace rbcc::sima
