# ESP32 replacement for the UT-133 Bluetooth unit

> **Design conjecture, not a build.** Nothing in this folder has been built,
> fitted or powered. The pinout comes from reading Icom's published service
> manual and the UT-133's public FCC exhibits (FCC ID `AFJ356100`), not from
> measuring a radio or a module. Three pins are still unassigned and the
> radio-to-module serial protocol is unknown. Expect corrections once bench
> work starts. Don't order boards or solder anything to a radio based on
> this yet.

The UT-133 is Icom's optional Bluetooth board for the ID-5100. It plugs into a
20-pin socket (`J301`) inside the radio and gives the radio Bluetooth headset
audio, headset PTT and keys, and a Bluetooth serial link for Icom's phone app.
This folder describes a replacement built on a classic ESP32 that plugs into
the same socket.

| File | Contents |
|---|---|
| [INTERFACE.md](INTERFACE.md) | The socket: pinout, power, audio levels, what the radio expects |
| [PLAN.md](PLAN.md) | v1 scope, parts, firmware layout, milestones, bench steps, risks |

## Why it belongs in this repository

Every digital signal on the socket lands on the **MAIN CPU**, the chip this
firmware already runs on (service manual ball table, IC300):

```
   J301 socket                                MAIN CPU (RX610, IC300)
  ┌───────────┐                              ┌──────────────────────────┐
  │ BTTXD  16 │◄──────────────────────────── │ E4  P00 TxD6  ┐          │
  │ BTRXD  18 │────────────────────────────► │ D2  P01 RxD6  ┘ SCI6     │
  │ BT_RES 14 │◄──────────────────────────── │ G3  P85  (H = reset)     │
  │ BT_SW   ? │◄──────────────────────────── │ J15 P70  (power enable)  │
  │ BTUNIT 17 │────────────────────────────► │ P12 P77  (L = fitted)    │
  │ H_PTT   3 │────────────────────────────► │ P6  P84  (L = PTT)       │
  │ FWD     6 │────────────────────────────► │ K14 P73                  │
  │ BWD    10 │────────────────────────────► │ J12 P72                  │
  │ BTPLAY  8 │────────────────────────────► │ J13 P71                  │
  │ BTAF   11 │◄── radio RX audio (analog)   └──────────────────────────┘
  │ BTMIC  15 │──► radio mic chain (analog)
  └───────────┘
```

So once a replacement board exists, this firmware can see and eventually
drive its serial link (SCI6) directly. That opens things stock can't do:
APRS/KISS to a phone over Bluetooth, status pushed to the board, and
board-side features controlled from our UI. The first version doesn't need any
of that; it is a plain Bluetooth headset gateway.

## System view

```
  ┌──────────────── ID-5100 MAIN unit ────────────────┐
  │                                                    │        Bluetooth Classic
  │  MAIN CPU ── SCI6 UART ──┐                         │        (HFP/HSP audio,
  │  (this CFW)  GPIO keys ──┤      ┌──────────────┐   │         later SPP)
  │              power/reset ┼──────┤ J301  20-pin │   │      ┌──────────────┐
  │  AF switch ── BTAF ──────┤      │   ESP32 +    │)))))))))))│ headset or   │
  │  mic amp  ◄── BTMIC ─────┘      │   codec      │   │      │ phone        │
  │  3.3 V LDO (200 mA) ───────────►│   board      │   │      └──────────────┘
  │                                 └──────────────┘   │
  └────────────────────────────────────────────────────┘
```

## Inside the board (v1 plan)

```
  J301                 ┌──────────────────────── replacement board ──────────────┐
  2,4   3.3 V ─────────┼─ bulk cap ─┬─ 3V3 ───────────────┐                      │
  19,20 GND   ─────────┼────────────┴─ GND ───────┐       │                      │
                       │                          │  ┌────┴─────────┐            │
  17 BTUNIT ◄──────────┼── held low ──────────────┼──┤              │            │
  3  H_PTT  ◄──────────┼── open drain ────────────┼──┤ classic ESP32│  antenna   │
  6/10/8 keys ◄────────┼── open drain ────────────┼──┤ (BT Classic) │──))))      │
  14 BT_RES ──────────►┼── input, observe only ───┼──┤              │            │
  16/18 UART ◄────────►┼── UART, log only in v1 ──┼──┤              │            │
                       │                          │  └──────┬───────┘            │
                       │                          │         │ I2S                │
                       │                          │  ┌──────┴───────┐            │
  11 BTAF  ───────────►┼── AC couple, pad ────────┼─►│ mic/line in  │            │
  15 BTMIC ◄───────────┼── AC couple, divider ────┼──│ headphone out│ codec      │
                       │                          │  └──────────────┘            │
  1,5,9 (unassigned) ──┼── high-Z until measured  │                              │
                       └─────────────────────────────────────────────────────────┘
```

## Status

| Area | State |
|---|---|
| Socket part and pinout | 17 of 20 pins identified from the service manual; pins 1, 5, 9 unresolved |
| Electrical limits | 3.3 V, 200 mA from the radio's LDO; analog audio both ways |
| Radio ↔ module serial protocol | Unknown; a passive log is the first bench step |
| Board design | Block-level only; no schematic or PCB |
| ESP32 firmware | Not started |
| CFW integration | Signals mapped to MAIN (above); no code |

## Not included here

Icom's service manual, the FCC photo exhibits and anything traced directly
from their drawings stay outside this repository, like every other vendor
input. The tables here are our own summary of facts from those documents.
