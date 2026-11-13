using System.Net;
using System.Text;
using System.Text.Json;
using Amazon.Lambda.Core;
using HackerNewsBackendLambda;

int checks = 0;
void Check(bool condition, string name)
{
    if (!condition) throw new Exception($"FAILED: {name}");
    ++checks;
}

var source = new FakeFirebase();
var client = new HackerNewsClient(new HttpClient(source));
var handler = new HackerNewsBackendHandler(client);
var logger = new Logger();
CoapOption Option(int number, string value) => new(number, Convert.ToBase64String(Encoding.UTF8.GetBytes(value)));
CoapRequest Get(string? since = "0") => new(0, 1, 123, "AQIDBA==",
    since is null ? [Option(11, "items"), Option(11, "100")] : [Option(11, "items"), Option(15, $"since={since}")]);
async Task<CoapResponse> Reply(CoapRequest request) =>
    await handler.HandleAsync(request, logger) ?? throw new Exception("Missing reply");

var startup = await Reply(Get());
var batch = startup.Payload!.Value.Deserialize(HackerNewsJsonContext.Default.ItemBatch)!;
Check(startup.Code == 69 && startup.ContentFormat == 50 && startup.Type == 2, "CoAP+ JSON ACK");
Check(startup.Token == "AQIDBA==" && startup.MessageId == 123, "request correlation");
Check(batch.Items.Length == 1 && batch.Items[0].Id == 100 && batch.Next == 100 && !batch.More, "startup at latest");
Check(logger.Messages.Any(m => m.Contains("HN metadata: since=0, items=1, next=100, more=False")),
    "successful metadata fetch logs cursor and item count");

batch = (await Reply(Get("50"))).Payload!.Value.Deserialize(HackerNewsJsonContext.Default.ItemBatch)!;
Check(batch.Items.Length == 20 && batch.Items[0].Id == 51 && batch.Next == 70 && batch.More, "bounded batch and continuation");
Check(batch.Items.All(i => i.Time == 1700000000L + i.Id), "metadata timestamps");
source.Missing = 55;
batch = await client.GetBatchAsync(50);
Check(batch.Items.Length == 4 && batch.Next == 54 && batch.More, "null item does not skip cursor");
source.Missing = null;
source.Deleted = 55;
batch = await client.GetBatchAsync(50);
Check(batch.Items.Length == 19 && batch.Next == 70, "deleted timestamp-less item advances safely");
source.Deleted = null;
source.Untimed = 55;
batch = await client.GetBatchAsync(50);
Check(batch.Next == 54, "incomplete item does not skip cursor");
source.Untimed = null;
batch = await client.GetBatchAsync(100);
Check(batch.Items.Length == 0 && batch.Next == 100 && !batch.More, "caught-up batch");
batch = await client.GetBatchAsync(int.MaxValue);
Check(batch.Next == int.MaxValue && batch.Items.Length == 0, "future cursor does not overflow");

Check((await Reply(Get("-1"))).Code == 128, "negative cursor rejected");
Check((await Reply(Get("2147483648"))).Code == 128, "overflow cursor rejected");
Check((await Reply(Get() with { Code = 2 })).Code == 133, "non-GET rejected");
Check((await Reply(Get() with { Options = [Option(11, "missing")] })).Code == 132, "unknown resource");
Check((await Reply(Get() with { Options = [Option(11, "items"), Option(15, "since=0"), new(17, Convert.ToBase64String([50]))] })).Code == 69,
    "JSON Accept accepted");
var paddedAcceptOptions = new[] {
    Option(11, "items"),
    Option(15, "since=0"),
    new CoapOption(17, Convert.ToBase64String([50]))
}.Concat(Enumerable.Repeat(new CoapOption(17, ""), 12)).ToArray();
Check((await Reply(Get() with { Options = paddedAcceptOptions })).Code == 69,
    "WireGuard padding after Accept ignored");
Check((await Reply(Get() with { Options = [Option(11, "items"), Option(15, "since=0"), new(17, "")] })).Code == 134, "Accept negotiation");
var contentWithAccept = await Reply(Get(null) with
{
    Options = [Option(11, "items"), Option(11, "100"), new(17, "")]
});
Check(contentWithAccept.Code == 69 && contentWithAccept.ContentFormat == 0, "plain-text Accept accepted");
Check((await Reply(Get() with { Options = [new(99, "")] })).Code == 130, "unknown critical option rejected");
Check((await Reply(Get() with { Options = [new(11, "!")] })).Code == 128, "malformed option rejected");
Check((await Reply(Get() with { Options = [new(6, "")] })).Code == 130, "Observe not advertised or silently accepted");
Check(await handler.HandleAsync(Get() with { Type = 2 }, logger) is null, "ACK ignored");
var ping = await Reply(new(0, 0, 456, "", []));
Check(ping.Type == 3 && ping.Code == 0 && ping.Token == "" && ping.Payload is null, "empty ping returns RST");
var non = await Reply(Get() with { Type = 1 });
Check(non.Type == 1 && non.Token == "AQIDBA==", "NON reply correlation");

var content = await Reply(Get(null));
string text = content.Payload!.Value.GetString()!;
Check(content.ContentFormat == 0 && text.StartsWith("*author*\n"), "on-demand plain-text content");
Check(Encoding.UTF8.GetByteCount(text) == 900 && text.EndsWith("..."), "content byte limit");
Check(text.All(c => c <= 127), "content is ASCII");
source.Missing = 100;
Check((await Reply(Get(null))).Code == 132, "missing content is explicit 4.04");
source.Missing = null;
source.Failure = true;
Check((await Reply(Get())).Code == 162, "upstream failure is 5.02");
source.Failure = false;
source.Timeout = true;
Check((await Reply(Get())).Code == 164, "upstream timeout is 5.04");
source.Timeout = false;
source.InvalidJson = true;
Check((await Reply(Get())).Code == 162, "invalid upstream JSON is 5.02");
source.InvalidJson = false;
source.Text = "<p>caf\u00e9 \u2014 hello\0world</p>";
text = (await Reply(Get(null))).Payload!.Value.GetString()!;
Check(text.Contains("cafe") && text.All(c => c <= 127) && !text.Contains('\0'), "HTML, Unicode and NUL-safe display conversion");

var worst = new ItemBatch(Enumerable.Range(0, 20).Select(i => new ItemSummary(int.MaxValue - 20 + i, long.MaxValue)).ToArray(), int.MaxValue, true);
int payloadBytes = JsonSerializer.SerializeToUtf8Bytes(worst, HackerNewsJsonContext.Default.ItemBatch).Length;
Check(payloadBytes + 32 < 1024, $"metadata wire budget ({payloadBytes} payload bytes)");
var envelope = new GatewayResponse([new("tag", JsonSerializer.SerializeToElement(startup, GatewayJsonContext.Default.CoapResponse))]);
string json = JsonSerializer.Serialize(envelope, GatewayJsonContext.Default.GatewayResponse);
using var parsed = JsonDocument.Parse(json);
Check(parsed.RootElement.GetProperty("Replies")[0].GetProperty("Data").GetProperty("Payload").ValueKind == JsonValueKind.Object,
    "CoAP+ payload is an object, not base64 or nested JSON text");
Check(JsonSerializer.Serialize(new GatewayResponse([]), GatewayJsonContext.Default.GatewayResponse) == "{\"Replies\":[]}", "empty reply batch shape");
var ntp = new byte[48];
ntp[0] = 0x23;
ntp[40] = 42;
var ntpReply = HackerNewsBackendHandler.HandleNtp(ntp, logger)!;
Check(ntpReply.Length == 48 && ntpReply[0] == 0x24 && ntpReply[24] == 42, "NTP reply and originate timestamp");
Check(HackerNewsBackendHandler.HandleNtp([0x23], logger) is null, "short NTP rejected");
Check(logger.Messages.Any(m => m.Contains("length=1, firstByte=0x23")), "invalid NTP logs packet shape");
Check(HackerNewsBackendHandler.HandleNtp([], logger) is null &&
    logger.Messages.Any(m => m.Contains("length=0, firstByte=none")), "empty NTP diagnostic is safe");
Check(logger.Messages.Count > 0, "errors are logged");
var input = new GatewayRequest([
    new("ping", "coap+", JsonSerializer.SerializeToElement(new CoapRequest(0, 0, 456, "", []), GatewayJsonContext.Default.CoapRequest)),
    new("ntp", "base64", JsonSerializer.SerializeToElement(Convert.ToBase64String(ntp), GatewayJsonContext.Default.String)),
    new("ack", "coap+", JsonSerializer.SerializeToElement(new CoapRequest(2, 0, 789, "", []), GatewayJsonContext.Default.CoapRequest))
]);
var decoded = JsonSerializer.Deserialize(JsonSerializer.Serialize(input, GatewayJsonContext.Default.GatewayRequest), GatewayJsonContext.Default.GatewayRequest)!;
var output = await Function.FunctionHandler(decoded, new Context(logger));
Check(output.Replies.Length == 2 && output.Replies[0].Tag == "ping" && output.Replies[1].Tag == "ntp", "mixed batch routing and tags");
Check(output.Replies[0].Data.GetProperty("Type").GetInt32() == 3 && output.Replies[1].Data.GetBytesFromBase64().Length == 48, "mixed formatter reply types");
Check(logger.Messages.Any(m => m.Contains("Gateway batch completed: messages=3, replies=2, elapsedMs=")) &&
    logger.Messages.Any(m => m.Contains("CoAP request: messageId=456")) &&
    logger.Messages.Any(m => m.Contains("HN content ready: id=100, bytes=900")) &&
    logger.Messages.Any(m => m.Contains("NTP reply ready: requestBytes=48, version=4, replyBytes=48")),
    "diagnostics report batch outcomes, request correlation and generated payload sizes");
Check(logger.Messages.Any(m => m.Contains("formatter=coap+, dataKind=Object")) &&
    logger.Messages.Any(m => m.Contains("formatter=base64, dataKind=String")) &&
    logger.Messages.Any(m => m.Contains("CoAP dispatch: type=0, code=0, replyCode=0")) &&
    logger.Messages.Any(m => m.Contains("CoAP dispatch: type=2, code=0, replyCode=none")),
    "gateway diagnostics distinguish formatter routing, replies and ignored messages");
Check((await Function.FunctionHandler(new([]), new Context(logger))).Replies.Length == 0, "empty input batch");
Console.WriteLine($"Passed {checks} protocol checks. Maximum metadata fixture: {payloadBytes} bytes; content limit: 900 bytes.");

sealed class Logger : ILambdaLogger
{
    public List<string> Messages { get; } = [];
    public void Log(string message) => Messages.Add(message);
    public void LogLine(string message) => Messages.Add(message);
}

sealed class FakeFirebase : HttpMessageHandler
{
    public int? Missing { get; set; }
    public int? Deleted { get; set; }
    public int? Untimed { get; set; }
    public bool Failure { get; set; }
    public bool Timeout { get; set; }
    public bool InvalidJson { get; set; }
    public string Text { get; set; } = new string('x', 1000);
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
    {
        if (Failure) return Task.FromResult(new HttpResponseMessage(HttpStatusCode.ServiceUnavailable));
        if (Timeout) throw new TaskCanceledException("Synthetic timeout");
        string path = request.RequestUri!.AbsolutePath;
        string json;
        if (InvalidJson) json = "{";
        else if (path.EndsWith("maxitem.json")) json = "100";
        else
        {
            int id = int.Parse(Path.GetFileNameWithoutExtension(path));
            json = id == Missing ? "null" : JsonSerializer.Serialize(new HnItem(id, "story", "author", "Title", id == Deleted || id == Untimed ? 0 : 1700000000L + id,
                Text, "https://example.com", id == Deleted), HackerNewsJsonContext.Default.HnItem);
        }

        return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent(json, Encoding.UTF8, "application/json") });
    }
}

sealed class Context(ILambdaLogger logger) : ILambdaContext
{
    public ILambdaLogger Logger => logger;
    public string AwsRequestId => throw new NotSupportedException();
    public IClientContext ClientContext => throw new NotSupportedException();
    public string FunctionName => throw new NotSupportedException();
    public string FunctionVersion => throw new NotSupportedException();
    public ICognitoIdentity Identity => throw new NotSupportedException();
    public string InvokedFunctionArn => throw new NotSupportedException();
    public string LogGroupName => throw new NotSupportedException();
    public string LogStreamName => throw new NotSupportedException();
    public int MemoryLimitInMB => throw new NotSupportedException();
    public TimeSpan RemainingTime => throw new NotSupportedException();
}
