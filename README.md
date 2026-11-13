# Hacker News on Cheap Yellow Display (CYD)

A playful demonstration of real-time Hacker News comment streaming to an ESP32-based "Cheap Yellow Display" (CYD) using CoAP over WireGuard instead of traditional HTTP/TLS. Because sometimes the untrodden path is the most fun.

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

1. **Poll metadata** - CYD sends a CoAP `GET /items?since=<cursor>` for up to 20 item IDs and Unix timestamps. `since=0` starts at the latest item.
2. **Queue items** - The response includes a continuation cursor and `more` flag. The device buffers up to 40 entries without skipping undisplayed items.
3. **Fetch on display** - CYD sends `GET /items/<id>` only when that item's display time arrives.
4. **Replay cadence** - Consecutive HN timestamp differences determine normal display intervals, with a two-second minimum. Queue growth gradually speeds playback up to 4x, with a one-second catch-up minimum and no skipped items.
5. **Keep NAT open** - When no other packets have been sent for 15 seconds, CYD sends an empty CoAP CON ping.

The gateway uses the **CoAP+ formatter** for structured Lambda events and replies. The firmware still polls; Observe, Packet Sources, and a Firebase streaming worker are not part of this step. Deploy backend and firmware together: the previous four-byte protocol is no longer supported.

```mermaid
sequenceDiagram
    participant CYD as CYD Display
    participant WG as WireGuard Tunnel
    participant PX as Proxylity Gateway
    participant LM as Lambda Function
    participant HN as HN Firebase API

    CYD->>WG: CoAP GET /items?since=cursor
    WG->>PX: Encrypted packet
    PX->>LM: Invoke with packet
    LM->>HN: GET maxitem and up to 20 item records
    HN-->>LM: Item IDs and timestamps
    LM-->>PX: CoAP+ metadata response
    PX-->>CYD: CoAP JSON batch and cursor
    CYD->>PX: CoAP GET /items/id when due
    PX->>LM: Structured CoAP+ request
    LM->>HN: GET /v0/item/id.json
    HN-->>LM: Item content
    LM->>LM: Convert HTML to Markdown
    LM->>LM: Transliterate to ASCII
    LM->>LM: Limit complete display text to 900 ASCII bytes
    LM-->>PX: UDP response packet
    PX-->>WG: Encrypted packet
    WG-->>CYD: Comment data
    CYD->>CYD: Display; wait for next timestamp interval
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
- ✅ CoAP GET batches with bounded client buffering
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

CoAP supplies standard GET request/response semantics over UDP, while WireGuard protects the traffic.

## 📊 Protocol

CoAP v1 over UDP inside WireGuard, using confirmable GETs:

| Resource | Response |
|----------|----------|
| `/items?since=123` | `2.05`, JSON: `{"items":[{"id":124,"time":1700000000}],"next":124,"more":false}` |
| `/items/124` | `2.05`, text/plain: display-ready author and item content |

`next` is a metadata scan cursor, not the last displayed item. Requests scan at most 20 consecutive IDs and stop before temporarily unavailable records. Deleted records without timestamps may advance the cursor without a queue entry. All HN item types, including comments, remain eligible.

See the [backend protocol documentation](hacker-news-backend/README.md#coap-resources) for response limits and error semantics.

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
- CoAP+ formatter for structured protocol/payload translation
- Html2Markdown for content conversion
- AnyAscii for character transliteration

## 🎯 Use Cases

- **Learning** - Understand UDP networking and WireGuard
- **Enjoying** - Fun way to follow HN in real-time
- **Proof of Concept** - Show that UDP can work for simple applications

## 🎯 Design Decisions

**Protocol Reliability**: Confirmable CoAP GETs use bounded exponential-backoff retransmissions. Metadata cursors advance only after a validated batch has been queued; items leave the queue only after content is received and displayed. Failed exchanges retain both cursor and queue. State is in RAM: rebooting deliberately starts at the latest item again.

**Other Aspects**:
- Single-datagram responses fit the client's 1024-byte receive buffer; content is capped at 900 ASCII bytes
- Metadata batches separate discovery from on-demand content retrieval
- A 40-entry queue bounds memory; adaptive playback catches up when possible, but the one-second catch-up minimum plus network latency can still limit throughput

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
