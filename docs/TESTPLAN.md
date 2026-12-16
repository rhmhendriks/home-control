# Acceptance test plan

| ID | Scenario | Expected |
|---|---|---|
| UI-01 | Boot, inactivity, tap clock | Ambient on boot/idle; Home separate; no ambient menu item |
| UI-02 | Rotate both modes | Touch mapping correct; left nav landscape, bottom portrait; icon-only ambient; no clipping/scroll on ambient |
| UI-03 | Start/stop media | Gauges shrink/expand, bottom strip after all energy; 4+4+2 readings stay visible |
| UI-04 | Night, presence, manual override | Time profile works, no external sensors, screen remains visible; camera fallback |
| CAL-01 | 0/1/2/4 all-day with 3+ timed events | 3/2/1/1 upcoming respectively; earliest always present; max 3 |
| CAL-02 | None, only all-day, exactly 12h, >12h, DST, multi-day | Correct time/date filtering, no duplicates, titles + italic calendars only |
| ROOM-01 | Select floor then room | Graphic floors, list rooms, back works, no foreign devices |
| ROOM-02 | Change display area | Home only selected Area; scenes only configured scope |
| LIGHT-01 | Switch-only, dim, CT, RGB, RGB+CT | Only supported controls, bounds per entity, commands confirmed by HA |
| MEDIA-01 | Local vs other room / Cast group | Home header only local or member group; ambient priority local then configured |
| MEDIA-02 | Click title/artwork | Radio/Spotify source selector, same player context |
| MEDIA-03 | Volume ambient / room | Popup ambient, inline room; values synchronized with HA |
| MEDIA-04 | Radio Favorites/All/Search | Full NL catalog via pages, logos/fallback, favorite persistence |
| MEDIA-05 | Spotify compatible/incompatible destinations | Only supported targets; explain errors; no local audio |
| MEDIA-06 | Transfer radio/Spotify, failed target | No lost session on failed transfer; provider-specific support |
| ENERGY-01 | Import/export, unavailable, solar zero | Accurate sign and unit, no fabricated data, balanced flow |
| ENERGY-02 | History periods and favorites | 8 max device readings, exactly two configurable ambient meters |
| PHOTO-01 | Cloud image success/error/oversize/rotation | Correct crop and contrast, bounded cache, fallback and nonblocking UI |
| ALARM-01 | Valid/invalid PIN, no network, blocked arm | HA validates, no local bypass or PIN logs, countdown and safe errors |
| ASSIST-01 | Wake/PTT, mute, NL command, TTS | Mic state respected, external Nest Mini playback only |
| CAM-01 | Ring event/snapshot/live, timeout | Priority event, stream only while needed, release buffers, external notifications |
| NET-01 | HA/WiFi dropout, reconnect | Stale/offline status; no false success; state re-sync |
| OTA-01 | New stable release / beta / old release | Auto stable install, reject beta/downgrade by default |
| OTA-02 | Bad hash/signature/board, interrupted download | Reject, keep healthy version |
| OTA-03 | Boot failure/power loss/config migration | Rollback/recovery, config preserved |
| OTA-04 | Active alarm/PIN/Assist | Brief deferral then auto installation |
| PERF-01 | Concurrent UI/photo/voice/video | Measure internal RAM/PSRAM/CPU/latency; no OOM; degrade if required |
| PERF-02 | 24–72h soak | No leaks, watchdog resets or persistent UI stalls |

## Test layers
- Host unit tests: calendar selection, energy arithmetic, media membership and source selection, capability mapping, retry/OTA manifest validation, config schema/migration.
- LVGL simulator: reference screenshots for both orientations × media on/off × agenda cases; touch actions, popups, navigation, long labels, unavailable values.
- HA integration: test instance and mocked WebSocket/REST failures, service acknowledgements, entity changes, authorization checks.
- Hardware: board-specific LCD/touch, rotation, mic, camera, thermal/power, OTA, recovery and network throughput. Record firmware version and exact board revision.
- Browser preview smoke tests are not proof of ESP32 performance or HA API compatibility.
