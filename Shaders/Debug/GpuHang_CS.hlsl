// gpu.hang (Debug builds, DX12 only): one thread that runs far past the 2 s TDR limit, so the GPU watchdog
// removes the device and the DirectX Dump File path can be checked (Docs/Notes/build-and-debug-tools.md).
// Never dispatch it for anything else.

RWStructuredBuffer<uint> g_counter : register(u0);

[numthreads(1, 1, 1)]
void CSMain()
{
    // The atomic keeps the loop from being optimized away, and the exit condition keeps it finite for the
    // compiler: 2^32 serialized atomics take minutes on any GPU.
    uint previous = 0;
    [loop]
    do {
        InterlockedAdd(g_counter[0], 1, previous);
    } while (previous != 0xFFFFFFFFu);
}
