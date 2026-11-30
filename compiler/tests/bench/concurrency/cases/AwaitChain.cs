using Godot;
using System.Threading.Tasks;

public partial class AwaitChain : CsCase
{
    private async Task<int> Chain(int depth)
    {
        if (depth == 1) { var timer = GetTree().CreateTimer(0); await ToSignal(timer, "timeout"); return 1; }
        return 1 + await Chain(depth - 1);
    }
    protected override async ValueTask<double> Measure()
    {
        var jobs = new Task<int>[1000];
        for (int i = 0; i < jobs.Length; ++i) jobs[i] = Chain(8);
        int sum = 0;
        foreach (int n in await Task.WhenAll(jobs)) sum += n;
        return sum;
    }
}
