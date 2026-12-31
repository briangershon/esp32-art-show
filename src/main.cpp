#include <M5Unified.h>
#include <WebServer.h>
#include <WiFi.h>
#include <cmath>

#include "control_page.h"

#if __has_include("wifi_config.local.h")
#include "wifi_config.local.h"
#else
constexpr char wifiSsid[] = "";
constexpr char wifiPassword[] = "";
#endif

namespace {
constexpr size_t maxGreetingLength = 24;
constexpr int footerHeight = 10; // Eight-pixel font with one pixel of padding above and below.
constexpr int degreesPerTouch = 10;
constexpr int fullTurn = 360;
constexpr unsigned long wifiRetryInterval = 30000;
WebServer server(80);
M5Canvas textSprite;
M5Canvas frame(&M5.Display);
String greeting = "Hello, world!";
IPAddress lanAddress;
unsigned long lastWifiAttempt = 0;
int angle = 0;
bool touchActive = false;
bool canRotate = false;

int greetingAreaHeight() {
    return M5.Display.height() - footerHeight;
}

void setGreetingStyle(lgfx::LGFXBase& target) {
    target.setTextColor(TFT_WHITE);
    target.setTextSize(3);
    target.setTextDatum(textdatum_t::middle_center);
}

bool createGreetingSprites() {
    // The default font is fixed-width. Allocate once for the longest greeting.
    setGreetingStyle(M5.Display);
    const int width = M5.Display.textWidth("W") * maxGreetingLength + 2;
    const int height = M5.Display.fontHeight() + 2;
    textSprite.setColorDepth(8);
    if (!textSprite.createSprite(width, height)) {
        return false;
    }
    setGreetingStyle(textSprite);

    frame.setColorDepth(8);
    const int frameSize = greetingAreaHeight();
    if (!frame.createSprite(frameSize, frameSize)) {
        textSprite.deleteSprite();
        return false;
    }
    return true;
}

void drawGreeting() {
    if (!canRotate) {
        M5.Display.fillRect(0, 0, M5.Display.width(), greetingAreaHeight(), TFT_BLACK);
        setGreetingStyle(M5.Display);
        if (M5.Display.textWidth(greeting.c_str()) > M5.Display.width()) {
            M5.Display.setTextSize(2);
        }
        M5.Display.drawString(greeting.c_str(), M5.Display.width() / 2,
                              greetingAreaHeight() / 2);
        return;
    }

    const int textWidth = textSprite.textWidth(greeting.c_str());
    const float diagonal = std::hypot(float(textWidth), float(textSprite.height()));
    const float zoom = fminf(1.0f, (frame.width() - 4) / diagonal);

    textSprite.fillScreen(TFT_BLACK);
    textSprite.drawString(greeting.c_str(), textSprite.width() / 2, textSprite.height() / 2);
    frame.fillScreen(TFT_BLACK);
    textSprite.pushRotateZoom(&frame, frame.width() / 2, frame.height() / 2,
                              angle, zoom, zoom);
    frame.pushSprite((M5.Display.width() - frame.width()) / 2, 0);
}

void drawFooter(const String& text) {
    auto& display = M5.Display;
    const int top = greetingAreaHeight();
    display.fillRect(0, top, display.width(), footerHeight, TFT_NAVY);
    display.setTextColor(TFT_WHITE);
    display.setFont(&fonts::Font0);
    display.setTextSize(1);
    display.setTextDatum(textdatum_t::middle_center);
    display.drawString(text, display.width() / 2, top + footerHeight / 2);
}

void rotateGreeting() {
    angle = (angle + degreesPerTouch) % fullTurn;
    drawGreeting();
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

bool isValidGreeting(const String& value) {
    if (value.isEmpty() || value.length() > maxGreetingLength) {
        return false;
    }
    for (size_t index = 0; index < value.length(); ++index) {
        if (value[index] < ' ' || value[index] > '~') {
            return false;
        }
    }
    return true;
}

void sendState() {
    String body = "{\"greeting\":\"";
    for (size_t index = 0; index < greeting.length(); ++index) {
        const char character = greeting[index];
        if (character == '"' || character == '\\') {
            body += '\\';
        }
        body += character;
    }
    body += "\",\"angle\":";
    body += angle;
    body += '}';
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", body);
}

void handleAction() {
    const String action = server.arg("action");
    if (action == "greeting") {
        String value = server.arg("greeting");
        value.trim();
        if (!isValidGreeting(value)) {
            server.send(400, "text/plain", "Enter 1 to 24 printable ASCII characters.");
            return;
        }
        greeting = value;
        drawGreeting();
    } else if (action == "rotate") {
        rotateGreeting();
    } else if (action == "reset") {
        angle = 0;
        drawGreeting();
    } else {
        server.send(400, "text/plain", "Unknown action.");
        return;
    }
    sendState();
}

void connectToWifi() {
    lastWifiAttempt = millis();
    WiFi.begin(wifiSsid, wifiPassword);
}

void startPhoneControls() {
    if (!wifiSsid[0]) {
        drawFooter("Wi-Fi not configured");
        return;
    }
    server.on("/", HTTP_GET, [] {
        server.send_P(200, "text/html; charset=utf-8", controlPage);
    });
    server.on("/api/state", HTTP_GET, sendState);
    server.on("/api/action", HTTP_POST, handleAction);

    drawFooter("Connecting to Wi-Fi");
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
            drawFooter("Connecting to Wi-Fi");
            lastWifiAttempt = millis();
        } else {
            server.begin();
            drawFooter(lanAddress.toString());
        }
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

    M5.Display.setRotation(1);
    M5.Display.fillScreen(TFT_BLACK);
    canRotate = createGreetingSprites();
    drawGreeting();

    startPhoneControls();
}

void loop() {
    M5.update();
    const bool pressed = screenIsTouched();
    if (pressed && !touchActive) {
        rotateGreeting();
    }
    touchActive = pressed;
    updatePhoneControls();
    delay(5);
}
