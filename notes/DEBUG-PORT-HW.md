# Hardware debug access on MAIN: the CP317–CP327 pad row

Reference evidence; current installation and limits: [STATUS](STATUS.md).

A second way into MAIN that doesn't go through the SCI5 data jack. Static
evidence only, from the service manual and the stock image: **nothing here has
been probed on the radio yet.** The bench checks are listed at the end.

## The pads

Service manual p.54 (MAIN UNIT 7/10) breaks out the RX610's on-chip-debug pins
to a row of 11 check points. p.43 (MAIN UNIT B-8059B, TOP VIEW) puts that row
on the **top edge of the top side**, beside connector `J400`.

| pad | net | RX610 ball / port | other functions |
|---|---|---|---|
| CP317 | GND | — | |
| CP318 | EMLE | E3 | low = normal; high = pins below become JTAG |
| CP319 | MD1 | F1 | mode |
| CP320 | MD0 | F2 | mode |
| CP321 | RESET (`MAN_RES`, via D300 `L1SS400`) | G1 `RES#` | |
| CP322 | TDI | A1 **P04** | **TxD4**, IRQ12-A, TMCI3 |
| CP323 | TMS | C3 **P03** | **SCK4**, IRQ11-A, TMRI3 |
| CP324 | TDO | E2 `WDTOVF#` | |
| CP325 | TRST# | C1 P02 | SCK6 (the Bluetooth SCI's clock pin, unused async) |
| CP326 | TCK | B2 **P05** | **RxD4**, IRQ13-A, TMO3 |
| CP327 | to the R902/R909 common rail (likely VCC) | — | **measure before use** |

R902 and R909 are 10 kΩ networks on TDI/TMS/TDO/TRST/TCK/EMLE/MD0/MD1. The
p.54 crop doesn't settle which of them pull up and which pull down, so meter
each pad at idle. The ball/port data is from `work/docs/rx610-pins.tsv`, and
the pad↔net order is read off the drawing, not the extracted text (which
scrambles it).

## Option 1: SCI4 on the same pads (EMLE low, the normal state)

With EMLE low, P03/P04/P05 are ordinary port pins, and **SCI4 is the one UART
stock never touches**: no SCI4 register references in `M_app` (FIRMWARE-ARCH
§4). Stock writes `P0.DDR` only as whole bytes `#0`/`#1` (`fff02877`,
`fff43c85`, `fff43e50`), so P03–P05 stay inputs and are never driven. An ESP32
on CP322 (TxD4, radio → ESP), CP326 (RxD4, ESP → radio) and CP317 (GND) gets a
hardware UART that shares nothing with the jack, the head link or the
Bluetooth SCI. Use 3.3 V logic, with ~1 kΩ in series on each line so an
unpowered ESP32 can't clamp or back-power the pins.

**Servicing it without a flash.** SCI4's vectors are in the flash vector table
and point at the default stub, so there's no ISR. Polling from the module tick
(~1130 passes/s, jittered by `aprsrx`) overruns a 1-byte RDR at 9600 baud
whenever a pass runs long. What's free is the **DTC**:

- RXI4 (vector 231) and TXI4 (232) can activate the DTC/DMAC (RX610 manual Table
  10.4: `RXI4 231 039Ch ... √ √ √`). Destination select is `ISELR231/232`,
  enable `IER1C.IEN7` / `IER1D.IEN0`.
- All four DMAC channels are taken (stock 0/1, `aprsrx` 2/3).
- Stock never starts the DTC. Its only reference is `DTCST` cleared in the
  module-stop path `fff43f5c`, and no code of ours touches `DTCVBR`/`DTCST`.
  So DTCVBR (`0x87404`) can point at a table in our pool. A **repeat-mode**
  transfer RDR4 → a 256-byte RAM ring makes a receive FIFO with zero CPU cost,
  and the module tick drains it into a second `dbg_feed` state. TX can be
  polled (we set the pace) or use a DTC normal-mode block on TXI4.
- Module stop: SCI4 is `MSTPCRB.MSTPB27`. `fff43f5c` writes **whole**
  constants to MSTPCRA/B (`0x7fffefff` / `0x7d7fffff`). That looks like the
  power-down path, but confirm live that bit 27 stays clear while the radio
  runs.

This is a RAM module first (no flash), loaded over SCI5 each boot. Once it's
proven, flash it into the platform tick.

## Option 2: JTAG on-chip debug (EMLE high)

Pull CP318 high (the probe does this) and P02–P05 + WDTOVF# become the JTAG
port. Option 1 and option 2 are **mutually exclusive on the same pads**, so
fit a header and choose per session. The payoff: halt, breakpoints and memory
access with no firmware cooperation, so no protocol to wedge.

**ID code (read this before connecting a probe).** Flash `0xFFFFFFA0–AF` in the
stock image reads:

```
45 B5 79 93 DD B4 33 57 FF FF FF FF FF FF FF FF
```

- **On-chip debugger** (Table 26.18): a control code other than FFh/52h means
  protection is on, and a wrong ID just keeps waiting. **Nothing gets erased.**
  The probe software needs that 16-byte code, which is the line above. This
  range is inside the boot block we never patch, so every NI7O build carries
  the same bytes.
- **Boot mode** (MD pins at reset, Table 26.11): control code `45h` =
  authentication method 1, and **a third wrong ID ERASES ALL FLASH**. Never
  strap MD0/MD1 into boot mode and let a tool guess. Keep the probe software's
  settings to "connect/debug, don't download, don't erase", and enter the ID
  above.
- Whether a given probe supports the RX610 is the probe's question. Check its
  target list before wiring anything. The JTAG pinout comes from the probe
  manual; map it by net name to the table above.

## RESET pad: remote recovery

CP321 is `RES#` behind diode D300. An open-drain GPIO pulling it low resets
**MAIN only**. That could recover a wedged SCI5 without the owner's hands.
Unknown: how the CONTROLLER/head reacts to MAIN resetting under it, and
whether a MAIN-only reset behaves like a power cycle for our pool (it should:
`plat_entry` clears the header on every reset). Bench-test it on a dummy load
before relying on it. It does not replace QUICK+power for the updater.

## Bench checks (in order, nothing transmits)

1. Radio off: meter CP317 = GND, then each pad's resistance to GND and to
   CP327. Radio on: CP327 voltage (expect 3.3 V); CP318 low; CP322/CP326 idle
   levels.
2. Live: `dbg.py peek 0x80014 4` (MSTPCRB), `peek 0x8C000 1` (P0.DDR),
   `peek 0x87404 4` (DTCVBR = 0?), `peek 0x8740C 1` (DTCST = 0?).
3. RAM module: clear MSTPB27, set SCI4 to 9600 8N1, poll-echo a byte with the
   ESP32. Then DTC repeat-mode RX, then the `dbg_feed` bridge.
