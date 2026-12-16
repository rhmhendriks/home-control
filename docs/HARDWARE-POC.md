# Hardware-POC — Guition JC8012P4A1

## Vastgesteld op dit exemplaar

- USB-aansluiting op de Mac: `/dev/cu.usbmodem101` (USB Serial/JTAG; nummer kan wijzigen).
- ESP32-P4 revisie 3.2, 400 MHz, 16 MiB flash. Secure Boot en flashversleuteling staan uit.
- De app-header vermeldt `esp_brookesia_demo` 1.0.1, gebouwd met `ESP-IDF v6.0.2-dirty`. De op het scherm getoonde `4.4` is nog niet aan een component gekoppeld.
- De partitietabel staat op `0x9000` en heeft een geldige MD5. Er zijn geen OTA-partities.
- De JD9365-initialisatietabel op flashoffset `0x6B900` bevat de onderscheidende registerwaarden van Guition LCD V2 (onder meer `01=44`, `04=38`, `18=AF`, `1B=AF` in de eerste gebruikerspagina en dezelfde gammawaarden). Gebruik V2 voor de eerste build. Dit is identificatie uit de fabrieksimage, geen fysieke beeld- of touchtest.

| Partitie | Start | Grootte |
|---|---:|---:|
| `nvs` | `0x00B000` | `0x006000` |
| `phy_init` | `0x011000` | `0x001000` |
| `factory` | `0x020000` | `0x700000` |
| `storage` (SPIFFS) | `0x720000` | `0x800000` |

De bestaande P4-flash staat in `../factory-backups/jc8012p4a1-p4-rev3.2-factory-16MiB-2026-12-16.bin`. Twee onafhankelijke USB-uitlezingen van 16.777.216 bytes zijn byte voor byte vergeleken; de controle van het bijbehorende `.sha256`-bestand slaagde. De P4-kopie is geen kopie van de aparte C6-flash. Een herstelkopie kan persoonsgegevens en netwerkinstellingen bevatten; publiceer hem niet bij de broncode of als releasebestand.

## Besluit voor de eerste firmware

Gebruik ESP-IDF/C++ en LVGL 9 met het upstream boardprofiel van [Guition Boards](https://components.espressif.com/components/guition/guition_boards). Gebruik de HTML-demo als referentie voor indeling en bediening. Start op het rustscherm en lever een native LVGL-UI met beide oriëntaties. Home Assistant blijft de bron van waarheid; toon ontbrekende metingen expliciet.

De [Guition Brookesia-demo voor P4 v3.x](https://github.com/guitionofficial/P4-series/tree/master/JC8012P4A1C_I_W_Y/JC8012P4A1C_I_W_Y/1-Demo/P4V3X_demo/IDF_6.0.2/JC8012P4A1C_I_W_Y_NewPanel%28P4V3x%29/esp_brookesia_phone) registreert ingebouwde apps vanuit het firmwareprogramma. Een extra native app vereist ook daar een aangepaste firmware. Zelfstandige firmware kan meteen op het rustscherm starten en heeft geen launcher nodig. ESPHome blijft een vergelijking voor de hardwareproef wanneer het BSP of de netwerkcompatibiliteit tegenvalt.

De eerste app-only-proef op `0x20000` stopte vóór `app_main` met `Illegal instruction` onder de fabrieksbootloader. Met de bijpassende ESP-IDF 6.1.1-bootloader op `0x2000` start het applicatieprogramma wel. De gegenereerde partitietabel was byte-identiek aan de actieve tabel en is niet opnieuw geschreven. Alleen de bootloader- en app-regio’s zijn geschreven.

De seriële uitvoer bevestigt 32 MiB PSRAM op 200 MHz en een geslaagde PSRAM-test. De JD9365 reageerde met ID `93 65 04`. De DSI-driver stelde de gevraagde 70 MHz bij naar 80 MHz en compenseerde de horizontale timing.

De eerste ingeschakelde GSL3680-driver ontving geen antwoord op `E0=88`. De fabrieksdemo gebruikt in plaats daarvan een puls op de resetlijn. De POC neemt die puls over in een gegenereerde buildkopie van de vastgepinde driver en wekt de controller ook vóór de I²C-probe. De 1000 Hz FreeRTOS-tick en 400 kHz I²C-instelling komen uit de fabrieksdemo. Als initialisatie alsnog mislukt, start het rustscherm zonder touch.

De geverifieerd geflashte landschapsbuild is 1.064.160 bytes. Na een seriële reset meldde het bord:

```text
I (1373) esp_psram: SPI SRAM memory test OK
I (1791) jd9365: LCD ID: 93 65 04
I (3067) DEV_LCD_TOUCH_SUB_I2C: Successfully initialized LCD touch: lcd_touch, addr: 0x80
I (3187) Display: event=display_registered width=1280 height=800 touch=ready
I (3209) home_control: event=ui_ready connectivity=offline internal_free=404819 internal_largest=335872 psram_total=33554432 psram_free=24332412
```

De hosttest voor navigatie en inactiviteit en de Chromium-smoketest van de HTML-referentie slaagden. Fysiek zicht op het paneel, touchcoördinaten, portret op het bord en opstarten na een volledige stroomonderbreking zijn nog niet bevestigd.

Voor productie-OTA is een afzonderlijke, gecontroleerde overstap naar twee app-slots nodig. De POC schrijft geen productieconfiguratie en werkt de C6 niet bij.

## Originele P4-flash terugzetten

Gebruik de kopie alleen op het bord waarvan die is gemaakt. Sluit het aan via USB, controleer de actuele seriële poort en verifieer eerst de kopie. Deze procedure overschrijft de volledige P4-flash, inclusief de instellingen, met de inhoud van de kopie. Dit is een herstelprocedure; een volledige restore is tijdens de eerste POC niet uitgevoerd.

```sh
cd "$HOME/Documents/Codedir/Codedir/HA-Scherm/factory-backups"
image=jc8012p4a1-p4-rev3.2-factory-16MiB-2026-12-16.bin
shasum -a 256 -c "$image.sha256" &&
  "$HOME/.local/bin/esptool" --chip esp32p4 --port /dev/cu.usbmodem101 \
    --baud 115200 write-flash 0x0 "$image"
```

## Hardwareacceptatie

1. Noteer het achterlabel, verifieer LCD-profiel en GSL3680-variant; behoud het originele beeld en de originele touch als referentie.
2. Controleer eerste start en autostart na stroomonderbreking, beeld, helderheid en touchhoeken in 1280×800 en 800×1280.
3. Meet PSRAM, interne heap en grootste vrije blok; identificeer C6-firmware, microfoon en eventuele CSI-camera.
4. Test USB-herstel vanaf de gecontroleerde kopie en ontwerp daarna pas de productietabel en A/B-rollbacktest.

Een geslaagde build of seriële opstartmelding bewijst geen correct beeld of touch. Registreer fysieke waarneming apart.
