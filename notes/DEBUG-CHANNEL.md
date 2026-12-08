# Platform and debug transport

Current [state](STATUS.md), [architecture/RAM map](../OVERVIEW.md).
Source: `target/platform/`, host `tools/dbg.py`; recovery/watchdog host tests
live beside the code. This note describes contracts, not device authorization.

## Gate and protocol

plat_entry clears header at1C000 on reset. plat_arm runs the stock QUICK
update check first, initializes private state, then publishes NI7O magic.
Tick/page/parser/key behavior falls back to stock without that gate.

SCI5 DATA-jack protocol: FE FE 7E 7E <ASCII> FD. P ping, R addr len,
W addr hex, C addr. Integrated NI7O3/NI7O4 profiles: reads <=120 bytes, writes <=56;
module boundary 1D000..1E800 exclusive. NI7O2 allowed a larger module region;
never infer bounds from the old profile. Host queries profile before loading.
Default owner baud9600; live utility can switch it, reboot restores stock rate.

`dbg.py peek/dump/snap/watch/capture` are read paths. `poke`, `call`, `load`,
`upload`, `overlay`, baud switching and service commands write/execute state.
One serial owner; `dbg.Port` flock rejects competing clients. RAM page/tick
module header is16 bytes. Page callback receives buffer/overlay; tick runs
from the post-check foreground hook. NI7O4 adds an owned-page input and read-only status request ABI. The
refill vector and runner are resident. Stop active RX hardware before replacing its
standalone module; stopping foreground code alone is insufficient.

## Serial recovery

Permanent TX startup publishes pointer/length/index before enabling output,
with the required interrupt ordering. Queued replies retry dispatch rather
than losing a busy reply. Host handles partial writes and truncated-reply
resynchronization; it does **not** resend side-effect W/C requests on timeout.

DLK1 at1C260..1C27F: magic, rx_bytes, rx_seen, rx_at, tx_at u32;
tx_index/rx_resets/tx_resets/uart_errors u16; owned byte. Progress watchdog
recovers stalled framing/replies after a bounded pass window (~2 s at the
measured loop rate; not an independent clock). A host timeout can precede
recovery. Release/reopen at known baud after recovery before rebooting.
A foreground/main-loop hang is outside this watchdog's guarantee.

Injected stale-RX/TX faults recovered with a RAM rescue module; permanent
logic landed in1.39. A natural reply stall later recovered without reboot.
The original outage trigger remains unproven. Do not claim injected-fault
reproduction identified it. Warm clock recovery is a separate mechanism in
[APRS-SERVICE](APRS-SERVICE.md), not evidence for serial root cause.

## Useful inspection

```sh
python3 tools/dbg.py --baud 9600 ping
python3 tools/combined.py status
python3 tools/ui_capture.py --help
python3 tools/aprsrx.py --help
```

Private logs/dumps belong under `work/`. `ui_capture.py` polls raw selectors,
labels/events read-only; polling can miss transient events. RAM `uiprobe`
records bounded events without stock writes. Exact current UI evidence is
[APRS-UI](APRS-UI.md), not an old session's byte interpretation.

Read installed trigger atFFF00480 before making a new artifact. Owner enters
QUICK update mode; `update_probe.py` is a no-write identity/recovery probe.
The physical identity drill passed on 1.54. A stale port owner, missing
reply or mismatched baud is not proof the radio needs another flash.

## Live APRS development

The existing page and tick callbacks run after the built-in service. Build
`make -C target/modules build/aprs-home-live.bin` and use `tools/dbg.py load`
to overlay the home badge. The loader disables the previous hook, uploads
and verifies the bytes, then enables the new hook. `dbg.py unload` disables
it immediately. On 1.52, a 472-byte module ran at 1D000 and changed the F3
label to APRSA with the existing AUTO state. The module reads settings and
runner state and writes only the existing label and its own counter.

Use the same callbacks for passive diagnostics. The 1.55 RMU1 ABI adds
dashboard, list, detail and editor experiments. Load, unload and edit modules
over the normal debug link. See the [RMU1 ABI](APRS-UI.md#rmu1-module-abi),
[module development](../docs/DEVELOPMENT.md) and
[remote update entry](UPDATER.md#entering-update-mode-without-quick).
