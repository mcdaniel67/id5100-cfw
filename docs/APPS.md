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

## Not on the radio

Apps ran on the radio's own screen in MAIN 1.93 to 1.99 and were removed. The
stock touch decoder has no zones for our tiles, so only the arrows, QUICK and
Back worked; sessions ended after about a minute; and remote control, phone
messaging or an armed beacon blocked them. Making it good needs touch zones in
the head and taps carried through MAIN. Prefer a native APRS page for anything
wanted on the radio. The code is in git before the commit that removed it.
