#include <M5Unified.h>

namespace {
constexpr char greeting[] = "Hello, world!";
}

void setup() {
    M5.begin(M5.config());
    Serial.begin(115200);

    M5.Display.setRotation(1);
    M5.Display.fillScreen(TFT_BLACK);
    M5.Display.setTextColor(TFT_WHITE);
    M5.Display.setTextSize(3);
    M5.Display.setTextDatum(textdatum_t::middle_center);
    M5.Display.drawString(greeting, M5.Display.width() / 2, M5.Display.height() / 2);
}

void loop() {
    Serial.println(greeting);
    delay(1000);
}
