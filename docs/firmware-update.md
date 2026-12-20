---
title: Espframe Firmware Updates
description: Configure Espframe over-the-air and HTTP firmware updates from GitHub, including auto-update, check frequency, and manual checks.
---

# Espframe Firmware Updates

OTA and HTTP updates from GitHub. A frame flashed from a fork's install page checks that fork's own manifest, which the fork's release workflow publishes to GitHub Pages: `https://<owner>.github.io/<repo>/manifest.json` for the original 10" build, and `https://<owner>.github.io/<repo>/manifest-guition-esp32-p4-jc8012p4a1-v3.json` for the v3 chip build. Each lists a single build: both are ESP32-P4, ESPHome installs the first build whose chip family matches, and neither build boots on the other's chip. A frame from the install page whose saved manifest URL names the other build's manifest (from a restored backup, say) is moved back onto its own at boot, as is a local build given one of the fork's manifest URLs. Releases from anyone else's fork, including the one you forked from, never reach it. A local build has no manifest URL, so it never checks for updates unless you set one (the README's `FIRMWARE_MANIFEST_URL`, or **Stable Manifest URL** below). Controls: device web UI at `http://<device-ip>/` under **Firmware** (and in Home Assistant).

During OTA updates, Espframe keeps the current backlight state while the update starts. After the update, or any other restart, the screen comes back on. The only exception is the screen schedule: if the restart happens during the schedule's off hours, the screen stays off until the schedule turns it on. A screen put to sleep by hand, from Home Assistant or with the 3-second hold, does not stay asleep through a restart.

While an update downloads, the slideshow stops fetching photos so the download has enough memory, and the current photo stays on screen. If the install fails, the slideshow starts again. If you started the install from the **Firmware** card, it shows **Install failed – try again**, with the **Install** button ready for another attempt.

<!-- ESPFRAME:SETTINGS_TABLE firmware_controls START -->
| Control | Type | Default | Description |
|---------|------|---------|-------------|
| **Auto Update** | Switch | On | Check at selected frequency and install when available |
| **Update Frequency** | Select | Daily | Hourly, Daily, Weekly, or Monthly |
| **Stable Manifest URL** | Text | Device default | Advanced: custom stable update manifest |
<!-- ESPFRAME:SETTINGS_TABLE firmware_controls END -->

| Status or action | Type | Description |
|------------------|------|-------------|
| **Version** | Text sensor | Installed version |
| **Check for Update** | Button | Check stable firmware; does not install |

**Check for Update** only checks for updates; it does not install. To install, use the **Install** button that appears when a stable update is available, or turn on **Auto Update** so the device installs at the selected frequency. With **Auto Update** on, the frame also checks about 2 minutes after every restart, so unplugging it and plugging it back in installs a waiting update.


## ESP32-C6 Wi-Fi Coprocessor Updates

The 10-inch ESP32-P4 frame also exposes separate controls in the WiFi section for the ESP32-C6 Wi-Fi coprocessor firmware. These use ESPHome's hosted ESP32-C6 firmware manifest, not the Espframe display firmware manifest.

| Status or action | Type | Description |
|------------------|------|-------------|
| **ESP32-C6: Update Available** | Text sensor | Shows whether the coprocessor firmware is up to date |
| **ESP32-C6: Current Firmware** | Text sensor | Installed ESP32-C6 firmware version |
| **ESP32-C6: Available Firmware** | Text sensor | Latest compatible ESP32-C6 firmware version |
| **Firmware ESP32-C6: Check for Update** | Button | Check for a coprocessor firmware update |
| **Firmware ESP32-C6: Install Update** | Button | Install the available coprocessor firmware update |

Advanced users can point the stable manifest URL at another ESP-Web-Tools style manifest. Use a full http:// or https:// URL. Firmware downloads then follow the paths declared by that manifest.
