# clock: Rainbow Clock

A fun dial clock for kids on an ESP32-C3 Super Mini and a 240×240 round GC9A01 display. It uses the same hardware and wiring as `statusled`.

- **Dial:** a rainbow ring with one candy-colored wedge per hour. The current hour's wedge turns white. The hour hand is pink, the minute hand blue, and the orange second hand sweeps smoothly with a heart on the end. A smiley sits in the middle.
- **Day and night:** from 7 am to 7 pm the face is cream with a spinning, smiling sun. From 7 pm to 7 am it turns into a dark night sky with a moon and twinkling stars.
- **Digital flip:** every 30 seconds the clock flips over like a card and shows a big digital clock for 8 seconds (at :22–:29 and :52–:59). This screen also shows the day, the date, AM/PM, a greeting ("Good morning!", "Sweet dreams!") and a rainbow ring that fills up as the seconds pass.

The time comes from the internet (NTP) over WiFi and re-syncs about once an hour, so daylight saving is handled automatically.

| Dial (night) | Digital |
|---|---|
| ![Dial](screenshots/analog.png) | ![Digital](screenshots/digital.png) |

## Setup

1. `cp secrets.h.example secrets.h` and fill in your WiFi details (2.4 GHz only).
2. Board: **ESP32C3 Dev Module**, **USB CDC On Boot: Enabled**.
3. Libraries: **LovyanGFX**.
4. Upload.

## Settings (top of `clock.ino`)

| Setting | Default |
|---|---|
| `TZ_INFO` | US Central (`CST6CDT,M3.2.0,M11.1.0`) |
| `ANALOG_SECONDS` | 22 (dial for 22 s, then digital for 8 s, in each 30 s block) |
| `NIGHT_START_HOUR` / `NIGHT_END_HOUR` | 19 / 7 |
| `USE_24_HOUR` | false |

## Screenshots

The board can send its own screen over USB. Close the Arduino IDE Serial Monitor, then run:

```powershell
powershell -ExecutionPolicy Bypass -File tools\screenshot.ps1 -Port COM3
```

This writes `screenshots/analog.png` and `screenshots/digital.png` (it needs Node.js). It works by sending `a` or `d` over serial; the board replies with the raw frame.

## Notes

The screen is drawn in two half-height strips, because a full-screen 16-bit buffer (115 KB) doesn't fit in one block of RAM alongside WiFi.

The backlight is wired straight to 3V3, so the screen can't be dimmed at night in software. If you want that, wire BL to a GPIO pin instead.
