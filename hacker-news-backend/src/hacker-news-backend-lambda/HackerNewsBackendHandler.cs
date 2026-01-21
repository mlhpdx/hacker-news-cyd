namespace HackerNewsBackendLambda;

public class HackerNewsBackendHandler : Proxylity.UdpGateway.LambdaSdk.DecapsulatedHandler
{
    private const int NtpPacketSize = 48;
    private const byte ServerMode = 4;
    private const byte ClientMode = 3;
    private static readonly DateTime NtpEpoch =
        new(1900, 1, 1, 0, 0, 0, DateTimeKind.Utc);

    private readonly HackerNewsClient _hnClient = new();
    Html2Markdown.Converter converter = new();

    // echo UDP
    public override async Task<byte[]?> HandleAsync(PacketDotNet.UdpPacket packet, Proxylity.UdpGateway.LambdaSdk.RemoteEndpoint remote, Amazon.Lambda.Core.ILambdaLogger logger)
    {
        logger.LogLine($"Received tunneled UDP packet from {remote.IpAddress}:{remote.Port}");
        if (packet.ParentPacket is not PacketDotNet.IPPacket ip)
        {
            logger.LogLine("Received UDP packet without a parent IP packet.");
            return null;
        }

        if (packet.DestinationPort == 123)
        {
            return await HandleNtpAsync(packet, remote, logger);
        }

        try {
            PacketDotNet.IPPacket parent = ip.Version switch
            {
                PacketDotNet.IPVersion.IPv4 => new PacketDotNet.IPv4Packet(ip.DestinationAddress, ip.SourceAddress),
                PacketDotNet.IPVersion.IPv6 => new PacketDotNet.IPv6Packet(ip.DestinationAddress, ip.SourceAddress),
                _ => throw new NotSupportedException($"IP version {ip.Version} UDP is not supported.")
            };

            var request = packet.PayloadData;
            var baseId = request.Length > 3 ? BitConverter.ToUInt32(request, 0) : 0;

            logger.LogLine($"Fetching newest Hacker News comment since ID {baseId}.");

            var item = await _hnClient.GetNext(baseId, logger);
            if (item == null)
            {
                logger.LogLine("No comments retrieved from Hacker News.");
                return [];
            }

            logger.LogLine($"Fetched Hacker News item ID {item.Id} of type {item.Type}.");
            logger.LogLine($"By: {item.By}");
            logger.LogLine($"Title: {item.Title}");
            logger.LogLine($"URL: {item.Url}");
            logger.LogLine($"Text: {item.Text}");

            item = item with { Text = AnyAscii.Transliteration.Transliterate(converter.Convert(item.Text ?? string.Empty)) };
            item = item with { Text = item.Text.Length > 800 ? item.Text[..797] + "..." : item.Text };

            var author_bytes = System.Text.Encoding.ASCII.GetBytes(item.By ?? string.Empty);
            byte[] buffer = [
                ..BitConverter.GetBytes(item.Id),
                (byte)(author_bytes.Length + 1), // +1 for null terminator
                ..author_bytes,
                0, // null terminator for author
                ..item.Type switch
                {
                    "story" => System.Text.Encoding.ASCII.GetBytes($"{item.Title}\n{item.Url}\n{item.Text}"),
                    _ => System.Text.Encoding.ASCII.GetBytes($"{item.Text ?? string.Empty}"),
                }
            ];
            
            logger.LogLine($"Echoing back {buffer.Length} bytes of Hacker News item {item.Id}.");

            var udp = new PacketDotNet.UdpPacket(packet.DestinationPort, packet.SourcePort)
            {
                PayloadData = buffer
            };
            parent.PayloadPacket = udp;
            if (parent is PacketDotNet.IPv4Packet ip4) ip4.UpdateIPChecksum();
            udp.UpdateUdpChecksum();

            return parent.Bytes;
        } catch (Exception ex) {
            logger.LogLine($"Error handling UDP packet: {ex}");
            return null;
        }
    }

    private async Task<byte[]?> HandleNtpAsync(PacketDotNet.UdpPacket packet, Proxylity.UdpGateway.LambdaSdk.RemoteEndpoint remote, Amazon.Lambda.Core.ILambdaLogger logger)
    {
        var request = packet.PayloadData;
        if (request.Length < NtpPacketSize)
            return null;

        byte liVnMode = request[0];
        byte version = (byte)((liVnMode >> 3) & 0b111);
        byte mode = (byte)(liVnMode & 0b111);

        // Only answer client mode
        if (mode != ClientMode || version < 3)
            return null;

        var response = new byte[NtpPacketSize];

        // LI = 0, VN = same as client, Mode = Server
        response[0] = (byte)((0 << 6) | (version << 3) | ServerMode);

        response[1] = 2;      // Stratum 2
        response[2] = 6;      // Poll (reasonable default)
        response[3] = unchecked((byte)-20); // Precision (~1 µs)

        // Root Delay & Dispersion (fixed-point, 16.16)
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(response.AsSpan(4), 0);
        System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(response.AsSpan(8), 0x00010000); // ~1ms

        // Reference ID: "LOCL"
        response[12] = (byte)'L';
        response[13] = (byte)'O';
        response[14] = (byte)'C';
        response[15] = (byte)'L';

        DateTime now = DateTime.UtcNow;

        // Reference Timestamp
        write_timestamp(response, 16, now);

        // Originate Timestamp = client's Transmit Timestamp
        Buffer.BlockCopy(request, 40, response, 24, 8);

        // Receive Timestamp
        write_timestamp(response, 32, now);

        // Transmit Timestamp
        write_timestamp(response, 40, now);

        return response;
        
        static void write_timestamp(byte[] buffer, int offset, DateTime utc)
        {
            ulong seconds = (ulong)(utc - NtpEpoch).TotalSeconds;
            ulong fraction = (ulong)(
                (utc.Ticks % TimeSpan.TicksPerSecond) *
                ((double)(1UL << 32) / TimeSpan.TicksPerSecond));

            System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(
                buffer.AsSpan(offset),
                (uint)seconds);

            System.Buffers.Binary.BinaryPrimitives.WriteUInt32BigEndian(
                buffer.AsSpan(offset + 4),
                (uint)fraction);
        }
    }
}