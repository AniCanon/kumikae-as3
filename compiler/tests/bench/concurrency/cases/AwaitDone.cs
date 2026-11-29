using System.Threading.Tasks;

public partial class AwaitDone : CsCase
{
    private static ValueTask<int> Done(int n) => new(n);
    protected override async ValueTask<double> Measure()
    {
        int sum = 0;
        for (int i = 0; i < 20000; ++i) sum += await Done(i);
        return sum;
    }
}
