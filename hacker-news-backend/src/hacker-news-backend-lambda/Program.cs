using Amazon.Lambda.Serialization.SystemTextJson;

namespace HackerNewsBackendLambda;

public static class Program
{
    public static async Task Main()
    {
        var builder = Amazon.Lambda.RuntimeSupport.LambdaBootstrapBuilder.Create<GatewayRequest, GatewayResponse>(
            Function.FunctionHandler,
            new SourceGeneratorLambdaJsonSerializer<GatewayJsonContext>());
        await builder.Build().RunAsync();
    }
}