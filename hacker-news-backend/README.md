# Hacker News UDP API Backend

A serverless AWS Lambda function that provides a UDP API for fetching Hacker News comments. Built with .NET 10 and Native AOT compilation for blazing fast cold starts.

## 🏗️ Architecture

This backend is powered by [Proxylity UDP Gateway](https://www.proxylity.com/), which allows AWS Lambda functions to handle UDP traffic. The Lambda receives UDP packets tunneled through WireGuard, fetches HN comments from Firebase, and responds with formatted content.

```mermaid
graph TB
    A[Client UDP Packet] -->|WireGuard Tunnel| B[Proxylity UDP Gateway]
    B -->|Lambda Invoke| C[Lambda Function]
    C -->|Parse UDP| D[HackerNewsBackendHandler]
    D -->|Request| E[HackerNewsClient]
    E -->|HTTP GET| F[Firebase HN API]
    F -->|JSON| E
    E -->|HnItem| D
    D -->|Process| G[HTML → Markdown]
    G -->|Convert| H[Unicode → ASCII]
    H -->|Truncate| I[UDP Response Packet]
    I -->|Return| B
    B -->|WireGuard Tunnel| A
    
    style C fill:#ffeb3b
    style B fill:#2196F3
    style F fill:#4CAF50
```

## 📋 Features

- ✅ **UDP Protocol Handler** - Processes raw UDP packets via Proxylity SDK
- ✅ **HN API Integration** - Fetches latest comments from Firebase
- ✅ **Content Processing** - HTML to Markdown conversion
- ✅ **ASCII Transliteration** - Converts Unicode to ASCII for display compatibility
- ✅ **NTP Server** - Built-in NTP responder for client time synchronization
- ✅ **Native AOT** - Fast cold starts with ahead-of-time compilation
- ✅ **Stateless Design** - No database or persistent storage needed

## 🚀 Prerequisites

You're going to need a Linux environment, but WSL and Mac probably work just fine. YMMV.

1. **AWS Account** with appropriate permissions
2. **Proxylity UDP Gateway Subscription** ([Subscribe here](https://aws.amazon.com/marketplace/pp/prodview-xyz))
3. **.NET 10 SDK** ([Download](https://dotnet.microsoft.com/download))
4. **AWS SAM CLI** ([Install guide](https://docs.aws.amazon.com/serverless-application-model/latest/developerguide/install-sam-cli.html))
5. **Make** (for build process)

## 📦 Dependencies

The Lambda function uses the following NuGet packages:

- `Amazon.Lambda.Core` - Lambda runtime support
- `Amazon.Lambda.RuntimeSupport` - Custom runtime hosting
- `Proxylity.UdpGateway.LambdaSdk` - UDP packet handling
- `PacketDotNet` - Network packet manipulation (via Proxylity SDK)
- `Html2Markdown` - Convert HN HTML comments to Markdown
- `AnyAscii` - Unicode to ASCII transliteration

See [hacker-news-backend-lambda.csproj](src/hacker-news-backend-lambda/hacker-news-backend-lambda.csproj) for complete list.

## 🔧 Building

The project uses Native AOT compilation for optimal Lambda performance:

```bash
# Build the Lambda function
sam build

# The Makefile compiles with:
# dotnet publish -c Release -r linux-x64 -p:PublishAot=true
```

This produces a self-contained `bootstrap` executable that Lambda can run directly.

## 🌍 Deployment

### First-Time Deployment

You will need to generate a private/public key pair for the WireGuard connection. The private key will be installed on the device, and the public key used to setup the backend (you'll beed to have the wireguard CLI installed):

```bash
wg genkey | tee private.key | wg pubkey > public.key
```

Next, deploy the backend stack:

```bash
# Interactive deployment wizard
sam deploy --guided
```

You'll be prompted for:
- **Stack Name**: e.g., `hacker-news-udp-backend`
- **AWS Region**: e.g., `us-west-2`, `us-east-1` or `eu-west-1`
- **DevicePublicKey**: Public key matching the private key used on the CYD
- **ClientCidrToAllow**: IP range allowed to connect (default: `0.0.0.0/0`)
- Confirm changes before deploy: `Y`
- Allow SAM CLI IAM role creation: `Y`
- Save arguments to configuration file: `Y`

### Subsequent Deployments

```bash
# Use saved configuration
sam deploy
```

## 📝 Configuration

### Template Parameters

The CloudFormation template ([template.json](template.json)) accepts:

| Parameter | Description | Default |
|-----------|-------------|---------|
| `DevicePublicKey` | Public key of the CYD | N/A |
| `ClientCidrToAllow` | CIDR range allowed to connect | `0.0.0.0/0` |

Restrict access to the backend as you see fit, but I recommend restricting access to your home IP (v4 and v6 are supported). Connections will only be allowed using the peer key you provide, but nonetheless you may want to restrict access.

### Proxylity Integration

The template automatically integrates with Proxylity using the `AWS::Include` transform:

```json
{
  "Fn::Transform": {
    "Name": "AWS::Include",
    "Parameters": {
      "Location": "s3://proxylity-config-${AWS::Region}/${AWS::AccountId}/customer-config.json"
    }
  }
}
```

This pulls your Proxylity configuration automatically after subscription.  If you get permissions errors here, it may be because your account isn't yet subscribed to UDP Gateway (check on [AWS Marketplace](https://aws.amazon.com/marketplace/procurement/?productId=prod-b3c2xq5ynpqa4&offerId=offer-btadeggf3a5ty)).

## 🔍 How It Works

### UDP Request Format

Clients send a 4-byte packet containing the last item ID they received:

```
Bytes 0-3: last_item_id (uint32_t, little-endian)
```

If the value is `0` or missing, the backend fetches the current max item ID.

### UDP Response Format

The backend responds with:

```
Bytes 0-3:   item_id (uint32_t)
Byte  4:     author_length (uint8_t, includes null terminator)
Bytes 5-N:   author (ASCII string)
Byte  N+1:   0x00 (null terminator)
Bytes N+2-*: content (ASCII string, truncated to ~800 chars)
```

### Content Processing Pipeline

1. **Fetch** - GET from `https://hacker-news.firebaseio.com/v0/item/{id}.json`
2. **Parse** - Deserialize JSON to `HnItem` record
3. **Convert** - HTML → Markdown using Html2Markdown
4. **Transliterate** - Unicode → ASCII using AnyAscii
5. **Truncate** - Limit to 800 characters (fit in MTU)
6. **Pack** - Build binary UDP response packet

### NTP Support

The handler also responds to NTP requests (port 123):

```csharp
if (packet.DestinationPort == 123) {
    return await HandleNtpAsync(packet, remote, logger);
}
```

This allows clients to synchronize time over the WireGuard tunnel without internet access.

## 🔬 Code Structure

```
src/hacker-news-backend-lambda/
├── Function.cs                    # Lambda entry point
├── HackerNewsBackendHandler.cs    # Main UDP handler
├── HackerNewsClient.cs            # HN Firebase API client
├── JsonContext.cs                 # JSON serialization context
├── Program.cs                     # Bootstrap code
├── Makefile                       # Build instructions
└── hacker-news-backend-lambda.csproj
```

### Key Classes

**`HackerNewsBackendHandler`** - Main handler inheriting from `Proxylity.UdpGateway.LambdaSdk.DecapsulatedHandler`
- Processes incoming UDP packets
- Routes to NTP or HN handler
- Constructs response packets

**`HackerNewsClient`** - Simple HTTP client for Firebase API
- Fetches item by ID
- Uses `System.Text.Json` for parsing

**`HnItem`** - Record type for HN data
```csharp
public record HnItem(
    int Id, 
    string Type, 
    string By, 
    string Title, 
    ulong Time, 
    string Text, 
    string Url
);
```

## 📊 Monitoring

After deployment, monitor your function in AWS Console:

- **CloudWatch Logs** - `/aws/lambda/<function-name>`
- **Lambda Metrics** - Invocations, Duration, Errors
- **Proxylity Dashboard** - UDP traffic statistics

## 💰 Costs

Expected AWS costs (free or very low for this use case) since usage falls completely within the AWS free tier and Proxylity free tier. If you are already beyond the free teirs the costs are still minimal:

- **Lambda** - ~$0.20/million requests + compute time
- **Proxylity** - Usage cost ($1.25 per million packets)
- **Data Transfer** - Minimal for small packets

For a device polling every 10 seconds:
- ~260K requests/month
- ~$0.40/month in Lambda costs (well within free tier)
- ~$0.40/month in Proxylity usage (also well within the free tier)

## 🔒 Security Considerations

- UDP traffic is encrypted via WireGuard
- Lambda has no public internet access (Proxylity handles routing)
- IAM roles follow least-privilege principle
- No secrets stored in code (WireGuard keys on client side)
- `ClientCidrToAllow` parameter can restrict access by IP

## 🐛 Troubleshooting

### Build Errors

**Error**: `Makefile build failed: 'make' is not recognized as an internal or external command`
- This occurs when running `sam build` on Windows or without `make` installed
- Install `make` for your OS
- Build and deploy under WSL/Linux as recommended in Prerequisites

**Error**: `.NET 10 SDK not found`
- Install .NET 10 SDK from Microsoft
- Verify with `dotnet --version`

### Deployment Errors

**Error**: `Proxylity config not found`
- Subscribe to Proxylity UDP Gateway in AWS Marketplace
- Wait a few minutes for configuration bucket creation

**Error**: `Insufficient permissions`
- Ensure your AWS credentials have Lambda, IAM, and CloudFormation permissions

### Runtime Errors

**Error**: `No comments retrieved from Hacker News`
- Might be normal if no new comments have been posted
- HN API may be temporarily down
- Check CloudWatch Logs for detailed error/exception information

**Error**: `UDP packet without parent IP packet`
- Indicates malformed packet arrived at your listener
- Perhaps not a packet from your CYD
- Configure IP restriction on the listener?

## 📚 Learn More

- [Hacker News API](https://github.com/HackerNews/API)
- [Proxylity UDP Gateway Documentation](https://www.proxylity.com/docs)
- [AWS Lambda .NET Guide](https://docs.aws.amazon.com/lambda/latest/dg/lambda-csharp.html)
- [Native AOT Deployment](https://aws.amazon.com/blogs/compute/introducing-the-net-8-runtime-for-aws-lambda/)

## 🤝 Contributing

Improvements welcome! 

## 📄 License

MIT License - see [LICENSE](../LICENSE) for details.