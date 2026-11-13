using System.Net.Http.Json;
using System.Text.Json.Serialization;

namespace HackerNewsBackendLambda;

public class HackerNewsClient
{
    private static readonly HttpClient SharedHttp = new() { Timeout = TimeSpan.FromSeconds(6) };
    private readonly HttpClient _http;
    private const string FirebaseBase = "https://hacker-news.firebaseio.com/v0/";

    public HackerNewsClient(HttpClient? http = null) => _http = http ?? SharedHttp;

    public Task<HnItem?> GetItemAsync(int id) =>
        _http.GetFromJsonAsync($"{FirebaseBase}item/{id}.json", HackerNewsJsonContext.Default.HnItem);

    public async Task<ItemBatch> GetBatchAsync(int since)
    {
        int max = await _http.GetFromJsonAsync($"{FirebaseBase}maxitem.json", HackerNewsJsonContext.Default.Int32);
        if (max < 1) throw new System.Text.Json.JsonException("Invalid maxitem ID");
        int cursor = since == 0 ? max - 1 : since;
        int count = (int)Math.Min(20L, Math.Max(0L, (long)max - cursor));
        var fetched = await Task.WhenAll(Enumerable.Range(0, count).Select(i => GetItemAsync(cursor + i + 1)));
        var items = new List<ItemSummary>();
        foreach (var item in fetched)
        {
            // A newly allocated ID may not be readable yet. Never move the cursor past it.
            if (item is null) break;
            if (item.Id != cursor + 1) throw new System.Text.Json.JsonException("Unexpected item ID");
            if (item.Time <= 0 && !item.Deleted) break;
            cursor = item.Id;
            if (item.Time > 0) items.Add(new(item.Id, item.Time));
        }
        return new(items.ToArray(), cursor, cursor < max);
    }
}

public record HnItem(int Id, string? Type, string? By, string? Title, long Time, string? Text, string? Url, bool Deleted = false);
public record ItemSummary(int Id, long Time);
public record ItemBatch(ItemSummary[] Items, int Next, bool More);