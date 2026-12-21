// The Lab's side of App: every Lab function body, and the adapters that let a
// lab::Mode or lab::ReaderHook use the firmware without seeing App. App.cpp only
// holds the call sites. Bar board only. See docs/lab-modes.md.
#include "app/App.h"

#if RSVP_LAB_ENABLED

#include <WiFi.h>

#include "lab/LabMode.h"
#include "lab/LabModes.h"
#include "lab/LabRegistry.h"
#include "lab/core/ClockMath.h"
#include "lab/hal/AudioEngine.h"
#include "lab/hal/LabSound.h"
#include "lab/hal/MotionSensor.h"
#include "lab/hal/WallClock.h"
#include "lab/ui/LabText.h"
#include "lab/ui/LabUi.h"
#include "net/WifiConnection.h"

namespace {

constexpr uint32_t kLabClockSyncTimeoutMs = 8000;
constexpr uint32_t kLabClockSyncPollMs = 100;
constexpr uint32_t kLabVolumeCueWaitMs = 500;
constexpr uint32_t kLabVolumeCueTailMs = 80;  // let the last DMA buffers play out

// Rows of the Lab list after the modes, in order.
enum LabUtilityRow : size_t {
    LabRowVolume,
    LabRowTimeZone,
    LabRowSetClock,
    LabRowBack,
    LabUtilityRowCount,
};

}  // namespace

// ---------------------------------------------------------------------------
// lab::Host on top of App
// ---------------------------------------------------------------------------

class AppLabHost final : public lab::Host {
public:
    explicit AppLabHost(App& app) : app_(app) {}

    DisplayManager& display() override { return app_.display_; }
    Preferences& prefs() override { return app_.preferences_; }
    bool storageReady() override { return app_.storageReady_; }
    Board::UiOrientation orientation() override { return app_.readerUiOrientation(); }
    uint16_t readerWpm() override { return app_.reader_.wpm(); }
    bool otaCheckBusy() override { return app_.otaCheckInProgress_; }
    uint8_t userBrightnessPercent() override { return app_.currentBrightnessPercent(); }
    uint8_t batteryPercent() override { return app_.batteryDisplayedPercent_; }
    bool batteryPresent() override { return app_.batteryPresent_; }

    const lab::ReaderSnapshot& reader() override {
        const String path = app_.usingStorageBook_ ? app_.currentBookPath_ : String();
        const size_t index = app_.reader_.currentIndex();
        const size_t count = app_.reader_.wordCount();
        if (snapshotValid_ && snapshot_.bookPath == path && snapshot_.wordIndex == index
            && snapshot_.wordCount == count) {
            return snapshot_;
        }

        snapshot_.bookPath = path;
        snapshot_.bookTitle = app_.currentBookTitle_;
        snapshot_.chapterLabel = app_.currentChapterLabel();
        snapshot_.wordIndex = index;
        snapshot_.wordCount = count;
        snapshot_.progressPercent = app_.readingProgressPercent();
        snapshot_.storageBook = app_.usingStorageBook_;
        snapshot_.sentence = currentSentence(index, count);
        snapshotValid_ = true;
        return snapshot_;
    }

    bool wifiCredentials(String& ssid, String& pass) override {
        const OtaUpdater::Config config = app_.preferredOtaConfig();
        ssid = config.wifiSsid;
        pass = config.wifiPassword;
        return !ssid.isEmpty();
    }

    void requestExit() override { app_.labExitRequested_ = true; }

    bool requestTextEntry(const String& title, const String& prompt, const String& initial, size_t maxLen) override {
        if (app_.labActiveMode_ == nullptr || app_.state_ != AppState::Menu
            || app_.menuScreen_ != App::MenuScreen::LabMode) {
            Serial.println("[lab] text entry refused: no mode on screen");
            return false;
        }
        app_.openTextEntry(App::TextEntryPurpose::LabText, title, prompt, "", initial, "", false,
                           maxLen == 0 ? 1 : maxLen, App::MenuScreen::LabMode);
        return true;
    }

    void setAutoOpenOnBoot(const char* modeIdOrNull) override {
        if (modeIdOrNull == nullptr || modeIdOrNull[0] == '\0') {
            app_.preferences_.remove(lab::kPrefBootMode);
            Serial.println("[lab] auto-open on boot cleared");
            return;
        }
        if (app_.preferences_.putString(lab::kPrefBootMode, modeIdOrNull) == 0) {
            Serial.printf("[lab] could not save auto-open mode %s\n", modeIdOrNull);
            return;
        }
        Serial.printf("[lab] auto-open on boot: %s\n", modeIdOrNull);
    }

    bool currentPosition(String& path, uint32_t& wordIndex) override {
        if (!app_.usingStorageBook_ || app_.currentBookPath_.isEmpty()) {
            return false;
        }
        path = app_.currentBookPath_;
        wordIndex = static_cast<uint32_t>(app_.reader_.currentIndex());
        return true;
    }

    uint32_t savedPositionFor(const String& path) override {
        if (path.isEmpty()) {
            return lab::kNoSavedPosition;
        }
        if (app_.usingStorageBook_ && app_.currentBookPath_ == path) {
            return static_cast<uint32_t>(app_.reader_.currentIndex());
        }
        // Not App::savedWordIndexForBook(): that validates against the book
        // that is loaded right now, which is a different one.
        const String key = app_.bookPositionKey(path);
        return app_.preferences_.isKey(key.c_str()) ? app_.preferences_.getUInt(key.c_str(), 0)
                                                    : lab::kNoSavedPosition;
    }

    lab::OpenResult openBookAt(const String& path, uint32_t wordIndex, const String& expectFirstWord,
                               bool stayInLab) override {
        if (!app_.storageReady_ || path.isEmpty()) {
            Serial.println("[lab] openBookAt: no SD card");
            return lab::OpenResult::BookNotFound;
        }

        const uint32_t nowMs = millis();
        const bool hadBook = app_.usingStorageBook_ && !app_.currentBookPath_.isEmpty();
        const String previousPath = hadBook ? app_.currentBookPath_ : String();
        const bool sameBook = hadBook && previousPath == path;

        if (!sameBook) {
            const int bookIndex = app_.findBookIndexByPath(path);
            if (bookIndex < 0) {
                Serial.printf("[lab] openBookAt: not in library: %s\n", path.c_str());
                return lab::OpenResult::BookNotFound;
            }
            // Loading paints progress screens over the mode and replaces the
            // open book, so the old position is saved first.
            app_.saveReadingPosition(true);
            app_.mirrorReadingPositionToSidecar();
            app_.labForceRender_ = true;
            snapshotValid_ = false;
            if (!app_.loadBookAtIndex(static_cast<size_t>(bookIndex), nowMs)) {
                Serial.printf("[lab] openBookAt: load failed: %s\n", path.c_str());
                restorePreviousBook(previousPath, nowMs);
                return lab::OpenResult::BookNotFound;
            }
        }

        const bool inRange = wordIndex < app_.reader_.wordCount();
        if (!inRange || (!expectFirstWord.isEmpty() && app_.reader_.wordAt(wordIndex) != expectFirstWord)) {
            Serial.printf("[lab] openBookAt: book changed at word %lu: %s\n",
                          static_cast<unsigned long>(wordIndex), path.c_str());
            if (!sameBook) {
                restorePreviousBook(previousPath, nowMs);
            }
            return lab::OpenResult::BookChanged;
        }

        if (sameBook) {
            app_.saveReadingPosition(true);
        }
        app_.reader_.seekTo(wordIndex);
        app_.invalidateContextPreviewWindow();
        app_.saveReadingPosition(true);
        snapshotValid_ = false;
        if (!stayInLab) {
            app_.labLeaveToReaderRequested_ = true;  // honoured by App::updateLab
        }
        return lab::OpenResult::Ok;
    }

    void invalidateSnapshot() { snapshotValid_ = false; }

private:
    String currentSentence(size_t index, size_t count) {
        if (count == 0 || index >= count) {
            return String();
        }
        // Bounded both ways: the reader's own sentence scan is not.
        size_t start = index;
        size_t scanned = 1;
        while (start > 0 && scanned < lab::kReaderSentenceMaxWords && !app_.reader_.wordEndsSentence(start - 1)) {
            --start;
            ++scanned;
        }
        size_t end = index;
        while (end + 1 < count && scanned < lab::kReaderSentenceMaxWords && !app_.reader_.wordEndsSentence(end)) {
            ++end;
            ++scanned;
        }

        String sentence;
        for (size_t i = start; i <= end; ++i) {
            if (i > start) {
                sentence += ' ';
            }
            sentence += app_.reader_.wordAt(i);
        }
        return sentence;
    }

    // A failed or rejected open must not leave the reader on the wrong book.
    void restorePreviousBook(const String& previousPath, uint32_t nowMs) {
        snapshotValid_ = false;
        if (!previousPath.isEmpty()) {
            const int previousIndex = app_.findBookIndexByPath(previousPath);
            if (previousIndex >= 0 && app_.loadBookAtIndex(static_cast<size_t>(previousIndex), nowMs)) {
                return;  // loadBookAtIndex restored its saved position
            }
            Serial.printf("[lab] could not reopen previous book %s\n", previousPath.c_str());
        }
        if (app_.usingStorageBook_ && app_.currentBookPath_ == previousPath && app_.activeBookStore_.isOpen()) {
            return;  // nothing was replaced
        }
        // Same clean-up as App::handleCurrentBookReadFailure, without leaving
        // the mode: the reader falls back to the built-in demo text.
        app_.activeBookStore_.close();
        app_.reader_.clearLoadedBook(nowMs);
        app_.chapterMarkers_.clear();
        app_.paragraphStarts_.clear();
        app_.currentBookPath_ = "";
        app_.currentBookTitle_ = "Demo";
        app_.usingStorageBook_ = false;
        app_.invalidateContextPreviewWindow();
        app_.invalidateTimeEstimateCache();
    }

    App& app_;
    lab::ReaderSnapshot snapshot_;
    bool snapshotValid_ = false;
};

// ---------------------------------------------------------------------------
// lab::ReaderHookHost on top of App
// ---------------------------------------------------------------------------

class AppLabReaderHookHost final : public lab::ReaderHookHost {
public:
    explicit AppLabReaderHookHost(App& app) : app_(app) {}

    bool isPlaying() override { return app_.state_ == AppState::Playing; }
    bool isPaused() override { return app_.state_ == AppState::Paused; }
    uint32_t msSinceLastInput() override { return millis() - app_.labLastInputMs_; }
    size_t currentIndex() override { return app_.reader_.currentIndex(); }
    size_t wordCount() override { return app_.reader_.wordCount(); }
    String wordAt(size_t index) override { return app_.reader_.wordAt(index); }
    bool wordEndsSentence(size_t index) override { return app_.reader_.wordEndsSentence(index); }
    uint32_t wordIntervalMs() override { return app_.reader_.wordIntervalMs(); }
    String bookPath() override { return app_.usingStorageBook_ ? app_.currentBookPath_ : String(); }
    String bookTitle() override { return app_.currentBookTitle_; }
    String chapterLabel() override { return app_.currentChapterLabel(); }
    bool usingStorageBook() override { return app_.usingStorageBook_; }
    bool storageReady() override { return app_.storageReady_; }
    Preferences& prefs() override { return app_.preferences_; }

    void seekAndReplay(size_t index) override {
        if (app_.state_ != AppState::Paused && app_.state_ != AppState::Playing) {
            return;
        }
        const uint32_t nowMs = millis();
        app_.reader_.seekTo(index);
        // Restart word timing here, or the replay would skip its first words
        // catching up on the time the shake took.
        app_.reader_.start(nowMs);
        app_.chapterTransitionVisible_ = false;
        app_.invalidateContextPreviewWindow();
        app_.renderActiveReader(nowMs);
    }

    void showFooterNote(const String& text, uint32_t durationMs, bool urgent) override {
        if (app_.state_ != AppState::Paused && app_.state_ != AppState::Playing) {
            return;
        }
        const uint32_t nowMs = millis();
        app_.labFooterNote_ = text;
        app_.labFooterNoteUntilMs_ = nowMs + durationMs;
        app_.labFooterNoteVisible_ = !text.isEmpty() && durationMs > 0;
        app_.labFooterNoteUrgent_ = urgent;
        app_.renderActiveReader(nowMs);
    }

    void cancelTouch() override {
        // Not Input::cancel(): that re-arms the touch driver and the finger
        // still on the glass would start a fresh gesture. touchPlayHeld_ is
        // left alone so hold-to-play keeps playing.
        app_.pausedTouch_.active = false;
        app_.pausedTouchIntent_ = App::TouchIntent::None;
        app_.resetReaderTapTracking();
    }

    bool cue(lab::core::Cue c) override { return lab::sound::cueBlocking(c); }

private:
    App& app_;
};

namespace {

// One App exists; the adapters live as long as it does.
AppLabHost& labHost(App& app) {
    static AppLabHost host(app);
    return host;
}

AppLabReaderHookHost& labReaderHookHost(App& app) {
    static AppLabReaderHookHost host(app);
    return host;
}

}  // namespace

// ---------------------------------------------------------------------------
// Boot
// ---------------------------------------------------------------------------

void App::beginLab() {
    lab::clock::setTzOffsetMinutes(preferences_.getShort(lab::kPrefTzMinutes, 0));
    lab::audio::setVolumeLevel(preferences_.getUChar(lab::kPrefVolume, lab::audio::kDefaultVolumeLevel));
    if (!lab::clock::begin()) {
        Serial.println("[lab] clock not set: dates and daily features are off until Lab > Set clock");
    }
    if (!lab::MotionSensor::instance().begin()) {
        Serial.println("[lab] no IMU: motion modes will say so and run without it");
    }
    Serial.printf("[lab] ready modes=%u volume=%u/%u tz=%d min\n", static_cast<unsigned>(lab::modeCount()),
                  static_cast<unsigned>(lab::audio::volumeLevel() + 1),
                  static_cast<unsigned>(lab::audio::kVolumeLevelCount),
                  static_cast<int>(lab::clock::tzOffsetMinutes()));
}

void App::maybeAutoOpenLab(uint32_t nowMs) {
    if (labAutoOpenChecked_) {
        return;
    }
    // Wait for the boot book and for the boot-time update check, which owns the
    // radio a mode such as Pager needs.
    if (state_ == AppState::Booting || pendingBootBookLoad_ || otaCheckInProgress_) {
        return;
    }

    // The update check can take many seconds, and "Paused" is also the state of
    // someone scrubbing, changing WPM or reading the context view. Any input
    // since boot means the device is in use. (labLastInputMs_ is 0 until the
    // first input event; the power-on button hold does not produce one.) Input
    // given to the update prompt is not use of the reader, hence the latch.
    const bool usedSinceBoot = !labAutoOpenAwaitingPrompt_ && labLastInputMs_ != 0;

    // The update prompt goes first. It opened in this same loop iteration (see
    // App::update), so do not give up for the whole boot: wait for the answer,
    // then auto-open if the reader is paused again. Otherwise a unit with an
    // update waiting would never come back as its auto-start mode.
    const bool updatePromptUp = otaUpdatePromptPending_
        || (state_ == AppState::Menu && menuScreen_ == MenuScreen::UpdateConfirm);
    if (updatePromptUp && !usedSinceBoot) {
        labAutoOpenAwaitingPrompt_ = true;
        return;
    }
    labAutoOpenChecked_ = true;

    const String modeId = preferences_.getString(lab::kPrefBootMode, "");
    if (modeId.isEmpty()) {
        return;
    }
    lab::Mode* mode = lab::findMode(modeId.c_str());
    if (mode == nullptr) {
        Serial.printf("[lab] auto-open skipped: unknown mode '%s'\n", modeId.c_str());
        return;
    }
    // Only from the untouched, paused reader: if the user already started
    // reading or opened a menu, leave them where they are.
    if (state_ != AppState::Paused || usedSinceBoot) {
        Serial.printf("[lab] auto-open skipped: device in use (state=%s input=%s)\n", stateName(state_),
                      usedSinceBoot ? "yes" : "no");
        return;
    }

    Serial.printf("[lab] auto-opening %s\n", mode->id());
    for (size_t i = 0; i < lab::modeCount(); ++i) {
        if (lab::modeAt(i) == mode) {
            labMenuSelectedIndex_ = i;
        }
    }
    menuScreen_ = MenuScreen::LabMenu;
    setState(AppState::Menu, nowMs);
    openLabMode(mode, nowMs);
}

// ---------------------------------------------------------------------------
// Lab list
// ---------------------------------------------------------------------------

size_t App::labMenuItemCount() const { return lab::modeCount() + LabUtilityRowCount; }

String App::labMenuItemLabel(size_t index) const {
    if (index < lab::modeCount()) {
        return String(lab::modeAt(index)->label());
    }
    switch (index - lab::modeCount()) {
    case LabRowVolume:
        return String("Volume: ") + String(lab::audio::volumeLevel() + 1) + "/"
            + String(lab::audio::kVolumeLevelCount);
    case LabRowTimeZone: {
        char zone[12];
        lab::core::formatTzOffset(lab::clock::tzOffsetMinutes(), zone, sizeof(zone));
        return String("Time zone: ") + zone;
    }
    case LabRowSetClock:
        return lab::clock::valid() ? String("Set clock (Wi-Fi)") : String("Set clock (Wi-Fi) - not set");
    case LabRowBack:
    default:
        return uiText(UiText::Back);
    }
}

void App::openLabMenu() {
    if (labMenuSelectedIndex_ >= labMenuItemCount()) {
        labMenuSelectedIndex_ = 0;
    }
    menuScreen_ = MenuScreen::LabMenu;
    renderLabMenu();
}

void App::renderLabMenu() {
    std::vector<String> items;
    const size_t count = labMenuItemCount();
    items.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        items.push_back(labMenuItemLabel(i));
    }
    display_.renderMenu(items, labMenuSelectedIndex_);
}

void App::selectLabMenuItem(uint32_t nowMs) {
    if (labMenuSelectedIndex_ < lab::modeCount()) {
        openLabMode(lab::modeAt(labMenuSelectedIndex_), nowMs);
        return;
    }

    switch (labMenuSelectedIndex_ - lab::modeCount()) {
    case LabRowVolume: {
        const uint8_t level = static_cast<uint8_t>((lab::audio::volumeLevel() + 1) % lab::audio::kVolumeLevelCount);
        lab::audio::setVolumeLevel(level);
        preferences_.putUChar(lab::kPrefVolume, level);
        renderLabMenu();
        // One tone at the new level: feedback, and the quickest check that the
        // Lab's audio path works at all.
        if (lab::sound::begin()) {
            lab::sound::cue(lab::core::Cue::Beat);
            const uint32_t startMs = millis();
            while (!lab::sound::idle() && millis() - startMs < kLabVolumeCueWaitMs) {
                lab::sound::tick(millis());
                delay(10);
            }
            delay(kLabVolumeCueTailMs);
            lab::sound::end();
        } else {
            // This row doubles as the audio self-test, so a dead audio path has
            // to be said on screen: without it the new level looks like success.
            Serial.println("[lab] volume saved; speaker unavailable so no test tone");
            lab::ui::notice(display_, lab::ui::kNoSpeaker, "VOLUME SAVED - NO TEST TONE", "", true);
            display_.canvasFlush();
            delay(lab::ui::kProblemNoteMs);
            renderLabMenu();
        }
        return;
    }
    case LabRowTimeZone: {
        const int16_t minutes = lab::core::nextTzOffsetMinutes(lab::clock::tzOffsetMinutes());
        lab::clock::setTzOffsetMinutes(minutes);
        preferences_.putShort(lab::kPrefTzMinutes, minutes);
        renderLabMenu();
        return;
    }
    case LabRowSetClock:
        runLabSetClock(nowMs);
        return;
    case LabRowBack:
    default:
        menuScreen_ = MenuScreen::Main;
        renderMainMenu();
        return;
    }
}

void App::runLabSetClock(uint32_t nowMs) {
    if (blockNetworkActionForOtaCheck("Clock", nowMs)) {
        return;  // it showed why and repainted the Lab list
    }

    const OtaUpdater::Config config = preferredOtaConfig();
    if (config.wifiSsid.isEmpty()) {
        Serial.println("[lab-clock] set clock: no Wi-Fi network configured");
        lab::ui::notice(display_, lab::ui::kNoWifi, "CANNOT SET THE CLOCK", lab::ui::kFixWifi, true);
        display_.canvasFlush();
        delay(lab::ui::kProblemNoteMs);
        renderLabMenu();
        return;
    }

    display_.renderProgress("Clock", "Connecting", config.wifiSsid, 0);
    const bool connected = net::connectStation(config.wifiSsid, config.wifiPassword, [this, &config](int percent) {
        display_.renderProgress("Clock", "Connecting", config.wifiSsid, percent);
    });
    if (!connected) {
        net::disconnect();
        Serial.printf("[lab-clock] set clock: could not join %s\n", config.wifiSsid.c_str());
        lab::ui::notice(display_, "WI-FI FAILED", config.wifiSsid, "", true);
        display_.canvasFlush();
        delay(lab::ui::kProblemNoteMs);
        renderLabMenu();
        return;
    }

    display_.renderProgress("Clock", "Asking time server", "pool.ntp.org", 60);
    lab::clock::startNetworkSync();
    bool synced = false;
    const uint32_t startMs = millis();
    while (millis() - startMs < kLabClockSyncTimeoutMs) {
        if (lab::clock::networkSyncDone()) {
            synced = true;
            break;
        }
        delay(kLabClockSyncPollMs);
    }
    lab::clock::stopNetworkSync();
    net::disconnect();

    if (!synced) {
        Serial.println("[lab-clock] set clock: no answer from the time servers");
        lab::ui::notice(display_, "NO TIME ANSWER", "TRY AGAIN LATER", "", true);
        display_.canvasFlush();
        delay(lab::ui::kProblemNoteMs);
        renderLabMenu();
        return;
    }

    const bool stored = lab::clock::setFromSystemTime();
    char zone[12];
    lab::core::formatTzOffset(lab::clock::tzOffsetMinutes(), zone, sizeof(zone));
    lab::ui::notice(display_, lab::clock::formatLocal(true) + " " + zone,
                    stored ? "SAVED TO CLOCK CHIP" : "CLOCK CHIP MISSING - LOST AT POWER OFF", "",
                    false);
    display_.canvasFlush();
    delay(lab::ui::kProblemNoteMs);
    renderLabMenu();
}

// ---------------------------------------------------------------------------
// One mode on screen
// ---------------------------------------------------------------------------

void App::openLabMode(lab::Mode* mode, uint32_t nowMs) {
    if (mode == nullptr) {
        return;
    }
    closeLabMode();
    applyReaderUiOrientation();  // the canvas is landscape only
    pausedTouch_.active = false;
    pausedTouchIntent_ = TouchIntent::None;
    labExitRequested_ = false;
    labLeaveToReaderRequested_ = false;
    labForceRender_ = false;
    labActiveMode_ = mode;
    menuScreen_ = MenuScreen::LabMode;
    Serial.printf("[lab] open %s\n", mode->id());

    AppLabHost& host = labHost(*this);
    host.invalidateSnapshot();
    mode->enter(host, nowMs);
    if (labActiveMode_ == mode && menuScreen_ == MenuScreen::LabMode) {
        mode->render(host, true);
        labForceRender_ = false;
    }
}

// The one way out of a mode. Every exit path ends here: the Lab list, the main
// menu, standby, power off, sleep, low battery, a jump back to the reader.
void App::closeLabMode() {
    lab::Mode* mode = labActiveMode_;
    if (mode == nullptr) {
        return;  // setState() calls this on every Menu exit
    }
    labActiveMode_ = nullptr;  // first, so nothing the mode does in exit() re-enters
    labExitRequested_ = false;
    labLeaveToReaderRequested_ = false;
    labForceRender_ = false;
    Serial.printf("[lab] close %s\n", mode->id());

    mode->exit(labHost(*this));

    // Whatever the mode left running is stopped here regardless.
    lab::sound::end();
    lab::audio::stop();
    lab::MotionSensor::instance().disableGyro();
    if (!otaCheckInProgress_ && WiFi.getMode() != WIFI_OFF) {
        Serial.println("[lab] mode left Wi-Fi on; turning it off");
        net::disconnect();
    }
    display_.setBrightnessPercent(currentBrightnessPercent());  // also turns the backlight back on
    applyReaderUiOrientation();

    if (textEntrySession_.active && textEntrySession_.purpose == TextEntryPurpose::LabText) {
        textEntrySession_ = TextEntrySession();
        textEntryButtons_.clear();
    }
    menuScreen_ = MenuScreen::LabMenu;
}

void App::renderLabMode(bool full) {
    if (labActiveMode_ == nullptr) {
        // Should not happen; never leave a blank LabMode screen behind.
        menuScreen_ = MenuScreen::LabMenu;
        renderLabMenu();
        return;
    }
    labForceRender_ = false;
    labActiveMode_->render(labHost(*this), full);
}

void App::updateLab(uint32_t nowMs) {
    if (labActiveMode_ == nullptr || state_ != AppState::Menu || menuScreen_ != MenuScreen::LabMode) {
        return;  // closed, or its text entry is open
    }

    AppLabHost& host = labHost(*this);
    if (labForceRender_) {
        labForceRender_ = false;
        labActiveMode_->render(host, true);
    }
    labActiveMode_->update(host, nowMs);

    if (labActiveMode_ == nullptr) {
        return;
    }
    if (labLeaveToReaderRequested_) {
        closeLabMode();
        menuScreen_ = MenuScreen::Main;
        setState(AppState::Paused, nowMs);
        saveReadingPosition(true);
        return;
    }
    if (labExitRequested_) {
        closeLabMode();
        renderLabMenu();
    }
}

bool App::handleLabModeInput(const Input::Event& event, uint32_t nowMs) {
    lab::Mode* mode = labActiveMode_;
    if (mode == nullptr) {
        menuScreen_ = MenuScreen::LabMenu;
        renderLabMenu();
        return true;
    }

    AppLabHost& host = labHost(*this);
    if (Input::isTouchEvent(event)) {
        mode->onTouch(host, event, nowMs);
        return true;
    }
    if (mode->onButton(host, event, nowMs)) {
        return true;  // the mode is protecting a live run
    }

    const bool primary = Input::hasControl(event.controls, Input::InputPrimary);
    if (primary
        && (event.gesture == Input::Gesture::LongPressed || event.gesture == Input::Gesture::TriplePressed)) {
        Serial.println("[lab] BOOT hold -> standby");
        enterStandby(nowMs);
        return true;
    }
    if (primary && event.gesture == Input::Gesture::ShortPressed) {
        closeLabMode();
        renderLabMenu();
        return true;
    }
    if (Input::hasControl(event.controls, Input::InputPower) && event.gesture == Input::Gesture::ShortPressed) {
        closeLabMode();
        menuScreen_ = MenuScreen::Main;
        renderMainMenu();
        return true;
    }
    return false;
}

void App::finishLabTextEntry(bool committed) {
    const String value = textEntrySession_.value;
    textEntrySession_ = TextEntrySession();
    textEntryButtons_.clear();

    lab::Mode* mode = labActiveMode_;
    if (mode == nullptr) {
        menuScreen_ = MenuScreen::LabMenu;
        renderLabMenu();
        return;
    }
    menuScreen_ = MenuScreen::LabMode;
    labForceRender_ = true;  // the keyboard is still on screen
    mode->onTextEntry(labHost(*this), value, committed);
}

bool App::labKeepsAwake() const {
    return state_ == AppState::Menu && labActiveMode_ != nullptr && labActiveMode_->keepAwake();
}

// ---------------------------------------------------------------------------
// Reader hook (Keepsake capture)
// ---------------------------------------------------------------------------

bool App::labFooterNoteActive() const { return labFooterNoteVisible_; }

void App::updateLabReaderHook(uint32_t nowMs) {
    if (state_ != AppState::Paused && state_ != AppState::Playing) {
        return;
    }
    if (labFooterNoteVisible_ && static_cast<int32_t>(nowMs - labFooterNoteUntilMs_) >= 0) {
        labFooterNoteVisible_ = false;
        labFooterNote_ = "";
        renderActiveReader(nowMs);
    }
    labReaderHookAttached_ = true;
    lab::keepsakeReaderHook().update(labReaderHookHost(*this), nowMs);
}

void App::labReaderLeave() {
    labFooterNoteVisible_ = false;
    labFooterNote_ = "";
    if (!labReaderHookAttached_) {
        return;
    }
    labReaderHookAttached_ = false;
    lab::keepsakeReaderHook().onReaderLeave(labReaderHookHost(*this));
}

// ---------------------------------------------------------------------------
// Standby face ("Quotes" screensaver)
// ---------------------------------------------------------------------------

bool App::seedLabStandbyFace(uint32_t nowMs) {
    (void) nowMs;
    endLabStandbyFace();
    applyReaderUiOrientation();
    labStandbyFaceActive_ = lab::keepsakeStandbyFace().begin(labHost(*this));
    labStandbyFaceDrawn_ = false;
    if (!labStandbyFaceActive_) {
        Serial.println("[lab] Quotes screensaver has nothing to show; using Life");
    }
    return labStandbyFaceActive_;
}

void App::updateLabStandbyFace(uint32_t nowMs) {
    if (!labStandbyFaceActive_) {
        return;
    }
    lab::keepsakeStandbyFace().update(labHost(*this), nowMs);
    labStandbyFaceDrawn_ = true;
}

void App::endLabStandbyFace() {
    if (!labStandbyFaceActive_) {
        return;
    }
    labStandbyFaceActive_ = false;
    labStandbyFaceDrawn_ = false;
    lab::keepsakeStandbyFace().end();
}

#endif  // RSVP_LAB_ENABLED
