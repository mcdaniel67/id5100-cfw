# Companion apps

Open **Apps** on the XIAO bridge page, or go to `/apps`. The companion
renders a 320 × 128 monochrome screen. The browser sends taps or navigation
events and paints the returned pixels. It needs no external scripts, map tiles,
PC renderer or remote-control grant. The app shell has no radio input or
transmit endpoint. As with the heard list, anyone who can reach the bridge
can read packet data. Keep the bridge on a trusted network.

## Try it locally

From the repository root, run the following with Python 3 and a host C compiler.

```sh
python3 tools/headsim/apps.py
```

Open [the simulator](http://127.0.0.1:5100/apps). It compiles the same C
runtime into a temporary library and supplies synthetic packets and link
counters. The bridge link returns to the simulator. Restart after C changes.

Tap a tile or use the arrow keys and Enter. Escape goes back. Home resets
the session. A tap on the title bar also goes back. Each tab has independent
navigation and refreshes once a second while open.

| App | Controls and limits |
|---|---|
| Packets | Scroll the latest 12 received frames. Open a row for a text preview from the first 96 bytes of AX.25 data. A detail stays on the selected sequence until it leaves the list. |
| Traffic | Tap a bar or step through 30 rolling one-minute buckets, newest at right. Counts cover at most the last 128 frames. |
| Link | Inspect the local baud rate, BLE subscription, received frame total and the last reported MAIN loss count. Check the age of that report. |
| Timer | Tap the center or press Enter to start or pause. Prev resets. Leaving the app clears the timer. Refresh after a device restart. |

## Add an app

Apps are trusted C code compiled into the XIAO image. The API is in
[apps.h](../hardware/xiao-kiss/main/apps.h) and the registry is in
[apps.c](../hardware/xiao-kiss/main/apps.c). For a first app, put this
function above the registry.

```c
static void counter(canvas f, struct app_state *s, const struct app_feed *d, unsigned event) {
    (void)d;
    if (event == SELECT) ++s->cursor;
    if (event == PREV) s->cursor = 0;
    number(f, 30, 45, s->cursor, " COUNT", 3);
}
```

Append this entry to the `apps[]` array. Next advances to a second page
when there are more than four tiles.

```c
{"COUNT", {"RESET", "ADD", ""}, counter, NULL, 0},
```

- The shell clears the frame and owns the title and soft keys. Draw at
  y = 20 through 111 with `app_box` and `app_text`. One bit per pixel,
  byte index `(y / 8) * 320 + x`, bit zero at the top.
- Entry starts with zeroed state and a TICK. Handle events once, and redraw
  every call. An optional tap handler returns an event for the update.
  With `nested` set, Back clears a nonzero detail before returning home.
- The browser echoes `app,cursor,detail,newest` from the X-App-State header
  as unsigned query parameters `a,c,d,n` on GET `/api/apps`. Treat all four
  as untrusted. Bound indices before access. The event is `k`, with optional
  coordinates `x,y`. Responses are exactly 5,120 framebuffer bytes.
- The server snapshots the ring under its lock and releases it before drawing.
  The feed is read-only for the duration of the call. Keep callbacks bounded
  and synchronous. Avoid blocking the HTTP task or retaining pointers.
- Rebuild with the [XIAO build instructions](../hardware/xiao-kiss/README.md).
  Adding an app requires a new companion image. No MAIN changes are needed
  for the browser display.

## Head compatibility

```sh
make -C hardware/xiao-kiss host-check
work/venv/bin/python tools/headsim/apps.py --drill work/apps/screens
```

The drill needs the extracted stock head, Unicorn, Arm tools and ImageMagick.
It drives the FBZ encoder and emulated head receive path, compares each
framebuffer, checks the LCD bus on the last screen and verifies stock repaint.

The second pass replays the actual fragments from the host version of
the [bench transport](../target/modules/applink/display.h), including a
launcher, focus change, app open and chart selection.

## Experimental radio display

With a matched FBZ head and app-capable XIAO, build the companion
profile with `--launcher`. Open **MENU → Others → Information → Version**.
Release the controls, then press **QUICK** to open the launcher. Use the
arrows to change selection and QUICK to open an app. Stock Back leaves
Version. After a timeout, release QUICK and press again to start over.

The launcher needs a quiet link. Close the mirror and Modchip page, end
remote grants and turn off phone messaging before launching. Allow
several seconds for their fast mode to end. The session then asks the
XIAO for 153,600 baud with unpaced replies
([burst sessions](../notes/LINK.md#burst-app-sessions-launcher-profile)).
A XIAO without that support stays silent, and the session runs at 9600
after about half a second. Regular link4 features resume outside the
display session. AX.25 forwarding has priority.
The browser and radio each maintain their own display.

MAIN checks for an idle, disarmed runner, the expected head identity,
and an inactive APRS editor. A version string alone cannot certify the
head hooks. MAIN releases its marker on page exit, TX activity, link
contention, 2,260 passes without progress or 67,800 total passes
(roughly one minute). Opening Version alone leaves About visible.

The permanent build embeds the link code immediately after MAIN's six
API slots. RAM holds the DTC vector, state, two entry stubs and the ROM
digest. Keep `autoload/launcher.bin`, `.elf` and `.rom` together. Use
`launcher.bin` for status and unload. Only boot can restore this pair.

For a temporary test, `make -C target/modules build/applink.bin` builds a
standalone RAM module with the same controls. It replaces link4 until
reboot and omits the mirror, remote control, phone messaging and fast mode.

The module observes class 1D key edges without capturing stock actions.
Codes 06 and 07 move focus, QUICK selects and 0C requests app Back.
Stock Back can leave Version. The browser has pixel taps. The radio
still uses the stock touch decoder, so the visible tiles do not have
individual touch zones. Keep the matched module ELF with the binary.
Check `tools/link0.py status --image PATH` for app state and fragment counts.
Exit Version and verify stock repaint before unloading with the same image.
A power cycle restores the boot profile.

The poll and reply use type 0E, standard link escaping and CRC, a four-byte
challenge and a big-endian position. A reset starts with a full screen.
Subsequent polls acknowledge the previous output end and request the next
fragment. Replies carry at most 128 FBZ token bytes, or an empty confirmation
when unchanged. MAIN validates the offset, grammar, framebuffer bounds
and decode cost before forwarding through the idle stock sender. A lost
reply expires the session. There is no blind retransmission of an input.

On the bench, the Version page rebuilt the ADL record and cleared the
marker after the first reply. The RAM page hook now restores it after
that rebuild only when the final byte is unused and the session still
owns it. Timeout cleared the marker and restored About in RAM.

## Next steps for application mode

**Aim for under 500 ms from QUICK to a usable launcher and under 100 ms
from an arrow press to visible focus movement.** Measure app opening
separately. The operator reports that selecting an app can feel like a
five-second wait even after the focus redraw was reduced to one fragment.

| Action | Debug input to MAIN update completion |
| --- | --- |
| Open launcher from Version | 3.59–5.28 s across three launches |
| Move focus | 192–256 ms across eleven steps |
| Open Traffic | 1.99 s in one run |

These timings include debug overhead and stop before LCD confirmation.
The launcher still needs a full repaint on entry. The head simulator
counted 16 fragments for launch and one for focus. Each fragment needs
a poll and a reply. At 9600 baud each reply byte takes about 1.04 ms
on the wire plus a 1.8 ms gap because MAIN polls one byte at a time.
Reducing the gap to 0.6 ms caused a receive error and session timeout.

1. **Measure the whole path.** Time physical QUICK, arrows, app selection
   and Back through visible LCD completion. Compare first launch with
   reopening. Record fragment counts, UART errors and time waiting for
   the stock head sender to separate link delays from display delays.
2. **Prove burst sessions on the radio.** The launcher profile now
   receives through a DTC ring and negotiates 153,600 baud for apps. This
   is built and host-tested only. The host model enters the launcher in
   253 main-loop passes (about 0.22 s) against 4,850 at 9600, without
   XIAO rendering or head transfer time. On hardware, check unpaced
   XIAO-to-MAIN bursts, UART errors, APRS reception during a session,
   disconnects and an older XIAO.
3. **Overlap fragments.** If launch is still over target, request the next
   fragment while the head sender is busy with the last one.
4. **Render common controls on MAIN.** Prototype a local launcher and
   immediate focus feedback. Let the XIAO own app state and send compact
   data or bounded drawing commands. Compare latency and memory use with
   FBZ pixel updates before choosing which screens to migrate.

Repeat the physical timing checks after each change. Verify AX.25 priority,
stock repaint on exit or timeout, and recovery after link contention.
Preserve the disarmed-only gate and never replay an input after a lost reply.
