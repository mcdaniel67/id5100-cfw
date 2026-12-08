# J301 interface (design conjecture)

Summarized from the ID-5100 service manual (main unit sheets, MAIN CPU ball
table, parts list) and the UT-133's FCC exhibits. Not yet measured on a radio.
See the [README](README.md) for status.

## The stock module

| Item | Value |
|---|---|
| Bluetooth chip | CSR BlueCore5-Multimedia (`BC57E687CG`), BT 3.0 + EDR, built-in codec and DSP |
| Firmware | Icom's own, on an external SPI flash; not a generic serial module |
| Size | 20 × 35 × 5.3 mm, plug on the underside |
| Antenna | PCB trace antenna on one edge; the module is the certified transmitter |
| RF power | ~3.2 mW conducted per the FCC grant |
| Profiles | HFP, HSP, SPP; up to 8 paired devices |

The module handles everything itself: the Bluetooth stack, headset audio, the
serial bridge, key/PTT mapping and the mount-detect signal. A replacement has
to do all of that, or at least the parts it claims to support.

## Connector

`J301` is a JST JMC-series board-to-board receptacle (`20P5.0-JMCS-G-B-TF`),
0.5 mm pitch, 2 × 10, 0.5 A per contact. The module carries the mating
**plug**, which has a different part number. Confirm gender, entry direction
and stack height against the real socket before ordering.

## Pinout (radio side)

Odd pins in one row, even in the other. Every line passes through a ferrite bead.

| Pin | Signal | Direction | Notes | Confidence |
|---|---|---|---|---|
| 1 | one of `BT_SW` / `BTMICSW` / `AF_RSW` | ? | 100 k + 1 nF RC on the line | medium |
| 2 | +3.3 V | radio → board | switched LDO output | high |
| 3 | `H_PTT` | board → radio | low = PTT pressed | high |
| 4 | +3.3 V | radio → board | same rail as pin 2 | high |
| 5 | one of `BT_SW` / `BTMICSW` / `AF_RSW` | ? | goes to a 100 k node | medium |
| 6 | `FWD` | board → radio | low = pressed | high |
| 7 | `BT_DEMP` | ? | 100 k pull-down; de-emphasis handling | high (name), low (meaning) |
| 8 | `BTPLAY` | board → radio | low = pressed | high |
| 9 | one of `BT_SW` / `BTMICSW` / `AF_RSW` | ? | 100 k + 1 nF RC on the line | medium |
| 10 | `BWD` | board → radio | low = pressed | high |
| 11 | `BTAF` | radio → board | RX audio, 220 k series resistor | high |
| 12 | `CPU_DEMP` | ? | de-emphasis handling | high (name), low (meaning) |
| 13 | not connected | — | useful as a keying reference | high |
| 14 | `BT_RES` | radio → board | high = hold module in reset | high |
| 15 | `BTMIC` | board → radio | mic audio into the radio's mic amp | high |
| 16 | `BTTXD` | radio → board | UART, MAIN `TxD6` | high |
| 17 | `BTUNIT` | board → radio | low = module fitted | high |
| 18 | `BTRXD` | board → radio | UART, MAIN `RxD6` | high |
| 19 | GND | — | | high |
| 20 | GND | — | | high |

Pins 1, 5 and 9 are the three remaining control nets. The drawing crossings at
that corner are ambiguous, so they need a continuity check on a real radio.
`BTMICSW` and `AF_RSW` probably decide whether the radio switches its mic to
Bluetooth and mutes its own speaker, so they matter for v1.

## Power

```
  MAIN 13.8 V ── ... ── IC306 XC6221A332MR (3.3 V, 200 mA) ──┬── ferrite ── J301 pin 2
                              ▲ CE                           └── ferrite ── J301 pin 4
                              │
  MAIN CPU P70 (BT_SW) ───────┘   power is only present while BT_SW is high
```

- **200 mA maximum, continuous.** A headset audio link keeps the radio on all
  the time, so this is an average budget, not a peak. It is the hardest
  constraint for an ESP32.
- Don't back-feed the rail: power the replacement from pins 2/4, never from
  USB at the same time.

## Audio

```
  board ──(pin 15 BTMIC)──► AC couple ─► IC307 op-amp, gain ≈ 8.3 (100k/12k)
                                                │
                                                └─► 2.2 µF ─► IC100 4066 switch ─► TX modulator
                                                              (BTMICSW: BT mic vs front mic)

  radio AF switch ──► R1089 220 k ──(pin 11 BTAF)──► board audio input
```

- **TX (pin 15):** the radio adds about 18 dB, so the board outputs a
  mic-level signal, a few mV to tens of mV.
- **RX (pin 11):** the source impedance is 220 k, so a high-impedance input
  keeps the level; a few tens of k attenuates it a lot.
- Whether `BTAF` is before or after the volume control and de-emphasis is
  unknown. Turning the volume knob while measuring will answer it.

## What the module must do for the radio

1. **Report itself fitted:** hold `BTUNIT` low, or the radio shows no
   Bluetooth menus.
2. **Headset audio gateway:** headset mic to `BTMIC`, `BTAF` to the earpiece.
3. **Keys and PTT:** headset buttons pull `H_PTT`, `FWD`, `BWD`, `BTPLAY` low.
4. **Status over the UART:** the radio shows Bluetooth and VOX icons and knows
   the pairing state, so some status crosses `BTTXD`/`BTRXD` besides the
   phone app's CI-V traffic. This protocol is the main unknown.
5. **Respect power control:** the radio only powers the socket while `BT_SW`
   is high, and may hold `BT_RES` high.

## Open questions

| # | Question | Matters for |
|---|---|---|
| Q1 | UART baud rate and framing | everything on the serial side |
| Q2 | Does the radio need a handshake before enabling Bluetooth? | whether v1 works with `BTUNIT` alone |
| Q3 | Is phone CI-V passed through raw or wrapped? | the serial bridge |
| Q4 | How do headset buttons reach the module (HFP commands or serial)? | key mapping |
| Q5 | What do `BT_DEMP`, `CPU_DEMP`, `AF_RSW` and pins 1/5/9 do? | speaker mute, mic select |
| Q6 | Is `BTAF` before or after volume and de-emphasis? | headset volume, audio EQ |
| Q7 | Real audio levels at pins 11 and 15 | divider values |
