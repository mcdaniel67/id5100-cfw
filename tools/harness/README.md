# PTY updater harness

`drive.py` and the earlier helper scripts exercise the owner's official updater
against a synthetic radio endpoint. This is protocol research, not a real-radio
flasher. Current wire/install semantics: [PROTOCOL](../../notes/PROTOCOL.md)
and [INSTALL-PATH](../../notes/INSTALL-PATH.md).

Create a dedicated Wine prefix whose COM mapping points ONLY at the PTY.
Never give that prefix a physical radio port. Older helpers contain owner-local
paths and exploratory responses; read their arguments/source before running.
`drive.py --help` describes the current harness interface.

Previously tracked `capture-*` files contained vendor MAIN/loader upload bytes.
They are excluded from source publication and its initial history. Owner-local
copies are under `work/private-harness/`; `tools/wirecodec.py` points there.
Capture-dependent tests skip if those fixtures or extracted images are absent.
Synthetic host tests still run in a source-only checkout:

```sh
python3 -m unittest discover -s tests -p test_harness.py
python3 -m unittest discover -s tools -p test_wirecodec.py
```

Store new logs/streams/payloads under `work/`. Do not commit a fixture merely
because it is text: hex logs can contain reconstructable vendor firmware.
