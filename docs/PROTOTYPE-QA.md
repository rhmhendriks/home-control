# Prototype validation

- `node --check prototype/app.js`: passed.
- Chromium / Playwright smoke tests: passed, no JavaScript page errors. Tested initial agenda, icon-only navigation, local media, volume popup, portrait rotation, floor and room filtering, light settings, Spotify source selection and transfer to another speaker.
- Ambient layout checked at landscape width 1280 and portrait width 650: no vertical overflow with/without media; gauge width decreased from 239 to 182 px in landscape and 198 to 159 px in portrait.
- Screenshots visually checked for active media in both orientations.
- Test uses injected local assets because file:// navigation was blocked by the test environment. Opening directly in the user's browser was not independently tested.
- To rerun: install Playwright (`python -m pip install playwright` then `python -m playwright install chromium`), run `python tests/test_browser.py`. Optionally set CHROMIUM_PATH to an installed Chromium binary.
- This is not hardware or HA integration validation. Actual idle/presence detection, cloud photos, voice, playback, live camera, OTA and persistent settings remain firmware implementation tasks. The preview has manual simulation controls and sample data.
