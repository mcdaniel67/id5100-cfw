# Build plan (design conjecture)

Proposed, not started. Read [INTERFACE.md](INTERFACE.md) first; the
constraints here come from it.

## v1 scope: headset audio only

v1 is a Bluetooth headset gateway that plugs into `J301`. No phone app
support, no CI-V, no CFW changes. It must:

1. hold `BTUNIT` low so the radio believes a module is fitted;
2. act as a Bluetooth **audio gateway** (HFP/HSP) to a headset;
3. send radio RX audio (pin 11) to the headset earpiece;
4. send the headset mic to pin 15;
5. drive `H_PTT` and the three keys from headset buttons;
6. get the radio to mute its speaker and switch its mic path while in use.

The serial protocol doesn't block v1, but logging it from day one costs
nothing and may explain item 6.

**Later:** phone link over Bluetooth serial (SPP). With the CFW owning SCI6,
that could carry APRS/KISS to a phone app, not just Icom's CI-V traffic.

## Constraints

- **Bluetooth Classic is required** for headset profiles. That rules out the
  BLE-only ESP32 variants (C3, S2, S3, C6, H2). Use a classic ESP32, such as
  `ESP32-PICO-MINI-02` (smallest) or `ESP32-WROOM-32UE` (external antenna).
- **≤ 200 mA average** from the radio's 3.3 V LDO: capped Bluetooth TX power,
  modem sleep between audio slots, bulk capacitance at the connector, and a
  measurement before any PCB. If that fails, swapping `IC306` for a 500 mA part
  is a radio modification, not a board fix.
- **Fits 20 × 35 × 5.3 mm** including the plug, antenna edge toward the
  radio's plastic window.

## Parts sketch

| Part | Why |
|---|---|
| `ESP32-PICO-MINI-02` | Classic Bluetooth, flash, crystal and antenna in one small package |
| `ES8311` codec | Mono I2S codec with mic preamp and headphone DAC; the ESP32's own ADC/DAC are too noisy for voice |
| JST JMC 20-pin plug | Mates with `J301`; confirm variant first |
| 470 µF + 10 µF + 100 nF | Bulk and decoupling for Bluetooth current bursts |
| 2.2 µF ×2, resistor network | Audio coupling and level setting, tuned after measuring |
| Test pads | Pins 1/5/9 and both audio lines, for probing |

The bench prototype is a devkit on flying leads. A drop-in PCB only makes
sense once audio works end to end.

## Firmware layout (ESP-IDF)

ESP-IDF's Bluedroid stack has the HFP audio-gateway role; Arduino-ESP32 does not.

```
main/
  app_main.c   init order: io → codec → Bluetooth
  io.c         BTUNIT low, BT_RES watch, PTT/keys open-drain with debounce
  audio.c      I2S duplex: headset audio → pin 15, pin 11 → headset
  bt_hfp.c     HFP audio gateway: link setup, audio on/off, button → PTT
  uart_log.c   passive UART logger, no protocol assumptions
```

- **PTT:** HFP has no press/release events. A generic headset's button
  arrives as a single command, so it maps to a timed PTT window. A
  self-built companion headset could send true press/release over serial.
- **Audio:** 8 kHz CVSD first (every headset supports it), wideband later.
- **Recovery:** if the Bluetooth stack dies, restart it and keep `BTUNIT` low.
- **Never drive `BT_RES`;** only observe it.

## Milestones

| M | Deliverable | Exit test |
|---|---|---|
| M0 | Devkit on flying leads: power, GND, `BTUNIT` low, UART logger | Radio boots normally; boot-time UART log captured |
| M1 | Headset pairs with the ESP32, no radio audio | Audio link opens on demand |
| M2 | RX audio: pin 11 → headset | Radio receive audible in the earpiece at a sane level |
| M3 | TX audio: headset mic → pin 15 | Clean modulation into a **dummy load**, checked on a second receiver |
| M4 | PTT and three keys | All four radio actions from the headset |
| M5 | Speaker mute and mic switching correct | Radio speaker quiet and mic selected while the headset is active |
| M6 | Drop-in PCB, current measured | A full day at ≤ 200 mA average, no brownouts |

## Bench steps, cheapest first

```
  step 1  radio off: find J301, mark pin 1, photo, check clearance
  step 2  radio on, nothing fitted: measure pins 2/4/14/16/17/18 and 1/5/9
  step 3  logic analyser only (USB-powered, GND on 19/20):
          sniff pins 16/18 at 9600 … 115200 while toggling the Bluetooth menu
  step 4  devkit powered FROM pins 2/4: hold 17 low, log UART  → Q1, Q2
  step 5  watch pins 1/5/9 while asserting H_PTT and playing audio → Q5
  step 6  scope pins 11 and 15 with signal present → Q6, Q7
```

Any transmit test (M3 onward) goes into a dummy load, at low power, with the
radio owner present.

## Risks

| Risk | Mitigation |
|---|---|
| Radio won't route or mute audio without a serial handshake | M0's log tells us; implement only the status messages needed |
| 200 mA average budget | Lower Bluetooth power, bulk capacitance, or the `IC306` swap |
| Mic-level assumption wrong | Measure at M3 before any PCB |
| Space and antenna inside the chassis | Smallest module first; external-antenna variant if range is poor |
| Regulatory | The UT-133 is the certified transmitter. A hand-built replacement is not. Use a pre-certified ESP32 module with its reference antenna, and treat it as a modification of your own radio. |

## Fallback

An ESP32 on the radio's DATA jack gives a Bluetooth serial link (CI-V or our
debug/KISS channel) with no radio surgery, but no headset audio. See the
[roadmap](../../notes/ROADMAP.md) phone-link item.
