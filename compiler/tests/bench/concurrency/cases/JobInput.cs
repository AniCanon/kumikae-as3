using System.Threading.Tasks;

public partial class JobInput : CsCase
{
    private static Task<double> Submit()
    {
        var data = new double[1000000];
        data[0] = 2;
        data[data.Length - 1] = 7;
        return Task.Run(() => data.Length + data[0] + data[data.Length - 1]);
    }
    protected override async ValueTask<double> Measure() => await Submit();
}
