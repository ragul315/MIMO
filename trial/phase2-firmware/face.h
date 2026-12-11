#pragma once
// OLED face. Same moods as the Phase 1 Wokwi sketch.

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Wire.h>
#include "config.h"

Adafruit_SSD1306 display(128, 64, &Wire, -1);

struct Shape { int h; int look; };
enum Mood { NEUTRAL, HAPPY, SAD, SURPRISED, THINKING, SLEEPY, MOOD_COUNT };
const Shape SHAPES[MOOD_COUNT] = {
  {28, 0}, {14, 0}, {22, 6}, {38, 0}, {28, -10}, {10, 4},
};

int moodFromName(const String& name) {
  if (name == "happy") return HAPPY;
  if (name == "sad") return SAD;
  if (name == "surprised") return SURPRISED;
  if (name == "thinking") return THINKING;
  if (name == "sleepy") return SLEEPY;
  return NEUTRAL;
}

bool faceBegin() {
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  return display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
}

void faceDraw(int mood, bool blinking, unsigned long now) {
  display.clearDisplay();
  const Shape& s = SHAPES[mood];
  int h = blinking ? 2 : s.h;
  int bob = (int)(2.0 * sin(now / 400.0));
  int cy = 32 + bob + s.look / 2;
  for (int x : {36, 92}) {
    display.fillRoundRect(x - 15, cy - h / 2, 30, h, min(12, h / 2), SSD1306_WHITE);
  }
  display.display();
}

// Single line of status text at the bottom (for setup, Wi-Fi, errors).
void faceStatus(const String& text) {
  display.fillRect(0, 56, 128, 8, SSD1306_BLACK);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 56);
  display.print(text.substring(0, 21));
  display.display();
}
