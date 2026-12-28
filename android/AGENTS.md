# AGENTS.md — id5100-android

Use Kotlin, Compose, Hilt, Room and the local version catalog. What the app does, commands and limits:
[README](README.md). Specific to this app:

- Everything is per radio: never add a setting, cache or connection for "the radio".
- Use the sibling `../hardware/xiao-kiss/main` for the bridge contract. Tests use synthetic
  packets and local mock servers, never a live bridge.
- One request at a time to a bridge.
- Over Bluetooth a KISS data frame (command 00) goes on the air. `KissDecoder.radioRequest()` makes command 06 only;
  do not add another encoder or a general write without the owner's word.
- Never send an action twice, by a retry or by OkHttp: see "Control" in the README.
- Car code stays in `src/debug`. Row titles there must not change by themselves: see "Android Auto" in the README.
- Writes: MAIN owns the remote grant, keep the tag the user reviewed across retries, and read back an
  `unverified` write.
- A new action or changed reply goes into `FakeRadio` and `tools/mock_radio.py` as well, after `radio_api.h`.
- Text fields inside a Material dialog never settle under Robolectric at phone sizes; use a page.
