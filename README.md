# CAN Multi-Node ECU Communication System

A three-node Controller Area Network (CAN) bus system simulating a
distributed automotive ECU network — built across **two silicon
vendors, three microcontroller families, and three separate
toolchains**, communicating over a single shared CAN bus in real time.

---

## Overview

Modern vehicles run dozens of ECUs (Engine Control Units) that talk to
each other over CAN — a steering ECU, a body-control module, a sensor
hub, all sharing one bus. This project recreates that pattern at small
scale: one node senses the environment, one node acts on it, and one
node monitors the whole bus independently — with **zero shared code**
between the three platforms, forcing every interface to be built from
the protocol spec up.

```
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

## What each node does

| Node | Role | Vendor / Board | Toolchain |
|---|---|---|---|
| **MSPM0G3507** | Sensor + Transmitter | TI LaunchPad | Code Composer Studio |
| **TM4C123GXL** | Receiver + Actuator | TI LaunchPad | Code Composer Studio |
| **STM32H7A3ZI-Q** | Receiver + Telemetry | ST Nucleo | STM32CubeIDE |

- **MSPM0G3507** reads an **ADXL345 accelerometer** over I2C and a
  **potentiometer** over ADC, and transmits both over CAN at
  **500 kbps** as two Classic CAN frames (ID=1: 6-byte accel X/Y/Z,
  ID=2: 2-byte potentiometer value).
  - The potentiometer models a **steering input** — its value is
    mapped downstream to a steering angle.
  - The accelerometer models **road-bump / pothole detection** —
    sudden deltas in X/Y/Z beyond a threshold flag a bump event.
- **TM4C123GXL** receives both frames, drives a **servo** to simulate
  steering from the potentiometer value, and sounds a **buzzer** when
  accelerometer deltas cross the bump threshold.
- **STM32H7A3ZI-Q** independently receives the same frames via
  **FDCAN**, computes the steering angle and flags bump events, and
  streams live decoded readings over UART to a PC terminal via its
  ST-LINK virtual COM port.

## Bus configuration

- Classic CAN, **500 kbps**, standard 11-bit IDs
- Transceivers: **VP1050** (MSPM0 side), **MCP2551** (TM4C side, with
  a voltage divider on RXD for 5V/3.3V level compatibility)
- 120Ω termination at the two physical bus ends only (STM32 sits as an
  unterminated stub node)
- Independent USB power per board, single shared ground plane

```markdown
## CAN Message Definition

The three nodes use a simple application-level CAN protocol with
standard 11-bit identifiers.

| CAN ID | Direction | Payload | Length | Purpose |
|---:|---|---|---:|---|
| `0x001` | MSPM0 → TM4C / STM32 | Accel X, Y, Z | 6 bytes | Motion / bump detection |
| `0x002` | MSPM0 → TM4C / STM32 | ADC potentiometer value | 2 bytes | Steering input |

### Payload Format

**CAN ID `0x001` — Accelerometer**

```text
Byte 0-1 → X-axis acceleration
Byte 2-3 → Y-axis acceleration
Byte 4-5 → Z-axis acceleration

## Key engineering challenges solved

This project involved real hardware/firmware debugging across three
independent toolchains — not just wiring pre-built examples together:

- **Cross-vendor CAN interoperability** — bridging TI's DriverLib CAN
  API (TM4C), TI's MCAN driver (MSPM0), and ST's HAL FDCAN driver
  (STM32) so all three agree on frame IDs, byte order, and bit timing.
- **I2C bus recovery** — implemented a manual SCL clock-out recovery
  routine to unstick a hung ADXL345 bus before peripheral init, and
  resolved a repeated-start race condition causing intermittent read
  failures.
- **STM32 clock tree debugging** — diagnosed a PLL configuration
  producing an out-of-range VCO frequency that silently hung the MCU
  before any output was possible; rebuilt the clock tree to hit both a
  valid SYSCLK and the exact FDCAN kernel clock needed for 500 kbps.
- **Interrupt chain debugging** — traced CAN reception failing all the
  way from GPIO alternate-function pin config → NVIC interrupt
  enable → missing ISR handler, fixing each layer in turn.
- **ADC signal integrity** — resolved an all-zero ADC reading traced
  to a problematic pin, fixed by remapping to a known-good channel and
  switching to an interrupt-driven sampling pattern.

## Problems I Faced (In Simple Words)

Building this wasn't just wiring three boards together — a lot went
wrong along the way, and here's what happened in plain language:

**1. The accelerometer sensor stopped responding (I2C bus stuck)**
Sometimes the I2C bus would get "stuck" and the accelerometer would
never reply, especially after a reset. This happens when a sensor
gets confused mid-conversation and just stops talking.
*Fix:* I wrote a small routine that manually toggles the clock line a
few times before starting anything else, which forces the sensor to
"let go" of the bus and reset itself cleanly.

**2. Accelerometer readings failed randomly**
Even after the bus was working, reads would sometimes fail for no
clear reason.
*Fix:* It turned out I was starting a new read too quickly after the
previous one — like talking over someone before they finished. Adding
a small pause and reworking the read sequence fixed it.

**3. Potentiometer always read zero**
The steering-input sensor kept reading 0 no matter how I turned it.
*Fix:* I was using the wrong physical pin, and I was also not
"re-arming" the sensor to prepare it for the next reading. Switching
to a working pin and adding that reset step fixed it.

**4. STM32 board showed nothing on the screen — not even at startup**
This was the toughest one. The STM32 board would power on but print
absolutely nothing, not even a simple "Starting..." message that runs
almost immediately.
*Fix:* After a lot of digging, I found the chip's internal clock
settings were invalid — I had asked it to run at a speed it physically
couldn't produce, so the chip got stuck trying to start its clock and
never even reached the first line of code. Recalculating the clock
settings to a valid speed fixed it.

**5. STM32 started up fine, but never received any CAN messages**
Once the clock was fixed, the board printed its startup messages —
but never showed any incoming sensor data.
*Fix:* This turned out to be three small missing pieces stacked on
top of each other:
- The physical pins for CAN communication were never actually turned
  on for CAN mode (they were just sitting idle).
- The chip was never told to "listen" for the CAN interrupt signal.
- Even after telling it to listen, there was no actual code written
  to respond when that signal arrived.

Fixing all three, one at a time, finally got live sensor data showing
up on the screen.

**6. One board would only work right after flashing/debugging it, but
went silent every time I just unplugged and replugged it**
This looked like a software bug at first, but turned out to be
something simpler: the board needed the debugger to actively reset it
to start running properly — a plain power plug-in wasn't giving it a
clean restart the same way.
*Fix:* Doing a full clean flash (erasing and reprogramming the chip
from scratch, instead of just re-flashing on top of old code) resolved
the inconsistent behavior.

Every one of these was a case of "it looks broken everywhere, but it's
actually one small missing setting" — which is honestly most of
embedded systems debugging.


```
├── TI MSPM0G3507_CAN_TX/       # Transmitter: I2C + ADC + CAN TX
├── TI TM4C123GXL_CAN_RX/       # Receiver: CAN RX + PWM + GPIO
├── STM32 H7A3ZI-Q_CAN_RX/      # Receiver: FDCAN RX + UART telemetry
└── README.md
```

Each folder contains its own toolchain-specific build instructions.

## Status

✅ All three nodes confirmed working end-to-end — MSPM0 transmits live
sensor data, TM4C and STM32 both receive, decode, and act on it in
real time.

## Skills demonstrated

Embedded C · I2C · ADC · CAN/FDCAN protocol · GPIO/AF configuration ·
clock tree configuration · interrupt-driven design · cross-platform
firmware debugging · TI Code Composer Studio · STM32CubeIDE/CubeMX ·
low-level register-and-datasheet debugging