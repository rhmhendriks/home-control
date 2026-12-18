# Home Control Center — Firmware (ESP32-P4)

> [!CAUTION]
> **ALPHA SOFTWARE — USE AT YOUR OWN RISK / GEBRUIK OP EIGEN RISICO**
>
> Dit project verkeert in een **vroege alpha-fase** en wordt actief ontwikkeld. Functies, API's en partitietabellen kunnen zonder vooraankondiging wijzigen.
> Het flashen van firmware en aanpassen van partitietabellen op hardware brengt risico's met zich mee. De auteur is **niet verantwoordelijk of aansprakelijk** voor eventuele schade aan hardware, gegevensverlies, onjuiste energie-/schakelweergave of andere problemen die voortvloeien uit het gebruik van deze software. Maak altijd eerst een volledige flash-backup van je apparaat voordat je begint.
>
> *This project is in early **Alpha**. Software and firmware are provided "AS IS", without warranty of any kind. The author accepts no liability for bricked hardware, misconfigurations, or any issues resulting from use.*

Zelfstandige **ESP-IDF v6.1 / C++ / LVGL 9** wandpaneel-firmware voor het 10,1-inch **Guition JC8012P4A1** display (ESP32-P4 + ESP32-C6). Ontworpen om 100% generiek samen te werken met de bijbehorende Home Assistant HACS-integratie: **[home-control-ha](https://github.com/rhmhendriks/home-control-ha)**.

## Functies

- **Eerste-opstartwizard op het scherm**: wifi-scanner, Home Assistant URL (`http`/`https`, TLS 1.3), 8-tekens eenmalige koppelcode en profielkeuze.
- **HomeWizard-stijl Rustscherm (Ambient)**: grote live energie-cirkel met instelbaar doel (kleurt groen bij teruglevering, met `↑/↓` dagtotalen), optionele zonne-productie sub-cirkel met stippellijn, tot 5 extra cirkels met eigen doelen/kleuren, 4 layouts (portret & landschap), 2 favoriete apparaten en actieve lockscreen mediabalk.
- **Startscherm (Home)**: automatisch op basis van je Home Assistant Area — top widgets, mediaspeler met cover art, scènes, verlichting (dimmen, kleurtemperatuur in Kelvin, RGB), schakelaars en overige apparaten.
- **Energie-dashboard**: exacte 5-knoops HA Energieverdeling met geanimeerde energiestromen (`Nu / Vandaag / Week / Maand / Jaar`) en overzicht van alle energiemeters met favorieten.
- **Media-bediening**: Radio Browser (favorieten met logo's + doorzoekbare zenderlijst per land met paginering), Spotify playlists (Spotify Connect & Spotcast), speler-keuze en volumepopups.
- **Draadloze OTA-updates met automatische rollback**: dual-OTA (`ota_0` + `ota_1`), SHA-256 verificatie via Home Assistant als lokale proxy, en hardware rollback als een nieuwe versie niet kan opstarten of verbinden.

## Eerste installatie (éénmalig via USB)

Voor draadloze OTA-updates is éénmalig het flashen van bootloader, dual-OTA partitietabel (`partitions.csv`) en de initiële firmware via USB vereist. Daarna verlopen alle updates draadloos via het **Home Control** zijmenu in Home Assistant.

```sh
# Vanuit firmware/ met ESP-IDF v6.1 actief:
idf.py build
idf.py -p <PORT> flash
```

Vooraf gecompileerde binaries (`home_control.bin` + SHA-256) zijn beschikbaar bij de [GitHub Releases](https://github.com/rhmhendriks/home-control/releases).

## Structuur

- `firmware/` — ESP-IDF v6.1 project (`partitions.csv` met dual-OTA, `main/` C++/LVGL 9 UI & netwerk/OTA-services).
- `docs/` — Functioneel/technisch ontwerp ([`ONTWERP.md`](docs/ONTWERP.md)), testplan ([`TESTPLAN.md`](docs/TESTPLAN.md)) en hardware-herstelprocedure ([`HARDWARE-POC.md`](docs/HARDWARE-POC.md)).
- `prototype/` — Interactieve browsermockup als UX-referentie.
- `tests/` — Host-unittests voor firmwaremodules (`navigation`, `panel_protocol`).

## Host-tests

```sh
clang -c firmware/managed_components/espressif__cjson/cJSON/cJSON.c -o /tmp/cJSON.o
clang++ -std=c++17 -Wall -Wextra -Werror \
  -Ifirmware/main -Ifirmware/managed_components/espressif__cjson/cJSON \
  tests/firmware/test_protocol.cpp firmware/main/panel_protocol.cpp /tmp/cJSON.o \
  -o /tmp/test_protocol && /tmp/test_protocol
```
