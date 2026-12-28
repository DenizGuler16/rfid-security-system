# Smart RFID Security System

**Arduino-based access-control and door-monitoring prototype**

**Academic team project** · EEE305 Microcontrollers · Kadir Has University · December 2026

## Project overview

A desktop mechatronics prototype that combines RFID card recognition and keypad PIN verification with a servo-operated latch and physical door monitoring. The system provides local visual and audible feedback, records user information locally and reports events to a PC over serial communication.

| Configured feature | Value |
| --- | --- |
| User database capacity | 10 users in EEPROM |
| Failed PIN threshold | 3 attempts |
| Temporary lockout | 30 seconds |
| Minimum unlock interval | 15 seconds |
| Continuous door-closure confirmation | 2 seconds |

These are firmware configuration values, not independent timing measurements.

## Final hardware prototype

![Original RFID hardware prototype](rfid-final-prototype.jpg)

*Photograph of the team-built final prototype, showing the enclosure, security door, LCD, keypad, status LEDs and RFID reader.*

## System architecture

```mermaid
flowchart LR
    RFID[MFRC522 RFID reader] -->|SPI| MCU[Arduino UNO]
    Keypad[4x3 keypad] -->|GPIO| MCU
    Reed[Reed switch] -->|GPIO| MCU
    MCU <-->|Local records| EEPROM[(EEPROM)]
    MCU -->|I2C| LCD[16x2 LCD]
    MCU --> Servo[Servo latch]
    MCU --> Feedback[LEDs and buzzer]
    MCU -->|USB serial| PC[PC event monitoring]
```

### Hardware and communication

| Component | Function |
| --- | --- |
| Arduino UNO / ATmega328P | Reads inputs and executes the control logic |
| MFRC522 RFID reader | Card identification via SPI; 3.3 V interface with logic-level conversion |
| Matrix keypad | PIN input and local user-management navigation |
| 16 x 2 I2C LCD | Prompts and system feedback |
| Servo actuator | Commands the locking mechanism |
| Reed switch | Detects door closure independently of the servo command |
| LEDs and buzzer | Status and alarm feedback |
| Separate actuator supply | Reduces power disturbances; shares a common ground reference |

## Firmware design

The C/C++ firmware uses two finite-state machines: a five-state main controller and a separate eight-state administration controller. Non-blocking timing with `millis()` allows the system to continue checking inputs while managing delays.

- **LOCKED:** Wait for a recognized card.
- **PASSWORD:** Validate the user's entered PIN.
- **OPEN:** Control the latch and monitor the door.
- **ALARM:** Provide feedback when an unauthorized opening is detected.
- **LOCKOUT:** Temporarily block authentication after repeated failed PIN submissions.

The normal access path requires both an authorized card and a valid PIN. Relocking is conditional on the elapsed open interval and continuous confirmation of door closure. EEPROM supports local user records; the admin menu allows record management through the keypad.

## Development challenges

| Challenge | Approach |
| --- | --- |
| Unreliable RFID connections | Checked connections and soldered the relevant wiring. |
| Incorrect keypad mapping | Tested individual keys and corrected the mapping. |
| Actuator power disturbances | Used a separate regulated actuator supply with a common ground. |
| Unreliable serial admin input | Moved user management to the keypad and retained serial monitoring. |
| Door closing versus lock position | Added independent reed-switch closure detection. |

## Functional validation

The following outcomes are documented in the team's final technical report.

| Test | Reported outcome |
| --- | --- |
| Registered card and correct PIN | Passed; serial output documented |
| Invalid card or incorrect PIN | Passed, team-reported |
| Repeated failed PIN attempts and lockout | Passed, team-reported |
| Door sensing and automatic relock | Passed; serial output documented |
| Admin user management | Passed, team-reported |
| PC event monitoring | Passed |
| Unauthorized-opening alarm | Passed before final mechanical assembly |
| Power-cycle persistence | Not separately documented |

## My contribution

I participated in planning, hardware connections, firmware revisions, enclosure integration, troubleshooting, functional testing and technical documentation. The prototype and results are the work of a three-person academic team; no individual percentage allocation was recorded.

## Limitations and future improvements

This is an educational prototype, not a commercial or certified security system. The project did not independently measure actual current consumption, precise timing error, mechanical strength or long-term reliability. The servo position is commanded rather than independently sensed. Stronger authentication, secure credential storage, more robust locking hardware, persistent event logs and a custom PCB are potential improvements.

## Repository scope

This public case study is based on the EEE305 final technical report, the December 2026 prototype and the team's V5 firmware documentation. Raw academic submission files, original card UIDs, user PINs, the administrator password and personal identifiers are intentionally excluded. With publication permission, the repository includes a sanitized copy of the team-developed V5 firmware.

### Firmware source

- [SmartRFIDSecurityV5.ino](SmartRFIDSecurityV5.ino) — Arduino Uno firmware, with the original default user records, card UIDs, PINs and administrator password replaced by fictitious demo values.
- Required libraries: MFRC522, Keypad, LiquidCrystal_I2C, Servo; SPI, Wire and EEPROM are supplied by the Arduino environment.
- Open the sketch in Arduino IDE, install the required libraries, select the Arduino Uno and configure your own bench-test credentials. The included demo values are public placeholders, not security credentials.

The public copy has been reviewed for personal identifiers and hard-coded credentials. It was not recompiled or retested in the publication environment. It is an educational prototype, not production access-control software.

## Technical references

- [Arduino UNO Rev3 documentation](https://docs.arduino.cc/hardware/uno-rev3/)
- [MFRC522 data sheet](https://www.nxp.com/docs/en/data-sheet/MFRC522.pdf)
- [Arduino EEPROM guide](https://docs.arduino.cc/learn/programming/eeprom-guide/)

[Back to my engineering portfolio](https://github.com/DenizGuler16)
