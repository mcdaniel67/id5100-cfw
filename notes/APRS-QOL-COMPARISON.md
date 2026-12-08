# APRS usability comparison and priorities

Reference evidence; current installation and limits: [STATUS](STATUS.md).

Sources: manufacturer manuals, not device tests.
- [Yaesu FTM-500 APRS manual](https://public2024.yaesu.com/FileLibraryF/DFDF4D53-1B78-7375-E6C7A6E4B192BE13/FTM-500DR_DE_APRS_ENG_2503-C_VerUp.pdf): pp24-25 beacon access/timing, p23 raw packet view, pp38-41 menu inventory.
- [Kenwood TH-D75 user manual](https://kasc.kenwood.com/files/prod/3692/5/THD75E_User_manuals_English.pdf): APRS chapter, especially beacon control14-13/14-14, station list14-5, messages14-9, SmartBeaconing14-17 and APRS lock14-13.

Both describe delaying a due automatic beacon while busy and attempting it after busy clears. FTM-500 p24 explicitly documents the squelch condition; Kenwood14-14 likewise describes deferral. Neither citation establishes our proposed clear dwell, random backoff, expiry or queue implementation details.

FTM-500 also documents manual one-shot beacons independent of automatic mode, configurable intervals, SmartBeaconing speed/turn parameters, station/message lists, raw packet inspection, APRS-band mute and selectable notifications. TH-D75 documents manual/PTT/auto/SmartBeaconing methods, stationary decay and proportional pathing (not simultaneous with SmartBeaconing), station/message functions, configurable data band/TX inhibition, and APRS frequency/control locks.

Priorities that informed the roadmap. Pending work is tracked in ROADMAP.md:
1. One pending current-position beacon; busy deferral with clear dwell/backoff and final gate recheck. Disarm cancels, no FIFO of stale positions. Review both-band busy gating separately from stock TX/resource ownership before changing it.
2. Show WAIT CHANNEL/GPS/WRONG CHANNEL/VOICE BUSY, pending age, last local TX age and last reason. Current SKIP aggregate hides the cause.
3. Separate BEACON NOW from ARM AUTO; same gates, rate limited. Arming should not be the manual-send workaround.
4. Persistent operator configuration: callsign/SSID, path, symbol/comment, interval, chosen APRS band, mute/notification preferences. Boot arming policy explicit; retain current disarmed default meanwhile.
5. SmartBeaconing speed/turn behavior and stationary decay profile. Requires qualified current speed/course/time inputs; our live adapter currently supplies position only.
6. Bounded last-heard station table with deduplication, age, range/bearing and raw detail. Eight-frame FIFO is diagnostic transport, not station history.
7. Own-packet-heard indication distinct from local TX completion. Hearing a digipeated copy does not prove iGate delivery; its absence does not prove TX failure.
8. Later: APRS messages with ACK/retry handling, QSY/voice-frequency announcements, KISS/phone integration. Do not put these ahead of reliable beacons.

Recent manual review puts independent APRS data-band operation first for
daily use. The FTM-500 has explicit data-band selection, APRS-band mute,
and separate pop-up and ringer settings for beacons, messages and relayed
copies of its own packet. The TH-D75 documents data-band busy sensing
with voice PTT priority and a data-band frequency/PTT lock. Both provide
motion-aware beaconing. Message ACK/retry and Kenwood USB/Bluetooth KISS
remain later deliverables.

Sources: [Yaesu FTM-500 APRS manual](https://www.yaesu.com/FileLibraryF/DFDF4D53-1B78-7375-E6C7A6E4B192BE13/FTM-500DR_DE_APRS_ENG_2503-C_VerUp.pdf),
[Kenwood TH-D75 manual](https://kasc.kenwood.com/files/prod/3692/5/THD75E_User_manuals_English.pdf).
