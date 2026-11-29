using Godot;
using System.Threading.Tasks;

public partial class AwaitSignal : CsCase
{
    private sealed class Listener
    {
        public int Hits;
        public async void Once(AwaitSignal source) { await source.ToSignal(source, SignalName.Pulse); ++Hits; }
    }
    private readonly Listener[] _readers = new Listener[2000];
    public override void setup()
    {
        for (int i = 0; i < _readers.Length; ++i) _readers[i] = new();
    }
    protected override ValueTask<double> Measure()
    {
        foreach (var listener in _readers) listener.Once(this);
        EmitSignal(SignalName.Pulse);
        int sum = 0;
        foreach (var listener in _readers) { sum += listener.Hits; listener.Hits = 0; }
        return new(sum);
    }
}
