/* ItsyBitsy Express RGBW LED Unit with EEPROM Storage (FastLED)
 * 
 * Stores a single RGBW color in EEPROM and displays it on LED strip
 * I2C Address: 0x10
 * 
 * Hardware:
 * - LED Strip (SK6812 RGBW): Data pin connected to Pin 5, 5V power
 * - I2C: SDA/SCL for communication with Teensy
 * 
 * Protocol (see FRAME_LEN below): the Teensy writes a 7-byte checksummed frame
 * [CMD, SEQ, R, G, B, W, CHK], then reads a 7-byte reply
 * [SEQ, STATUS, R, G, B, W, CHK] confirming what was received and applied.
 * - 0x10: Ping (link check)
 * - 0x30: Send RGBW to LED (temporary)
 * - 0x40: Save RGBW to flash (persistent) and display it
 * 
 * FastLED Power Management:
 * - Voltage and amperage control configured for safe operation
 * - Automatic brightness limiting based on power constraints
 * 
 * On power-up: Loads and displays RGBW value from EEPROM
 */

#include <Wire.h>
#include <Arduino.h>
#include <FastLED.h>
#include <FlashStorage.h>

#define I2C_ADDRESS 0x10
#define LED_PIN 5
#define NUM_LEDS 1000  // Adjust this to match your LED strip length

// Power Supply Configuration
#define VOLTS 5          // Power Supply Voltage and Amperage 
#define MAX_MILLIAMPS 10000  

// RGBW Color structure
typedef struct {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint8_t w;
  bool valid;
} RGBWData;

FlashStorage(rgbw_storage, RGBWData);

// FastLED array - we handle RGBW by maintaining separate white channel
CRGB leds[NUM_LEDS];
uint8_t whiteChannel[NUM_LEDS];  // Separate array for white channel data

// I2C Commands (must match Teensy firmware)
#define CMD_PING     0x10   // Link check, no LED change
#define CMD_SEND_LED 0x30   // Send RGBW to LED (temporary display)
#define CMD_SAVE_LED 0x40   // Save RGBW to EEPROM (persistent storage)

// Frame, Teensy -> here:  [CMD, SEQ, R, G, B, W, CHK]
// Reply, here -> Teensy:  [SEQ, STATUS, R, G, B, W, CHK]  (R,G,B,W echo what was received)
// CHK = 0xA5 XOR all preceding bytes.
#define FRAME_LEN 7
#define STATUS_OK       0x00  // Applied (SEND) / saved (SAVE) / alive (PING)
#define STATUS_PENDING  0x01  // Received and valid, still being processed
#define STATUS_BAD_CHK  0x02
#define STATUS_BAD_LEN  0x03
#define STATUS_BAD_CMD  0x04

// Current state
RGBWData currentRGBW;

// Work queued by the ISR, consumed in loop()
volatile bool pendingDisplay = false;
volatile bool pendingSave = false;
volatile uint8_t pendingR, pendingG, pendingB, pendingW, pendingSeq;
volatile uint32_t rxSerial = 0;  // increments on every valid command frame

// Reply returned on the next I2C read. Written from ISR or from loop() with IRQs off.
uint8_t replyBuf[FRAME_LEN];

// Onboard LED feedback. Set to 0 (or build with -D DEBUG_LED=0) to disable.
//   3 slow blinks at boot ........ firmware is running
//   short flash .................. valid frame received
//   3 fast blinks ................ corrupt/unknown frame received
//   2 slow blinks ................ color saved to flash
#ifndef DEBUG_LED
#define DEBUG_LED 1
#endif
#define DEBUG_LED_FLASH_MS 40

volatile uint32_t debugLedOffAt = 0;
volatile bool errorBlinkPending = false;

uint8_t frameChecksum(const uint8_t* d, uint8_t n) {
  uint8_t c = 0xA5;
  for(uint8_t i = 0; i < n; i++) c ^= d[i];
  return c;
}

void blinkLed(uint8_t times, uint16_t ms) {
  for(uint8_t i = 0; i < times; i++) {
    digitalWrite(LED_BUILTIN, HIGH);
    delay(ms);
    digitalWrite(LED_BUILTIN, LOW);
    delay(ms);
  }
}

// Caller must guarantee exclusive access (ISR context, or IRQs disabled)
void setReply(uint8_t seq, uint8_t status, uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
  replyBuf[0] = seq;
  replyBuf[1] = status;
  replyBuf[2] = r;
  replyBuf[3] = g;
  replyBuf[4] = b;
  replyBuf[5] = w;
  replyBuf[6] = frameChecksum(replyBuf, FRAME_LEN - 1);
}

// Display RGBW color on LED strip
void displayRGBW(uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
  // For RGBW strips: FastLED doesn't natively support RGBW, but we can
  // approximate by adding white channel to RGB values
  // For a more accurate representation, use: RGB + W for final color
  
  for(int i = 0; i < NUM_LEDS; i++) {
    // Store RGB values
    leds[i].r = r;
    leds[i].g = g;
    leds[i].b = b;
    
    // Store white value separately
    whiteChannel[i] = w;
    
    // Optional: blend white into RGB for display
    // You can adjust this blending based on desired behavior
    if(w > 0) {
      leds[i].r = qadd8(leds[i].r, w);  // FastLED's saturating add
      leds[i].g = qadd8(leds[i].g, w);
      leds[i].b = qadd8(leds[i].b, w);
    }
  }
  
  // FastLED's show() with automatic power management
  FastLED.show();
  delayMicroseconds(50);  // Small delay to stabilize signal
}

// Handle I2C receive events (commands from Teensy)
void receiveEvent(int bytes) {
  uint8_t f[FRAME_LEN] = {0};
  int n = 0;
  while(Wire.available()) {
    int v = Wire.read();
    if(n < FRAME_LEN) f[n] = (uint8_t)v;
    n++;
  }
  if(n == 0) return;

#if DEBUG_LED
  digitalWrite(LED_BUILTIN, HIGH);
  debugLedOffAt = millis() + DEBUG_LED_FLASH_MS;
#endif

  if(n != FRAME_LEN) {
    setReply(n > 1 ? f[1] : 0, STATUS_BAD_LEN, 0, 0, 0, 0);
    errorBlinkPending = true;
    return;
  }
  if(f[6] != frameChecksum(f, FRAME_LEN - 1)) {
    setReply(f[1], STATUS_BAD_CHK, 0, 0, 0, 0);
    errorBlinkPending = true;
    return;
  }

  switch(f[0]) {
    case CMD_PING:
      rxSerial++;
      setReply(f[1], STATUS_OK, 0, 0, 0, 0);
      break;

    // Queue for loop() — never call FastLED.show() or write flash from an ISR
    case CMD_SEND_LED:
    case CMD_SAVE_LED:
      pendingSeq = f[1];
      pendingR = f[2];
      pendingG = f[3];
      pendingB = f[4];
      pendingW = f[5];
      if(f[0] == CMD_SEND_LED) pendingDisplay = true; else pendingSave = true;
      rxSerial++;
      setReply(f[1], STATUS_PENDING, f[2], f[3], f[4], f[5]);
      break;

    default:
      setReply(f[1], STATUS_BAD_CMD, 0, 0, 0, 0);
      errorBlinkPending = true;
      break;
  }
}

// Teensy reads the reply for the most recent command
void requestEvent() {
  Wire.write(replyBuf, FRAME_LEN);
}

void setup() {
  pinMode(LED_BUILTIN, OUTPUT);
#if DEBUG_LED
  blinkLed(3, 150);  // Boot indicator: proves this firmware is running
#endif
  
  // Initialize FastLED for SK6812 RGBW strips
  // Note: FastLED uses WS2812 chipset for SK6812 (compatible protocol)
  FastLED.addLeds<WS2812, LED_PIN, GRB>(leds, NUM_LEDS);
  
  FastLED.setMaxPowerInVoltsAndMilliamps(VOLTS, MAX_MILLIAMPS);

  // FastLED.setBrightness(200);
    FastLED.clear();
  FastLED.show();

  delay(200);
  
  // Read RGBW data from EEPROM
  currentRGBW = rgbw_storage.read();
  
  // Initialize with default color if first time (white)
  if(!currentRGBW.valid) {
    currentRGBW.r = 255;
    currentRGBW.g = 255;
    currentRGBW.b = 255;
    currentRGBW.w = 255;
    currentRGBW.valid = true;
    rgbw_storage.write(currentRGBW);
  }
  
  // Initialize I2C as slave
  setReply(0, STATUS_OK, 0, 0, 0, 0);
  Wire.begin(I2C_ADDRESS);
  Wire.onReceive(receiveEvent);
  Wire.onRequest(requestEvent);

  // Display saved RGBW color from EEPROM on power-up
  displayRGBW(currentRGBW.r, currentRGBW.g, currentRGBW.b, currentRGBW.w);
}

void loop() {
  // I2C events are handled by interrupts; LED updates and flash writes are done here
#if DEBUG_LED
  if(debugLedOffAt != 0 && (int32_t)(millis() - debugLedOffAt) >= 0) {
    digitalWrite(LED_BUILTIN, LOW);
    debugLedOffAt = 0;
  }

  if(errorBlinkPending) {
    errorBlinkPending = false;
    blinkLed(3, 60);
    debugLedOffAt = 0;
  }
#else
  errorBlinkPending = false;
#endif

  if(pendingDisplay || pendingSave) {
    // Snapshot the queued command so a newer frame can't be half-applied
    noInterrupts();
    bool doSave = pendingSave;
    pendingDisplay = false;
    pendingSave = false;
    uint8_t seq = pendingSeq;
    uint8_t r = pendingR, g = pendingG, b = pendingB, w = pendingW;
    uint32_t serial = rxSerial;
    interrupts();

    if(doSave) {
      currentRGBW.r = r;
      currentRGBW.g = g;
      currentRGBW.b = b;
      currentRGBW.w = w;
      currentRGBW.valid = true;
      rgbw_storage.write(currentRGBW);
    }
    displayRGBW(r, g, b, w);

    // Report completion unless a newer frame arrived meanwhile (it owns the reply now)
    noInterrupts();
    if(serial == rxSerial) setReply(seq, STATUS_OK, r, g, b, w);
    interrupts();

#if DEBUG_LED
    if(doSave) {
      blinkLed(2, 100);  // Double blink confirms the flash write
      debugLedOffAt = 0;
    }
#endif
  }

  delay(10);
}