#include <ArduinoJson.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_sleep.h>

#include "artwork_feed.h"
#include "control_page.h"

#if __has_include("wifi_config.local.h")
#include "wifi_config.local.h"
#else
constexpr char wifiSsid[] = "";
constexpr char wifiPassword[] = "";
#endif

namespace {
constexpr int titleLineHeight = 18;
constexpr int artistLineHeight = 10;
constexpr int headerHeight = titleLineHeight + artistLineHeight;
constexpr int footerHeight = 10; // Eight-pixel font with one pixel of padding above and below.
constexpr int textInset = 4;
constexpr unsigned long powerPollInterval = 500;
constexpr unsigned long batteryRefreshInterval = 5000;
constexpr unsigned long batterySleepInterval = 10 * 60 * 1000UL;
constexpr unsigned long wifiRetryInterval = 30000;
constexpr unsigned long slideInterval = 60000;
constexpr unsigned long footerDuration = 4000;
constexpr unsigned long frameInterval = 84; // At most 12 frames per second.
constexpr unsigned long touchDebounceInterval = 60;
constexpr unsigned long artworkLoadingInterval = 20000;
WebServer server(80);
M5Canvas animationFrame(&M5.Display);
Preferences slideshowPreferences;
IPAddress lanAddress;
String batteryLabel;
unsigned long lastPowerPoll = 0;
unsigned long lastBatteryRead = 0;
unsigned long batteryStartedAt = 0;
unsigned long lastWifiAttempt = 0;
unsigned long wifiConnectedAt = 0;
unsigned long lastSlide = 0;
unsigned long footerStartedAt = 0;
unsigned long lastFrameAt = 0;
unsigned long lastFrameElapsed = 0;
unsigned long touchStartedAt = 0;
uint8_t normalBrightness = 0;
bool batteryMode = false;
bool ignoreWakeTouch = false;
bool touchActive = false;
bool touchHandled = false;
bool clockStarted = false;
bool feedStarted = false;
bool frameDirty = false;
bool footerDrawn = false;
Artwork slideshow[artworkCount]{};
ArtworkFrame currentFrame{};
ArtworkFrame prefetchedFrame{};
int currentSlide = -1;
int displayedArtworkId = 0;
int savedArtworkId = 0;
bool preferencesReady = false;
bool decodePending = false;
bool advancePending = false;
size_t readyCount = 0;
const char* displayedStatus = nullptr;

int artworkAreaHeight() {
    return M5.Display.height() - headerHeight - footerHeight;
}

String networkLabel() {
    if (!wifiSsid[0]) {
        return "Wi-Fi not configured";
    }
    return lanAddress == IPAddress() ? String("Connecting to Wi-Fi") : lanAddress.toString();
}

void drawFooter(lgfx::LGFXBase& display) {
    const int top = display.height() - footerHeight;
    display.fillRect(0, top, display.width(), footerHeight, TFT_NAVY);
    display.setTextColor(TFT_WHITE);
    display.setFont(&fonts::Font0);
    display.setTextSize(1);
    const int centerY = top + footerHeight / 2;
    display.setTextDatum(textdatum_t::middle_left);
    display.drawString(networkLabel(), textInset, centerY);
    display.setTextDatum(textdatum_t::middle_right);
    display.drawString(batteryLabel, display.width() - textInset, centerY);
}

void refreshFooter() {
    if (currentSlide < 0) {
        drawFooter(M5.Display);
    } else if (millis() - footerStartedAt < footerDuration) {
        frameDirty = true;
    }
}

String readBatteryLabel() {
    // A checked gauge read preserves a genuine 0% when an I2C failure would also return zero.
    constexpr uint8_t batteryLevelRegister = 0xA4;
    uint8_t level;
    if (!M5.Power.Axp2101.readRegister(batteryLevelRegister, &level, 1) || level > 100) {
        return "Battery --";
    }
    return String(int(level)) + '%';
}

bool refreshPowerStatus() {
    const unsigned long now = millis();
    lastPowerPoll = now;

    constexpr uint8_t batteryPresentMask = 1u << 3;
    constexpr uint8_t vbusPresentMask = 1u << 5;
    uint8_t status;
    if (M5.Power.getType() != m5::Power_Class::pmic_axp2101 ||
        !M5.Power.Axp2101.readPmuStatus1(&status)) {
        return false;
    }

    const bool batteryPresent = (status & batteryPresentMask) != 0;
    const bool onBattery = batteryPresent && (status & vbusPresentMask) == 0;
    const bool modeChanged = onBattery != batteryMode;
    if (modeChanged) {
        batteryMode = onBattery;
        if (batteryMode) {
            batteryStartedAt = now;
        }
        M5.Display.setBrightness(batteryMode ? normalBrightness / 2 : normalBrightness);
        frameDirty = true;
    }

    String label;
    if (batteryMode) {
        if (!modeChanged && now - lastBatteryRead < batteryRefreshInterval) {
            return true;
        }
        lastBatteryRead = now;
        label = readBatteryLabel();
    } else if (!batteryPresent) {
        label = "No battery";
    }

    if (label != batteryLabel) {
        batteryLabel = label;
        refreshFooter();
    }
    return true;
}

void saveDisplayedArtwork() {
    if (!preferencesReady || displayedArtworkId == 0 || displayedArtworkId == savedArtworkId) {
        return;
    }
    if (slideshowPreferences.putInt("artwork-id", displayedArtworkId)) {
        savedArtworkId = displayedArtworkId;
    } else {
        Serial.printf("Could not save artwork %d for resume\n", displayedArtworkId);
    }
}

void playPowerDownSound() {
    constexpr int channel = 0;
    constexpr unsigned long playbackTimeout = 500;
    constexpr unsigned long audioDrainTime = 100;
    if (!M5.Speaker.tone(850, 90, channel)) {
        return;
    }
    M5.Speaker.tone(425, 140, channel, false);

    const unsigned long startedAt = millis();
    while (M5.Speaker.isPlaying(channel) && millis() - startedAt < playbackTimeout) {
        delay(5);
    }
    // The final samples can still be in the I2S buffers after the channel clears.
    delay(audioDrainTime);
}

const char* displayTitle(const Artwork& artwork) {
    switch (artwork.id) {
        case 24645: return "The Great Wave";
        case 27992: return "A Sunday on La Grande Jatte";
        default: return artwork.info.title;
    }
}

void drawHeaderLine(lgfx::LGFXBase& display, String text, int centerY) {
    const int availableWidth = display.width() - 2 * textInset;
    if (display.textWidth(text) > availableWidth) {
        const int truncatedWidth = availableWidth - display.textWidth("...");
        while (text.length() && display.textWidth(text) > truncatedWidth) {
            // Remove one UTF-8 code point at a time.
            size_t end = text.length() - 1;
            while (end > 0 && (static_cast<uint8_t>(text[end]) & 0xc0) == 0x80) {
                --end;
            }
            text.remove(end);
        }
        text += "...";
    }
    display.drawString(text, display.width() / 2, centerY);
}

void drawArtworkHeader(lgfx::LGFXBase& display, const Artwork& artwork) {
    display.fillRect(0, 0, display.width(), headerHeight, TFT_BLACK);
    display.setTextSize(1);
    display.setTextDatum(textdatum_t::middle_center);

    display.setTextColor(TFT_WHITE);
    display.setFont(&fonts::Font2);
    drawHeaderLine(display, displayTitle(artwork), titleLineHeight / 2);

    display.setTextColor(TFT_LIGHTGREY);
    display.setFont(&fonts::Font0);
    drawHeaderLine(display, artwork.info.artist, titleLineHeight + artistLineHeight / 2);
}

struct ArtworkView {
    float scale;
    float x;
    float y;
};

float easeBetween(float progress, float start, float end) {
    const float t = max(0.0f, min(1.0f, (progress - start) / (end - start)));
    return t * t * (3.0f - 2.0f * t);
}

ArtworkView artworkView(const ArtworkFrame& frame, int width, int height, float progress) {
    const float zoomIn = easeBetween(progress, 0.0f, 0.30f);
    const float sweep = easeBetween(progress, 0.30f, 0.70f);
    const float zoomOut = easeBetween(progress, 0.70f, 1.0f);
    // A small margin keeps the screen edges covered after the affine renderer rounds pixels.
    const float cover = max(float(width + 2) / frame.width, float(height + 2) / frame.height);
    const float scale = cover * (1.0f + 0.42f * zoomIn - 0.32f * zoomOut);
    const float pan = 0.20f + 0.60f * ((frame.index % 2) ? 1.0f - sweep : sweep);
    return {scale, -(frame.width * scale - width) * pan,
                   -(frame.height * scale - height) * (1.0f - pan)};
}

void updateArtworkFrame() {
    const unsigned long now = millis();
    const unsigned long elapsed = min(now - lastSlide, slideInterval);
    const bool showFooter = now - footerStartedAt < footerDuration;
    const bool buffered = animationFrame.getBuffer() != nullptr;
    const bool animate = buffered && !batteryMode;
    if (!frameDirty && showFooter == footerDrawn &&
        (!animate || lastFrameElapsed == slideInterval || now - lastFrameAt < frameInterval)) {
        return;
    }

    const auto& artwork = slideshow[currentSlide];
    lgfx::LGFXBase& target = buffered ? static_cast<lgfx::LGFXBase&>(animationFrame) : M5.Display;
    const float progress = animate ? float(elapsed) / slideInterval : 0.0f;
    const auto view = artworkView(currentFrame, target.width(), target.height(), progress);
    const float matrix[6] = {view.scale, 0, view.x, 0, view.scale, view.y};

    target.startWrite();
    target.pushImageAffine(matrix, currentFrame.width, currentFrame.height, currentFrame.pixels);
    drawArtworkHeader(target, artwork);
    if (showFooter) {
        drawFooter(target);
    }
    target.endWrite();
    if (buffered) {
        animationFrame.pushSprite(0, 0);
    }

    if (artwork.id != displayedArtworkId) {
        displayedArtworkId = artwork.id;
        saveDisplayedArtwork();
    }
    lastFrameAt = now;
    lastFrameElapsed = elapsed;
    footerDrawn = showFooter;
    frameDirty = false;
}

const char* artworkStatus() {
    if (currentSlide >= 0) {
        return "";
    }
    if (!wifiSsid[0]) {
        return "Set up Wi-Fi to load artwork";
    }
    if (lanAddress == IPAddress()) {
        return "Waiting for Wi-Fi";
    }
    if (feedStarted && millis() - wifiConnectedAt < artworkLoadingInterval) {
        return "Loading artwork";
    }
    return "Artwork unavailable";
}

void drawArtworkStatus() {
    const char* status = artworkStatus();
    if (displayedStatus && strcmp(displayedStatus, status) == 0) {
        return;
    }
    displayedStatus = status;
    auto& display = M5.Display;
    display.fillRect(0, headerHeight, display.width(), artworkAreaHeight(), TFT_BLACK);
    display.setTextColor(TFT_WHITE);
    display.setFont(&fonts::Font0);
    display.setTextSize(1);
    display.setTextDatum(textdatum_t::middle_center);
    display.drawString(status, display.width() / 2, headerHeight + artworkAreaHeight() / 2);
}

int nextReadySlide() {
    if (currentSlide < 0 && savedArtworkId > 0) {
        for (size_t index = 0; index < artworkCount; ++index) {
            if (slideshow[index].jpeg && slideshow[index].id == savedArtworkId) {
                return static_cast<int>(index);
            }
        }
    }
    for (size_t step = 1; step <= artworkCount; ++step) {
        const size_t index = (currentSlide + static_cast<int>(step)) % artworkCount;
        if (static_cast<int>(index) != currentSlide && slideshow[index].jpeg) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void discardFrame(ArtworkFrame& frame) {
    free(frame.pixels);
    frame = {};
}

void selectPrefetchedArtwork() {
    discardFrame(currentFrame);
    currentFrame = prefetchedFrame;
    prefetchedFrame = {};
    currentSlide = currentFrame.index;
    lastSlide = millis();
    footerStartedAt = lastSlide;
    frameDirty = true;
    advancePending = false;
}

void advanceArtwork() {
    const int next = nextReadySlide();
    if (next < 0) {
        if (currentSlide >= 0) {
            footerStartedAt = millis();
            frameDirty = true;
        }
        return;
    }
    if (prefetchedFrame.pixels && prefetchedFrame.index == static_cast<size_t>(next)) {
        selectPrefetchedArtwork();
    } else {
        advancePending = true;
    }
}

void updateSlideshow() {
    Artwork artwork;
    while (receiveArtwork(artwork)) {
        slideshow[artwork.index] = artwork;
        ++readyCount;
    }

    ArtworkFrame frame;
    if (receiveArtworkFrame(frame)) {
        decodePending = false;
        if (frame.pixels) {
            prefetchedFrame = frame;
        } else {
            Serial.printf("Could not decode artwork %d\n", slideshow[frame.index].id);
            free(slideshow[frame.index].jpeg);
            slideshow[frame.index] = {};
            --readyCount;
        }
    }

    int next = nextReadySlide();
    if (prefetchedFrame.pixels && static_cast<int>(prefetchedFrame.index) != next) {
        discardFrame(prefetchedFrame);
    }
    if (next < 0) {
        advancePending = false;
    } else if (prefetchedFrame.pixels &&
               (currentSlide < 0 || advancePending || millis() - lastSlide >= slideInterval)) {
        selectPrefetchedArtwork();
        next = nextReadySlide();
    }
    if (next >= 0 && !prefetchedFrame.pixels && !decodePending) {
        decodePending = requestArtworkFrame(slideshow[next]);
    }

    if (currentSlide < 0) {
        drawArtworkStatus();
    } else {
        updateArtworkFrame();
    }
}

bool screenIsTouched() {
    const auto count = M5.Touch.getCount();
    for (size_t index = 0; index < count; ++index) {
        if (M5.Touch.getDetail(index).isPressed()) {
            return true;
        }
    }
    return false;
}

void updateTouch() {
    const bool pressed = screenIsTouched();
    const unsigned long now = millis();
    if (ignoreWakeTouch) {
        if (pressed) {
            touchStartedAt = now;
        } else if (now - touchStartedAt >= touchDebounceInterval) {
            ignoreWakeTouch = false;
        }
        return;
    }
    if (pressed && !touchActive) {
        touchStartedAt = now;
        touchHandled = false;
    }
    touchActive = pressed;
    if (pressed && !touchHandled && now - touchStartedAt >= touchDebounceInterval) {
        touchHandled = true;
        advanceArtwork();
    }
}

void sendState() {
    JsonDocument state;
    state["status"] = artworkStatus();
    state["canAdvance"] = currentSlide >= 0 && readyCount > 1 && !advancePending;
    if (currentSlide < 0) {
        state["artwork"] = nullptr;
    } else {
        const auto& current = slideshow[currentSlide];
        auto artwork = state["artwork"].to<JsonObject>();
        artwork["title"] = current.info.title;
        artwork["artist"] = current.info.artist;
        artwork["url"] = String("https://www.artic.edu/artworks/") + current.id;
    }
    String body;
    serializeJson(state, body);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", body);
}

void connectToWifi() {
    lastWifiAttempt = millis();
    WiFi.begin(wifiSsid, wifiPassword);
}

void startPhoneControls() {
    if (!wifiSsid[0]) {
        return;
    }

    server.on("/", HTTP_GET, [] {
        server.send_P(200, "text/html; charset=utf-8", controlPage);
    });
    server.on("/api/state", HTTP_GET, sendState);
    server.on("/api/next", HTTP_POST, [] {
        advanceArtwork();
        sendState();
    });

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    connectToWifi();
}

void updatePhoneControls() {
    if (!wifiSsid[0]) {
        return;
    }

    const IPAddress noAddress;
    const IPAddress address = WiFi.isConnected() ? WiFi.localIP() : noAddress;
    if (address != lanAddress) {
        lanAddress = address;
        if (lanAddress == noAddress) {
            server.stop();
            lastWifiAttempt = millis();
        } else {
            server.begin();
            Serial.printf("Artwork controls: %s\n", lanAddress.toString().c_str());
            wifiConnectedAt = millis();
            if (!clockStarted) {
                configTime(0, 0, "pool.ntp.org");
                clockStarted = true;
            }
        }
        refreshFooter();
    }

    if (lanAddress != noAddress) {
        server.handleClient();
    } else if (millis() - lastWifiAttempt >= wifiRetryInterval) {
        connectToWifi();
    }
}
}

void setup() {
    M5.begin(M5.config());
    Serial.begin(115200);
    const auto wakeCause = esp_sleep_get_wakeup_cause();
    ignoreWakeTouch = wakeCause == ESP_SLEEP_WAKEUP_EXT0 || wakeCause == ESP_SLEEP_WAKEUP_EXT1;
    preferencesReady = slideshowPreferences.begin("slideshow");
    if (preferencesReady) {
        savedArtworkId = slideshowPreferences.getInt("artwork-id", 0);
    } else {
        Serial.println("Could not open slideshow preferences");
    }
    normalBrightness = M5.Display.getBrightness();
    M5.Display.setRotation(0); // Native 320 x 240 landscape orientation.
    M5.Display.setSwapBytes(false);
    M5.Display.fillScreen(TFT_BLACK);
    animationFrame.setColorDepth(16);
    animationFrame.setPsram(true);
    animationFrame.setSwapBytes(false);
    animationFrame.createSprite(M5.Display.width(), M5.Display.height());
    drawArtworkStatus();
    drawFooter(M5.Display);
    refreshPowerStatus();
    M5.Speaker.setVolume(48);
    M5.Speaker.tone(1000, 120);
    feedStarted = startArtworkFeed(wifiSsid[0] != '\0', savedArtworkId);
    startPhoneControls();
    touchStartedAt = millis();
}

void loop() {
    M5.update();
    if (millis() - lastPowerPoll >= powerPollInterval) {
        if (refreshPowerStatus() && batteryMode &&
            lastPowerPoll - batteryStartedAt >= batterySleepInterval && !screenIsTouched()) {
            saveDisplayedArtwork();
            playPowerDownSound();
            M5.update();
            if (refreshPowerStatus() && batteryMode && !screenIsTouched()) {
                Serial.println("Entering battery deep sleep");
                M5.Power.deepSleep(M5.Power.sleep_no_timer, true);
                // If sleep entry fails, redraw and let the next power poll retry.
                frameDirty = true;
            }
        }
    }
    updateTouch();
    updatePhoneControls();
    updateSlideshow();
    delay(5);
}
