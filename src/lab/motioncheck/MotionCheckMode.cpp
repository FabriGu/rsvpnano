// Lab > Motion check (foundation-owned). The on-device tuning and verification
// screen every motion pick relies on: run it first after flashing.
//
//   - the dot on the ruler must roll to the LOW end of the bar; if it climbs,
//     tap the screen once (this stores pref lab_xflip, which lab::longAxisG
//     applies for every mode). Only a quick tap counts: a thumb resting on
//     the glass while you tilt the bar must not flip the calibration.
//   - AX/AY/AZ should read about 1 g in total when the bar is still
//   - the HP bar shows how hard a shake is against the 0.6 / 0.9 / 1.2 g
//     thresholds the picks use
//   - RATE is how many new samples per second the main loop really gets
//   - the header turns to IMU READ FAIL, and the readings are hidden, as soon
//     as the sensor stops answering while the screen is open
#include <cmath>
#include <cstdio>

#include "display/DisplayManager.h"
#include "lab/LabModes.h"
#include "lab/core/MotionMath.h"
#include "lab/core/ShakeDetector.h"
#include "lab/core/TouchGesture.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"

namespace lab {

namespace {

constexpr uint32_t kRedrawMs = 100;         // the full-screen flush takes about 35 ms
constexpr uint32_t kPeakHoldMs = 1500;      // how long the HP peak marker stays
constexpr uint32_t kGravityTauMs = 120;     // smoothing of the ruler dot
// No new sample for this long = the IMU stopped answering. A healthy sensor
// delivers one at least every MotionSensor::kDuplicateTimeoutMs (100 ms) even
// when perfectly still, so this only trips on real read failures.
constexpr uint32_t kSampleStaleMs = 500;
constexpr int kTextScale = 2;
constexpr int kMarginX = 20;
constexpr int kRulerY = 34;
constexpr int kRulerHalfHeight = 8;
constexpr int kDotSize = 12;
constexpr int kBarY = 90;
constexpr int kBarHeight = 12;
constexpr float kBarFullScaleG = 1.5f;
constexpr float kBarTicksG[] = {0.6f, 0.9f, 1.2f};  // quake / scatter / strict thresholds
constexpr int kRowHeader = 4;
constexpr int kRowTilt = 50;
constexpr int kRowAccel = 68;
constexpr int kRowHighPass = 108;
constexpr int kRowClock = 130;
constexpr int kRowShake = 150;

class MotionCheckMode final : public Mode {
 public:
  const char *id() const override { return "motioncheck"; }
  const char *label() const override { return "Motion check"; }
  bool keepAwake() const override { return true; }  // you wave it, you do not touch it

  void enter(Host &host, uint32_t nowMs) override {
    MotionSensor &sensor = MotionSensor::instance();
    imuOk_ = sensor.begin();
    gyroOk_ = imuOk_ && sensor.enableGyro();
    flip_ = host.prefs().getBool(kPrefAxisFlip, false);
    detector_.configure(core::ShakeConfig{});
    detector_.reset();
    gravityLongAxis_ = core::LowPass{};
    sample_ = MotionSample{};
    haveSample_ = false;
    peakG_ = 0.0f;
    peakMs_ = nowMs;
    shakeSeen_ = false;
    // millis(), not nowMs: begin() and enableGyro() above block for a while,
    // and the stale-sample timeout must start counting after them.
    lastSampleMs_ = millis();
    lastRedrawMs_ = nowMs - kRedrawMs;
    tracker_.cancel();
  }

  void exit(Host &) override { MotionSensor::instance().disableGyro(); }

  void update(Host &host, uint32_t nowMs) override {
    MotionSensor &sensor = MotionSensor::instance();
    MotionSample sample;
    if (sensor.poll(nowMs, sample)) {
      const float dtMs = haveSample_ ? static_cast<float>(sample.tMs - lastSampleMs_) : 0.0f;
      lastSampleMs_ = sample.tMs;
      sample_ = sample;
      haveSample_ = true;
      gravityLongAxis_.update(longAxisG(sample, host.orientation(), flip_), dtMs, kGravityTauMs);
      if (detector_.feed(sample.ax, sample.ay, sample.az, sample.tMs)) {
        shakeSeen_ = true;
        shakeMs_ = nowMs;
      }
      const float highPass = detector_.lastHighPassG();
      if (highPass >= peakG_ || nowMs - peakMs_ > kPeakHoldMs) {
        peakG_ = highPass;
        peakMs_ = nowMs;
      }
    }

    if (nowMs - lastRedrawMs_ >= kRedrawMs) {
      lastRedrawMs_ = nowMs;
      render(host, false);
    }
  }

  void onTouch(Host &host, const Input::Event &event, uint32_t nowMs) override {
    if (event.gesture == Input::Gesture::TouchStart) {
      tracker_.start(event.x, event.y, nowMs);
    } else if (event.gesture == Input::Gesture::TouchMove) {
      tracker_.move(event.x, event.y);
    } else if (Input::isTouchReleaseGesture(event.gesture) && tracker_.active()) {
      if (core::isDeliberateTap(tracker_.release(event.x, event.y, nowMs))) {
        flip_ = !flip_;
        if (host.prefs().putBool(kPrefAxisFlip, flip_) == 0) {
          Serial.println("[lab-motion] could not save lab_xflip");
        }
        gravityLongAxis_ = core::LowPass{};
        Serial.printf("[lab-motion] long axis flip %s\n", flip_ ? "on" : "off");
        render(host, true);
      }
    }
  }

  void render(Host &host, bool) override {
    DisplayManager &display = host.display();
    const int width = display.canvasWidth();
    const uint16_t word = display.themeWord();
    const uint16_t dim = display.themeDim();
    const uint16_t focus = display.themeFocus();
    char line[64];

    display.canvasClear();

    // Header: sensor status and delivered sample rate. The status is live: a
    // sensor that answered in enter() and then went quiet must not keep
    // reading "IMU OK" over frozen numbers.
    MotionSensor &sensor = MotionSensor::instance();
    const uint32_t nowMs = millis();
    const uint32_t sampleAgeMs = nowMs - lastSampleMs_;
    const bool readFailing = imuOk_ && sampleAgeMs > kSampleStaleMs;
    display.canvasTinyText("MOTION CHECK", kMarginX, kRowHeader, word, kTextScale);
    if (readFailing) {
      std::snprintf(line, sizeof(line), "IMU READ FAIL  0 HZ");
    } else {
      std::snprintf(line, sizeof(line), "%s  %s  %d HZ", imuOk_ ? "IMU OK" : "IMU MISSING",
                    gyroOk_ ? "GYRO OK" : (imuOk_ ? "GYRO FAIL" : "GYRO -"),
                    static_cast<int>(sensor.measuredRateHz() + 0.5f));
    }
    display.canvasTinyText(line, width - kMarginX - display.canvasTinyTextWidth(line, kTextScale),
                           kRowHeader, imuOk_ && gyroOk_ && !readFailing ? dim : focus, kTextScale);

    // Ruler: the dot sits where a ball would roll to.
    const int rulerLeft = kMarginX + kDotSize;
    const int rulerRight = width - kMarginX - kDotSize;
    const int rulerCenter = (rulerLeft + rulerRight) / 2;
    const int rulerHalf = (rulerRight - rulerLeft) / 2;
    display.canvasFillRect(rulerLeft, kRulerY, rulerRight - rulerLeft, 1, dim);
    for (int tick = -4; tick <= 4; ++tick) {
      const int tickX = rulerCenter + (rulerHalf * tick) / 4;
      const int half = tick == 0 ? kRulerHalfHeight : kRulerHalfHeight / 2;
      display.canvasFillRect(tickX, kRulerY - half, 1, half * 2 + 1, dim);
    }
    const float longG = core::clampf(gravityLongAxis_.value(), -1.0f, 1.0f);
    if (haveSample_ && !readFailing) {
      const int dotX = rulerCenter + static_cast<int>(longG * static_cast<float>(rulerHalf));
      display.canvasFillRect(dotX - kDotSize / 2, kRulerY - kDotSize / 2, kDotSize, kDotSize, focus);
    }

    if (!imuOk_) {
      display.canvasTinyText("NO MOTION SENSOR FOUND - MOTION MODES WILL NOT WORK", kMarginX, kRowTilt,
                             focus, kTextScale);
    } else if (readFailing) {
      // Stale readings are hidden on purpose: frozen numbers and a still dot
      // look exactly like a healthy sensor lying on a table.
      std::snprintf(line, sizeof(line), "NO SAMPLE FOR %lu S - IMU STOPPED ANSWERING",
                    static_cast<unsigned long>(sampleAgeMs / 1000));
      display.canvasTinyText(line, kMarginX, kRowTilt, focus, kTextScale);
      display.canvasTinyText("READINGS HIDDEN - SERIAL LOG: (LAB-IMU)", kMarginX, kRowAccel, focus,
                             kTextScale);
    } else {
      const float total = core::length(core::Vec3{sample_.ax, sample_.ay, sample_.az});
      std::snprintf(line, sizeof(line), "TILT %+03d DEG  FLIP %s  DOT CLIMBS? TAP",
                    static_cast<int>(std::lround(core::tiltDegrees(longG, total))), flip_ ? "ON" : "OFF");
      display.canvasTinyText(line, kMarginX, kRowTilt, word, kTextScale);

      std::snprintf(line, sizeof(line), "AX %+.2f AY %+.2f AZ %+.2f", sample_.ax, sample_.ay, sample_.az);
      display.canvasTinyText(line, kMarginX, kRowAccel, word, kTextScale);
      if (sample_.hasGyro) {
        std::snprintf(line, sizeof(line), "GYRO %+04d %+04d %+04d",
                      static_cast<int>(sample_.gx), static_cast<int>(sample_.gy),
                      static_cast<int>(sample_.gz));
        display.canvasTinyText(line, width - kMarginX - display.canvasTinyTextWidth(line, kTextScale),
                               kRowAccel, dim, kTextScale);
      }

      // High-pass bar against the thresholds the picks use.
      const int barLeft = kMarginX;
      const int barWidth = width - 2 * kMarginX;
      const float highPass = detector_.lastHighPassG();
      const int fill = static_cast<int>(core::clampf(highPass / kBarFullScaleG, 0.0f, 1.0f) *
                                        static_cast<float>(barWidth));
      const int peakX = barLeft + static_cast<int>(core::clampf(peakG_ / kBarFullScaleG, 0.0f, 1.0f) *
                                                   static_cast<float>(barWidth - 2));
      display.canvasFillRect(barLeft, kBarY + kBarHeight, barWidth, 1, dim);
      display.canvasFillRect(barLeft, kBarY, fill, kBarHeight, word);
      display.canvasFillRect(peakX, kBarY, 2, kBarHeight, focus);
      for (float tickG : kBarTicksG) {
        const int tickX = barLeft + static_cast<int>(tickG / kBarFullScaleG * static_cast<float>(barWidth));
        display.canvasFillRect(tickX, kBarY - 4, 1, kBarHeight + 8, dim);
      }
      std::snprintf(line, sizeof(line), "HP %.2f G  PEAK %.2f  TICKS .6 .9 1.2 G", highPass, peakG_);
      display.canvasTinyText(line, kMarginX, kRowHighPass, dim, kTextScale);
    }

    // Clock.
    if (clock::valid()) {
      std::snprintf(line, sizeof(line), "CLOCK %s  %s", clock::formatLocal(true).c_str(),
                    clock::rtcPresent() ? "RTC OK" : "RTC MISSING");
      display.canvasTinyText(line, kMarginX, kRowClock, dim, kTextScale);
    } else {
      display.canvasTinyText(clock::rtcPresent() ? "CLOCK NOT SET - LAB > SET CLOCK"
                                                 : "CLOCK NOT SET - RTC MISSING",
                             kMarginX, kRowClock, focus, kTextScale);
    }

    // Shake: the default detector (0.9 g, 3 alternating crossings).
    if (shakeSeen_) {
      const uint32_t agoMs = nowMs - shakeMs_;
      std::snprintf(line, sizeof(line), "SHAKE %lu.%lu S AGO (0.9 G X3)",
                    static_cast<unsigned long>(agoMs / 1000), static_cast<unsigned long>((agoMs % 1000) / 100));
      display.canvasTinyText(line, kMarginX, kRowShake, agoMs < 1000 ? focus : word, kTextScale);
    } else {
      display.canvasTinyText(detector_.suspect(nowMs) ? "SHAKE: ALMOST..." : "SHAKE: NONE YET - SHAKE IT",
                             kMarginX, kRowShake, dim, kTextScale);
    }

    display.canvasFlush();
  }

 private:
  core::ShakeDetector detector_;
  core::LowPass gravityLongAxis_;
  core::TouchTracker tracker_;
  MotionSample sample_;
  bool imuOk_ = false;
  bool gyroOk_ = false;
  bool flip_ = false;
  bool haveSample_ = false;
  bool shakeSeen_ = false;
  float peakG_ = 0.0f;
  uint32_t peakMs_ = 0;
  uint32_t shakeMs_ = 0;
  uint32_t lastSampleMs_ = 0;
  uint32_t lastRedrawMs_ = 0;
};

}  // namespace

Mode &motionCheckMode() {
  static MotionCheckMode mode;
  return mode;
}

}  // namespace lab
