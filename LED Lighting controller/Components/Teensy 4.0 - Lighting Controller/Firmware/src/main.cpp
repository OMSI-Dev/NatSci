/* Teensy 4.0 RGBW LED Controller with EEPROM Storage and Animation Mode
 * 
 * Hardware connections:
 * - OLED Display (128x64): SDA > pin 18, SCL > pin 19, VCC > 5V, GND > GND
 * - Rotary Encoder: A1 > pin 15, B1 > pin 14, GND > GND
 * - Buttons S1-S4: pins 2-5 (Presets 1-4)
 * - Button S5 (EDIT): pin 6
 * - Button S6 (SAVE): pin 7
 * - Button S7 (WRITE): pin 8
 * - Button S8 (EXPORT/Animation Toggle): pin 9
 * - LED Indicator: pin 10 (for S8 button)
 * - I2C to ItsyBitsy: Wire1 on pins 16/17 (3.3V bus)
 * - I2C to OLED: Wire on pins 18/19 (3.3V bus)
 * 
 * Button Functions:
 * - S1-S4: Select preset slots (Static RGBW or Animation based on mode)
 * - S5 (EDIT): Cycle through R→G→B→W→Neutral edit modes
 * - S6 (WRITE): Save current RGBW to ItsyBitsy EEPROM (persistent)
 * - S7 (EXPORT): Save current RGBW to Teensy EEPROM preset slot
 * - S8 (ANIM): Toggle Animation Mode ON/OFF
 * 
 * Edit Mode:
 * - Press EDIT to cycle: Neutral → R (red blinks) → G (green blinks) → B (blue blinks) → W (white blinks) → Neutral
 * - In R/G/B/W mode: rotary encoder edits that color channel (0-255)
 * - In Neutral mode: no editing, can send to LED or save to presets
 * 
 * Animation Mode:
 * - When toggled ON: LED indicator lights up, presets become animation slots
 * - OLED displays "Animation Preset X" instead of "Preset X"
 * - Animation sequences not yet implemented
 */

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Arduino.h>
#include <EEPROM.h>

#define ITSYBITSY_ADDRESS 0x10

// OLED display settings
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define SCREEN_ADDRESS 0x3C

// Button pins
#define BUTTON_S1 2      // Preset 1
#define BUTTON_S2 3      // Preset 2
#define BUTTON_S3 4      // Preset 3
#define BUTTON_S4 5      // Preset 4
#define BUTTON_S5 6      // EDIT button
#define BUTTON_S6 7      // WRITE button
#define BUTTON_S7 8      // EXPORT button
#define BUTTON_S8 9      // ANIM/Animation Toggle button
#define LED_S8 10        // LED indicator for S8 button

// Rotary encoder pins
#define ENCODER_A 15     // A1
#define ENCODER_B 14     // B1

// I2C Commands (must match ItsyBitsy firmware)
#define CMD_PING 0x10          // Link check, no LED change
#define CMD_SEND_LED 0x30      // Send RGBW to LED (temporary display)
#define CMD_SAVE_LED 0x40      // Save RGBW to ItsyBitsy flash (persistent)

// Frame, here -> unit:  [CMD, SEQ, R, G, B, W, CHK]
// Reply, unit -> here:  [SEQ, STATUS, R, G, B, W, CHK]  (R,G,B,W echo what the unit received)
// CHK = 0xA5 XOR all preceding bytes.
#define FRAME_LEN 7
#define STATUS_OK 0x00
#define STATUS_PENDING 0x01
#define STATUS_BAD_CHK 0x02
#define STATUS_BAD_LEN 0x03
#define STATUS_BAD_CMD 0x04

#define SAVE_CONFIRM_TIMEOUT_MS 600   // Flash write + LED refresh on the unit
#define LINK_CHECK_INTERVAL_MS 2000

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// RGBW structure
struct RGBWColor {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint8_t w;
};

// EEPROM storage for 4 RGBW presets (Teensy EEPROM)
#define EEPROM_START_ADDR 0
#define EEPROM_MAGIC 0xA5  // Magic number to check if EEPROM is initialized
RGBWColor presetColors[4];

// Current state
int selectedPreset = -1;  // 0-3 for presets 1-4, -1 for none
RGBWColor currentColor = {0, 0, 0, 0};

// Edit mode: 0 = Neutral, 1 = Edit R, 2 = Edit G, 3 = Edit B, 4 = Edit W
int editMode = 0;

// Animation mode
bool animationMode = false;  // false = Static RGB mode, true = Animation mode

// Rotary encoder state
volatile int lastEncoderA = HIGH;
volatile int lastEncoderB = HIGH;

// Button state tracking
unsigned long lastPressTime = 0;
const unsigned long DEBOUNCE_DELAY = 200;

// Blink state for editing indicator
unsigned long lastBlinkTime = 0;
bool blinkState = false;
const unsigned long BLINK_INTERVAL = 500;  // 500ms blink interval

// Transient status message shown on the OLED
const char* statusMsg = nullptr;
unsigned long statusUntil = 0;
const unsigned long STATUS_DURATION = 1500;

void showStatus(const char* msg) {
  statusMsg = msg;
  statusUntil = millis() + STATUS_DURATION;
}



void saveAllPresetsToEEPROM() {
  int addr = EEPROM_START_ADDR + 1;  // Skip magic byte
  for(int i = 0; i < 4; i++) {
    EEPROM.write(addr++, presetColors[i].r);
    EEPROM.write(addr++, presetColors[i].g);
    EEPROM.write(addr++, presetColors[i].b);
    EEPROM.write(addr++, presetColors[i].w);
  }
  Serial.println("✓ Saved all presets to Teensy EEPROM");
}

void loadAllPresetsFromEEPROM() {
  int addr = EEPROM_START_ADDR + 1;  // Skip magic byte
  for(int i = 0; i < 4; i++) {
    presetColors[i].r = EEPROM.read(addr++);
    presetColors[i].g = EEPROM.read(addr++);
    presetColors[i].b = EEPROM.read(addr++);
    presetColors[i].w = EEPROM.read(addr++);
    Serial.print("Preset ");
    Serial.print(i + 1);
    Serial.print(": R=");
    Serial.print(presetColors[i].r);
    Serial.print(" G=");
    Serial.print(presetColors[i].g);
    Serial.print(" B=");
    Serial.print(presetColors[i].b);
    Serial.print(" W=");
    Serial.println(presetColors[i].w);
  }
}

void savePresetToEEPROM(uint8_t presetIndex) {
  if(presetIndex >= 4) return;
  
  int addr = EEPROM_START_ADDR + 1 + (presetIndex * 4);
  EEPROM.write(addr, presetColors[presetIndex].r);
  EEPROM.write(addr + 1, presetColors[presetIndex].g);
  EEPROM.write(addr + 2, presetColors[presetIndex].b);
  EEPROM.write(addr + 3, presetColors[presetIndex].w);
  
  Serial.print("✓ Saved Preset ");
  Serial.print(presetIndex + 1);
  Serial.print(" to Teensy EEPROM: R=");
  Serial.print(presetColors[presetIndex].r);
  Serial.print(" G=");
  Serial.print(presetColors[presetIndex].g);
  Serial.print(" B=");
  Serial.print(presetColors[presetIndex].b);
  Serial.print(" W=");
  Serial.println(presetColors[presetIndex].w);
}

enum LinkResult {
  LINK_OK,            // Unit confirmed receipt (SEND/PING) or completion (SAVE)
  LINK_NO_ACK,        // Nobody answered at the address (wiring/pull-ups/power)
  LINK_NO_REPLY,      // Unit ACKed the write but returned no reply bytes
  LINK_BAD_REPLY,     // Reply corrupt or for a different frame
  LINK_MISMATCH,      // Unit echoed different RGBW than we sent
  LINK_UNIT_BAD_CHK,  // Unit saw a corrupt frame
  LINK_UNIT_BAD_LEN,  // Unit saw a truncated frame
  LINK_UNIT_BAD_CMD,  // Unit did not recognise the command
  LINK_TIMEOUT        // Unit received a save but never reported completion
};

const char* linkResultText(LinkResult r) {
  switch(r) {
    case LINK_OK:           return "OK";
    case LINK_NO_ACK:       return "NO ACK: CHECK I2C";
    case LINK_NO_REPLY:     return "NO REPLY FROM UNIT";
    case LINK_BAD_REPLY:    return "BAD REPLY (NOISE?)";
    case LINK_MISMATCH:     return "UNIT GOT WRONG DATA";
    case LINK_UNIT_BAD_CHK: return "UNIT: BAD CHECKSUM";
    case LINK_UNIT_BAD_LEN: return "UNIT: BAD LENGTH";
    case LINK_UNIT_BAD_CMD: return "UNIT: BAD COMMAND";
    case LINK_TIMEOUT:      return "UNIT SAVE TIMED OUT";
  }
  return "?";
}

// Link health as last observed, shown in the OLED header
bool linkOk = false;
unsigned long lastLinkCheck = 0;
uint8_t frameSeq = 0;
uint8_t lastI2CError = 0;  // Wire endTransmission() code from the last NO_ACK

uint8_t frameChecksum(const uint8_t* d, uint8_t n) {
  uint8_t c = 0xA5;
  for(uint8_t i = 0; i < n; i++) c ^= d[i];
  return c;
}

// One write+read exchange. Returns LINK_OK for status OK, or PENDING when pendingIsOk.
// Sets *stillPending when the unit reports it is not finished yet.
LinkResult exchangeOnce(uint8_t cmd, RGBWColor color, bool pendingIsOk, bool* stillPending) {
  *stillPending = false;
  uint8_t seq = ++frameSeq;
  uint8_t frame[FRAME_LEN] = {cmd, seq, color.r, color.g, color.b, color.w, 0};
  frame[6] = frameChecksum(frame, FRAME_LEN - 1);

  Wire1.beginTransmission(ITSYBITSY_ADDRESS);
  Wire1.write(frame, FRAME_LEN);
  lastI2CError = Wire1.endTransmission();
  if(lastI2CError != 0) return LINK_NO_ACK;

  // Poll for completion (SAVE) or take the first reply (SEND/PING)
  unsigned long deadline = millis() + (pendingIsOk ? 20 : SAVE_CONFIRM_TIMEOUT_MS);
  for(;;) {
    uint8_t reply[FRAME_LEN];
    if(Wire1.requestFrom((uint8_t)ITSYBITSY_ADDRESS, (uint8_t)FRAME_LEN) != FRAME_LEN) {
      while(Wire1.available()) Wire1.read();
      return LINK_NO_REPLY;
    }
    for(uint8_t i = 0; i < FRAME_LEN; i++) reply[i] = Wire1.read();

    if(reply[6] != frameChecksum(reply, FRAME_LEN - 1) || reply[0] != seq) return LINK_BAD_REPLY;

    switch(reply[1]) {
      case STATUS_BAD_CHK: return LINK_UNIT_BAD_CHK;
      case STATUS_BAD_LEN: return LINK_UNIT_BAD_LEN;
      case STATUS_BAD_CMD: return LINK_UNIT_BAD_CMD;
      case STATUS_OK:
      case STATUS_PENDING:
        if(cmd != CMD_PING &&
           (reply[2] != color.r || reply[3] != color.g || reply[4] != color.b || reply[5] != color.w)) {
          return LINK_MISMATCH;
        }
        if(reply[1] == STATUS_OK || pendingIsOk) return LINK_OK;
        break;  // PENDING and caller wants completion: keep polling
      default:
        return LINK_BAD_REPLY;
    }

    if((long)(deadline - millis()) <= 0) {
      *stillPending = true;
      return LINK_TIMEOUT;
    }
    delay(5);
  }
}

// Send a command and confirm it with the unit, retrying transient failures.
// waitForCompletion: true for SAVE (wait until flash write is done), false for SEND/PING (receipt is enough).
LinkResult transact(uint8_t cmd, RGBWColor color, bool waitForCompletion, uint8_t attempts) {
  LinkResult res = LINK_NO_ACK;
  for(uint8_t a = 0; a < attempts; a++) {
    bool stillPending;
    res = exchangeOnce(cmd, color, !waitForCompletion, &stillPending);
    if(res == LINK_OK || res == LINK_UNIT_BAD_CMD || res == LINK_TIMEOUT) break;
    delay(3);
  }

  linkOk = (res == LINK_OK);
  if(res != LINK_OK) {
    Serial.print("\xE2\x9C\x97 I2C link: ");
    Serial.print(linkResultText(res));
    if(res == LINK_NO_ACK) {
      Serial.print(" (Wire1 error ");
      Serial.print(lastI2CError);
      Serial.print(")");
    }
    Serial.println();
  }
  return res;
}

// Send RGBW to ItsyBitsy LED strip (temporary display); true if the unit confirmed receipt
bool sendRGBWToLED(RGBWColor color) {
  return transact(CMD_SEND_LED, color, false, 2) == LINK_OK;
}

// Save RGBW to ItsyBitsy flash (persistent); true only once the unit confirms the write
LinkResult saveRGBWToItsyBitsy(RGBWColor color) {
  LinkResult res = transact(CMD_SAVE_LED, color, true, 2);
  if(res == LINK_OK) {
    Serial.print("\xE2\x9C\x93 ItsyBitsy confirmed save: R=");
    Serial.print(color.r);
    Serial.print(" G=");
    Serial.print(color.g);
    Serial.print(" B=");
    Serial.print(color.b);
    Serial.print(" W=");
    Serial.println(color.w);
  }
  return res;
}

bool pingItsyBitsy() {
  lastLinkCheck = millis();
  return transact(CMD_PING, {0, 0, 0, 0}, false, 3) == LINK_OK;
}

void scanWire1() {
  Serial.println("Scanning Wire1 (pins 16/17)...");
  int found = 0;
  for(uint8_t addr = 1; addr < 127; addr++) {
    Wire1.beginTransmission(addr);
    if(Wire1.endTransmission() == 0) {
      Serial.print("  device at 0x");
      Serial.println(addr, HEX);
      found++;
    }
  }
  if(found == 0) Serial.println("  no devices found - check wiring, pull-ups, ItsyBitsy power");
}


// EEPROM Functions
void initializeEEPROM() {
  // Check if EEPROM is initialized
  if(EEPROM.read(EEPROM_START_ADDR) != EEPROM_MAGIC) {
    Serial.println("Initializing Teensy EEPROM with default RGBW presets...");
    
    // Set default RGBW presets
    presetColors[0] = {255, 0, 0, 0};      // Pure Red
    presetColors[1] = {0, 255, 0, 0};      // Pure Green
    presetColors[2] = {0, 0, 255, 0};      // Pure Blue
    presetColors[3] = {0, 0, 0, 255};      // Pure White
    
    // Write magic number
    EEPROM.write(EEPROM_START_ADDR, EEPROM_MAGIC);
    
    // Write presets to EEPROM
    saveAllPresetsToEEPROM();
  } else {
    Serial.println("Loading RGBW presets from Teensy EEPROM...");
    loadAllPresetsFromEEPROM();
  }
}

void drawHeader() {
  display.setTextSize(1);
  display.setTextWrap(false);
  display.setTextColor(SSD1306_WHITE);

  // Left: title (9 chars = 54px)
  display.setCursor(0, 1);
  display.print("RGBW CTRL");

  // Middle: link status to the LED unit (confirmed by its replies)
  display.setCursor(56, 1);
  display.print(linkOk ? "L:OK" : "L:--");

  // Right: edit tag, inverted and right-aligned (never overlaps the title)
  const char* editModeLabels[] = {"NEUTRAL", "EDIT R", "EDIT G", "EDIT B", "EDIT W"};
  const char* label = editModeLabels[editMode];
  int w = strlen(label) * 6 + 4;
  int x = SCREEN_WIDTH - w;
  display.fillRect(x, 0, w, 9, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  display.setCursor(x + 2, 1);
  display.print(label);
  display.setTextColor(SSD1306_WHITE);

  display.drawFastHLine(0, 10, SCREEN_WIDTH, SSD1306_WHITE);
}

void drawChannelRow(int y, char name, uint8_t value, bool active) {
  const int BAR_X = 50;
  const int BAR_W = SCREEN_WIDTH - BAR_X;  // 78px

  // Active-channel marker
  display.setCursor(0, y);
  display.print(active ? ">" : " ");
  display.print(name);
  display.print(":");

  // Value, right-aligned in a fixed 3-char column; blinks while editing
  if(!(active && !blinkState)) {
    display.setCursor(24 + (value < 10 ? 12 : (value < 100 ? 6 : 0)), y);
    display.print(value);
  }

  // Level bar
  display.drawRect(BAR_X, y, BAR_W, 8, SSD1306_WHITE);
  int fill = ((BAR_W - 4) * value) / 255;
  if(fill > 0) display.fillRect(BAR_X + 2, y + 2, fill, 4, SSD1306_WHITE);
}

void updateDisplay() {
  display.clearDisplay();
  drawHeader();

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  if(selectedPreset >= 0) {
    if(statusMsg && (long)(statusUntil - millis()) > 0) {
      // Status banner replaces the preset name line
      display.fillRect(0, 12, SCREEN_WIDTH, 10, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
      display.setCursor((SCREEN_WIDTH - strlen(statusMsg) * 6) / 2, 13);
      display.print(statusMsg);
      display.setTextColor(SSD1306_WHITE);
    } else {
      display.setCursor(0, 13);
      display.print(animationMode ? "Animation Preset " : "Preset ");
      display.print(selectedPreset + 1);
    }

    drawChannelRow(24, 'R', currentColor.r, editMode == 1);
    drawChannelRow(34, 'G', currentColor.g, editMode == 2);
    drawChannelRow(44, 'B', currentColor.b, editMode == 3);
    drawChannelRow(54, 'W', currentColor.w, editMode == 4);
  } else {
    display.setCursor(0, 14);
    display.print("Select Preset 1-4");
    display.setCursor(0, 26);
    display.print("S5:EDIT  S6:WRITE");
    display.setCursor(0, 36);
    display.print("S7:EXPORT S8:ANIM");
    if(animationMode) {
      display.setCursor(0, 52);
      display.print("[ANIMATION MODE]");
    }
  }

  display.display();
}

void readEncoder() {
  int encoderA = digitalRead(ENCODER_A);
  int encoderB = digitalRead(ENCODER_B);
  
  if (encoderA != lastEncoderA) {
    if (encoderA == LOW) {
      int direction = (encoderB == HIGH) ? 1 : -1;
      int stepSize = 5;  // Adjust values by ±5 instead of ±1 for faster changes
      
      // Update current color channel based on edit mode
      switch(editMode) {
        case 1:  // Edit Red
          currentColor.r = constrain(currentColor.r + (direction * stepSize), 0, 255);
          sendRGBWToLED(currentColor);
          updateDisplay();
          break;
        case 2:  // Edit Green
          currentColor.g = constrain(currentColor.g + (direction * stepSize), 0, 255);
          sendRGBWToLED(currentColor);
          updateDisplay();
          break;
        case 3:  // Edit Blue
          currentColor.b = constrain(currentColor.b + (direction * stepSize), 0, 255);
          sendRGBWToLED(currentColor);
          updateDisplay();
          break;
        case 4:  // Edit White
          currentColor.w = constrain(currentColor.w + (direction * stepSize), 0, 255);
          sendRGBWToLED(currentColor);
          updateDisplay();
          break;
      }
    }
  }
  
  lastEncoderA = encoderA;
  lastEncoderB = encoderB;
}

void checkButtons() {
  int buttonPins[] = {BUTTON_S1, BUTTON_S2, BUTTON_S3, BUTTON_S4, BUTTON_S5, BUTTON_S6, BUTTON_S7, BUTTON_S8};
  
  for(int i = 0; i < 8; i++) {
    if(digitalRead(buttonPins[i]) == LOW) {
      unsigned long currentTime = millis();
      if(currentTime - lastPressTime > DEBOUNCE_DELAY) {
        lastPressTime = currentTime;
        
        // Buttons S1-S4: Select preset from Teensy EEPROM
        if(i >= 0 && i <= 3) {
          selectedPreset = i;
          editMode = 0;
          
          currentColor = presetColors[selectedPreset];
          
          Serial.print("Selected ");
          if(animationMode) {
            Serial.print("Animation ");
          }
          Serial.print("Preset ");
          Serial.print(selectedPreset + 1);
          Serial.print(": R=");
          Serial.print(currentColor.r);
          Serial.print(" G=");
          Serial.print(currentColor.g);
          Serial.print(" B=");
          Serial.print(currentColor.b);
          Serial.print(" W=");
          Serial.println(currentColor.w);
          
          sendRGBWToLED(currentColor);
        }
        // Button S5 (EDIT): Cycle through edit modes
        else if(i == 4) {
          if(selectedPreset >= 0) {
            editMode = (editMode + 1) % 5;
            Serial.print("Edit mode: ");
            const char* modes[] = {"NEUTRAL", "R", "G", "B", "W"};
            Serial.println(modes[editMode]);
          }
        }
        // Button S6 (WRITE): Save to ItsyBitsy EEPROM
        else if(i == 5) {
          if(selectedPreset >= 0) {
            LinkResult res = saveRGBWToItsyBitsy(currentColor);
            showStatus(res == LINK_OK ? "SAVED & CONFIRMED" : linkResultText(res));
            editMode = 0;
          }
        }
        // Button S7 (EXPORT): Save to Teensy EEPROM preset slot
        else if(i == 6) {
          if(selectedPreset >= 0) {
            presetColors[selectedPreset] = currentColor;
            savePresetToEEPROM(selectedPreset);
            sendRGBWToLED(currentColor);
            editMode = 0;
            Serial.println("Saved preset to Teensy EEPROM");
            static char exportMsg[32];
            snprintf(exportMsg, sizeof(exportMsg), "EXPORTED TO P%d", selectedPreset + 1);
            showStatus(exportMsg);
          }
        }
        // Button S8 (ANIM): Toggle Animation Mode
        else if(i == 7) {
          animationMode = !animationMode;
          digitalWrite(LED_S8, animationMode ? HIGH : LOW);
          Serial.print("Animation Mode: ");
          Serial.println(animationMode ? "ON" : "OFF");
        }
        
        updateDisplay();
      }
      break;
    }
  }
}


void setup() {
  Serial.begin(9600);
  delay(100);
  Serial.println("=== RGBW LED Controller Starting ===");
  
  // Initialize rotary encoder pins
  pinMode(ENCODER_A, INPUT_PULLUP);
  pinMode(ENCODER_B, INPUT_PULLUP);
  lastEncoderA = digitalRead(ENCODER_A);
  lastEncoderB = digitalRead(ENCODER_B);
  
  // Initialize LED indicator pin
  pinMode(LED_S8, OUTPUT);
  digitalWrite(LED_S8, LOW);
  
  // Initialize button pins with internal pull-up resistors
  pinMode(BUTTON_S1, INPUT_PULLUP);
  pinMode(BUTTON_S2, INPUT_PULLUP);
  pinMode(BUTTON_S3, INPUT_PULLUP);
  pinMode(BUTTON_S4, INPUT_PULLUP);
  pinMode(BUTTON_S5, INPUT_PULLUP);
  pinMode(BUTTON_S6, INPUT_PULLUP);
  pinMode(BUTTON_S7, INPUT_PULLUP);
  pinMode(BUTTON_S8, INPUT_PULLUP);
  
  // Initialize I2C for OLED (Wire on pins 18/19)
  Wire.setSDA(18);
  Wire.setSCL(19);
  Wire.begin();
  
  // Initialize I2C for ItsyBitsy (Wire1 on pins 16/17)
  Wire1.begin();
  Wire1.setClock(100000);

  delay(100);

  // Initialize OLED display
  if(!display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
    Serial.println("✗ OLED display failed!");
    for(;;);  // Stop if display fails
  }

  // Show startup screen
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(10, 5);
  display.println("RGBW LED");
  display.setCursor(10, 17);
  display.println("Controller");
  display.display();

  // Initialize Teensy EEPROM (load or create RGB presets)
  initializeEEPROM();

  // Confirm the LED unit is alive (it needs a moment to boot after power-up)
  scanWire1();
  bool unitFound = false;
  for(int i = 0; i < 5 && !unitFound; i++) {
    unitFound = pingItsyBitsy();
    if(!unitFound) delay(300);
  }
  display.setCursor(10, 35);
  display.println(unitFound ? "LED unit: OK" : "LED unit: NOT FOUND");
  display.setCursor(20, 50);
  display.println("Ready!");
  display.display();
  Serial.println(unitFound ? "✓ LED unit responded to ping" : "✗ LED unit did not respond to ping");

  delay(2000);
  
  Serial.println("=== Teensy EEPROM RGBW Presets ===");
  for(int i = 0; i < 4; i++) {
    Serial.print("Preset ");
    Serial.print(i + 1);
    Serial.print(": R=");
    Serial.print(presetColors[i].r);
    Serial.print(" G=");
    Serial.print(presetColors[i].g);
    Serial.print(" B=");
    Serial.print(presetColors[i].b);
    Serial.print(" W=");
    Serial.println(presetColors[i].w);
  }
  Serial.println("==================================");
  
  // Show initial screen
  updateDisplay();
}

void loop() {
  // Read rotary encoder
  if(editMode > 0) {
    readEncoder();
  }
  
  // Handle blinking for active edit channel
  unsigned long currentTime = millis();
  if(currentTime - lastBlinkTime > BLINK_INTERVAL) {
    lastBlinkTime = currentTime;
    blinkState = !blinkState;
    if(editMode > 0) {
      updateDisplay();
    }
  }
  
  if(statusMsg && (long)(statusUntil - currentTime) <= 0) {
    statusMsg = nullptr;
    updateDisplay();
  }

  // Periodic heartbeat so a dropped link shows up without touching a control
  if(currentTime - lastLinkCheck > LINK_CHECK_INTERVAL_MS) {
    bool before = linkOk;
    pingItsyBitsy();
    if(linkOk != before) updateDisplay();
  }

  checkButtons();

  delay(10);
}



