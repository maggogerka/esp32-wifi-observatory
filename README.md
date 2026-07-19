# ESP32-S3 Wi-Fi Observatory

Autonomous ESP32-S3 Wi-Fi analysis device with a local browser dashboard.

This tool only observes wireless networks that are within the ESP32-S3 radio
reception range. It cannot discover remote networks outside the local RF
environment and does not scan wired networks.

## Current Version

v0.3.0

## What v0.3.0 Adds

- ESP32-S3 runs in `WIFI_MODE_APSTA`.
- Local WPA2 access point: `WiFi-Observatory-XXXX`, where suffix comes from the board MAC.
- Browser dashboard at `http://192.168.4.1`.
- Embedded HTML, CSS, and JavaScript, no CDN or internet required.
- Versioned JSON API under `/api/v1/`.
- WebSocket update notifications at `/ws`.
- Snapshot state store protected by a FreeRTOS mutex.
- Non-blocking Wi-Fi scanning in a dedicated scanner task.
- Manual scan trigger from GUI or `POST /api/v1/scan`.
- Runtime scan settings through `GET/PUT /api/v1/config`.

## API

- `GET /api/v1/system`
- `GET /api/v1/scan/latest`
- `GET /api/v1/channels`
- `GET /api/v1/history?bssid=AA:BB:CC:DD:EE:FF&limit=60`
- `GET /api/v1/events`
- `POST /api/v1/scan`
- `GET /api/v1/config`
- `PUT /api/v1/config`

## Build And Flash

Use an ESP-IDF PowerShell where `idf.py` works:

```powershell
idf.py set-target esp32s3
idf.py -p COM10 flash monitor
```

If an older firmware still appears:

```powershell
idf.py fullclean
idf.py set-target esp32s3
idf.py -p COM10 flash monitor
```

Then connect to the board AP and open:

```text
http://192.168.4.1
```
<img width="1871" height="980" alt="image" src="https://github.com/user-attachments/assets/37936c44-042b-4360-854b-f0bc36fa68dd" />


## Configuration

Open:

```powershell
idf.py menuconfig
```

Section:

```text
Wi-Fi Observatory configuration
```


Options:

- AP password
- AP channel
- scan interval
- maximum AP records
- hidden networks

The AP password is not stored in `app_main.c`.

## Release Security Note

The repository default AP password is:

```text
observatory1234
```

This is only a lab default so a freshly flashed board is easy to open. Before
using the device outside a controlled workspace, change it in `idf.py
menuconfig` under `Wi-Fi Observatory configuration -> AP password` and rebuild.

The GUI also shows a warning while the default password is active.

Runtime settings changes are protected by the same AP password: the browser
dashboard sends it only when applying settings, and `PUT /api/v1/config` rejects
requests without the `X-Observatory-Admin` header.

## Release Hardening In v0.3.0

- Manual scan requests are de-duplicated with a one-entry scanner command queue.
- Timed-out scans are stopped, stale task notifications are cleared, and the
  Wi-Fi scan result list is released before the next scan may start.
- Runtime config changes wake the scanner task even when automatic scanning was
  previously disabled.
- `PUT /api/v1/config` requires the AP password in `X-Observatory-Admin`.
- BSSID history evicts old, non-pinned entries when the fixed table is full.
- Access-point disappearance is reported only after repeated missed scans or a
  longer absence window.
- Repeated same-SSID timeline noise is suppressed unless the observed group
  size changes.
- The browser dashboard uses WebSocket updates first and falls back to polling
  only when WebSocket is disconnected.
- Channel recommendations are experimental and limited to channels 1-11 for
  safer router compatibility; validate against your router region and actual
  throughput measurements.

## Source Layout

- `main/app_main.c` - bootstraps NVS, scanner, state store, and web server.
- `components/wifi_scanner` - APSTA setup and non-blocking Wi-Fi scans.
- `components/network_analyzer` - AP model, RSSI history, channel analysis helpers.
- `components/observatory_state` - mutex-protected snapshot, tracked BSSIDs, events.
- `components/web_server` - static GUI, JSON API, WebSocket notifications.
- `frontend` - embedded browser UI.
