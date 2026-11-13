using System.Buffers.Binary;
using System.Globalization;
using System.Text;
using System.Text.Json;
using Amazon.Lambda.Core;

namespace HackerNewsBackendLambda;

public class HackerNewsBackendHandler
{
    public const int MaxContentBytes = 900;
    private readonly HackerNewsClient _client;

    public HackerNewsBackendHandler(HackerNewsClient? client = null) => _client = client ?? new();

    public async Task<CoapResponse?> HandleAsync(CoapRequest request, ILambdaLogger logger)
    {
        if (request.Type is 2 or 3) return null;
        if (request.Type is not (0 or 1))
        {
            logger.LogLine("Ignoring invalid CoAP message type.");
            return null;
        }
        if (request.Code == 0)
            return request.Type == 0
                ? new CoapResponse(3, 0, request.MessageId, "", null, null, [])
                : null;

        CoapResponse Reply(int code, JsonElement payload, int format = 0) =>
            new(request.Type == 0 ? 2 : 1, code,
                request.Type == 0 ? request.MessageId : Random.Shared.Next(65536),
                request.Token, format, payload, [new(14, "")]);
        CoapResponse Error(int code, string text)
        {
            logger.LogLine($"CoAP {code >> 5}.{code & 31:00}: {text}");
            return Reply(code, JsonSerializer.SerializeToElement(text, HackerNewsJsonContext.Default.String));
        }

        try
        {
            if (request.Code != 1) return Error(133, "GET required");
            var options = request.Options ?? [];
            if (options.Any(o => (o.Number & 1) != 0 && o.Number is not (11 or 15 or 17)))
                return Error(130, "Unsupported critical option");
            if (options.Any(o => o.Number is 6 or 23 or 27))
                return Error(130, "Observe and block transfers are not supported");

            var path = "/" + string.Join("/", options.Where(o => o.Number == 11).Select(Decode));
            var queries = options.Where(o => o.Number == 15).Select(Decode).ToArray();
            int format = path == "/items" ? 50 : 0;
            var accepts = options.Where(o => o.Number == 17).ToArray();
            var acceptedFormats = accepts.Select(ReadUInt).ToArray();
            // Decapsulated WireGuard padding can appear as trailing empty Accept options.
            bool acceptMatches = acceptedFormats.Length == 0 ||
                acceptedFormats[0] == format &&
                (acceptedFormats.Length == 1 ||
                 acceptedFormats.Length <= 16 &&
                 acceptedFormats.Skip(1).All(value => value == 0) &&
                 options.SkipWhile(o => o.Number != 17).Skip(1)
                     .All(o => o.Number == 17 && o.Value.Length == 0));
            if (!acceptMatches)
            {
                logger.LogLine(
                    $"CoAP Accept mismatch for {path}: expected {format}, received [{string.Join(", ", acceptedFormats)}].");
                return Error(134, "Unsupported Accept format");
            }

            if (path == "/items")
            {
                if (queries.Length != 1 || !queries[0].StartsWith("since=", StringComparison.Ordinal) ||
                    !int.TryParse(queries[0].AsSpan(6), NumberStyles.None, CultureInfo.InvariantCulture, out int since))
                    return Error(128, "Expected since=<nonnegative item ID>");

                logger.LogLine($"HN metadata fetch started: since={since}.");
                var batch = await _client.GetBatchAsync(since);
                logger.LogLine(
                    $"HN metadata: since={since}, items={batch.Items.Length}, next={batch.Next}, more={batch.More}.");
                return Reply(69, JsonSerializer.SerializeToElement(batch, HackerNewsJsonContext.Default.ItemBatch), 50);
            }
            if (path.StartsWith("/items/", StringComparison.Ordinal) &&
                int.TryParse(path.AsSpan(7), NumberStyles.None, CultureInfo.InvariantCulture, out int id) && id > 0)
            {
                if (queries.Length != 0) return Error(128, "Content GET does not accept a query");
                logger.LogLine($"HN content fetch started: id={id}.");
                var item = await _client.GetItemAsync(id);
                if (item is null) return Error(132, "Item not available");
                var converter = new Html2Markdown.Converter();
                string text = item.Deleted ? "[deleted]" : item.Type == "story"
                    ? $"{item.Title}\n{item.Url}\n{converter.Convert(item.Text ?? "")}"
                    : converter.Convert(item.Text ?? "");
                text = AnyAscii.Transliteration.Transliterate($"*{item.By ?? "unknown"}*\n{text}").Replace("\0", "");
                if (text.Length > MaxContentBytes) text = text[..(MaxContentBytes - 3)] + "...";
                logger.LogLine($"HN content ready: id={id}, bytes={Encoding.UTF8.GetByteCount(text)}, deleted={item.Deleted}.");
                return Reply(69, JsonSerializer.SerializeToElement(text, HackerNewsJsonContext.Default.String));
            }
            return Error(132, "Resource not found");
        }
        catch (FormatException ex)
        {
            return Error(128, $"Invalid option: {ex.Message}");
        }
        catch (HttpRequestException ex)
        {
            logger.LogLine($"Firebase request failed: {ex}");
            return Error(162, "Upstream request failed");
        }
        catch (TaskCanceledException ex)
        {
            logger.LogLine($"Firebase request timed out: {ex}");
            return Error(164, "Upstream timed out");
        }
        catch (JsonException ex)
        {
            logger.LogLine($"Invalid Firebase response: {ex}");
            return Error(162, "Invalid upstream response");
        }
    }

    private static string Decode(CoapOption option) => Encoding.UTF8.GetString(Convert.FromBase64String(option.Value));

    private static uint ReadUInt(CoapOption option)
    {
        var bytes = Convert.FromBase64String(option.Value);
        if (bytes.Length > 2) throw new FormatException("Accept value is too large");
        uint value = 0;
        foreach (byte b in bytes) value = (value << 8) | b;
        return value;
    }

    public static byte[]? HandleNtp(byte[] request, ILambdaLogger logger)
    {
        if (request.Length < 48 || (request[0] & 7) != 3 || ((request[0] >> 3) & 7) is not (3 or 4))
        {
            string header = request.Length == 0 ? "none" : $"0x{request[0]:X2}";
            logger.LogLine($"Ignoring invalid NTP client request: length={request.Length}, firstByte={header}.");
            return null;
        }
        var response = new byte[48];
        response[0] = (byte)((request[0] & 0x38) | 4);
        response[1] = 2;
        response[2] = 6;
        response[3] = unchecked((byte)-20);
        BinaryPrimitives.WriteUInt32BigEndian(response.AsSpan(8), 0x00010000);
        Encoding.ASCII.GetBytes("LOCL").CopyTo(response, 12);
        Buffer.BlockCopy(request, 40, response, 24, 8);
        var now = DateTime.UtcNow;
        WriteTimestamp(16);
        WriteTimestamp(32);
        WriteTimestamp(40);
        logger.LogLine($"NTP reply ready: requestBytes={request.Length}, version={(request[0] >> 3) & 7}, replyBytes={response.Length}.");
        return response;

        void WriteTimestamp(int offset)
        {
            var epoch = new DateTime(1900, 1, 1, 0, 0, 0, DateTimeKind.Utc);
            BinaryPrimitives.WriteUInt32BigEndian(response.AsSpan(offset), (uint)(now - epoch).TotalSeconds);
            BinaryPrimitives.WriteUInt32BigEndian(response.AsSpan(offset + 4),
                (uint)((now.Ticks % TimeSpan.TicksPerSecond) * ((double)(1UL << 32) / TimeSpan.TicksPerSecond)));
        }
    }
}
