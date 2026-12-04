# esp32-mqttui

Real-time MQTT monitoring TUI and Web UI for the **LilyGO TTGO T-Display / TENSTAR ESP32** (`ESP32-D0WDQ6`, 16 MB flash, 135×240 ST7789 IPS TFT), inspired by `mqttui.js`.

---

## Screenshots

| Status Page | Closed-Loop Power | Trailer Main | Mountain Power | 1-Wire Temps |
| :---: | :---: | :---: | :---: | :---: |
| ![Status](docs/screenshots/tft_status.png) | ![pvN](docs/screenshots/tft_pvn.png) | ![Trailer](docs/screenshots/tft_trailer.png) | ![Mountain](docs/screenshots/tft_mountain_power.png) | ![1-Wire](docs/screenshots/tft_w1_temps.png) |

### Web UI
![Web UI](docs/screenshots/webui.png)

---

## Features

* **Portrait Tile UI (`135×240`):** Flicker-free `TFT_eSprite` rendering with 12 rows per page, sub-paging for larger tiles, threshold color coding, and blinking alerts.
* **Exact & Wildcard (`+` / `=`) Topic Routing:** Supports dotted JSON paths, recursive nested property lookup, `-` sign inversion, `printf` formatting/unit suffixes, and dynamically sorted wildcard rows.
* **Ordered Endpoint Failover + TLS-PSK:** Each broker supports an ordered `endpoints` list (e.g., local LAN → overlay → external `host:8883` with `tls: true` using `WiFiClientSecure::setPreSharedKey()` and `/psk.json`).
* **Web UI (`http://<device-ip>/`):**
  * **Tiles tab:** Edit each tile's topic, JSON paths, formats, and thresholds individually; reorder/add/delete tiles; jump the physical display to any tile (**Show on Display**); live values & expanded wildcard rows (auto-pauses polling when the browser tab is hidden).
  * **Brokers / Thresholds / JSON & OTA tabs:** Edit failover endpoints & subscriptions, edit threshold rules, import/export `config.json`, reboot remotely, or flash firmware/LittleFS via `/update`.
* **Persistent Display Controls (NVS):**
  * 12-bit `1 kHz` gamma-corrected PWM backlight (`0%`–`100%`) via Web UI slider or physical buttons.
  * 180° screen rotation (`flip`) via Web UI checkbox or physical button.
* **On-Screen OTA Progress Bar:** Displays percentage, progress bar, and KB transferred during `/update` firmware or LittleFS flashes.
* **Supply / Battery Voltage (`Vusb` / `Vbat`):** Reads `GPIO 34` (16-sample eFuse-calibrated average × 2, with `+0.40 V` USB diode-drop compensation when `rawV > 4.30 V`, labeled `Vusb` on USB and `Vbat` on battery).

---

## Hardware & Button Controls

| Pin | Function |
| :--- | :--- |
| `GPIO 19, 18, 5, 16, 23` | ST7789 SPI display (`MOSI, SCLK, CS, DC, RST`) |
| `GPIO 4` | Backlight PWM (`LEDC` 12-bit @ 1 kHz) |
| `GPIO 0` (`S1`) | Front button 1 |
| `GPIO 35` (`S2`) | Front button 2 |
| `GPIO 34` | `Vbat` / USB rail ADC (2× divider) |

### Controls (`S1` / `S2` stay fixed regardless of 180° flip)

* **Normal Tile View:**
  * `S1` (short): Previous tile / sub-page
  * `S2` (short): Next tile / sub-page
  * `S1` (hold >650 ms): Toggle 5-second Auto-Cycle
  * `S2` (hold >650 ms): Open Status / Device Info page
* **Status Page (`1/2:Dim H1:Flip H2:Ex`):**
  * `S1` (short): Brightness `-10%`
  * `S2` (short): Brightness `+10%`
  * `S1` (hold >650 ms): Flip screen 180°
  * `S2` (hold >650 ms): Exit Status page

> [!NOTE]
> The onboard **TP4054** charger supports **1S 3.7 V (4.2 V max) Li-Ion / LiPo** cells on the JST connector (use a protected cell and verify `+`/`-` polarity). Do **not** connect a 3.2 V LiFePO4 cell directly.

---

## Configuration & Secrets

`.gitignore` excludes `data/config.json`, `data/psk.json`, keys, and certs so network details and credentials stay out of git. Copy `data/config.example.json` → `data/config.json` and `data/psk.example.json` → `data/psk.json` to get started.

* **`data/config.json`** (converted from `mqttui.yaml` via `scripts/yaml_to_json.py`, or edited in the Web UI):
  ```json
  {
    "autoCycleSec": 0,
    "brightness": 100,
    "brokers": [
      {
        "name": "main",
        "endpoints": [
          { "host": "192.168.1.10", "port": 1883, "tls": false },
          { "host": "mqtt.example.com", "port": 8883, "tls": true }
        ],
        "subs": ["sensors/#"]
      }
    ],
    "tiles": [],
    "thresholds": {}
  }
  ```
* **`data/psk.json`** (required for `tls: true` endpoints):
  ```json
  {
    "ident": "esp32-device-id",
    "key": "<64-hex-char-256-bit-psk>"
  }
  ```

---

## Building & Flashing

Requires [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html).

```bash
# Build firmware & LittleFS image
pio run
pio run -t buildfs

# Flash over USB (run uploadfs and upload separately)
pio run -t uploadfs
pio run -t upload

# Flash over HTTP OTA (Origin header required by HTTPUpdateServer)
curl -H "Origin: http://<device-ip>" -F "filesystem=@.pio/build/ttgo-tdisplay/littlefs.bin" http://<device-ip>/update
curl -H "Origin: http://<device-ip>" -F "firmware=@.pio/build/ttgo-tdisplay/firmware.bin" http://<device-ip>/update
```
