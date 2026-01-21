# Hacker News for Cheap Yellow Display (CYD)

Real-time Hacker News comment viewer for ESP32-based "Cheap Yellow Display" devices. Displays the latest HN comments as they're posted, streamed over UDP through a WireGuard VPN tunnel.

![CYD Display](https://img.shields.io/badge/ESP32-CYD-orange) ![WireGuard](https://img.shields.io/badge/VPN-WireGuard-blue) ![LVGL](https://img.shields.io/badge/GUI-LVGL_9.3-purple)

## 🖥️ What It Does

This ESP32 firmware:
- Connects to your WiFi network
- Establishes a WireGuard VPN tunnel
- Sends UDP heartbeat packets every 10 seconds
- Receives and displays HN comments as they are posted
- Auto-adjusts screen brightness based on ambient light
- Syncs time via NTP over the VPN tunnel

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
- MOSI: 23
- MISO: 19
- CLK:  18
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
  PaulStoffregen/XPT2046_Touchscreen@^1.4   # Touch driver
  ciniml/WireGuard-ESP32@^0.1.5             # VPN client
```

### LVGL Configuration

This project uses LVGL 9.3 for the GUI. **Important:** You must use a compatible `lv_conf.h` file.

If you encounter build errors:
1. Download `lv_conf.h` from [RandomNerdTutorials CYD Guide](https://randomnerdtutorials.com/cyd-lvgl/)
2. Place it in the project root or lib directory
3. Uncomment `#define LV_CONF_INCLUDE_SIMPLE` if needed

### TFT_eSPI Configuration

The TFT_eSPI library requires a `User_Setup.h` configuration for the CYD.

If display doesn't work:
1. Download `User_Setup.h` from [RandomNerdTutorials](https://randomnerdtutorials.com/cyd-lvgl/)
2. Place it in `.pio/libdeps/esp32dev/TFT_eSPI/`
3. Or modify your global TFT_eSPI configuration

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
unsigned long send_interval = 10000;         // Heartbeat interval (ms)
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

In `STATE_READY`, the device:

1. **Adjusts Brightness** - Reads LDR sensor and adjusts backlight
2. **Receives UDP** - Checks for incoming packets from backend
3. **Sends Heartbeat** - Every 10 seconds, sends current `last_item_id`
4. **Syncs Time** - Every 15 minutes, updates via NTP

```cpp
void loop() {
  lv_task_handler();  // Process GUI events
  
  switch (state) {
    case STATE_READY:
      adjust_brightness();
      receive_udp();
      if (send_data && millis() - last_send > send_interval) {
        send_udp();
      }
      if (millis() - last_ntp_sync > ntp_sync_interval) {
        synchronize_time();
      }
      break;
    // ... other states ...
  }
}
```

### UDP Protocol

**Outgoing packet (heartbeat):**
```cpp
void send_udp() {
  Udp.beginPacket(remote_vpn_ip, remote_vpn_port);
  Udp.write((uint8_t*)&last_item_id, sizeof(last_item_id));
  Udp.endPacket();
}
```

**Incoming packet (HN comment):**
```cpp
void receive_udp() {
  while ((c = Udp.parsePacket()) > 0) {
    int l = Udp.read(buffer, min(c, 1024 - 1));
    
    // Parse response
    last_item_id = *(uint32_t*)buffer;
    int author_len = *(uint8_t*)(buffer + 4);
    char* author = buffer + 5;
    char* item = author + author_len;
    
    // Display on screen
    lv_label_set_text_fmt(text_label, "*%s*\n%s", author, item);
  }
}
```

### Display Layout

```
┌─────────────────────────────┐
│ Hacker News          [Y18]  │ ← Header and Icon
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

The Y18 logo is displayed from `y18.c` image file.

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

**Solution:** Download compatible lv_conf.h for LVGL 9.x

**Error:** `User_Setup.h not configured for ILI9341`

**Solution:** Use CYD-specific User_Setup.h file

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

### Change Heartbeat Interval

```cpp
unsigned long send_interval = 10000;  // 10 seconds (default)
```

Faster = more real-time, but more battery/bandwidth.

### Adjust Auto-Brightness

```cpp
void adjust_brightness() {
  // Change min/max brightness (0-4095)
  ledcAnalogWrite(LEDC_CHANNEL_0, 
    min(max(100, 4095 - smooth_ldr), 2048),  // Min 100, Max 2048
    4095);
}
```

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

Typical resource usage:

- **RAM:** ~40KB used (out of ~320KB available)
- **Flash:** ~1.2MB firmware (out of ~4MB available)
- **Power:** ~150mA @ 5V when active (display on)
- **WiFi:** ~10KB/hour data transfer

Battery operation is possible with a 18650 battery (expected ~6-8 hours runtime).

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
│   └── y18.c                     # Y Combinator logo image
├── data/
│   └── config.txt                # Configuration file
├── platformio.ini                # Build configuration
└── README.md                     # This file
```

### Adding Features

Example: Add support for filtering comments by score:

1. Modify UDP request to include filter criteria
2. Update backend to handle filter parameter
3. Display filter UI on touchscreen
4. Store filter preference in LittleFS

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