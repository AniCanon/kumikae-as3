using System.Threading.Tasks;

public partial class JobResult : CsCase
{
    private static double[] Make()
    {
        var data = new double[1000000];
        for (int i = 0; i < data.Length; ++i) data[i] = i;
        return data;
    }
    protected override async ValueTask<double> Measure()
    {
        var data = await Task.Run(Make);
        return data.Length + data[0] + data[999999];
    }
}
