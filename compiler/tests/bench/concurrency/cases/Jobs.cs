using System.Threading.Tasks;

public partial class Jobs : CsCase
{
    private static int Work(int n) => n + 1;
    protected override async ValueTask<double> Measure()
    {
        var jobs = new Task<int>[1000];
        for (int i = 0; i < jobs.Length; ++i)
        {
            int index = i;
            jobs[i] = Task.Run(() => Work(index));
        }
        int sum = 0;
        foreach (int n in await Task.WhenAll(jobs)) sum += n;
        return sum;
    }
}
