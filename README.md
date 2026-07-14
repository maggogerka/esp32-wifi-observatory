# ESP32-S3 Wi-Fi Observatory

Autonomous ESP32-S3 Wi-Fi analysis device with a local browser dashboard.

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

## Source Layout

- `main/app_main.c` - bootstraps NVS, scanner, state store, and web server.
- `components/wifi_scanner` - APSTA setup and non-blocking Wi-Fi scans.
- `components/network_analyzer` - AP model, RSSI history, channel analysis helpers.
- `components/observatory_state` - mutex-protected snapshot, tracked BSSIDs, events.
- `components/web_server` - static GUI, JSON API, WebSocket notifications.
- `frontend` - embedded browser UI.
