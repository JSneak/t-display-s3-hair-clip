# T-Display-S3 Hair Clip

Wearable animated LED/LCD hair clip firmware for the **LILYGO T-Display-S3** (ESP32-S3, 320×170 ST7789) with a browser-based **Web Serial** controller for updating text, animations, colors, and brightness while plugged in via USB.

## Features

- **6 Smooth Flicker-Free Animations** (60 FPS `TFT_eSprite` double-buffered):
  - `scroll` — Classic marquee scrolling text
  - `flash` — Bold flashing text
  - `rainbow` — Per-character animated rainbow text
  - `pulse` — Smooth breathing / glow fade
  - `bounce` — Bouncing / panning text
  - `sparkle` — Twinkling star sparkles behind your message
- **Web Serial Web Interface (`web/index.html`)**:
  - Plug in via USB-C and open `web/index.html` in Chrome or Edge — no Wi-Fi setup required.
  - Live 320×170 canvas preview, color pickers & themes, speed, text size, brightness, and 180° rotation.
  - Reports firmware version and live battery voltage.
- **Persistent Storage (NVS)**:
  - All settings are saved to ESP32 flash (`Preferences`) so your message and animation resume automatically when unplugged and worn on battery.
- **On-Board Buttons**:
  - **Button 1 (GPIO 0):** Cycle animation mode
  - **Button 2 (GPIO 14):** Flip display 180° (left/right hair-clip orientation)

## Building & Flashing

Requires [PlatformIO](https://platformio.org/).

```bash
pio run -t upload
```

## Using the Web Controller

1. Plug your T-Display-S3 into your computer via USB-C.
2. Open `web/index.html` in **Google Chrome** or **Microsoft Edge** (you can open the file directly or serve it locally, e.g., `python -m http.server` inside `web/`).
3. Click **Connect via USB** and select the ESP32-S3 serial port.
4. Edit your text, animation, colors, speed, size, brightness, or orientation — changes apply live and save automatically to flash.

## Serial JSON Protocol (`115200` baud)

Newline-delimited JSON over USB CDC:

- **Get current config:** `{"cmd":"get"}`
- **Update & save config:**
  ```json
  {"cmd":"set","text":"HELLO WORLD!","mode":"rainbow","fg":"#FF2E97","bg":"#000000","speed":55,"size":2,"brightness":220,"rotation":1}
  ```
- **Ping:** `{"cmd":"ping"}`
