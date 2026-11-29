using System.Threading.Tasks;

public partial class ParallelSaxpy : CsCase
{
    private readonly double[] _x = new double[1000000];
    private readonly double[] _y = new double[1000000];
    public override void prepare()
    {
        for (int i = 0; i < _x.Length; ++i) { _x[i] = i * 0.5; _y[i] = i; }
    }
    protected override ValueTask<double> Measure()
    {
        double[] a = _x, b = _y;
        Parallel.For(0, a.Length, i => b[i] = 2 * a[i] + b[i]);
        return new(b[0] + b[500000] + b[999999]);
    }
}
