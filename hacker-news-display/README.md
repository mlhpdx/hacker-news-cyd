# Hacker News for Cheap Yellow Display (CYD)

Real-time Hacker News comment viewer for ESP32-based "Cheap Yellow Display" devices. Displays the latest HN comments as they're posted, streamed over UDP through a WireGuard VPN tunnel.

![CYD Display](https://img.shields.io/badge/ESP32-CYD-orange) ![WireGuard](https://img.shields.io/badge/VPN-WireGuard-blue) ![LVGL](https://img.shields.io/badge/GUI-LVGL_9.3-purple)

## 🖥️ What It Does

This ESP32 firmware:
- Connects to your WiFi network
- Establishes a WireGuard VPN tunnel
- Syncs time via NTP over the VPN tunnel
- Polls CoAP metadata batches of up to 20 IDs and Unix timestamps
- Prefetches one item's content ahead and holds it until its scheduled display time
- Shows a scannable QR code for the public repository when anywhere in the orange header is touched
- Uses timestamp differences for cadence, speeding up as the queue grows with a one-second catch-up minimum
- Sends an empty CoAP ping after 15 seconds without other outbound traffic to keep NAT open
- Auto-adjusts screen brightness based on ambient light

## 📺 Hardware Requirements

### Cheap Yellow Display (CYD)

The "CYD" is an ESP32-based development board with:
- **ESP32-2432S028R** module
- **2.8" TFT LCD** (320x240 resolution, ILI9341 driver)
- **Resistive touchscreen** (XPT2046 controller)
- **Light sensor** (LDR for auto-brightness)
- **USB-C** programming port
- **Onboard RGB LED**

Purchase from: AliExpress, Amazon, or other electronics suppliers (~$15-20)

### Pinout Configuration

The firmware uses the following pins (standard CYD pinout):

```
TFT Display (ILI9341):
- CS:   15
- DC:   2
- RST:  (not used, tied to 3.3V)
- MOSI: 13
- MISO: 12
- CLK:  14
- BL:   21 (backlight, PWM controlled)

Touchscreen (XPT2046):
- CS:   33
- IRQ:  36
- MOSI: 32
- MISO: 39
- CLK:  25

Light Sensor:
- LDR:  34 (analog input)
```

## 🚀 Getting Started

### Prerequisites

1. **PlatformIO** - [Install PlatformIO IDE](https://platformio.org/install/ide) or CLI
2. **CYD Hardware** - ESP32-2432S028R development board
3. **WiFi Network** - 2.4GHz WiFi with internet access
4. **WireGuard Server** - Proxylity UDP Gateway subscription (for backend integration)
5. **Backend** - Deploy the companion Lambda function (see [../hacker-news-backend/README.md](../hacker-news-backend/README.md))

### Installation

#### 0. Clone the Repo

```bash
git clone https://github.com/mlhpdx/hacker-news-cyd
cd hacker-news-cyd
```

#### 1. Deploy the Backend

See the backend [README.md](../hacker-news-backend/README.md) for details.  Be sure to capture the keys, and the output from the stack since you'll need then for confuring the display, below.

#### 2. Open Project and Configure Settings

Open in PlatformIO IDE (VS Code with PlatformIO extension) or use CLI.
Then edit `data/config.txt` with your credentials:

```ini
# WiFi credentials
ssid_name: YourNetworkName
ssid_psk: YourWiFiPassword

# WireGuard configuration (from backend deployment)
wg_private_key: <your-device-private-key>
wg_peer_public_key: <server-public-key>
wg_peer_endpoint: <listener domain>
wg_peer_port: <listener port>
```

#### 3. Upload Filesystem (Config)

```bash
# Upload config.txt to device LittleFS
pio run --target uploadfs
```

This uploads the `data/` folder contents to the ESP32's LittleFS filesystem.

#### 4. Build and Upload Firmware

```bash
# Compile and upload firmware
pio run --target upload

# Monitor serial output
pio device monitor
```

Or use the PlatformIO IDE buttons: ✓ Build → → Upload → 🔌 Monitor

## 📋 Dependencies

Defined in [platformio.ini](platformio.ini):

```ini
lib_deps = 
  lvgl/lvgl@^9.3.0                          # GUI library
  bodmer/TFT_eSPI@^2.5.43                   # Display driver
  https://github.com/PaulStoffregen/XPT2046_Touchscreen.git#v1.4
  https://github.com/JULITHCH/arduino-wireguard.git#4d214e7c38a516fe3133eef8404aee7b35a1a504
  bblanchon/ArduinoJson@^7.4.2              # Metadata parsing
```

### LVGL Configuration

The repository includes [include/lv_conf.h](include/lv_conf.h) for LVGL 9. PlatformIO adds the directory to the include path, so no copying into the installed library is needed. It enables RGB565, the TFT_eSPI driver and Montserrat 16, with a 32 KiB LVGL memory pool. Unused widgets are disabled and link-time optimization is enabled to fit the default application partition.

### TFT_eSPI Configuration

PlatformIO configures TFT_eSPI for the documented ILI9341 CYD pinout in `platformio.ini`; no library file edits are needed. Adjust the build flags for a different display.

The project uses pioarduino 55.03.37 (Arduino 3.3.7) and a pinned WireGuard fork. It resolves the endpoint before initializing the fork's lwIP interface under the TCP/IP core lock, then waits for a peer handshake before starting UDP. A successful build alone does not verify display pins or live WireGuard/NAT behavior.

## 🔧 Configuration Details

### WiFi Settings

```cpp
String ssid = "YourNetwork";
String psk = "YourPassword";
```

The device connects to 2.4GHz WiFi on boot. It will retry indefinitely if connection fails.

### WireGuard Settings

```cpp
String wg_private_key = "...";               // Device private key
IPAddress wg_local_vpn_ip(10, 0, 0, 2);     // Device VPN IP
int local_vpn_port = 10101;                  // Local UDP port

String wg_peer_public_key = "...";          // Server public key
String wg_peer_endpoint = "server.com";      // Server address
int wg_peer_port = 1234;                     // Server WireGuard port
```

### Backend Settings

```cpp
IPAddress remote_vpn_ip(10, 10, 10, 10);    // Lambda VPN IP
int remote_vpn_port = 1010;                  // Lambda UDP port
constexpr unsigned long POLL_INTERVAL_MS = 10000;  // Metadata poll interval
constexpr unsigned long KEEPALIVE_INTERVAL_MS = 15000;
```

Feel free to modify these to your needs. The `wg_local_vpn_ip` in particular may need adjusted if you're actuall on a `10.../16` network.

## 🎨 How It Works

### State Machine

The firmware progresses through connection states:

```mermaid
stateDiagram-v2
    [*] --> STATE_INIT
    STATE_INIT --> STATE_WIFI_BEGIN: Start WiFi
    STATE_WIFI_BEGIN --> STATE_WIFI_CONNECTED: Connected
    STATE_WIFI_CONNECTED --> STATE_TIME_CONFIG: Configure NTP
    STATE_TIME_CONFIG --> STATE_TIME_CONFIGURED: Time synced
    STATE_TIME_CONFIGURED --> STATE_WIREGUARD_BEGIN: Start VPN
    STATE_WIREGUARD_BEGIN --> STATE_WIREGUARD_CONNECTED: VPN up
    STATE_WIREGUARD_CONNECTED --> STATE_UDP_BEGIN: Start UDP
    STATE_UDP_BEGIN --> STATE_UDP_CONNECTED: UDP ready
    STATE_UDP_CONNECTED --> STATE_READY: Ready!
    STATE_READY --> STATE_READY: Running
```

### Main Loop

Once the backlight is initialized, the main loop reads the LDR and adjusts brightness independently of WiFi or VPN connection state. In `STATE_READY`, the device:

1. **Receives UDP** - Checks for incoming packets from backend
2. **Services CoAP** - Retries outstanding GETs, prefetches content, fills the metadata queue, and sends idle keepalives
3. **Syncs Time** - Every 15 minutes, updates via NTP

```cpp
void loop() {
  if (backlight_initialized) adjust_brightness();
  lv_task_handler();  // Process GUI events
  
  switch (state) {
    case STATE_READY:
      receive_udp();
      service_coap();
      if (millis() - last_ntp_sync > ntp_sync_interval) {
        synchronize_time();
      }
      break;
    // ... other states ...
  }
}
```

### CoAP protocol and playback

- `GET /items?since=0` starts at the latest HN item. Subsequent requests use the last validated metadata `next` cursor.
- JSON replies contain `items` (`id`/`time` pairs), `next`, and `more`. All item types, including comments, are eligible.
- A 40-entry RAM queue accepts complete batches of at most 20 entries. Metadata is polled every ten seconds when there is room; `more=true` permits immediate continuation while room remains.
- `GET /items/<id>` fetches plain-text content for the queue head one item ahead. The firmware holds it until that item's scheduled display time; bodies consisting only of `[delayed]`, `[dead]`, or `[flagged]` are skipped immediately, ignoring the backend's `*username*` author line and surrounding whitespace.
- With one item queued, the interval is `max(2 seconds, next.time - previous.time)`, measured from the preceding actual display. Each additional queued item adds 0.1x playback speed, up to 4x at 31 queued items. Divide the normal interval by that speed, with a one-second minimum during catch-up. Playback slows back toward normal as the queue drains; ordinary posts are not skipped, and placeholders do not consume a display interval.
- Network delays can still lengthen intervals, and sustained arrivals faster than the one-second minimum plus fetch time can still build a backlog. Serial `Playback` messages report queue depth and the selected delay. Very long timestamp gaps saturate at about 49 days before speed adjustment; equal or decreasing timestamps use the normal two-second interval before adjustment.
- Confirmable requests use a four-byte token and up to four retransmissions with exponential backoff starting at a randomized 2-3 seconds. Exhausted exchanges and errors retry after ten seconds without dropping entries.
- Idle keepalives are empty CON messages; RST replies indicate transport reachability without fetching HN. Quiet periods do not restart the UDP socket.
- Unexpected source endpoints, oversized/truncated messages, unmatched tokens, unsupported options and invalid payloads are rejected. The complete response must fit a 1024-byte receive buffer.

This is polling, not Observe. Queue/cursor state survives transport retries in RAM but is not written to flash; rebooting starts at the latest item. A sustained arrival rate faster than playback can still build a backlog.

Deploy matching backend and firmware versions: the previous four-byte protocol is incompatible. See [backend resources](../hacker-news-backend/README.md#coap-resources).

### Display Layout

```
┌─────────────────────────────┐
│ Hacker News       [QR][Y18] │ ← Header and Icons
│┌───────────────────────────┐│
││ This is the comment text  ││
││ displayed in the scrollable│ ← Scrollable text area
││ container. Users can touch││
││ to scroll through longer  ││
││ comments...               ││
│└───────────────────────────┘│
│ 14:32:15                    │ ← Current time
└─────────────────────────────┘
```

The Y18 logo is displayed from `y18.c`. Touch anywhere in the orange header, including the title or either icon, to show a QR code for the public GitHub repository; tap the QR screen to return. LVGL generates the QR code in memory, so it does not need to be stored in LittleFS.

## 🔍 Troubleshooting

### WiFi Won't Connect

**Symptom:** Stuck at "Connecting to WiFi..."

**Solutions:**
- Verify SSID and password in `config.txt`
- Ensure 2.4GHz WiFi (ESP32 doesn't support 5GHz)
- Check WiFi network allows new devices
- Monitor serial output for error messages

### WireGuard Fails to Connect

**Symptom:** "WireGuard failed to begin"

**Solutions:**
- Verify keys are correct (no extra spaces/newlines)
- Check endpoint address is reachable
- Confirm UDP port is not blocked by firewall
- Ensure peer's public key matches

### No Comments Displayed

**Symptom:** Display shows "..." or old comment

**Solutions:**
- Check backend is deployed and running
- Verify VPN IP addresses match backend config
- Monitor serial output for UDP activity
- Ensure backend has internet access to HN API

### Display Issues

**Symptom:** Garbled screen, wrong colors, or no output

**Solutions:**
- Verify `User_Setup.h` is configured for CYD
- Check TFT_eSPI library version compatibility
- Try inverting display with `tft.invertDisplay(true)`
- Inspect hardware connections (if using custom wiring)

### Build Errors

**Error:** `lv_conf.h: No such file or directory`

**Solution:** Build from this project directory with PlatformIO so that the include path and `LV_CONF_INCLUDE_SIMPLE` build flag in `platformio.ini` are applied.

**Display pins differ from the documented CYD pinout**

**Solution:** Update the TFT_eSPI build flags in `platformio.ini` for your hardware.

### Serial Monitor

Monitor device output for debugging:

```bash
pio device monitor --baud 115200
```

Expected output:
```
Loading config...
CONFIG: Found key ssid_name
CONFIG: Found key wg_private_key
...
State: STATE_INIT (starting WiFi)
WiFi connected
IP address: 192.168.1.100
WireGuard setup began.
UDP started on port 10101
State: READY
```

## 🎛️ Customization

### Change Polling / Keepalive Intervals

```cpp
constexpr unsigned long POLL_INTERVAL_MS = 10000;
constexpr unsigned long KEEPALIVE_INTERVAL_MS = 15000;
```

Shorter metadata intervals reduce idle discovery latency but increase traffic. Keepalive timing must remain shorter than your network's NAT timeout; metadata polling can pause when the queue is full.

### Adjust Auto-Brightness

Brightness is updated independently of network readiness. Serial `Backlight` diagnostics every two seconds report the raw and averaged LDR readings, requested brightness and actual PWM duty.

The GPIO34 LDR uses explicit 12-bit ADC readings at 0 dB attenuation, with a 50-sample running average (approximately one second at the 20 ms sampling interval) to reduce flicker. At startup, only collected samples contribute to the average. [backlight.h](src/backlight.h) maps the measured light range (0 in room light to approximately 1900 when covered) linearly to PWM duty 2048 down to 100, clamping outside that range. Adjust `BRIGHT_READING` and `DARK_READING` for your board using the serial diagnostics; `MIN_DUTY` and `MAX_DUTY` set the brightness limits on the 0–4095 PWM scale.

### Modify Display Font

```cpp
lv_obj_set_style_text_font(subject_label, &lv_font_montserrat_18, 0);
```

Available LVGL fonts: `lv_font_montserrat_*` (10, 12, 14, 16, 18, 20, etc.)

### Change Time Zone

```cpp
void synchronize_time() {
  setenv("TZ", "PST8PDT,M3.2.0,M11.1.0", 1);  // Pacific Time
  tzset();
}
```

See [TZ Database](https://en.wikipedia.org/wiki/List_of_tz_database_time_zones) for formats.

## 📊 Performance

Metadata buffering is bounded to 40 entries, with one prefetched content buffer, a 1024-byte receive buffer and a 128-byte outgoing request buffer. Measure RAM/flash with `pio run` using your actual LVGL/TFT configuration. Network traffic includes metadata polls, prefetched content, retries and idle keepalives; power and bandwidth depend on activity and display settings.

## 🔒 Security Notes

- WireGuard provides encryption for all UDP traffic
- Private keys stored in LittleFS filesystem (not in source code)
- No passwords transmitted over the network
- VPN tunnel isolates device from public internet
- No web server or open ports on device

**Best practices:**
- Generate unique keys per device
- Restrict WireGuard peer IPs if possible
- Keep firmware updated
- Use strong WiFi passwords

## 🛠️ Development

### Project Structure

```
hacker-news-display/
├── src/
│   ├── hacker_news_cyd.ino      # Main firmware
│   ├── coap.h                  # Bounded CoAP codec and timestamp timing
│   ├── hn_content.h            # Hacker News content filtering
│   ├── backlight.h             # LDR-to-PWM mapping and calibration limits
│   └── y18.c                     # Y Combinator logo image
├── data/
│   └── config.txt                # Configuration file
├── platformio.ini                # Build configuration
└── README.md                     # This file
```

### Adding Features

Example: Add support for filtering comments by score:

1. Extend the CoAP GET query contract with filter criteria
2. Update backend to handle filter parameter
3. Display filter UI on touchscreen
4. Store filter preference in LittleFS

### Protocol checks

The portable [codec and content checks](tests/coap_checks.cpp) cover GET encoding, response decoding, malformed/truncated packets, timestamp cadence and Hacker News placeholder filtering. From a Visual Studio Developer Command Prompt at the repository root:

```bat
cl /nologo /EHsc /std:c++14 /W4 /WX hacker-news-display\tests\coap_checks.cpp /Fo:%TEMP%\coap_checks.obj /Fe:%TEMP%\coap_checks.exe
%TEMP%\coap_checks.exe
cl /nologo /EHsc /std:c++14 /W4 /WX hacker-news-display\tests\backlight_checks.cpp /Fo:%TEMP%\backlight_checks.obj /Fe:%TEMP%\backlight_checks.exe
%TEMP%\backlight_checks.exe
```

After deploying the matching backend and uploading firmware, verify startup at the latest item, continuation over more than 20 IDs, timestamp-based playback, recovery after packet loss, idle NAT keepalives and tunneled NTP. These require the actual gateway and device.

### Debugging

Enable verbose logging:

```cpp
Serial.setDebugOutput(true);
esp_log_level_set("*", ESP_LOG_VERBOSE);
```

## 🤝 Contributing

Ideas for contributions:

- [ ] Touch controls (pause on touch, while scrolling)
- [ ] Multiple color themes
- [ ] WiFi configuration via web portal
- [ ] OTA (over-the-air) firmware updates
- [ ] Display multiple comments in a list
- [ ] Battery mode (sleep)

## 📚 Resources

- [ESP32 Documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/)
- [LVGL Documentation](https://docs.lvgl.io/)
- [TFT_eSPI Guide](https://github.com/Bodmer/TFT_eSPI)
- [WireGuard-ESP32](https://github.com/ciniml/WireGuard-ESP32)
- [Random Nerd Tutorials - CYD](https://randomnerdtutorials.com/cyd-lvgl/)

## 📄 License

MIT License - see [LICENSE](../LICENSE) for details.