using System.Text.Json;
using System.Text.Json.Serialization;

namespace HackerNewsBackendLambda;

public record GatewayRequest(GatewayMessage[] Messages);
public record GatewayMessage(string Tag, string Formatter, JsonElement Data);
public record GatewayResponse(GatewayReply[] Replies);
public record GatewayReply(string Tag, JsonElement Data);
public record CoapOption(int Number, string Value);
public record CoapRequest(int Type, int Code, int MessageId, string Token, CoapOption[]? Options = null);
public record CoapResponse(int Type, int Code, int MessageId, string Token, int? ContentFormat,
    JsonElement? Payload, CoapOption[] Options);

[JsonSerializable(typeof(GatewayRequest))]
[JsonSerializable(typeof(GatewayResponse))]
[JsonSerializable(typeof(CoapRequest))]
[JsonSerializable(typeof(CoapResponse))]
[JsonSerializable(typeof(string))]
[JsonSourceGenerationOptions(DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull)]
public partial class GatewayJsonContext : JsonSerializerContext;
