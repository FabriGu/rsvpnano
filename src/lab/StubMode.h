#pragma once

#include "display/DisplayManager.h"
#include "lab/LabMode.h"

namespace lab {

// What sits behind a Lab row until its pick lands: "<LABEL> - COMING SOON".
class StubMode : public Mode {
 public:
  StubMode(const char *id, const char *label) : id_(id), label_(label) {}

  const char *id() const override { return id_; }
  const char *label() const override { return label_; }
  void enter(Host &, uint32_t) override {}
  void exit(Host &) override {}
  void update(Host &, uint32_t) override {}

  void render(Host &host, bool) override {
    DisplayManager &display = host.display();
    String title(label_);
    title.toUpperCase();
    title += " - COMING SOON";
    display.canvasClear();
    display.canvasTinyTextCentered(title, 66, display.themeWord(), 3);
    display.canvasTinyTextCentered("BOOT: LAB LIST   PWR: MENU", 112, display.themeDim(), 2);
    display.canvasFlush();
  }

 private:
  const char *id_;
  const char *label_;
};

class NullReaderHook : public ReaderHook {
 public:
  void update(ReaderHookHost &, uint32_t) override {}
  void onReaderLeave(ReaderHookHost &) override {}
};

class NullStandbyFace : public StandbyFace {
 public:
  bool begin(Host &) override { return false; }
  void update(Host &, uint32_t) override {}
  void end() override {}
};

}  // namespace lab
