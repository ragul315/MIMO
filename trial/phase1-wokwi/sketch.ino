// MIMO Phase 1: animated eyes on a 0.96" SSD1306 OLED, mood changes from a touch/push button.
//
// Button (TTP223 touch in hardware, pushbutton in Wokwi): short press = next mood.
// Serial (115200 baud): type "mood happy" (or neutral, sad, surprised, thinking, sleepy)
// to set the mood directly. This is how Phase 4 will receive emotions from the cloud.

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

constexpr int SDA_PIN = 8;
constexpr int SCL_PIN = 9;
constexpr int BUTTON_PIN = 4;
constexpr int SCREEN_W = 128;
constexpr int SCREEN_H = 64;
constexpr uint8_t OLED_ADDR = 0x3C;

Adafruit_SSD1306 display(SCREEN_W, SCREEN_H, &Wire, -1);

enum Mood { NEUTRAL, HAPPY, SAD, SURPRISED, THINKING, SLEEPY, MOOD_COUNT };
const char* MOOD_NAMES[MOOD_COUNT] = {"neutral", "happy", "sad", "surprised", "thinking", "sleepy"};

// eye height in pixels, and vertical look offset
struct Shape { int h; int look; };
const Shape SHAPES[MOOD_COUNT] = {
  {28, 0},   // neutral
  {14, 0},   // happy (squint)
  {22, 6},   // sad (eyes droop)
  {38, 0},   // surprised (wide)
  {28, -10}, // thinking (look up)
  {10, 4},   // sleepy
};

int mood = NEUTRAL;
unsigned long nextBlinkAt = 0;
unsigned long blinkEndAt = 0;

// button debounce
bool lastReading = HIGH;
bool stableState = HIGH;
unsigned long lastChangeAt = 0;
const unsigned long DEBOUNCE_MS = 30;

void setMood(int newMood) {
  if (newMood < 0 || newMood >= MOOD_COUNT) return;
  mood = newMood;
  Serial.printf("mood=%s\n", MOOD_NAMES[mood]);
}

void drawFace(bool blinking, unsigned long now) {
  display.clearDisplay();

  const Shape& s = SHAPES[mood];
  int h = blinking ? 2 : s.h;
  int bob = (int)(2.0 * sin(now / 400.0));
  int cy = SCREEN_H / 2 + bob + s.look / 2;
  const int w = 30;
  const int eyeX[2] = {36, 92};

  for (int i = 0; i < 2; i++) {
    int r = min(12, h / 2);
    display.fillRoundRect(eyeX[i] - w / 2, cy - h / 2, w, h, r, SSD1306_WHITE);
  }

  display.display();
}

void handleSerial() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (!line.startsWith("mood ")) return;
  String name = line.substring(5);
  for (int i = 0; i < MOOD_COUNT; i++) {
    if (name == MOOD_NAMES[i]) {
      setMood(i);
      return;
    }
  }
  Serial.println("unknown mood");
}

void handleButton() {
  bool reading = digitalRead(BUTTON_PIN);
  if (reading != lastReading) {
    lastChangeAt = millis();
    lastReading = reading;
  }
  if (millis() - lastChangeAt > DEBOUNCE_MS && reading != stableState) {
    stableState = reading;
    if (stableState == LOW) {  // pressed (INPUT_PULLUP)
      setMood((mood + 1) % MOOD_COUNT);
    }
  }
}

void scheduleBlink(unsigned long now) {
  blinkEndAt = now + 120;
  nextBlinkAt = now + random(2500, 5000);
}

void setup() {
  Serial.begin(115200);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  Wire.begin(SDA_PIN, SCL_PIN);

  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    Serial.println("OLED not found. Check wiring and address.");
    while (true) delay(1000);
  }
  display.setTextColor(SSD1306_WHITE);
  scheduleBlink(millis());
  Serial.println("MIMO phase 1 ready. Press the button to change mood.");
}

void loop() {
  unsigned long now = millis();

  handleButton();
  handleSerial();

  if (now >= nextBlinkAt) scheduleBlink(now);
  bool blinking = now < blinkEndAt;

  drawFace(blinking, now);
  delay(33);  // about 30 fps
}
