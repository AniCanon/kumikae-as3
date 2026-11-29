using System.Collections.Generic;
using System.Threading.Tasks;

public partial class Generator : CsCase
{
    private static IEnumerable<int> Numbers()
    {
        for (int i = 0; i < 20000; ++i) yield return i;
    }
    protected override ValueTask<double> Measure()
    {
        int sum = 0;
        foreach (int n in Numbers()) sum += n;
        return new(sum);
    }
}
