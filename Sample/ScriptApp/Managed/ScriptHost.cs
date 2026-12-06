using System;
using System.Runtime.InteropServices;
using System.Text;

namespace SasamiScript;

// Entry points the C++ host (Sample/ScriptApp/ScriptApp.cpp) looks up by name. Each is [UnmanagedCallersOnly], so
// the host calls it as a plain C function pointer; signatures must match the typedefs in ScriptApp.cpp.
public static unsafe class ScriptHost
{
    // C++ `void Log(const char* utf8)` handed over by Initialize.
    private static delegate* unmanaged<byte*, void> s_log;

    public static void Log(string message)
    {
        if (s_log == null)
        {
            return;
        }
        byte[] utf8 = Encoding.UTF8.GetBytes(message + "\0");
        fixed (byte* p = utf8)
        {
            s_log(p);
        }
    }

    [UnmanagedCallersOnly]
    public static int Initialize(IntPtr logFunction)
    {
        s_log = (delegate* unmanaged<byte*, void>)logFunction;
        Log($"C# ready (.NET {Environment.Version})");
        return 0;
    }

    [UnmanagedCallersOnly]
    public static int Add(int a, int b) => a + b;

    // Calls back into C++ so the selftest sees the managed -> native direction work too.
    [UnmanagedCallersOnly]
    public static void Ping(int value) => Log($"ping {value}");
}
