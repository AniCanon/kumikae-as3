using Godot;
using System.Threading.Tasks;

public partial class SignalStream : CsCase
{
    private sealed class Reader
    {
        public int Hits;
        public async void Listen(SignalStream source)
        {
            while (GodotObject.IsInstanceValid(source))
            {
                await source.ToSignal(source, SignalName.Pulse);
                ++Hits;
            }
        }
    }
    private readonly Reader[] _readers = new Reader[2000];
    public override void setup()
    {
        for (int i = 0; i < _readers.Length; ++i) { _readers[i] = new(); _readers[i].Listen(this); }
    }
    protected override ValueTask<double> Measure()
    {
        EmitSignal(SignalName.Pulse);
        int sum = 0;
        foreach (var reader in _readers) { sum += reader.Hits; reader.Hits = 0; }
        return new(sum);
    }
}
