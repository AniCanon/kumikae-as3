public partial class PendingAwaits : CsCase
{
    private async void Wait() { await ToSignal(this, SignalName.Pulse); }
    public override void setup()
    {
        for (int i = 0; i < 50000; ++i) Wait();
    }
}
