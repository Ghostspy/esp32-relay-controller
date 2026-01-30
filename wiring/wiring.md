#define RELAY_ON HIGH
#define RELAY_OFF LOW
```

### 2. **No PWM Control**
Relays are ON/OFF only, so I added two control modes:

**Bang-Bang Control (Simple):**
- Heater turns ON when temp < target - 2°C
- Heater turns OFF when temp > target + 2°C
- Simple but causes temperature oscillation

**Time-Proportional Control (Advanced):**
- Uses PID to calculate power needed (0-100%)
- Cycles relay ON/OFF over 10-second periods
- 50% power = 5 seconds ON, 5 seconds OFF
- Smoother temperature control

### 3. **Wiring Requirements**

Since you're controlling 24V devices with AC relays:
```
Option 1: Use relays to switch 24V DC directly
┌──────────────┐
│ 24V Power    │
│ Supply       │
└──────┬───────┘
       │
       ├─→ Relay 1 COM → Heater+ → Heater- → GND
       ├─→ Relay 2 COM → Fan+ → Fan- → GND
       └─→ Relay 3 COM → LED+ → LED- → GND
```
```
Option 2: Use relays to switch AC power to 24V power supplies
┌──────────────┐
│ AC Outlet    │
└──────┬───────┘
       │
       ├─→ Relay 1 → 24V PSU 1 → Heater
       ├─→ Relay 2 → 24V PSU 2 → Fan
       └─→ Relay 3 → 24V PSU 3 → LEDs
```

## DS18B20 Wiring (Same as before)
```
DS18B20 → ESP32
Red    → 3.3V
Black  → GND
Yellow → GPIO 4 (with 4.7kΩ pullup to 3.3V)