using Amazon.Lambda.Core;
using Amazon.Lambda.Serialization.SystemTextJson;
using System.Diagnostics;
using System.Text.Json;

[assembly: LambdaSerializer(typeof(SourceGeneratorLambdaJsonSerializer<HackerNewsBackendLambda.GatewayJsonContext>))]

namespace HackerNewsBackendLambda;

public class Function
{
    private static readonly HackerNewsBackendHandler Handler = new();

    public static async Task<GatewayResponse> FunctionHandler(GatewayRequest request, ILambdaContext context)
    {
        var timer = Stopwatch.StartNew();
        context.Logger.LogLine($"Gateway batch started: messages={request.Messages.Length}.");
        var replies = await Task.WhenAll(request.Messages.Select(message => HandleMessage(message, context)));
        var response = new GatewayResponse(replies.OfType<GatewayReply>().ToArray());
        context.Logger.LogLine(
            $"Gateway batch completed: messages={request.Messages.Length}, replies={response.Replies.Length}, elapsedMs={timer.ElapsedMilliseconds}.");
        return response;
    }

    private static async Task<GatewayReply?> HandleMessage(GatewayMessage message, ILambdaContext context)
    {
        context.Logger.LogLine($"Gateway message: formatter={message.Formatter}, dataKind={message.Data.ValueKind}.");
        if (message.Formatter == "base64")
        {
            var bytes = HackerNewsBackendHandler.HandleNtp(message.Data.GetBytesFromBase64(), context.Logger);
            return bytes is null ? null : new(message.Tag,
                JsonSerializer.SerializeToElement(Convert.ToBase64String(bytes), GatewayJsonContext.Default.String));
        }
        if (message.Formatter == "coap+")
        {
            var coap = message.Data.Deserialize(GatewayJsonContext.Default.CoapRequest)
                ?? throw new JsonException("Missing CoAP request");
            var timer = Stopwatch.StartNew();
            context.Logger.LogLine(
                $"CoAP request: messageId={coap.MessageId}, type={coap.Type}, code={coap.Code}, options={coap.Options?.Length ?? 0}.");
            var response = await Handler.HandleAsync(coap, context.Logger);
            context.Logger.LogLine(
                $"CoAP dispatch: type={coap.Type}, code={coap.Code}, replyCode={response?.Code.ToString() ?? "none"}, messageId={coap.MessageId}, elapsedMs={timer.ElapsedMilliseconds}.");
            return response is null ? null : new(message.Tag,
                JsonSerializer.SerializeToElement(response, GatewayJsonContext.Default.CoapResponse));
        }
        context.Logger.LogLine($"Unsupported formatter: {message.Formatter}");
        throw new JsonException("Unsupported gateway formatter");
    }
}
