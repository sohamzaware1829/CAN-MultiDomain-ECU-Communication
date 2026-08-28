# CAN Multi-Node ECU Communication System

A three-node Controller Area Network (CAN) bus system simulating a distributed automotive ECU network — built across **two silicon vendors, three microcontroller families, and three separate toolchains**, communicating over a single shared CAN bus in real time.

---

## Overview

Modern vehicles run dozens of ECUs (Engine Control Units) that talk to each other over CAN — a steering ECU, a body-control module, a sensor hub, all sharing one bus. This project recreates that pattern at small scale: one node senses the environment, one node acts on it, and one node monitors the whole bus independently — with **zero shared code** between the three platforms, forcing every interface to be built from the protocol spec up.

![System Architecture](docs/images/system-architecture.jpeg)

```text
 ┌────────────────────┐        CAN Bus (Classic CAN, 500 kbps)
 │   MSPM0G3507        │◄──────────────────────────────────────┐
 │   (TI LaunchPad)    │                                        │
 │                     │        ┌───────────────────┐          │
 │  ADXL345 (I2C) ─────┼───────►│   TM4C123GXL       │◄─────────┤
 │  Potentiometer(ADC) │  TX    │   (TI LaunchPad)   │  RX      │
 │                     │        │                     │          │
 │  → CAN ID 1: Accel  │        │  → Servo (steering) │          │
 │  → CAN ID 2: Pot    │        │  → Buzzer (bumps)   │          │
 └─────────────────────┘        └─────────────────────┘          │
                                                                   │
                                ┌─────────────────────┐          │
                                │  STM32H7A3ZI-Q       │◄─────────┘
                                │  (ST Nucleo)         │   RX
                                │                      │
                                │  → UART/PuTTY output │
                                │    (steering angle,  │
                                │     bump alerts)     │
                                └──────────────────────┘
```

---

## Hardware Prototype

The physical prototype consists of the TI MSPM0G3507 transmitter node, TM4C123GXL receiver/actuator node, MCP2551 CAN transceiver, servo motor, buzzer, and steering-control input.

![Hardware Prototype](docs/images/hardware-prototype.jpeg)

---

---

## Working Demonstration

### Video 1 — MSPM0G3507 Sensor Acquisition & CAN Transmission
[▶️ Watch Demo](https://youtu.be/-bRpi0EqIXU)

### Video 2 — TM4C123GXL CAN Reception & Actuator Control
[▶️ Watch Demo](https://youtu.be/HbWKUPlR3VI)

### Video 3 — STM32H7A3ZI-Q FDCAN Reception & UART Telemetry
[▶️ Watch Demo](https://youtu.be/XLwTDrN9wk4)

---

## What each node does

| Node | Role | Vendor / Board | Toolchain |
|---|---|---|---|
| **MSPM0G3507** | Sensor + Transmitter | TI LaunchPad | Code Composer Studio |
| **TM4C123GXL** | Receiver + Actuator | TI LaunchPad | Code Composer Studio |
| **STM32H7A3ZI-Q** | Receiver + Telemetry | ST Nucleo | STM32CubeIDE |

### MSPM0G3507 — Sensor + Transmitter

- Reads an **ADXL345 accelerometer** over I2C.
- Reads a **potentiometer** over ADC.
- Transmits both sensor values over CAN at **500 kbps**.
- Sends two Classic CAN frames:
  - **ID = 1:** 6-byte accelerometer X/Y/Z data.
  - **ID = 2:** 2-byte potentiometer value.
- The potentiometer models a **steering input** — its value is mapped downstream to a steering angle.
- The accelerometer models **road-bump / pothole detection** — sudden deltas in X/Y/Z beyond a threshold flag a bump event.

### TM4C123GXL — Receiver + Actuator

- Receives CAN frames from the MSPM0G3507.
- Decodes the steering-input potentiometer value.
- Drives a **servo** to simulate steering.
- Decodes accelerometer data.
- Sounds a **buzzer** when accelerometer deltas cross the bump threshold.

### STM32H7A3ZI-Q — Receiver + Telemetry

- Independently receives the same CAN frames via **FDCAN**.
- Computes the steering angle.
- Flags bump events.
- Streams live decoded readings over UART.
- UART output is monitored on a PC terminal through the **ST-LINK virtual COM port**.

---

## Bus Configuration

- Classic CAN, **500 kbps**, standard 11-bit IDs.
- Transceivers:
  - **VP1050** on the MSPM0 side.
  - **MCP2551** on the TM4C side.
- A voltage divider is used on the MCP2551 RXD path for **5V/3.3V level compatibility**.
- **120Ω termination** is used at the two physical bus ends only.
- STM32 is connected as an **unterminated stub node**.
- Independent USB power is used for each board.
- Single shared ground plane.

---

## CAN Message Definition

The three nodes use a simple application-level CAN protocol with standard 11-bit identifiers.

| CAN ID | Direction | Payload | Length | Purpose |
|---:|---|---|---:|---|
| `0x001` | MSPM0 → TM4C / STM32 | Accel X, Y, Z | 6 bytes | Motion / bump detection |
| `0x002` | MSPM0 → TM4C / STM32 | ADC potentiometer value | 2 bytes | Steering input |

### Payload Format

#### CAN ID `0x001` — Accelerometer

```text
Byte 0-1 → X-axis acceleration
Byte 2-3 → Y-axis acceleration
Byte 4-5 → Z-axis acceleration
```

#### CAN ID `0x002` — Potentiometer

```text
Byte 0-1 → ADC potentiometer value
```

---

## Data Flow

```text
ADXL345 ──I2C──► MSPM0G3507
                    │
                    │ CAN ID 0x001
                    │ Accelerometer X/Y/Z
                    │
                    ├──────────────────► TM4C123GXL
                    │                       │
                    │                       ├──► Buzzer
                    │                       │    (Bump detection)
                    │                       │
                    │                       └──► Servo
                    │                            (Steering)
                    │
                    │
Potentiometer ─ADC─► MSPM0G3507
                    │
                    │ CAN ID 0x002
                    │ ADC value
                    │
                    ├──────────────────► TM4C123GXL
                    │
                    └──────────────────► STM32H7A3ZI-Q
                                              │
                                              └──► UART / PuTTY
                                                   Steering angle
                                                   Bump alerts
                                                   Sensor data
```

---

## Key Engineering Challenges Solved

This project involved real hardware/firmware debugging across three independent toolchains — not just wiring pre-built examples together:

- **Cross-vendor CAN interoperability** — bridging TI's DriverLib CAN API (TM4C), TI's MCAN driver (MSPM0), and ST's HAL FDCAN driver (STM32) so all three agree on frame IDs, byte order, and bit timing.

- **I2C bus recovery** — implemented a manual SCL clock-out recovery routine to unstick a hung ADXL345 bus before peripheral init, and resolved a repeated-start race condition causing intermittent read failures.

- **STM32 clock tree debugging** — diagnosed a PLL configuration producing an out-of-range VCO frequency that silently hung the MCU before any output was possible; rebuilt the clock tree to hit both a valid SYSCLK and the exact FDCAN kernel clock needed for 500 kbps.

- **Interrupt chain debugging** — traced CAN reception failing all the way from GPIO alternate-function pin config → NVIC interrupt enable → missing ISR handler, fixing each layer in turn.

- **ADC signal integrity** — resolved an all-zero ADC reading traced to a problematic pin, fixed by remapping to a known-good channel and switching to an interrupt-driven sampling pattern.

---

## Problems I Faced (In Simple Words)

Building this wasn't just wiring three boards together — a lot went wrong along the way, and here's what happened in plain language:

### 1. The accelerometer sensor stopped responding (I2C bus stuck)

Sometimes the I2C bus would get "stuck" and the accelerometer would never reply, especially after a reset. This happens when a sensor gets confused mid-conversation and just stops talking.

**Fix:** I wrote a small routine that manually toggles the clock line a few times before starting anything else, which forces the sensor to "let go" of the bus and reset itself cleanly.

### 2. Accelerometer readings failed randomly

Even after the bus was working, reads would sometimes fail for no clear reason.

**Fix:** It turned out I was starting a new read too quickly after the previous one — like talking over someone before they finished. Adding a small pause and reworking the read sequence fixed it.

### 3. Potentiometer always read zero

The steering-input sensor kept reading 0 no matter how I turned it.

**Fix:** I was using the wrong physical pin, and I was also not "re-arming" the sensor to prepare it for the next reading. Switching to a working pin and adding that reset step fixed it.

### 4. STM32 board showed nothing on the screen — not even at startup

This was the toughest one. The STM32 board would power on but print absolutely nothing, not even a simple "Starting..." message that runs almost immediately.

**Fix:** After a lot of digging, I found the chip's internal clock settings were invalid — I had asked it to run at a speed it physically couldn't produce, so the chip got stuck trying to start its clock and never even reached the first line of code. Recalculating the clock settings to a valid speed fixed it.

### 5. STM32 started up fine, but never received any CAN messages

Once the clock was fixed, the board printed its startup messages — but never showed any incoming sensor data.

**Fix:** This turned out to be three small missing pieces stacked on top of each other:

- The physical pins for CAN communication were never actually turned on for CAN mode (they were just sitting idle).
- The chip was never told to "listen" for the CAN interrupt signal.
- Even after telling it to listen, there was no actual code written to respond when that signal arrived.

Fixing all three, one at a time, finally got live sensor data showing up on the screen.

### 6. One board would only work right after flashing/debugging it, but went silent every time I just unplugged and replugged it

This looked like a software bug at first, but turned out to be something simpler: the board needed the debugger to actively reset it to start running properly — a plain power plug-in wasn't giving it a clean restart the same way.

**Fix:** Doing a full clean flash (erasing and reprogramming the chip from scratch, instead of just re-flashing on top of old code) resolved the inconsistent behavior.

Every one of these was a case of "it looks broken everywhere, but it's actually one small missing setting" — which is honestly most of embedded systems debugging.

---

## Project Structure

```text
CAN-MultiDomain-ECU-Communication/
│
├── STM32 H7A3ZI-Q CAN_RX Project/
│   ├── Core/
│   ├── Drivers/
│   ├── .settings/
│   ├── .cproject
│   ├── .mxproject
│   ├── .project
│   ├── H7A3ZI-Q CAN_RX Project.ioc
│   ├── H7A3ZI-Q CAN_RX Project.launch
│   ├── STM32H7A3ZITXQ_FLASH.ld
│   └── STM32H7A3ZITXQ_RAM.ld
│
├── TI MSPM0G3507 CAN_TX Project/
│   └── Transmitter: I2C + ADC + CAN TX
│
├── TI TM4C123 CAN_RX Project/
│   └── Receiver: CAN RX + PWM + GPIO
│
├── docs/
│   └── images/
│       ├── hardware-prototype.jpeg
│       └── system-architecture.jpeg
│
└── README.md
```

Each folder contains its own toolchain-specific build instructions.

---

## Development Environment

| Platform | IDE / Toolchain | Main Peripherals |
|---|---|---|
| TI MSPM0G3507 | Code Composer Studio | I2C, ADC, CAN |
| TI TM4C123GXL | Code Composer Studio | CAN, PWM, GPIO |
| STM32H7A3ZI-Q | STM32CubeIDE / CubeMX | FDCAN, UART, GPIO |

---

## Hardware Components

### Microcontrollers / Development Boards

- TI MSPM0G3507 LaunchPad
- TI TM4C123GXL LaunchPad
- STM32H7A3ZI-Q Nucleo board

### Sensors and Actuators

- ADXL345 accelerometer
- Potentiometer
- Servo motor
- Buzzer

### CAN Hardware

- VP1050 CAN transceiver
- MCP2551 CAN transceiver
- 120Ω termination resistors
- Voltage divider for 5V/3.3V compatibility

---

## Debugging and Validation

The system was validated across the complete communication path:

```text
Sensor
  ↓
MSPM0G3507
  ↓
CAN Transmission
  ↓
Shared CAN Bus @ 500 kbps
  ↓
 ┌───────────────────────┐
 ↓                       ↓
TM4C123GXL          STM32H7A3ZI-Q
 ↓                       ↓
Servo / Buzzer       FDCAN + UART
                         ↓
                       PuTTY
```

The validation involved checking:

- Sensor acquisition.
- ADC readings.
- CAN frame transmission.
- CAN frame reception.
- CAN ID matching.
- Payload decoding.
- Interrupt operation.
- Servo response.
- Buzzer activation.
- STM32 FDCAN reception.
- UART telemetry output.
- Power-cycle behavior.

---

## Status

✅ All three nodes confirmed working end-to-end — MSPM0 transmits live sensor data, TM4C and STM32 both receive, decode, and act on it in real time.

---

## Skills Demonstrated

**Embedded C** · **I2C** · **ADC** · **CAN/FDCAN protocol** · **GPIO/AF configuration** · **PWM** · **UART** · **interrupt-driven design** · **clock tree configuration** · **cross-platform firmware debugging** · **TI Code Composer Studio** · **STM32CubeIDE/CubeMX** · **low-level register-and-datasheet debugging**

---

## Engineering Takeaways

This project provided hands-on experience with the type of problems that occur when multiple embedded platforms need to communicate reliably:

- Designing a common communication protocol across different MCU vendors.
- Debugging CAN communication from the physical layer through firmware.
- Working with multiple CAN driver implementations.
- Handling sensor communication failures and bus recovery.
- Debugging interrupt-driven embedded systems.
- Understanding MCU clock configuration and peripheral clock dependencies.
- Validating hardware and firmware together instead of testing software in isolation.
- Building a distributed embedded system where each node has an independent responsibility.

---
---

## Author

**Soham Zaware**

Embedded Systems · Firmware · Automotive Communication · CAN · STM32 · TI MCUs

📧 **Email:** sohamzaware18@gmail.com  
📱 **Phone:** +91 9881678259  
🔗 **LinkedIn:** [Soham Zaware](https://www.linkedin.com/in/soham-zaware-5983922b4/)