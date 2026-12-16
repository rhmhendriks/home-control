# Home Control Center — Firmware

Zelfstandige ESP-IDF / C++ / LVGL 9 firmware voor het 10,1-inch **Guition JC8012P4A1** wandpaneel (ESP32-P4 + ESP32-C6).

De bijbehorende Home Assistant-integratie (HACS) staat in een eigen repository: `home-control-ha`.

## Structuur

- `firmware/` — ESP-IDF v6.1.1 project (eerste-opstartwizard met wifi-scanner, Home Assistant koppeling, Home-startscherm en rustscherm). Zie [`firmware/README.md`](firmware/README.md).
- `docs/` — Functioneel/technisch ontwerp ([`ONTWERP.md`](docs/ONTWERP.md)), testplan ([`TESTPLAN.md`](docs/TESTPLAN.md)) en hardware-POC & herstelprocedure ([`HARDWARE-POC.md`](docs/HARDWARE-POC.md)).
- `prototype/` — Interactieve browsermockup als UX-referentie.
- `tests/` — Host-unittests voor firmwaremodules (`navigation`, `panel_protocol`) en browser-smoketest.

## Host-tests

```sh
clang++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/main \
  firmware/main/navigation.cpp tests/firmware/test_navigation.cpp -o /tmp/test_nav && /tmp/test_nav
```
