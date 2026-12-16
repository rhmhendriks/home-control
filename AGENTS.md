# Agentic implementation instructions

Read `docs/ONTWERP.md` and `docs/TESTPLAN.md` first. The browser prototype in `prototype/` is the UX baseline, not the firmware implementation. Preserve all agreed functionality and both orientations. Where prototype and requirements differ, the design document is authoritative; document deviations and assumptions. Do not copy mock credentials or data into firmware.

## Working method
1. Inspect available board documentation, exact board variant and existing repository. Verify current official ESP-IDF, LVGL, HA integration APIs and upstream board support; record versions and source URLs. Do not assume compatibility. Respect licenses.
2. Write an architecture decision record comparing ESP-IDF versus ESPHome and the HA bridge; choose after a hardware spike, not by guessing. Default proposed ESP-IDF/C++/LVGL 9.
3. Implement vertical slices in the order below. Each slice must build, have tests and docs. No claimed hardware test without actual hardware. Keep a clear `KNOWN_LIMITATIONS.md` and an implementation checklist.
4. Use complete modular files, Doxygen/Javadoc-equivalent documentation for C++/JS and Pydoc for Python; structured debug/info/warning/error logging, no print-based Python logging; no inline CSS for web simulator. Use tests for all modules and any Django apps if introduced. No secrets in code, logs, build artifacts or screenshots.
5. Prefer deterministic mocks and local simulator for rapid iteration; hardware-in-loop for driver/OTA/audio/video validation. Do not silently drop requested features. If hardware constraints demand degradation, record decision and safe fallback.

## Proposed repository layout
```
firmware/                 ESP-IDF project and board BSP
  components/             ui, ha_client, model, media, calendar, energy,
                          alarm, assist, camera, presence, wallpaper, ota
  main/                   composition and lifecycle
  partitions.csv          verified A/B partition table
homeassistant/            optional package/scripts/bridge; no user secrets
prototype/                supplied browser reference (retain)
simulator/                native LVGL desktop simulation and mocks
config/                   sample config and schema
scripts/                  build/release tooling
 tests/                   unit, UI, integration, HIL test assets
 docs/                    requirements, ADRs, setup, operations
```

## Delivery milestones
- M0: hardware bring-up LCD/touch/rotation, network coprocessor, mic/camera discovery, heap baseline, OTA A/B proof. Validate constraints before committing to streaming.
- M1: LVGL theme, navigation, responsive lockscreen/Home, deterministic fixtures, screenshot tests, touch mapping, state machine.
- M2: HA authentication/provisioning, reconnect, state sync, floors/areas, capability-based lighting, switches, scenes.
- M3: energy, calendar selection, cloud wallpapers/cache, time-based dimming and presence fallback.
- M4: radio browse/search/favorites/artwork, Spotify capabilities, room-scoped media, transfers, volume popups, external TTS audio.
- M5: alarm/PIN, Assist microphone pipeline, Ring snapshots and single stream POC; privacy safeguards.
- M6: secure signed release pipeline, automatic installation, rollback, migration, soak and performance tests; deployment and recovery guide.

## Definition of done
All applicable acceptance checks in TESTPLAN pass; actual test output attached. No hardcoded production entity IDs, PINs, passwords or fake data. Firmware fits target OTA slot, internal SRAM and PSRAM measured. Build reproducible, dependencies pinned, setup instructions complete, failed network states explicit, security and privacy controls verified. Open issues and hardware-dependent gaps clearly disclosed.
