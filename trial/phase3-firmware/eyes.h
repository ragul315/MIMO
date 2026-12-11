#pragma once
// Drawing for the OLED face. The geometry and animation are in logic.h (tested on the PC).

#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "logic.h"

extern Adafruit_SSD1306 display;

// Draws both eyes for the given mood, opening, look direction and style.
inline void drawEyes(float open, float lookX, float lookY, int style) {
  for (int side = -1; side <= 1; side += 2) {
    Rect b = eyeBody(side, open, style);
    display.fillRoundRect(b.x, b.y, b.w, b.h, b.r, SSD1306_WHITE);
    Rect p;
    if (pupilRect(b, style, lookX, lookY, p)) {
      display.fillRoundRect(p.x, p.y, p.w, p.h, p.r, SSD1306_BLACK);
    }
  }
  (void)lookY;
}

// One line of small text at the bottom of the screen.
inline void drawFooter(const char* text) {
  display.fillRect(0, 56, 128, 8, SSD1306_BLACK);
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 56);
  char line[22];
  strlcpy(line, text, sizeof(line));
  display.print(line);
}

// Full-screen overlay for a line of text (reminder, timer, reply).
inline void drawOverlay(const char* title, const char* body) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.print(title);
  display.setCursor(0, 16);
  char part[22];
  for (int line = 0; line < 3; line++) {
    size_t off = (size_t)line * 21;
    if (off >= strlen(body)) break;
    strlcpy(part, body + off, sizeof(part));
    display.setCursor(0, 16 + line * 12);
    display.print(part);
  }
}

// Break alert: inverted screen flashing, with the message.
inline void drawAlert(const char* text, bool flashOn) {
  display.clearDisplay();
  if (flashOn) display.fillRect(0, 0, 128, 64, SSD1306_WHITE);
  uint16_t fg = flashOn ? SSD1306_BLACK : SSD1306_WHITE;
  display.setTextSize(1);
  display.setTextColor(fg);
  display.setCursor(0, 4);
  display.print("TAKE A BREAK");
  display.setCursor(0, 24);
  char part[22];
  for (int line = 0; line < 3; line++) {
    size_t off = (size_t)line * 21;
    if (off >= strlen(text)) break;
    strlcpy(part, text + off, sizeof(part));
    display.setCursor(0, 24 + line * 11);
    display.print(part);
  }
  display.setTextColor(SSD1306_WHITE);
}
