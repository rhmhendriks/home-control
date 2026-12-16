# Offline first slice

Activate an ESP-IDF **6.1.1** environment, then from this directory run:

```sh
idf.py set-target esp32p4
idf.py bmgr -b jc8012p4a1
idf.py menuconfig
idf.py build
```

In menuconfig verify 16 MiB flash, partition table offset `0x9000`, custom
`partitions.csv`, P4 silicon revision compatibility, and Guition LCD V2 (matched
against the factory image; see [hardware measurements](../docs/HARDWARE-POC.md)). Under
Demo display, select the software rotation angle and required buffer count for
the desired orientation: 90° for landscape (default), 0° for portrait. The
More page does not change rotation at runtime. Inspect the resulting sdkconfig,
partition binary and app size before any deployment. The existing factory slot
is `0x20000`/`0x700000`; no OTA, persistent settings, or NVS erase is implemented.
The original 6.0.2-dirty bootloader failed to start this image after loading it.
Use the matching 6.1.1 bootloader for this POC. Keep the existing partition
table and data partitions. This POC has no HA connection, time source, actual
measurements, or implemented service controls.

Host test (from repository root):

```sh
c++ -std=c++17 -Wall -Wextra -Werror -I firmware/main firmware/main/navigation.cpp tests/firmware/test_navigation.cpp -o /tmp/home-control-test && /tmp/home-control-test
```
