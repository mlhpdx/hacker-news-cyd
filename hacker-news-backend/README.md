# Hacker News CoAP API Backend

A serverless AWS Lambda function that provides CoAP GET resources for Hacker News metadata batches and on-demand content. Built with .NET 10 and Native AOT compilation.

## 🏗️ Architecture

This backend is powered by [Proxylity UDP Gateway](https://www.proxylity.com/). WireGuard decapsulated delivery and the `coap+` formatter translate binary CoAP into structured JSON requests and encode structured replies back onto the wire. Lambda does not parse IP or CoAP wire headers.

```mermaid
graph TB
    A[Client UDP Packet] -->|WireGuard Tunnel| B[Proxylity UDP Gateway]
    B -->|Lambda Invoke| C[Lambda Function]
    C -->|Structured CoAP| D[HackerNewsBackendHandler]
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

- ✅ **CoAP+ Handler** - GET metadata batches and individual content resources
- ✅ **HN API Integration** - Fetches all HN item types, including comments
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
- `Amazon.Lambda.Serialization.SystemTextJson` - Source-generated gateway envelope serialization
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

## CoAP resources

The firmware uses the existing inner address `10.10.10.10:1010`. Deploy this backend and the new firmware together; the old four-byte binary request protocol is not supported.

### `GET /items?since=<id>`

Returns `2.05 Content`, Content-Format 50 (`application/json`):

```json
{"items":[{"id":124,"time":1700000000}],"next":124,"more":false}
```

- `since=0` starts with the latest HN item, not the entire history.
- Positive cursors scan up to 20 consecutive IDs after the supplied ID, in ascending ID order.
- `time` is the item's creation timestamp in Unix seconds.
- `next` is the last scanned ID; `more` means the cursor is below the max ID captured for this request.
- Missing/null or incompletely published records stop the scan before that ID, so the next poll can retry. Deleted records without timestamps advance `next` without an entry.
- `items: []` is a valid successful response when caught up or waiting for publication.
- The client must queue all entries before adopting `next`. A bounded response replaces multiple independent replies per GET.

### `GET /items/<id>`

Returns `2.05 Content`, Content-Format 0 (`text/plain`), containing `*author*` followed by display-ready content. The entire payload, including author, title and URL, is limited to 900 ASCII bytes; truncation ends in `...`. Deleted items return a deletion marker.

Both resources return Max-Age 0. Optional Accept values must match the resource's format. Invalid queries produce `4.00`; unsupported options/Observe/block transfers `4.02`; unavailable content or unknown resources `4.04`; non-GET requests `4.05`; unsupported Accept `4.06`; upstream errors `5.02`; upstream timeouts `5.04`. Errors are logged, and must not advance a client cursor.

CON requests receive piggybacked ACK responses with the original message ID and token. NON requests receive NON responses with a server-generated ID. Empty CON pings receive empty RST replies without fetching Firebase. ACK/RST messages do not invoke resource logic. This step does not implement Observe or Packet Sources.

### Gateway envelope

The Lambda input is `{"Messages":[{"Tag":"opaque","Formatter":"coap+","Data":{...}}]}`. CoAP `Data` has numeric `Type`, `Code`, `MessageId`, a base64 `Token`, and `Options` with numeric `Number` and base64 `Value`. URI path segments use option 11 and query parameters use option 15.

The reply is `{"Replies":[{"Tag":"opaque","Data":{...}}]}`. `Data.ContentFormat` selects encoding: metadata `Payload` is a JSON object, whereas content `Payload` is a plain string. Neither is manually base64-encoded. The original gateway tag is preserved.

### Content Processing Pipeline

1. **Fetch** - GET from `https://hacker-news.firebaseio.com/v0/item/{id}.json`
2. **Parse** - Deserialize JSON to `HnItem` record
3. **Convert** - HTML → Markdown using Html2Markdown
4. **Transliterate** - Unicode → ASCII using AnyAscii
5. **Truncate** - Limit the complete display text to 900 ASCII bytes
6. **Reply** - Return a structured CoAP+ text response

### NTP Support

The listener has a second destination using `base64`, filtered to NTP v3/v4 client headers (`0x1b` / `0x23`). The CoAP destination filters for CoAP version 1. Both use decapsulated delivery, allowing the gateway to rebuild tunneled replies from the request tag. NTP remains available at inner UDP port 123.

The existing raw-IP SDK handler was replaced with source-generated JSON models because the old SDK's byte-oriented models do not support CoAP+ object-valued `Data`. The Lambda timeout is 20 seconds to accommodate the max-ID lookup followed by parallel item reads (each HTTP request has a six-second timeout).

## 🔬 Code Structure

```
src/hacker-news-backend-lambda/
├── Function.cs                    # Lambda entry point
├── CoapModels.cs                  # Gateway and CoAP JSON models
├── HackerNewsBackendHandler.cs    # CoAP resources and NTP replies
├── HackerNewsClient.cs            # HN Firebase API client
├── JsonContext.cs                 # JSON serialization context
├── Program.cs                     # Bootstrap code
├── Makefile                       # Build instructions
└── hacker-news-backend-lambda.csproj
```

### Key Classes

**`HackerNewsBackendHandler`** handles decoded CoAP resources and constructs structured responses. Its NTP helper works with decapsulated NTP bytes.

**`HackerNewsClient`** fetches maxitem, bounded metadata batches and individual items using a shared HTTP client and source-generated JSON parsing.

**`HnItem`** - Record type for HN data
```csharp
public record HnItem(
    int Id, 
    string? Type,
    string? By,
    string? Title,
    long Time,
    string? Text,
    string? Url,
    bool Deleted = false
);
```

### Local protocol checks

Run from the repository root; the executable uses a fake Firebase HTTP handler, not AWS credentials or live HN:

```powershell
dotnet run --project .\hacker-news-backend\tests\ProtocolChecks\ProtocolChecks.csproj -p:PublishAot=false -p:PublishReadyToRun=false
```

Checks cover batching/cursors, unavailable records, content byte limits, CoAP semantics, error responses, JSON envelope shape and NTP.

## 📊 Monitoring

After deployment, listener and both destinations publish Proxylity metrics to the `Proxylity/UDP Gateway` CloudWatch namespace. Destination dimensions use the configured `<stack>-<region>-coap` and `<stack>-<region>-ntp` names.

- **CloudWatch Logs** - `/aws/lambda/<function-name>` for Lambda output, `/proxylity/<stack-name>/listener` for listener diagnostics, and `/proxylity/<stack-name>/destinations` for destination diagnostics
- **Proxylity Metrics** - Listener and destination ingress, egress, filtered traffic, and errors under `Proxylity/UDP Gateway` in the gateway region
- **Lambda Metrics** - Invocations, Duration, Errors
- **Proxylity Dashboard** - UDP traffic statistics

The template creates the Proxylity log groups and grants the listener and destination roles the CloudWatch permissions required for logging and metrics. Metrics appear after traffic is recorded; idle resources may not publish data continuously.

## 💰 Costs

Expected AWS costs (free or very low for this use case) since usage falls completely within the AWS free tier and Proxylity free tier. If you are already beyond the free teirs the costs are still minimal:

- **Lambda** - ~$0.20/million requests + compute time
- **Proxylity** - Usage cost ($1.25 per million packets)
- **Data Transfer** - Minimal for small packets

Traffic now includes metadata GETs, content GETs, retries and idle keepalive pings. Actual costs depend on playback cadence and backlog; the old estimate of one request per ten seconds no longer describes the workload.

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

**Error**: CoAP `5.02` or `5.04`
- Check CloudWatch Logs for Firebase request failures/timeouts
- The device keeps its queue and retries without skipping entries

**Error**: No CoAP replies after deployment
- Deploy matching firmware and backend versions
- Confirm `DecapsulatedDelivery: true`, `Formatter: "coap+"`, and destination filters in the listener
- Verify actual gateway event/response shapes and tunneled routing in your deployed region
- Lambda logs `Gateway message` with the received formatter and JSON kind, `CoAP dispatch` with the request/reply codes, and `HN metadata` with the fetched item count and cursor. A successful metadata reply has code 69 (CoAP `2.05`); zero items can be normal when caught up.
- Batch logs report message/reply counts and elapsed milliseconds. CoAP logs include message IDs and elapsed time; HN fetches log their start, cursor/item ID, and resulting counts or content byte sizes. Valid NTP replies also log their version and byte sizes. These diagnostics omit gateway tags, tokens, keys and post contents. A completed Lambda batch means replies were returned to the gateway, not that the device received them.
- Repeated `Ignoring invalid NTP client request` messages are not evidence of HN fetches. They mean the `base64` branch received bytes that are not a supported NTP request. The diagnostic includes only packet length and first byte: `0x40`–`0x7F` suggests CoAP, while `0x45` commonly indicates an IPv4 header that was not decapsulated. Check gateway delivery before changing Firebase logic; these hints alone do not prove the packet type.
- After reviewing changes, rebuild and deploy from this directory (`sam build`, then `sam deploy`) to enable the new diagnostics. Do not deploy only the template if the Lambda source changed.

## 📚 Learn More

- [Hacker News API](https://github.com/HackerNews/API)
- [Proxylity UDP Gateway Documentation](https://www.proxylity.com/docs)
- [AWS Lambda .NET Guide](https://docs.aws.amazon.com/lambda/latest/dg/lambda-csharp.html)
- [Native AOT Deployment](https://aws.amazon.com/blogs/compute/introducing-the-net-8-runtime-for-aws-lambda/)

## 🤝 Contributing

Improvements welcome! 

## 📄 License

MIT License - see [LICENSE](../LICENSE) for details.