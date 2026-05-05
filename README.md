# HydroBuddy Mark 1 V2

An automated hydroponics watering controller built on an Arduino Nano ATmega328P. HydroBuddy monitors float sensors in both the planter and reservoir, runs a water pump only when needed, and learns normal pump run durations over time to protect against stuck floats and pump failures.

---

## Hardware

| Component | Details |
|-----------|---------|
| Microcontroller | Arduino Nano ATmega328P (CH340 USB) |
| Planter sensor | Float switch (normally open) |
| Reservoir sensor | Float switch (normally open) |
| Pump | 12V submersible pump via relay module |
| Override switch | Momentary or latching switch |
| Status LED | Standard 5mm LED + resistor |
| Power | 5V USB (Nano) + 12V supply (pump) |

---

## Pin Layout

| Pin | Function |
|-----|----------|
| D2 | Planter float sensor (INPUT_PULLUP) |
| D3 | Reservoir float sensor (INPUT_PULLUP) |
| D4 | Pump relay |
| D5 | Manual override switch (INPUT_PULLUP) |
| D7 | Status LED |

---

## Features

### Automatic watering
The pump runs when the planter float sensor signals low water **and** the reservoir has water available. Both sensors are debounced with a 1-second window to prevent false triggers from wave action or vibration.

### Reservoir protection
If the reservoir runs dry mid-cycle, the pump shuts off immediately regardless of the planter's state.

### Manual override
Holding the override switch forces the pump on, bypassing all sensor logic and safety timers. Useful for priming, flushing, or manual top-offs. Any in-progress learning run is recorded when override is engaged.

### Adaptive safety timer
HydroBuddy learns how long normal float-triggered pump runs take:

1. **Learning phase** — the first 4 float-triggered pump cycles are recorded and averaged.
2. **Active phase** — once 4 samples exist, a threshold is calculated: `average run time × 1.5`. If any subsequent pump run exceeds this threshold, the pump is cut and a **24-hour lockout** begins. This protects against a stuck float valve leaving the pump running indefinitely.
3. **Lockout** — the status LED blinks at 1-second intervals during lockout. The override switch still works during lockout for manual intervention.
4. **Recovery** — after 24 hours the lockout clears, the learned data resets, and the learning phase restarts from scratch.

All learned run times and sample counts are persisted to EEPROM so the adaptive timer survives power cycles.

### EEPROM persistence
Run time data is stored in the first 22 bytes of EEPROM with a 4-byte magic marker to detect uninitialized or corrupt data. Layout:

```
Bytes 0–3   Magic marker (0xAB 0xCD 0xEF 0x01)
Bytes 4–5   Sample count (uint16_t)
Bytes 6–21  Run times ring buffer (4 × uint32_t)
```

---

## Serial Output

Connect at **9600 baud** to monitor system state. Messages are printed only on state changes to keep output clean:

```
EEPROM: no valid data, starting learning phase.
Pump ON. Planter needs water and reservoir has water.
Pump OFF. Planter has sufficient water.
Pump OFF. Reservoir is empty.
Pump ON. Manual Override.
Adaptive threshold updated: 14200ms
Adaptive safety triggered after 21400ms. Pump OFF. 24hr lockout started.
Lockout expired. Resuming normal operation. Learning phase restarted.
```

---

## Roadmap

### Mark 2 — Smarter monitoring
- OLED display showing pump state, sample count, threshold, and lockout countdown
- Audible buzzer alert on lockout trigger
- Configurable parameters (multiplier, sample count) via serial command instead of recompiling
- Individual per-run logging with timestamps using a DS3231 RTC module

### Mark 3 — Connected
- ESP32 target with Wi-Fi
- Web dashboard for live status, run history, and threshold tuning
- Push notifications (email or Telegram) on lockout events or reservoir empty
- OTA firmware updates
- Home Assistant / MQTT integration
