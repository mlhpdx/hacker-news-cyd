using System.Text.Json.Serialization;

namespace HackerNewsBackendLambda;

[JsonSerializable(typeof(int[]))]
[JsonSerializable(typeof(HnItem))]
[JsonSourceGenerationOptions(PropertyNamingPolicy = JsonKnownNamingPolicy.CamelCase)]
public partial class HackerNewsJsonContext : JsonSerializerContext
{
}
