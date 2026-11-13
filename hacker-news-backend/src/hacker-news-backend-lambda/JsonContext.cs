using System.Text.Json.Serialization;

namespace HackerNewsBackendLambda;

[JsonSerializable(typeof(int[]))]
[JsonSerializable(typeof(HnItem))]
[JsonSerializable(typeof(ItemBatch))]
[JsonSerializable(typeof(int))]
[JsonSerializable(typeof(string))]
[JsonSourceGenerationOptions(PropertyNamingPolicy = JsonKnownNamingPolicy.CamelCase)]
public partial class HackerNewsJsonContext : JsonSerializerContext
{
}
