# ESP32-S3 Wi-Fi Observatory

Firmware for observing nearby Wi-Fi access points from an ESP32-S3 board.

## Current Version

v0.2.0

## Features

- Scans nearby Wi-Fi access points in station mode.
- Uses BSSID as the unique access-point identity.
- Prints SSID, BSSID, RSSI, primary channel, secondary channel width, PHY modes, security mode, seen count, RSSI average, and RSSI stability.
- Keeps fixed-size RSSI history for each tracked BSSID.
- Detects events between scans:
  - new BSSID;
  - disappeared BSSID;
  - channel change;
  - security mode change;
  - sharp RSSI jump;
  - new BSSID for an already known SSID;
  - multiple current BSSIDs using the same SSID.
- Computes per-channel analysis:
  - AP count;
  - strongest signal;
  - wide-channel count;
  - interference estimate;
  - stability estimate;
  - GOOD / FAIR / POOR rating;
  - recommended channel.

## Build And Flash

Use an ESP-IDF PowerShell where `idf.py` already works:

```powershell
idf.py set-target esp32s3
idf.py -p COM10 flash monitor
```

If the monitor still shows an older program, clean the build first:

```powershell
idf.py fullclean
idf.py set-target esp32s3
idf.py -p COM10 flash monitor
```

## Main Files

- `main/wifi_observatory_main.c` - ESP-IDF startup, Wi-Fi scan loop, output orchestration.
- `main/observatory_types.h` - shared model types and limits.
- `main/observed_ap.c` - conversion from `wifi_ap_record_t` to project-owned `observed_ap_t`.
- `main/rssi_history.c` - fixed-size RSSI ring buffer.
- `main/event_detector.c` - BSSID history and scan-to-scan event detection.
- `main/channel_analysis.c` - channel load, stability, rating, and recommendation.
