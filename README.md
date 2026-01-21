# Hacker News on Cheap Yellow Display (CYD)

A playful demonstration of real-time Hacker News comment streaming to an ESP32-based "Cheap Yellow Display" (CYD) using UDP over WireGuard instead of traditional HTTP/TLS. Because sometimes the simple path is the most fun.

![Project Banner](https://img.shields.io/badge/ESP32-CYD-orange) ![AWS Lambda](https://img.shields.io/badge/AWS-Lambda-yellow) ![WireGuard](https://img.shields.io/badge/VPN-WireGuard-blue) ![UDP](https://img.shields.io/badge/Protocol-UDP-green)

![Hacker News on a CYD](./hacker-news-display/hn-cyd.jpg)

## 🎯 What's This?

This project streams Hacker News comments in real-time to a small ESP32 touchscreen display. Instead of using the conventional HTTP APIs and dealing with TLS certificates, it uses:

- **UDP** - A simple, stateless protocol
- **WireGuard** - Secure VPN tunnel for privacy
- **AWS Lambda** - Serverless backend powered by Proxylity UDP Gateway
- **CYD** - A cheap (~$15) ESP32 display that's perfect for IoT projects

The result? A fun desk gadget that shows the latest HN comments as they're posted, with minimal complexity and maximum joy.

## 🏗️ Architecture

```mermaid
graph LR
    A[CYD Display<br/>ESP32] -->|UDP over<br/>WireGuard| B[Proxylity<br/>UDP Gateway]
    B -->|Invokes| C[AWS Lambda<br/>.NET 10]
    C -->|HTTP| D[HN Firebase API<br/>Y Combinator]
    D -->|Comment Data| C
    C -->|UDP Response| B
    B -->|UDP over<br/>WireGuard| A
    
    style A fill:#ff9800
    style B fill:#2196F3
    style C fill:#ffeb3b
    style D fill:#4CAF50
```

### How It Works

1. **CYD sends heartbeat** - Every 10 seconds, the display sends a UDP packet with the last item ID it received
2. **Lambda fetches next item** - The backend retrieves the next HN comment from Firebase
3. **Response delivered** - The comment is sent back as a UDP packet (limited to MTU size)
4. **Display updates** - The CYD shows the new comment with author and text

```mermaid
sequenceDiagram
    participant CYD as CYD Display
    participant WG as WireGuard Tunnel
    participant PX as Proxylity Gateway
    participant LM as Lambda Function
    participant HN as HN Firebase API

    CYD->>WG: Heartbeat UDP (last_item_id)
    WG->>PX: Encrypted packet
    PX->>LM: Invoke with packet
    LM->>HN: GET /v0/item/{id+1}.json
    HN-->>LM: Comment data (JSON)
    LM->>LM: Convert HTML to Markdown
    LM->>LM: Transliterate to ASCII
    LM->>LM: Truncate to 800 chars
    LM-->>PX: UDP response packet
    PX-->>WG: Encrypted packet
    WG-->>CYD: Comment data
    CYD->>CYD: Display on screen
```

## 📁 Project Structure

```
hacker-news-cyd/
├── hacker-news-backend/      # AWS Lambda backend (.NET 10)
│   ├── src/
│   │   └── hacker-news-backend-lambda/
│   │       ├── HackerNewsBackendHandler.cs  # Main UDP handler
│   │       ├── HackerNewsClient.cs          # HN API client
│   │       └── Function.cs                  # Lambda entry point
│   ├── template.json         # SAM/CloudFormation template
│   └── samconfig.toml        # SAM deployment config
│
└── hacker-news-display/      # ESP32 firmware (PlatformIO)
    ├── src/
    │   └── hacker_news_cyd.ino  # Main firmware
    ├── data/
    │   └── config.txt        # WiFi & WireGuard config
    └── platformio.ini        # Build configuration
```

## 🚀 Quick Start

### Prerequisites

- **For Backend:**
  - AWS Account with Proxylity UDP Gateway subscription
  - .NET 10 SDK
  - AWS SAM CLI
  
- **For Display:**
  - ESP32 "Cheap Yellow Display" (CYD)
  - PlatformIO IDE or CLI
  - WireGuard key pair for device

### Backend Setup

See [hacker-news-backend/README.md](hacker-news-backend/README.md) for detailed instructions.

```bash
cd hacker-news-backend
sam build
sam deploy --guided
```

### Display Setup

See [hacker-news-display/README.md](hacker-news-display/README.md) for detailed instructions.

```bash
cd hacker-news-display
# Edit data/config.txt with your credentials
pio run --target uploadfs  # Upload config
pio run --target upload    # Upload firmware
```

## 🎨 Features

- ✅ Real-time HN comment streaming
- ✅ WireGuard encrypted tunnel
- ✅ Stateless UDP protocol (no connection management)
- ✅ Serverless architecture (pay per packet)
- ✅ Markdown rendering from HTML
- ✅ ASCII transliteration for display compatibility
- ✅ Built-in NTP time sync (over WireGuard!)
- ✅ Automatic reconnection handling
- ✅ Automatic brightness adjustment (via LDR sensor)

## 🤔 Why UDP Instead of HTTP?

1. **Simplicity** - UDP protocol is trivial to implement
2. **Stateless** - No connection overhead, session management, or TLS handshakes
3. **Low Resource** - Perfect for constrained IoT devices
4. **Privacy** - WireGuard provides encryption without TLS complexity
5. **Fun** - Because we can! 🎉

For a device that polls for updates periodically, UDP + WireGuard is beautifully simple.

## 📊 Protocol "Specification"

### Request Packet (CYD → Lambda)
```
Bytes 0-3: last_item_id (uint32_t, little-endian)
```

### Response Packet (Lambda → CYD)
```
Bytes 0-3:   item_id (uint32_t)
Byte  4:     author_length (uint8_t, includes null terminator)
Bytes 5-N:   author (ASCII string)
Byte  N+1:   null terminator (0x00)
Bytes N+2-*: item_text (ASCII string, truncated to MTU)
```

## 🔒 Security

- All traffic encrypted via **WireGuard tunnel**
- Device private key stored in device filesystem (not in code)
- Server private key never exposed (just the public key)
- No public internet exposure of device
- AWS Lambda runs in isolated execution environment
- Proxylity UDP Gateway provides DDoS protection

## 📚 Technologies Used

### Frontend
- ESP32 microcontroller
- LVGL 9.3 for GUI
- TFT_eSPI for display driver
- WireGuard-ESP32 for VPN
- PlatformIO for build system

### Backend
- .NET 10 with Native AOT compilation
- AWS Lambda with Proxylity UDP Gateway
- PacketDotNet for UDP packet manipulation
- Html2Markdown for content conversion
- AnyAscii for character transliteration

## 🎯 Use Cases

- **Learning** - Understand UDP networking and WireGuard
- **Enjoying** - Fun way to follow HN in real-time
- **Proof of Concept** - Show that UDP can work for simple applications

## 🎯 Design Decisions

**Protocol Reliability**: UDP doesn't ensure delivery at the transport layer, but this protocol achieves reliability through design. The client always sends the last item ID it received, so missed packets (request or response) don't cause skipped comments. The next poll simply fetches the subsequent item. This is eventual reliability without TCP's rigid overhead.

**Other Aspects**:
- MTU-limited messages (~1400 bytes max) means truncating comments, but that matches display modest capabilities
- Sequential comment fetching (as they happen)
- No buffering

## 🤝 Contributing

This is a toy project, but contributions are welcome! Feel free to:

- Add other data sources (Reddit, Twitter, etc.)
- Improve display (better pixels!)
- Implement "continuation" packets for long comments. Or not.
- Optimize power consumption, perhaps a "battery mode"

## 📝 License

MIT License - see individual component licenses for dependencies.

## 🔗 Related Links

- [WireGuard](https://www.wireguard.com/)
- [Hacker News API](https://github.com/HackerNews/API)
- [CYD Projects](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display)
- [Proxylity UDP Gateway](https://www.proxylity.com/)
