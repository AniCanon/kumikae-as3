using System.Collections.Generic;
using System.Threading.Tasks;

public partial class StreamItems : CsCase
{
    private static async IAsyncEnumerable<int> Numbers()
    {
        await Task.CompletedTask;
        for (int i = 0; i < 20000; ++i) yield return i;
    }
    protected override async ValueTask<double> Measure()
    {
        int sum = 0;
        await foreach (int n in Numbers()) sum += n;
        return sum;
    }
}
