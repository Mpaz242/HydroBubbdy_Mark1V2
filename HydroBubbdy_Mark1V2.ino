/*
 * HydroBuddy Mark 1 V2
 * Target: Arduino Nano ATmega328P
 */

#include <EEPROM.h>

// ── Easy-adjust parameters ────────────────────────────────────────────────────
const int           pumpMaxRunSamples = 4;          // Number of float-triggered runs to average
const float         lockoutMultiplier = 1.5;        // Threshold = average * this
const unsigned long lockoutDuration   = 86400000UL; // 24 hrs in milliseconds
const unsigned long blinkInterval     = 1000;       // LED blink period during lockout (ms)
// ─────────────────────────────────────────────────────────────────────────────

// Pin configuration
const int planterSensorPin   = 2;
const int reservoirSensorPin = 3;
const int pumpPin            = 4;
const int switchPin          = 5;
const int ledPin             = 7;

// Timing constants
const unsigned long debounceDelay   = 1000;
const unsigned long pumpToggleDelay = 2000;

// Timing variables
unsigned long lastPlanterCheckTime   = 0;
unsigned long lastReservoirCheckTime = 0;
unsigned long lastPumpToggleTime     = 0;

// State tracking
bool planterStateStable   = false;
bool reservoirStateStable = true;
bool pumpState            = false;
bool previousPumpState    = false;
bool overrideState        = false;

// ── Adaptive safety timer (float-valve triggered runs only) ──────────────────
// EEPROM layout:
//   Bytes 0..3   : magic marker (0xAB 0xCD 0xEF 0x01)
//   Bytes 4..5   : sampleCount (uint16_t)
//   Bytes 6..21  : runTimes[4] (4 x uint32_t, 4 bytes each)
//
const uint8_t  EEPROM_MAGIC[4]  = {0xAB, 0xCD, 0xEF, 0x01};
const int      EEPROM_ADDR_MAGIC = 0;
const int      EEPROM_ADDR_COUNT = 4;
const int      EEPROM_ADDR_TIMES = 6;

unsigned long  floatRunTimes[4]  = {0, 0, 0, 0};
int            floatSampleCount  = 0;
bool           adaptiveReady     = false;
unsigned long  adaptiveThreshold = 0;

bool           inLockout         = false;
unsigned long  lockoutStartTime  = 0;

bool           floatPumpRunning  = false;
unsigned long  floatPumpStartTime = 0;

unsigned long  lastBlinkTime     = 0;
bool           blinkState        = false;
// ─────────────────────────────────────────────────────────────────────────────

// ── EEPROM helpers ────────────────────────────────────────────────────────────
bool eepromMagicValid() {
  for (int i = 0; i < 4; i++) {
    if (EEPROM.read(EEPROM_ADDR_MAGIC + i) != EEPROM_MAGIC[i]) return false;
  }
  return true;
}

void eepromWriteMagic() {
  for (int i = 0; i < 4; i++) EEPROM.write(EEPROM_ADDR_MAGIC + i, EEPROM_MAGIC[i]);
}

void eepromWriteUint16(int addr, uint16_t val) {
  EEPROM.write(addr,      (val >> 8) & 0xFF);
  EEPROM.write(addr + 1,   val       & 0xFF);
}

uint16_t eepromReadUint16(int addr) {
  return ((uint16_t)EEPROM.read(addr) << 8) | EEPROM.read(addr + 1);
}

void eepromWriteUint32(int addr, uint32_t val) {
  EEPROM.write(addr,      (val >> 24) & 0xFF);
  EEPROM.write(addr + 1,  (val >> 16) & 0xFF);
  EEPROM.write(addr + 2,  (val >>  8) & 0xFF);
  EEPROM.write(addr + 3,   val        & 0xFF);
}

uint32_t eepromReadUint32(int addr) {
  return ((uint32_t)EEPROM.read(addr)     << 24)
       | ((uint32_t)EEPROM.read(addr + 1) << 16)
       | ((uint32_t)EEPROM.read(addr + 2) <<  8)
       |  (uint32_t)EEPROM.read(addr + 3);
}

void loadFromEEPROM() {
  if (!eepromMagicValid()) {
    floatSampleCount  = 0;
    adaptiveReady     = false;
    adaptiveThreshold = 0;
    Serial.println(F("EEPROM: no valid data, starting learning phase."));
    return;
  }
  floatSampleCount = (int)eepromReadUint16(EEPROM_ADDR_COUNT);
  if (floatSampleCount > pumpMaxRunSamples) floatSampleCount = pumpMaxRunSamples;
  for (int i = 0; i < pumpMaxRunSamples; i++) {
    floatRunTimes[i] = eepromReadUint32(EEPROM_ADDR_TIMES + i * 4);
  }
  if (floatSampleCount >= pumpMaxRunSamples) {
    unsigned long sum = 0;
    for (int i = 0; i < pumpMaxRunSamples; i++) sum += floatRunTimes[i];
    adaptiveThreshold = (unsigned long)((sum / pumpMaxRunSamples) * lockoutMultiplier);
    adaptiveReady     = true;
    Serial.print(F("EEPROM: loaded "));
    Serial.print(floatSampleCount);
    Serial.print(F(" samples. Threshold="));
    Serial.print(adaptiveThreshold);
    Serial.println(F("ms"));
  } else {
    Serial.print(F("EEPROM: loaded "));
    Serial.print(floatSampleCount);
    Serial.println(F(" samples. Still in learning phase."));
  }
}

void saveToEEPROM() {
  eepromWriteMagic();
  eepromWriteUint16(EEPROM_ADDR_COUNT, (uint16_t)floatSampleCount);
  for (int i = 0; i < pumpMaxRunSamples; i++) {
    eepromWriteUint32(EEPROM_ADDR_TIMES + i * 4, (uint32_t)floatRunTimes[i]);
  }
}
// ─────────────────────────────────────────────────────────────────────────────

// ── Record a completed float-triggered run ────────────────────────────────────
void recordFloatRunTime(unsigned long duration) {
  int idx = floatSampleCount % pumpMaxRunSamples;
  floatRunTimes[idx] = duration;
  floatSampleCount++;
  if (floatSampleCount > pumpMaxRunSamples) floatSampleCount = pumpMaxRunSamples;

  if (floatSampleCount >= pumpMaxRunSamples) {
    unsigned long sum = 0;
    for (int i = 0; i < pumpMaxRunSamples; i++) sum += floatRunTimes[i];
    adaptiveThreshold = (unsigned long)((sum / pumpMaxRunSamples) * lockoutMultiplier);
    adaptiveReady     = true;
    Serial.print(F("Adaptive threshold updated: "));
    Serial.print(adaptiveThreshold);
    Serial.println(F("ms"));
  }
  saveToEEPROM();
}
// ─────────────────────────────────────────────────────────────────────────────

void setup() {
  pinMode(planterSensorPin,   INPUT_PULLUP);
  pinMode(reservoirSensorPin, INPUT_PULLUP);
  pinMode(switchPin,          INPUT_PULLUP);
  pinMode(pumpPin,  OUTPUT);
  pinMode(ledPin,   OUTPUT);
  digitalWrite(pumpPin, LOW);
  digitalWrite(ledPin,  LOW);

  Serial.begin(9600);
  loadFromEEPROM();
}

void loop() {
  unsigned long currentTime  = millis();
  int planterState           = digitalRead(planterSensorPin);
  int reservoirState         = digitalRead(reservoirSensorPin);
  int switchState            = digitalRead(switchPin);

  overrideState = (switchState == LOW);

  // ── Debounce planter sensor ───────────────────────────────────────────────
  if (planterState == LOW && (currentTime - lastPlanterCheckTime > debounceDelay)) {
    planterStateStable   = true;
    lastPlanterCheckTime = currentTime;
  } else if (planterState == HIGH && (currentTime - lastPlanterCheckTime > debounceDelay)) {
    planterStateStable   = false;
    lastPlanterCheckTime = currentTime;
  }

  // ── Debounce reservoir sensor ─────────────────────────────────────────────
  if (reservoirState == LOW && (currentTime - lastReservoirCheckTime > debounceDelay)) {
    reservoirStateStable   = true;
    lastReservoirCheckTime = currentTime;
  } else if (reservoirState == HIGH && (currentTime - lastReservoirCheckTime > debounceDelay)) {
    reservoirStateStable   = false;
    lastReservoirCheckTime = currentTime;
  }

  // ── 24-hr soft lockout expiry check ──────────────────────────────────────
  if (inLockout && (currentTime - lockoutStartTime >= lockoutDuration)) {
    inLockout         = false;
    adaptiveReady     = false;
    floatSampleCount  = 0;
    adaptiveThreshold = 0;
    for (int i = 0; i < pumpMaxRunSamples; i++) floatRunTimes[i] = 0;
    saveToEEPROM();
    digitalWrite(ledPin, LOW);
    Serial.println(F("Lockout expired. Resuming normal operation. Learning phase restarted."));
  }

  // ── Adaptive threshold check during a float-triggered run ────────────────
  if (floatPumpRunning && adaptiveReady && !overrideState) {
    unsigned long elapsed = currentTime - floatPumpStartTime;
    if (elapsed >= adaptiveThreshold) {
      pumpState        = false;
      floatPumpRunning = false;
      digitalWrite(pumpPin, LOW);
      inLockout        = true;
      lockoutStartTime = currentTime;
      Serial.print(F("Adaptive safety triggered after "));
      Serial.print(elapsed);
      Serial.println(F("ms. Pump OFF. 24hr lockout started."));
    }
  }

  // ── Pump control logic ────────────────────────────────────────────────────
  if (overrideState) {
    if (floatPumpRunning) {
      recordFloatRunTime(currentTime - floatPumpStartTime);
      floatPumpRunning = false;
    }
    if (!pumpState) {
      pumpState = true;
      digitalWrite(pumpPin, HIGH);
      digitalWrite(ledPin,  HIGH);
      Serial.println(F("Pump ON. Manual Override."));
    }
  } else if (inLockout) {
    if (pumpState) {
      pumpState        = false;
      floatPumpRunning = false;
      digitalWrite(pumpPin, LOW);
      Serial.println(F("Pump OFF. Lockout active."));
    }
    if (currentTime - lastBlinkTime >= blinkInterval) {
      blinkState    = !blinkState;
      lastBlinkTime = currentTime;
      digitalWrite(ledPin, blinkState ? HIGH : LOW);
    }
  } else if (planterStateStable && reservoirStateStable) {
    if (!pumpState) {
      pumpState          = true;
      floatPumpRunning   = true;
      floatPumpStartTime = currentTime;
      digitalWrite(pumpPin, HIGH);
      digitalWrite(ledPin,  HIGH);
      lastPumpToggleTime = currentTime;
      Serial.println(F("Pump ON. Planter needs water and reservoir has water."));
    }
  } else {
    if (pumpState) {
      if (floatPumpRunning) {
        recordFloatRunTime(currentTime - floatPumpStartTime);
        floatPumpRunning = false;
      }
      pumpState = false;
      digitalWrite(pumpPin, LOW);
      digitalWrite(ledPin,  LOW);
      lastPumpToggleTime = currentTime;
      if (!reservoirStateStable) {
        Serial.println(F("Pump OFF. Reservoir is empty."));
      } else {
        Serial.println(F("Pump OFF. Planter has sufficient water."));
      }
    }
  }

  if (pumpState != previousPumpState) {
    previousPumpState = pumpState;
    Serial.println(pumpState ? F("Pump ON.") : F("Pump OFF."));
  }

  delay(100);
}
