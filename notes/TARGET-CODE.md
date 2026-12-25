# RX610 code, linker and ABI constraints

Current technical map: [OVERVIEW](../OVERVIEW.md). Build:
[BUILD](../docs/BUILD.md). Original compiler inputs live under `target/`.
Implementation stays freestanding C plus pinned RX assembly.

## Flash and storage order

Only cave A, aligned programmable range FFFCDD00..FFFFBF00, is eligible for
payloads. The raw erased run starts FFFCDC18 and ends before descriptor BFE8;
256-byte program boundaries determine usable endpoints. Cave B at FFFFE400+
is inside resident boot space and is **not usable**, even if erased/unreferenced.
Platform reserves FFFFB000..FFFFBE00. Protected tail FFFFBF00+ must match stock.
The old P86 reset guard failed on hardware; its historical test fixture is not
a current reservation or recommended entry. Keep scheduler FFF63E2A stock.

RX610 code is little-endian instruction encoding stored swapped per four-byte
word; big-endian constants/pointers are ordinary data. GCC flags
`-mbig-endian-data -mcpu=rx610`, objcopy `-I elf32-rx-be-ns`. Keep constant
source arrays out of executable sections. Patcher hook windows cover whole
stored words; unaffected neighboring bytes and branches must remain exact.

GNU RX currently uses arguments R1..R4, return R1, callee-saved R6..R13;
R1..R5/R15 are scratch across stock calls. Narrow args use low byte/word.
A stock resident interrupt wrapper may supply saves/RTE around a normal C
handler: do not add an interrupt attribute merely because a function runs in
an interrupt dispatch slot. [APRS-TX](APRS-TX.md) lists proven stock calls.

## RAM and ownership

Follow the explicit [RAM table](../OVERVIEW.md), linker scripts and layout
assertions. Highest known stock stack top 1B6A4 is not a universal free-memory
proof. Retained state at warm reset must be cleared/revalidated before use.
NI7O3 module end 1E800 protects permanent receiver state 1E800..1F7FF; changing
this requires every host/module reader to agree. Never load an old full-size
module over the permanent receiver. Frame/symbol buffers and status structs
are independent reservations, not a single reusable scratch area.

Memory-mapped accesses need volatile and correct width/ordering. Some RX I/O
registers appear bytewise little-endian through peeks while full-width C loads
are correct. Low-RAM readers use noipa to avoid compiler proof assumptions
about these addresses. Prove emitted code, not just host-simulated behavior.

## Build and verification

Integrated APIs at FFFCDD00/04/08/0C/10 must remain linker-pinned. Platform
assembly is verified instruction by instruction and absolute constants are
allow-listed by `verify_platform.py`. Generated dependencies and clean release
rebuilds prevent stale shared-ABI objects; `audit_integrated.py` independently
checks actual unpacked hook/API bytes and the compiled UI revision guard.

A passing source model does not qualify interrupt timing, analog deviation,
stock control paths or a flash. Check source/host, linked ELF, unpacked image,
live RAM and RF as separate evidence levels. Run [candidate checks](../docs/BUILD.md)
before physical installation; no vendor artifact belongs in GitHub releases.

Tools: `scan_caves.py`, `ram_budget.py`, `rx_abi_report.py`,
`check_rx_toolchain.sh`; private listings are authoritative over unreliable
Ghidra function-size exports. Raw stored words resembling FFFFxxxx may be
signed constants/sine data rather than pointers. Absolute-reference absence
cannot rule out computed peripheral access; use live ownership checks.
