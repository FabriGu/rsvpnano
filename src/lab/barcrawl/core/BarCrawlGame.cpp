#include "lab/barcrawl/core/BarCrawlGame.h"

#include <algorithm>
#include <cmath>

namespace lab::barcrawl {

namespace {

constexpr float kStepS = static_cast<float>(kSimStepMs) / 1000.0f;

bool overlaps(const Entity &a, const Entity &b) { return a.x < b.right() && b.x < a.right(); }

void countDown(uint16_t &timerMs) {
  timerMs = timerMs > kSimStepMs ? static_cast<uint16_t>(timerMs - kSimStepMs) : 0;
}

}  // namespace

float tiltFullG(Sensitivity sensitivity) {
  const uint8_t index = static_cast<uint8_t>(sensitivity);
  return kTiltFullG[index <= 2 ? index : kDefaultSensitivity];
}

float heroSpeedPxS(float tiltG, Sensitivity sensitivity) {
  const float magnitude = std::fabs(tiltG);
  if (!(magnitude > kTiltDeadG)) {
    return 0.0f;  // the dead zone, and NaN from a bad sample
  }
  const float fullG = tiltFullG(sensitivity);
  float t = (magnitude - kTiltDeadG) / (fullG - kTiltDeadG);
  t = t > 1.0f ? 1.0f : t;
  const float smooth = t * t * (3.0f - 2.0f * t);
  return (tiltG < 0.0f ? -1.0f : 1.0f) * kHeroMaxSpeedPxS * smooth;
}

// --- Run control ----------------------------------------------------------------

void Game::begin(Sensitivity sensitivity) {
  sensitivity_ = sensitivity;
  paused_ = false;
  accMs_ = 0;
  phaseMs_ = 0;
  playMs_ = 0;
  penaltyMs_ = 0;
  deaths_ = 0;
  corridorDeaths_ = 0;
  lastDeathCause_ = DeathCause::None;
  quakeChargeMs_ = kQuakeRechargeMs;  // a run starts with one quake ready
  quakeFlashMs_ = 0;
  killMarkMs_ = 0;
  pendingPoke_ = false;
  pendingQuake_ = false;
  corridorIndex_ = corridor_.index;
  loadCorridor();
  phase_ = Phase::Playing;
}

void Game::startRun(uint32_t baseSeed, Sensitivity sensitivity) {
  generated_ = true;
  baseSeed_ = baseSeed;
  corridorsInRun_ = kCorridorsPerRun;
  corridor_ = generate(baseSeed, 0);
  begin(sensitivity);
}

void Game::startSingle(const Corridor &corridor, Sensitivity sensitivity) {
  generated_ = false;
  baseSeed_ = corridor.seed;
  corridorsInRun_ = 1;
  corridor_ = corridor;
  begin(sensitivity);
}

void Game::stop() {
  phase_ = Phase::Idle;
  paused_ = false;
}

void Game::setPaused(bool paused) {
  paused_ = paused;
  if (!paused) {
    accMs_ = 0;
    pendingPoke_ = false;
    pendingQuake_ = false;
  }
}

// (Re)starts the current corridor: on entry and after every death.
void Game::loadCorridor() {
  hero_ = Entity{};
  hero_.kind = EntityKind::Hero;
  hero_.alive = true;
  hero_.w = kHeroW;
  hero_.x = static_cast<float>(kStartX) - static_cast<float>(kHeroW) * 0.5f;

  entityCount_ = std::min<int>(corridor_.hazardCount, kMaxEntities);
  for (int i = 0; i < entityCount_; ++i) {
    const Hazard &hazard = corridor_.hazards[i];
    Entity entity;
    entity.alive = true;
    entity.x = static_cast<float>(hazard.left);
    entity.w = hazard.w;
    entity.homeX = entity.x;
    entity.dir = (i & 1) != 0 ? 1 : -1;
    entity.phaseMs = hazard.phaseMs;
    switch (hazard.kind) {
      case HazardKind::Boulder:
        entity.kind = EntityKind::Boulder;
        break;
      case HazardKind::Walker:
        entity.kind = EntityKind::Walker;
        break;
      case HazardKind::Lava:
        entity.kind = EntityKind::Lava;
        break;
    }
    entities_[i] = entity;
  }
  // Boulder order is relied on below (left to right). The generator already
  // emits it; a hand-made corridor may not.
  for (int i = 1; i < entityCount_; ++i) {
    Entity moved = entities_[i];
    int j = i - 1;
    for (; j >= 0 && entities_[j].x > moved.x; --j) {
      entities_[j + 1] = entities_[j];
    }
    entities_[j + 1] = moved;
  }

  corridorMs_ = 0;
  suspectMs_ = 0;
  frozen_ = false;
  pushing_ = false;
  pokeActiveMs_ = 0;
  pokeCooldownMs_ = 0;
  fillHistory();
}

void Game::fillHistory() {
  for (float &entry : history_) {
    entry = hero_.x;
  }
  historyHead_ = 0;
}

// --- Stepping -------------------------------------------------------------------

Events Game::advance(uint32_t dtMs, const Inputs &inputs) {
  Events events;
  if (paused_ || phase_ == Phase::Idle || phase_ == Phase::Done) {
    return events;
  }
  if (dtMs > kAutoPauseGapMs) {
    // Something else had the loop (battery overlay, a stalled read). Do not
    // let the world run on without the player.
    paused_ = true;
    events.add(Events::AutoPaused);
    return events;
  }
  if (dtMs > kMaxFrameDtMs) {
    dtMs = kMaxFrameDtMs;
  }
  // Latched: a short frame may not contain a step.
  pendingPoke_ = pendingPoke_ || inputs.poke;
  pendingQuake_ = pendingQuake_ || inputs.quake;

  accMs_ += dtMs;
  while (accMs_ >= kSimStepMs && phase_ != Phase::Done) {
    accMs_ -= kSimStepMs;
    step(inputs, events);
  }
  return events;
}

void Game::step(const Inputs &inputs, Events &events) {
  const bool poke = pendingPoke_;
  const bool quake = pendingQuake_;
  pendingPoke_ = false;
  pendingQuake_ = false;
  countDown(quakeFlashMs_);
  countDown(killMarkMs_);

  switch (phase_) {
    case Phase::Playing:
      stepPlaying(inputs, poke, quake, events);
      break;
    case Phase::Dying:
      phaseMs_ += kSimStepMs;
      if (phaseMs_ >= kDeathMs) {
        loadCorridor();
        phase_ = Phase::Playing;
        phaseMs_ = 0;
      }
      break;
    case Phase::Clearing:
      phaseMs_ += kSimStepMs;
      if (phaseMs_ >= kClearWipeMs) {
        phaseMs_ = 0;
        if (corridorIndex_ + 1 >= corridorsInRun_ || !generated_) {
          phase_ = Phase::Done;
          events.add(Events::RunDone);
        } else {
          ++corridorIndex_;
          corridor_ = generate(baseSeed_ + corridorIndex_, corridorIndex_);
          corridorDeaths_ = 0;
          loadCorridor();
          phase_ = Phase::Playing;
        }
      }
      break;
    case Phase::Idle:
    case Phase::Done:
      break;
  }
}

void Game::stepPlaying(const Inputs &inputs, bool poke, bool quake, Events &events) {
  playMs_ += kSimStepMs;
  corridorMs_ += kSimStepMs;
  if (quakeChargeMs_ < kQuakeRechargeMs) {
    quakeChargeMs_ += kSimStepMs;
  }

  // While a shake may be starting the tilt reading cannot be trusted: hold the
  // hero (and the boulders that roll with the same tilt), but only briefly.
  if (inputs.suspect) {
    if (suspectMs_ <= kSuspectFreezeMs) {
      suspectMs_ += kSimStepMs;
    }
  } else {
    suspectMs_ = 0;
  }
  frozen_ = inputs.suspect && suspectMs_ <= kSuspectFreezeMs;

  if (quake) {
    // A confirmed shake: undo whatever it walked the hero into, charged or not.
    rewindHero(events);
    if (quakeReady()) {
      fireQuake(events);
    } else {
      events.add(Events::QuakeDenied);
    }
  }

  if (poke && pokeCooldownMs_ == 0) {
    pokeActiveMs_ = kPokeMs;
    pokeCooldownMs_ = kPokeCooldownMs;
    events.add(Events::Poke);
  }

  moveHeroAndBoulders(frozen_ ? 0.0f : heroSpeedPxS(inputs.tiltG, sensitivity_));
  moveWalkers();
  resolveBoulders(events);
  swallowBehindCollapse();
  if (pokeActiveMs_ > 0) {
    pokeKill(events);
  }
  countDown(pokeActiveMs_);
  countDown(pokeCooldownMs_);

  // The exit wins a tie with a hazard.
  if (hero_.center() >= static_cast<float>(kExitX)) {
    phase_ = Phase::Clearing;
    phaseMs_ = 0;
    events.add(Events::Clear);
    return;
  }

  const DeathCause cause = heroDeathCause();
  if (cause != DeathCause::None) {
    ++deaths_;
    ++corridorDeaths_;
    penaltyMs_ += kDeathPenaltyMs;
    lastDeathCause_ = cause;
    deathX_ = hero_.center();
    phase_ = Phase::Dying;
    phaseMs_ = 0;
    events.add(Events::Death);
    return;
  }

  history_[historyHead_] = hero_.x;
  historyHead_ = static_cast<uint8_t>((historyHead_ + 1) % kHistoryEntries);
}

// The hero and every boulder obey the same tilt. Boulders roll slower, so
// going right the hero catches the nearest one and leans on it; going left he
// walks away from it. A boulder never moves the hero and never passes him.
void Game::moveHeroAndBoulders(float heroSpeed) {
  pushing_ = false;
  const float heroDx = heroSpeed * kStepS;
  const float rollDx = heroDx * kBoulderSpeedFactor;
  if (heroDx == 0.0f) {
    return;
  }

  if (heroDx > 0.0f) {
    float heroRight = hero_.right() + heroDx;
    bool nearest = true;
    float previousRight = 0.0f;
    for (int i = 0; i < entityCount_; ++i) {
      Entity &boulder = entities_[i];
      if (!boulder.alive || boulder.kind != EntityKind::Boulder || boulder.right() <= hero_.x) {
        continue;
      }
      float next = boulder.x + rollDx;
      if (nearest) {
        nearest = false;
        if (heroRight > next) {
          const float pushed = boulder.x + heroDx * kPushSpeedFactor;
          next = std::max(next, std::min(heroRight, pushed));
          heroRight = next;  // he stays on the boulder's back
          pushing_ = true;
        }
      } else if (next < previousRight) {
        next = previousRight;  // a pushed boulder shoves the one in front
      }
      boulder.x = next;
      previousRight = boulder.right();
    }
    hero_.x = std::min(heroRight, static_cast<float>(kWorldW)) - static_cast<float>(hero_.w);
    return;
  }

  hero_.x = std::max(0.0f, hero_.x + heroDx);
  float barrier = hero_.right();
  for (int i = 0; i < entityCount_; ++i) {
    Entity &boulder = entities_[i];
    if (!boulder.alive || boulder.kind != EntityKind::Boulder || boulder.right() <= hero_.x) {
      continue;
    }
    boulder.x = std::max(boulder.x + rollDx, barrier);
    barrier = boulder.right();
  }
}

void Game::moveWalkers() {
  const float heroCenter = hero_.center();
  for (int i = 0; i < entityCount_; ++i) {
    Entity &walker = entities_[i];
    if (!walker.alive || walker.kind != EntityKind::Walker) {
      continue;
    }
    if (walker.stunMs > 0) {
      countDown(walker.stunMs);
      continue;
    }
    const float toHero = heroCenter - walker.center();
    if (std::fabs(toHero) < static_cast<float>(kAggroPx)) {
      walker.charging = true;
      walker.x += (toHero >= 0.0f ? 1.0f : -1.0f) * corridor_.walkerSpeedPxS * kStepS;
      continue;
    }
    if (walker.charging) {
      walker.charging = false;
      walker.homeX = walker.x;  // it idles where it gave up
    }
    walker.x += static_cast<float>(walker.dir) * kWalkerIdleSpeedPxS * kStepS;
    if (walker.x - walker.homeX >= static_cast<float>(kWalkerIdleWigglePx)) {
      walker.dir = -1;
    } else if (walker.x - walker.homeX <= -static_cast<float>(kWalkerIdleWigglePx)) {
      walker.dir = 1;
    }
  }
}

void Game::killWalker(Entity &walker, Events &events) {
  walker.alive = false;
  killMarkX_ = walker.center();
  killMarkMs_ = kKillMarkMs;
  events.add(Events::Kill);
}

void Game::resolveBoulders(Events &events) {
  for (int i = 0; i < entityCount_; ++i) {
    Entity &boulder = entities_[i];
    if (!boulder.alive || boulder.kind != EntityKind::Boulder) {
      continue;
    }
    if (boulder.right() >= static_cast<float>(kExitX)) {
      boulder.alive = false;  // gone at the gate: it can never block the exit
      continue;
    }
    for (int j = 0; j < entityCount_ && boulder.alive; ++j) {
      Entity &other = entities_[j];
      if (!other.alive) {
        continue;
      }
      if (other.kind == EntityKind::Lava) {
        const float center = boulder.center();
        if (center >= other.x && center < other.right() &&
            lavaPhase(other).state == LavaState::Live) {
          boulder.alive = false;
          events.add(Events::Melt);
        }
      } else if (other.kind == EntityKind::Walker && overlaps(boulder, other)) {
        killWalker(other, events);
      }
    }
  }
}

void Game::swallowBehindCollapse() {
  const float wallX = collapseX();
  if (wallX <= 0.0f) {
    return;
  }
  for (int i = 0; i < entityCount_; ++i) {
    Entity &entity = entities_[i];
    if (entity.alive && entity.kind != EntityKind::Lava && entity.right() <= wallX) {
      entity.alive = false;
    }
  }
}

void Game::pokeKill(Events &events) {
  const float heroCenter = hero_.center();
  for (int i = 0; i < entityCount_; ++i) {
    Entity &walker = entities_[i];
    if (walker.alive && walker.kind == EntityKind::Walker &&
        std::fabs(walker.center() - heroCenter) <= static_cast<float>(kPokeReachPx)) {
      killWalker(walker, events);
    }
  }
}

void Game::fireQuake(Events &events) {
  quakeChargeMs_ = 0;
  quakeFlashMs_ = kQuakeFlashMs;
  events.add(Events::Quake);
  const float heroCenter = hero_.center();
  for (int i = 0; i < entityCount_; ++i) {
    Entity &walker = entities_[i];
    if (!walker.alive || walker.kind != EntityKind::Walker) {
      continue;
    }
    if (std::fabs(walker.center() - heroCenter) <= static_cast<float>(kQuakeKillPx)) {
      killWalker(walker, events);
    } else {
      walker.stunMs = kQuakeStunMs;
    }
  }
}

// Puts the hero back where he stood kRewindMs ago, unless that spot has become
// deadly since. The history is one entry per step and holds still during the
// suspect freeze, so "freeze + rewind" lands on the pre-shake position.
void Game::rewindHero(Events &events) {
  const int stepsBack = std::min<int>(kRewindMs / kSimStepMs, kHistoryEntries - 1);
  const int index = (historyHead_ + 2 * kHistoryEntries - 1 - stepsBack) % kHistoryEntries;
  Entity moved = hero_;
  moved.x = history_[index];

  // He cannot be put inside a boulder that has rolled into the old spot.
  for (int i = 0; i < entityCount_; ++i) {
    const Entity &boulder = entities_[i];
    if (boulder.alive && boulder.kind == EntityKind::Boulder && boulder.right() > hero_.x &&
        moved.right() > boulder.x) {
      moved.x = boulder.x - static_cast<float>(moved.w);
    }
  }
  if (moved.x == hero_.x) {
    return;
  }
  const float wallX = collapseX();
  if (wallX > 0.0f && moved.x < wallX) {
    return;
  }
  for (int i = 0; i < entityCount_; ++i) {
    const Entity &other = entities_[i];
    if (!other.alive || !overlaps(moved, other)) {
      continue;
    }
    if (other.kind == EntityKind::Walker ||
        (other.kind == EntityKind::Lava && lavaPhase(other).state == LavaState::Live)) {
      return;  // going back would kill him: stay put
    }
  }
  hero_.x = moved.x;
  fillHistory();
  events.add(Events::Rewind);
}

DeathCause Game::heroDeathCause() const {
  for (int i = 0; i < entityCount_; ++i) {
    const Entity &other = entities_[i];
    if (!other.alive || !overlaps(hero_, other)) {
      continue;
    }
    if (other.kind == EntityKind::Walker) {
      return DeathCause::Walker;
    }
    if (other.kind == EntityKind::Lava && lavaPhase(other).state == LavaState::Live) {
      return DeathCause::Lava;
    }
  }
  const float wallX = collapseX();
  if (wallX > 0.0f && hero_.x < wallX) {
    return DeathCause::Collapse;
  }
  return DeathCause::None;
}

float Game::collapseX() const {
  if (corridorMs_ <= kCollapseStartMs) {
    return 0.0f;
  }
  const float seconds = static_cast<float>(corridorMs_ - kCollapseStartMs) / 1000.0f;
  return std::min(static_cast<float>(kWorldW), seconds * corridor_.collapseSpeedPxS);
}

LavaPhase Game::lavaPhase(const Entity &lava) const {
  return lavaPhaseAt(corridor_, lava.phaseMs, corridorMs_);
}

}  // namespace lab::barcrawl
