#include <M5Unified.h>

namespace {
constexpr char greeting[] = "Hello, world!";
constexpr int degreesPerTouch = 10;
constexpr int fullTurn = 360;
M5Canvas textSprite;
M5Canvas frame(&M5.Display);
int angle = 0;
bool touchActive = false;
bool canRotate = false;

void setGreetingStyle(lgfx::LGFXBase& target) {
    target.setTextColor(TFT_WHITE);
    target.setTextSize(3);
    target.setTextDatum(textdatum_t::middle_center);
}

bool createGreetingSprites() {
    textSprite.setColorDepth(8);
    setGreetingStyle(textSprite);
    const int width = textSprite.textWidth(greeting) + 2;
    const int height = textSprite.fontHeight() + 2;
    if (!textSprite.createSprite(width, height)) {
        return false;
    }

    frame.setColorDepth(8);
    const int frameSize = M5.Display.height();
    if (!frame.createSprite(frameSize, frameSize)) {
        textSprite.deleteSprite();
        return false;
    }

    textSprite.fillScreen(TFT_BLACK);
    textSprite.drawString(greeting, width / 2, height / 2);
    return true;
}

void drawRotatedGreeting() {
    frame.fillScreen(TFT_BLACK);
    textSprite.pushRotateZoom(&frame, frame.width() / 2, frame.height() / 2,
                              angle, 1.0f, 1.0f);
    frame.pushSprite((M5.Display.width() - frame.width()) / 2, 0);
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
}

void setup() {
    M5.begin(M5.config());

    M5.Display.setRotation(1);
    M5.Display.fillScreen(TFT_BLACK);
    canRotate = createGreetingSprites();
    if (canRotate) {
        drawRotatedGreeting();
        return;
    }

    setGreetingStyle(M5.Display);
    M5.Display.drawString(greeting, M5.Display.width() / 2, M5.Display.height() / 2);
}

void loop() {
    M5.update();
    const bool pressed = screenIsTouched();
    if (pressed && !touchActive && canRotate) {
        angle = (angle + degreesPerTouch) % fullTurn;
        drawRotatedGreeting();
    }
    touchActive = pressed;
    delay(5);
}
