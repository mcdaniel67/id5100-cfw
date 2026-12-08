# Platform direction

Keep Icom's firmware as the driver layer; add behavior on top of proven
post-update-check hooks. Current status and work order live in
[STATUS](STATUS.md) and [ROADMAP](ROADMAP.md), not a second phase checklist.

Principles:

- Preserve stock voice operation, settings and owner recovery path.
- Fail closed on uncertain GPS/channel/clock/resource state.
- Prefer reversible RAM experiments where the exposed interface supports it.
- Make enabled state and explicit actions understandable on the radio.
- Publish original source and guarded local generation, never vendor images.

The implemented foundation is MAIN C/RX assembly: debug/page/tick/input hooks,
measured GPS, TX/RX coordinator, qualified clock and native text UI. A Rust
migration was considered and the owner chose to stay with C.

Next product work: saved validated APRS configuration plus Beacon Now, followed
by daily-use qualification and station history. Private data-flash storage is
a design candidate, not permission to write stock EEPROM. Head graphics and
new labels require separate CONTROLLER restore qualification first. Host
installer/protocol work must preserve MAIN-only selection and protected tail.

Detailed superseded phase plans and experimental session receipts remain in
Git history; they are not additional current todos. The source-only GitHub
history starts before this consolidation and retains those notes for lookup.
