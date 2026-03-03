# OTA Update from GitHub Releases (ESP32)

This project runs on ESP32 and performs HTTPS OTA firmware updates from a GitHub Releases binary.

## Features

- Periodic OTA check every 10 seconds.
- Downloads firmware via HTTPS with redirect support.
- Retry logic (`MAX_RETRY_ATTEMPTS`) for transient failures.
- Firmware size validation (`MIN_FIRMWARE_SIZE`, `MAX_FIRMWARE_SIZE`).
- Update state persistence using `Preferences`.
- Boot failure tracking and safe-mode behavior.
- Basic progress logging over Serial.

## Hardware / Software

- ESP32 development board (`esp32dev` in PlatformIO).
- PlatformIO + Arduino framework.
- Serial monitor at `115200` baud.

## Project Structure

- `src/main.cpp`: OTA logic, Wi-Fi handling, update state tracking.
- `platformio.ini`: target board and build environment.

## Configuration

Set values in `platformio.ini` (recommended):

```ini
build_flags =
	-D WIFI_SSID=\"YOUR_WIFI_SSID\"
	-D WIFI_PASSWORD=\"YOUR_WIFI_PASSWORD\"
	-D FIRMWARE_URL=\"https://github.com/<owner>/<repo>/releases/download/<tag>/<firmware>.bin\"
```

You can still compile without these flags because `src/main.cpp` includes fallback defaults.

Also adjust safety constants if needed:

- `MAX_RETRY_ATTEMPTS`
- `WIFI_TIMEOUT`
- `HTTP_TIMEOUT`
- `MIN_FIRMWARE_SIZE`
- `MAX_FIRMWARE_SIZE`
- `MAX_BOOT_FAILURES`

## Build and Flash

From the project root:

```bash
pio run
pio run -t upload
pio device monitor -b 115200
```

## OTA Flow

1. Device boots and initializes persistent OTA state.
2. Boot counter increments; repeated failures trigger safe mode behavior.
3. Device connects to Wi-Fi.
4. In `loop()`, OTA check runs every 10 seconds.
5. Firmware is requested from GitHub Releases over HTTPS.
6. Binary size is validated.
7. Firmware stream is written using `Update.write()`.
8. On successful finalize (`Update.end(true)`), state is saved and device restarts.

## Notes

- HTTPS certificate verification is currently disabled via `client.setInsecure()`.
- Ensure the release asset is a valid ESP32 `.bin` built for this target.
- Current code checks one fixed URL; it does not compare semantic versions.

## Troubleshooting

- **Wi-Fi connection fails**: verify SSID/password and signal strength.
- **HTTP errors (404/403)**: confirm release URL and asset visibility.
- **Update aborted / not enough space**: verify partition layout and firmware size.
- **Repeated boot failures**: inspect Serial logs and reset/update the flashed firmware.