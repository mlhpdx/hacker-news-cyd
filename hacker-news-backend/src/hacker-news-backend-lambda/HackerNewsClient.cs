using System.Net.Http.Json;
using System.Text.Json.Serialization;
using AngleSharp.Dom;

namespace HackerNewsBackendLambda;

public class HackerNewsClient
{
    private readonly HttpClient _http = new HttpClient();
    private const string FirebaseBase = "https://hacker-news.firebaseio.com/v0/";

    public async Task<HnItem> GetNext(long baseItemId, Amazon.Lambda.Core.ILambdaLogger logger)
    {
        var maxItemId = baseItemId > 0 ? baseItemId : 
            long.Parse(await _http.GetStringAsync($"{FirebaseBase}maxitem.json")) - 1;
        
        var item = await _http.GetFromJsonAsync<HnItem>($"{FirebaseBase}item/{maxItemId + 1}.json", 
            HackerNewsJsonContext.Default.HnItem);

        return item!;
    }
}

// Data models for clean parsing
public record HnItem(int Id, string Type, string By, string Title, ulong Time, string Text, string Url);