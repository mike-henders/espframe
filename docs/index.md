---
title: Espframe for Immich – ESP32 Digital Photo Frame
titleTemplate: :title
description: Build a standalone Immich digital photo frame on a Guition ESP32-P4 touchscreen with ESPHome. No hub, cloud, or extra software required.
---

# Espframe for Immich

**Espframe** is a standalone Immich digital photo frame for a supported Guition ESP32-P4 touchscreen. It turns an ESP32 photo frame into a private, self-hosted photo frame that displays your [Immich](https://immich.app/) library directly from your own server.

The firmware runs on ESP32-P4 hardware with [ESPHome](https://esphome.io/) and connects to Immich over HTTP or HTTPS. It does not need Home Assistant, a cloud account, or a separate bridge service.

<img src="public/espframe.png" alt="Espframe displaying Immich photos on a Guition ESP32-P4 touchscreen" style="max-width: 100%; border-radius: 8px; margin: 1.5rem 0;" />

## Features

- **Photo Sources** — Show all photos, favorites only, specific albums, specific people, specific tags, "on this day" memories, or photos within a date range.
- **Display Tone Adjustment** — Adjust colour temperature so the panel looks right (e.g. warm the image if it’s too blue).
- **Night Tone** — Automatically adjust screen tone between sunset and sunrise.
- **Screen Scheduling** — Schedule when to turn off the display; set daytime and night-time brightness levels separately.
- **Portrait Pairing** — Automatically pairs portrait photos taken on the same day for a side-by-side display that fills the screen edge-to-edge. Without a same-day partner, another portrait from the slideshow's photos is used.
- **Accent Color Fill** — Replaces black letterbox bars with a muted color sampled from the photo itself.
- **Clock Overlay** — Displays the current time over your photos when enabled in settings.
- **No Hub Required** — Connects directly to your Immich server over HTTP or HTTPS — no Home Assistant, cloud service, or extra software needed.

## Where to Buy

| Model | Panel | Stand |
|-------|-------|-------|
| Guition ESP32-P4 10" `JC8012P4A1` | [AliExpress](https://s.click.aliexpress.com/e/_c4LLo3rH) | [MakerWorld](https://makerworld.com/en/models/2490049-guition-p4-10inch-screen-stand#profileId-2736046) |

The same board is also sold as the **"10.1-inch ESP32P4 development board supports Xiaozhi ESP32 C6 capacitive touch screen"** ([AliExpress](https://www.aliexpress.com/item/1005009147577522.html)), panel `JC8012P4A1C_I_W_Y`. It has the same JD9365 MIPI-DSI panel, GSL3680 touch, ESP32-C6 WiFi co-processor and pinout, so use the `JC8012P4A1` firmware. Its ESP32-C6 WiFi module has no built-in antenna, so make sure the included external antenna is clipped onto the C6 module's U.FL connector — without it, WiFi signal is too weak to connect.

## Support This Project

If you find this project useful, consider buying me a coffee to support ongoing development!

<a href="https://www.buymeacoffee.com/jtenniswood">
  <img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me A Coffee" height="60" style="border-radius:999px;" />
</a>
