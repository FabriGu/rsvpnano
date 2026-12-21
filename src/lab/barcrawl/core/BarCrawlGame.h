#pragma once

#include <cstdint>

#include "lab/barcrawl/core/BarCrawlTuning.h"
#include "lab/barcrawl/core/CorridorGen.h"

// Bar Crawl rules: a tilt-driven one-line dungeon. Arduino-free, fixed arrays,
// no heap, deterministic fixed-step simulation (host-tested in
// test/test_lab_barcrawl).
namespace lab::barcrawl {

enum class Sensitivity : uint8_t { Low = 0, Med = 1, High = 2 };

inline Sensitivity sensitivityFromIndex(uint8_t index) {
  return index <= 2 ? static_cast<Sensitivity>(index) : static_cast<Sensitivity>(kDefaultSensitivity);
}

// g on the long axis that gives full speed for a sensitivity.
float tiltFullG(Sensitivity sensitivity);

// The tilt curve: zero inside the dead zone, smoothstep up to full speed at
// tiltFullG, saturated beyond it, mirrored by sign. tiltG is gravity toward
// +x (lab::longAxisG, already low-passed).
float heroSpeedPxS(float tiltG, Sensitivity sensitivity);

// What the player did this frame. poke is an edge (one frame).
struct Inputs {
  float tiltG = 0.0f;
  bool poke = false;
};

// What happened during one advance(), as bit flags.
struct Events {
  enum Flag : uint16_t {
    Poke = 1 << 0,        // a poke started
    Kill = 1 << 1,        // a walker died (poke or boulder)
    Death = 1 << 2,       // the hero died
    Clear = 1 << 3,       // the hero reached the exit
    RunDone = 1 << 4,     // the last corridor's wipe finished
    AutoPaused = 1 << 5,  // the frame gap was too long: paused
    Melt = 1 << 6,        // a boulder melted in live lava
  };
  uint16_t bits = 0;

  bool has(Flag flag) const { return (bits & flag) != 0; }
  void add(Flag flag) { bits = static_cast<uint16_t>(bits | flag); }
};

enum class EntityKind : uint8_t { None, Hero, Boulder, Walker, Lava };

struct Entity {
  EntityKind kind = EntityKind::None;
  bool alive = false;
  float x = 0.0f;  // left edge, px
  int16_t w = 0;
  // Walker.
  float homeX = 0.0f;   // centre of its idle wiggle
  int8_t dir = 1;
  bool charging = false;
  // Lava.
  uint16_t phaseMs = 0;

  float right() const { return x + static_cast<float>(w); }
  float center() const { return x + static_cast<float>(w) * 0.5f; }
};

enum class Phase : uint8_t {
  Idle,      // no run
  Playing,
  Dying,     // kDeathMs burst, then the same corridor restarts
  Clearing,  // kClearWipeMs wipe, then the next corridor
  Done,      // run finished: totalMs() is the score
};

enum class DeathCause : uint8_t { None, Walker, Lava, Collapse };

class Game {
 public:
  // A run of kCorridorsPerRun corridors (kLongRunCorridors for Twist::LongRun);
  // corridor k is generate(baseSeed + k, k, twist).
  void startRun(uint32_t baseSeed, Sensitivity sensitivity, Twist twist = Twist::None);
  // A run of exactly this one corridor (tests and the solvability check).
  void startSingle(const Corridor &corridor, Sensitivity sensitivity);
  void stop();  // back to Idle

  // Advances by real elapsed time in fixed kSimStepMs steps. dtMs above
  // kAutoPauseGapMs pauses instead of simulating; otherwise it is clamped to
  // kMaxFrameDtMs. Does nothing while paused, Idle or Done.
  Events advance(uint32_t dtMs, const Inputs &inputs);

  void setPaused(bool paused);
  bool paused() const { return paused_; }
  void setSensitivity(Sensitivity sensitivity) { sensitivity_ = sensitivity; }
  Sensitivity sensitivity() const { return sensitivity_; }

  Phase phase() const { return phase_; }
  uint32_t phaseMs() const { return phaseMs_; }  // time inside Dying / Clearing
  uint8_t corridorIndex() const { return corridorIndex_; }
  uint8_t corridorsInRun() const { return corridorsInRun_; }
  Twist twist() const { return twist_; }
  const Corridor &corridor() const { return corridor_; }

  // The score: time spent playing plus kDeathPenaltyMs per death. The clock
  // stands still during the death burst and the clear wipe.
  uint32_t totalMs() const { return playMs_ + penaltyMs_; }
  uint32_t playMs() const { return playMs_; }
  uint32_t penaltyMs() const { return penaltyMs_; }
  uint32_t corridorMs() const { return corridorMs_; }  // since this attempt started
  uint16_t deaths() const { return deaths_; }
  uint16_t corridorDeaths() const { return corridorDeaths_; }
  DeathCause lastDeathCause() const { return lastDeathCause_; }
  float deathX() const { return deathX_; }

  const Entity &hero() const { return hero_; }
  int entityCount() const { return entityCount_; }
  const Entity &entity(int index) const { return entities_[index]; }

  float collapseX() const;  // right edge of the collapsed floor; 0 before it starts
  LavaPhase lavaPhase(const Entity &lava) const;
  bool heroPushing() const { return pushing_; }
  // +1 facing the exit, -1 facing the start: the last direction he moved.
  int8_t heroFacing() const { return heroFacing_; }

  bool pokeActive() const { return pokeActiveMs_ > 0; }
  bool pokeReady() const { return pokeCooldownMs_ == 0; }
  uint16_t killMarkMs() const { return killMarkMs_; }
  float killMarkX() const { return killMarkX_; }

  // Test hooks: place things exactly.
  Entity &heroForTest() { return hero_; }
  Entity &entityForTest(int index) { return entities_[index]; }

 private:
  void begin(Sensitivity sensitivity);
  void loadCorridor();
  void step(const Inputs &inputs, Events &events);
  void stepPlaying(const Inputs &inputs, bool poke, Events &events);
  void moveHeroAndBoulders(float heroSpeedPxS);
  void moveWalkers();
  void resolveBoulders(Events &events);
  void swallowBehindCollapse();
  void pokeKill(Events &events);
  void killWalker(Entity &walker, Events &events);
  DeathCause heroDeathCause() const;

  Corridor corridor_;
  Entity hero_;
  Entity entities_[kMaxEntities];
  int entityCount_ = 0;

  Phase phase_ = Phase::Idle;
  Sensitivity sensitivity_ = Sensitivity::Med;
  Twist twist_ = Twist::None;
  bool paused_ = false;
  bool generated_ = false;  // corridors come from generate(baseSeed_ + k, k, twist_)
  uint32_t baseSeed_ = 0;
  uint8_t corridorIndex_ = 0;
  uint8_t corridorsInRun_ = 0;

  uint32_t accMs_ = 0;
  uint32_t phaseMs_ = 0;
  uint32_t playMs_ = 0;
  uint32_t penaltyMs_ = 0;
  uint32_t corridorMs_ = 0;
  uint16_t deaths_ = 0;
  uint16_t corridorDeaths_ = 0;
  DeathCause lastDeathCause_ = DeathCause::None;
  float deathX_ = 0.0f;

  bool pendingPoke_ = false;
  bool pushing_ = false;
  int8_t heroFacing_ = 1;
  uint16_t pokeActiveMs_ = 0;
  uint16_t pokeCooldownMs_ = 0;
  uint16_t killMarkMs_ = 0;
  float killMarkX_ = 0.0f;
};

}  // namespace lab::barcrawl
