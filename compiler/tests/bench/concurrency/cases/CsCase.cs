using System;
using System.Threading.Tasks;
using Godot;

public partial class CsCase : Node
{
    [Signal] public delegate void PulseEventHandler();
    private bool _complete;
    private double _value;
    private string _failure = "";

    public virtual void setup() {}
    public virtual void prepare() {}
    public async void begin()
    {
        _complete = false;
        try { _value = await Measure(); }
        catch (Exception error) { _failure = error.ToString(); }
        _complete = true;
    }
    protected virtual ValueTask<double> Measure() => new(0.0);
    public bool finished() => _complete;
    public double checksum() => _value;
    public string problem() => _failure;
}
