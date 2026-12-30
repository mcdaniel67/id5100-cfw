# Product source map

Start at the root of this Git repository on local main. This is the maintained
stock-based product. The radio can run APRS with the XIAO absent.

| Component | Edit here | Host check |
|---|---|---|
| MAIN service and receiver | [service](../target/service/integrated.c), [sampler](../target/rx_target.c) | `make aprs-check` |
| [DMR capture](../notes/DMR.md) | [recorder](../target/modules/aprsrx/dmr_capture.h), [cable reader](../tools/dmr_capture.py), [call decoder](../tools/aprs/dmr_calls.py) | `python3 -m unittest discover -s tests -p 'test_dmr*.py'` |
| Native radio pages and controls | [pages](../target/ui/aprs_target.c), [settings](../target/settings/preferences.c) | `make aprs-check` |
| MAIN to XIAO | [link](../target/modules/link0/link0.c), [frames](../hardware/xiao-kiss/main/frames.h) | `make c5-check` |
| XIAO ESP32-C5 | [BLE](../hardware/xiao-kiss/main/bridge.c), [Wi-Fi](../hardware/xiao-kiss/main/web.c), [browser](../hardware/xiao-kiss/main/index.html) | `make c5-check` |
| Android phone and car | [app](../android/README.md), [build](../android/app/build.gradle.kts) | `make android-check` |

The stock MAIN drivers run the hardware. Our service processes packets, settings and
input and publishes display data. The STM32 head paints pages. The optional C5
connects to MAIN over SCI4 and exposes Wi-Fi HTTP and Bluetooth KISS. Android
uses one transport per radio. Android Auto is a debug prototype.

Run `make android` for android/app/build/outputs/apk/debug/app-debug.apk.
Use JDK 21, the Android SDK and Node. For cached Gradle dependencies add
`GRADLE_FLAGS=--offline`. Android packages the bridge's settings.json directly.
Run `make frames-check` to compare the browser decoder with the Android fixtures.
Review any differences before regenerating them. Run `make check` for all host checks.
Use the [firmware build guide](BUILD.md) and [C5 guide](COMPANION.md) for target-specific inputs.

## Source boundary

Keep stock reconstruction in its private research repository. This tree accepts
original implementations, documented interfaces, minimal reviewed integration
guards and synthetic tests. Assess provenance, licensing and necessity before
importing any new guard, test fixture, graphic or dependency. Exclude recovered
functions, instruction listings, firmware dumps, vendor assets and generated
application images. Review the [source checklist](PUBLISHING.md) before publication.
