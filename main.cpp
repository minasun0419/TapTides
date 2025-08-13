// TapTides

#include <FastLED.h>
#include "Arduino.h"
#include "fl/xymap.h"
#include "fl/ui.h"
#include "fx/2d/wave.h"

using namespace fl;

#define WIDTH 16
#define HEIGHT 16
#define NUM_LEDS ((WIDTH) * (HEIGHT))
#define LED_BRIGHTNESS 255
#define IS_SERPINTINE true

// Create XY map for serpentine or linear layout
XYMap xyMap(WIDTH, HEIGHT, IS_SERPINTINE);

// Map (x, y) coordinates to LED index
uint16_t XY(uint8_t x, uint8_t y) {
  // Each tile is 8×8
  uint8_t tileX = x / 8; // 0 or 1
  uint8_t tileY = y / 8; // 0 or 1

  // Position within the tile
  uint8_t localX = x % 8;
  uint8_t localY = y % 8;

  // Map logical (tileX, tileY) → physical tile number
  // Physical order: 1(top), 2, 3, 4(bottom)
  // Logical order:  [1][2]
  //                 [3][4]
  uint8_t physicalTile;
  if (tileY == 0 && tileX == 0) physicalTile = 0; // tile 1
  if (tileY == 0 && tileX == 1) physicalTile = 1; // tile 2
  if (tileY == 1 && tileX == 0) physicalTile = 2; // tile 3
  if (tileY == 1 && tileX == 1) physicalTile = 3; // tile 4

  // Now figure out the LED index in the physical strip
  uint16_t physicalY = localY + (physicalTile * 8);
  uint16_t index;

  if (IS_SERPINTINE && (physicalY % 2 == 1)) {
    index = (physicalY * 8) + (7 - localX);
  } else {
    index = (physicalY * 8) + localX;
  }

  return index;
}


#define DATA_PIN D10
#define CLOCK_PIN 13

// Touch sensors for each panel
const int MIC_PIN1  = D1;
const int MIC_PIN2  = D2;
const int MIC_PIN3  = D3;
const int MIC_PIN4  = D4;
CEveryNMillis uartTimer0(500);


CRGB leds[NUM_LEDS];


uint32_t baseMillis = 0;
uint32_t basePseudotime = 0;
float msmultiplier = 3.0;  // Adjust speed of animation
uint16_t sHue16 = 0;
uint32_t lastPrint = 0;
uint32_t sound_detected = 0;


//////////////////////////////////////////////////////////////////////////


enum RippleState {
  NONE,       // no overlay
  ADDING,     // overlay ripple expanding
  FULL,       // overlay full coverage
  REMOVING    // inverse ripple removing
};


RippleState rippleState = NONE;


float rippleCenterX, rippleCenterY;
float rippleRadius = 0;
float rippleMaxRadius = 16;
uint8_t rippleHue;
uint32_t rippleStartTime;
float rippleSpeed = 10.0; // LEDs per second expansion


void setup() {
  pinMode(MIC_PIN1, INPUT_PULLUP);
  pinMode(MIC_PIN2, INPUT_PULLUP);
  pinMode(MIC_PIN3, INPUT_PULLUP);
  pinMode(MIC_PIN4, INPUT_PULLUP);
  Serial.begin(115200);
  FastLED.addLeds<NEOPIXEL, DATA_PIN>(leds, NUM_LEDS).setScreenMap(WIDTH, HEIGHT);
  FastLED.setBrightness(LED_BRIGHTNESS);
}


void wave()
{
  // -- TIMING --
  uint32_t sPseudotime = basePseudotime + (millis() - baseMillis) * msmultiplier;
  uint16_t brightnesstheta16 = sPseudotime;
  uint16_t hue16 = sPseudotime * 3;         // drives hue cycling

  // Set hue based on time directly (no accumulation!)
  uint8_t hue8 = sHue16 >> 8;

  // -- PALETTE --
  CRGBPalette16 palette = OceanColors_p;

  // -- ANIMATION --
  for (int i = 0; i < NUM_LEDS; i++) {
    uint16_t angle16 = brightnesstheta16 + (i * 200);  // Spread out wave
    uint16_t s = sin16(angle16);  // Sine wave for movement
    uint8_t wave = (s >> 8) + 128;  // Normalize to 0-255
    uint8_t brightness = scale8(wave, 180) + 50;  // Range: 50–230
    uint8_t hue8 = (hue16 + i * 10) >> 8;  // Smooth flowing hue
    CRGB color = ColorFromPalette(palette, hue8 + (i * 3), brightness, LINEARBLEND);
    leds[i] = color;
  }
}


void startOverlay(uint8_t tileNum) {
  if (rippleState != NONE) return; // only from default

  // Map tileNum to center
  switch(tileNum) {
    case 1: rippleCenterX = 3.5;  rippleCenterY = 3.5;  break;
    case 2: rippleCenterX = 11.5; rippleCenterY = 3.5;  break;
    case 3: rippleCenterX = 3.5;  rippleCenterY = 11.5; break;
    case 4: rippleCenterX = 11.5; rippleCenterY = 11.5; break;
    default: return;
  }

  rippleRadius = 0;
  rippleHue = random8();
  rippleStartTime = millis();
  rippleState = ADDING;
}


void startRemoval(uint8_t tileNum) {
  if (rippleState != FULL) return; // only if overlay is fully active

  // Same center mapping as startOverlay
  switch(tileNum) {
    case 1: rippleCenterX = 3.5;  rippleCenterY = 3.5;  break;
    case 2: rippleCenterX = 11.5; rippleCenterY = 3.5;  break;
    case 3: rippleCenterX = 3.5;  rippleCenterY = 11.5; break;
    case 4: rippleCenterX = 11.5; rippleCenterY = 11.5; break;
    default: return;
  }

  rippleRadius = 0;
  rippleStartTime = millis();
  rippleState = REMOVING;
}


void updateRippleOverlay() {
  if (rippleState == NONE) return;

  float elapsed = (millis() - rippleStartTime) / 1000.0;
  float radius = elapsed * rippleSpeed;

  if (rippleState == ADDING) {
    rippleRadius = min(radius, rippleMaxRadius);
    uint8_t hue = rippleHue + (elapsed * 40);

    // Apply overlay where within radius
    for (int y = 0; y < HEIGHT; y++) {
      for (int x = 0; x < WIDTH; x++) {
        float dx = x - rippleCenterX;
        float dy = y - rippleCenterY;
        float dist = sqrt(dx*dx + dy*dy);
        if (dist <= rippleRadius) {
          uint8_t alpha = 128;
          CRGB overlayColor = CHSV(hue, 200, 255);
          nblend(leds[XY(x, y)], overlayColor, alpha);
        }
      }
    }
    if (rippleRadius >= rippleMaxRadius) {
      rippleState = FULL; // overlay is now permanent
    }
  }

  else if (rippleState == FULL) {
    // Overlay is applied fully every frame
    uint8_t hue = rippleHue + ((millis() - rippleStartTime) / 25);
    CRGB overlayColor = CHSV(hue, 200, 255);
    for (int i = 0; i < NUM_LEDS; i++) {
      nblend(leds[i], overlayColor, 128);
    }
  }


  else if (rippleState == REMOVING) {
    rippleRadius = min(radius, rippleMaxRadius);

    // Remove overlay within radius
    for (int y = 0; y < HEIGHT; y++) {
      for (int x = 0; x < WIDTH; x++) {
        float dx = x - rippleCenterX;
        float dy = y - rippleCenterY;
        float dist = sqrt(dx*dx + dy*dy);

        if (dist <= rippleRadius) {
          // Do nothing → let background show through
        } else {
          // Still tinted outside the radius
          uint8_t hue = rippleHue + ((millis() - rippleStartTime) / 25);
          CRGB overlayColor = CHSV(hue, 200, 255);
          nblend(leds[XY(x, y)], overlayColor, 128);
        }
      }
    }

    if (rippleRadius >= rippleMaxRadius) {
      rippleState = NONE; // back to default state
    }
  }
}

void tapRipple(int tileNum)
{
  if (rippleState == NONE) {
    startOverlay(tileNum);
  }
  else if (rippleState == FULL) {
    startRemoval(tileNum);
  }
}


void handleSerial() {
  if (Serial.available()) {
  String input = Serial.readStringUntil('\n');
  input.trim();

  if (input.startsWith("set")) {
    long newTime = input.substring(3).toInt();
    basePseudotime = newTime;
    baseMillis = millis();
    Serial.print("sPseudotime set to: ");
    Serial.println(basePseudotime);
  }
  else if (input.startsWith("tap")) {
    int tileNum = input.substring(3).toInt();


      if (rippleState == NONE) {
        startOverlay(tileNum);
      }
      else if (rippleState == FULL) {
        startRemoval(tileNum);
      }
    }
  }
}

void loop()
{
  if (!digitalRead(MIC_PIN1)) { // both host and dev will detect tapping sound
    if (sound_detected < 255) sound_detected++;
    Serial.println("Sound detected from 1 - "); Serial.println(sound_detected);
    tapRipple(1);
  }
  if (!digitalRead(MIC_PIN2)) { // both host and dev will detect tapping sound
    if (sound_detected < 255) sound_detected++;
    Serial.println("Sound detected from 2 - "); Serial.println(sound_detected);
    tapRipple(2);
  }
  if (!digitalRead(MIC_PIN3)) { // both host and dev will detect tapping sound
    if (sound_detected < 255) sound_detected++;
    Serial.println("Sound detected from 3 - "); Serial.println(sound_detected);
    tapRipple(3);
  }
  if (!digitalRead(MIC_PIN4)) { // both host and dev will detect tapping sound
    if (sound_detected < 255) sound_detected++;
    Serial.println("Sound detected from 4 - "); Serial.println(sound_detected);
    tapRipple(4);
  }
  handleSerial();
  wave();
  updateRippleOverlay();
  FastLED.show();


  if (millis() - lastPrint > 500) {  // Every 500ms
    uint32_t sPseudotime = basePseudotime + (millis() - baseMillis) * msmultiplier;
    Serial.print("sPseudotime: ");
    Serial.println(sPseudotime);
    lastPrint = millis();
  }
}