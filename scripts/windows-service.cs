// Compiled with the in-box .NET Framework compiler at install time. No shell is
// involved at boot. SCM runs only this Program Files binary as LocalSystem;
// Node, providers and every update run in the interactive owner's limited token.
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.ServiceProcess;
using System.Text;
using System.Threading;

sealed class CompanionService : ServiceBase
{
    readonly string owner, node, entry, config;
    readonly ManualResetEvent stopping = new ManualResetEvent(false);
    Thread thread;

    CompanionService(string[] args)
    {
        ServiceName = args[0]; owner = new SecurityIdentifier(args[1]).Value;
        node = args[2]; entry = args[3]; config = args[4];
        if (ServiceName != "CodexUsageMeterCompanion-" + owner ||
            !Path.IsPathRooted(node) || !Path.IsPathRooted(entry) || !Path.IsPathRooted(config))
            throw new ArgumentException("Invalid service configuration");
    }

    static void Main(string[] args) { ServiceBase.Run(new CompanionService(args)); }
    protected override void OnStart(string[] args)
    {
        thread = new Thread(Watch) { IsBackground = true };
        thread.Start();
    }
    protected override void OnStop() { stopping.Set(); thread.Join(8000); }

    void Watch()
    {
        IntPtr job = IntPtr.Zero, process = IntPtr.Zero;
        int session = 0;
        try {
            while (!stopping.WaitOne(0)) {
                try {
                    if (process != IntPtr.Zero && (WaitForSingleObject(process, 0) != 258 || !StillOwner(session))) {
                        CloseHandle(job); CloseHandle(process); job = process = IntPtr.Zero;
                    }
                    if (process == IntPtr.Zero) {
                        IntPtr token = FindOwner(out session);
                        if (token != IntPtr.Zero) {
                            try { Start(token, out job, out process); }
                            finally { CloseHandle(token); }
                        }
                    }
                } catch (Win32Exception error) {
                    try { EventLog.WriteEntry("Could not start the owner companion (Windows error " + error.NativeErrorCode + ")."); }
                    catch (Exception) { /* Event Log may be restricted by policy. */ }
                    if (stopping.WaitOne(30000)) break;
                }
                stopping.WaitOne(3000);
            }
        } finally {
            if (job != IntPtr.Zero) CloseHandle(job); // Kill the entire owner worker tree, including provider helpers.
            if (process != IntPtr.Zero) CloseHandle(process);
        }
    }

    bool Matches(IntPtr token)
    {
        using (var identity = new WindowsIdentity(token)) return owner == identity.User.Value;
    }

    bool StillOwner(int session)
    {
        IntPtr token;
        if (!WTSQueryUserToken((uint)session, out token)) return false;
        try { return Matches(token); } finally { CloseHandle(token); }
    }

    IntPtr FindOwner(out int session)
    {
        session = 0;
        IntPtr list; int count;
        if (!WTSEnumerateSessions(IntPtr.Zero, 0, 1, out list, out count)) throw new Win32Exception();
        try {
            for (int i = 0; i < count; i++) {
                var item = (SESSION)Marshal.PtrToStructure(IntPtr.Add(list, i * Marshal.SizeOf(typeof(SESSION))), typeof(SESSION));
                // An owner who locks or disconnects RDP must keep serving quota.
                if (item.Id == 0 || (item.State != 0 && item.State != 1 && item.State != 4)) continue;
                IntPtr token;
                if (!WTSQueryUserToken((uint)item.Id, out token)) continue;
                try {
                    if (!Matches(token)) continue;
                    int elevated, size;
                    if (!GetTokenInformation(token, 20, out elevated, sizeof(int), out size)) throw new Win32Exception();
                    if (elevated != 0) {
                        IntPtr linked;
                        if (!GetTokenInformation(token, 19, out linked, IntPtr.Size, out size)) continue;
                        CloseHandle(token);
                        token = linked;
                        if (!Matches(token) || !GetTokenInformation(token, 20, out elevated, sizeof(int), out size) || elevated != 0) continue;
                    }
                    IntPtr primary;
                    if (!DuplicateTokenEx(token, 0x02000000, IntPtr.Zero, 2, 1, out primary)) throw new Win32Exception();
                    session = item.Id;
                    return primary;
                } finally { CloseHandle(token); }
            }
        } finally { WTSFreeMemory(list); }
        return IntPtr.Zero;
    }

    void Start(IntPtr token, out IntPtr jobHandle, out IntPtr process)
    {
        jobHandle = process = IntPtr.Zero;
        IntPtr env;
        if (!CreateEnvironmentBlock(out env, token, false)) throw new Win32Exception();
        IntPtr job = IntPtr.Zero;
        PROCESS child = new PROCESS();
        try {
            job = CreateJobObject(IntPtr.Zero, null);
            if (job == IntPtr.Zero) throw new Win32Exception();
            var limits = new JOB_LIMITS();
            limits.Basic.Flags = 0x2000; // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            if (!SetInformationJobObject(job, 9, ref limits, (uint)Marshal.SizeOf(typeof(JOB_LIMITS)))) throw new Win32Exception();
            var startup = new STARTUP { Size = Marshal.SizeOf(typeof(STARTUP)), Desktop = @"winsta0\default" };
            var command = new StringBuilder(Quote(node) + " " + Quote(entry) + " --windows-service " + Quote(config) +
                " --transport=wifi --interval-ms=300000 --bind=0.0.0.0 --port=8787 --owner-auth-only");
            // Suspended until in the kill-on-close job; no inherited SYSTEM handles.
            if (!CreateProcessAsUser(token, node, command, IntPtr.Zero, IntPtr.Zero, false, 0x08000404,
                env, AppDomain.CurrentDomain.BaseDirectory, ref startup, out child)) throw new Win32Exception();
            if (!AssignProcessToJobObject(job, child.ProcessHandle) || ResumeThread(child.ThreadHandle) == uint.MaxValue) {
                int error = Marshal.GetLastWin32Error();
                TerminateProcess(child.ProcessHandle, 1);
                throw new Win32Exception(error);
            }
            jobHandle = job; job = IntPtr.Zero;
            process = child.ProcessHandle; child.ProcessHandle = IntPtr.Zero;
        } finally {
            if (child.ProcessHandle != IntPtr.Zero) CloseHandle(child.ProcessHandle);
            if (child.ThreadHandle != IntPtr.Zero) CloseHandle(child.ThreadHandle);
            if (job != IntPtr.Zero) CloseHandle(job);
            DestroyEnvironmentBlock(env);
        }
    }

    // All installer arguments are absolute file paths (not directories) or IDs.
    static string Quote(string value) {
        if (value.IndexOf('"') >= 0 || value.EndsWith("\\")) throw new ArgumentException("Invalid path");
        return "\"" + value + "\"";
    }

    [StructLayout(LayoutKind.Sequential)] struct SESSION { public int Id; public IntPtr Name; public int State; }
    [StructLayout(LayoutKind.Sequential)] struct PROCESS {
        public IntPtr ProcessHandle, ThreadHandle; public uint ProcessId, ThreadId;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct STARTUP {
        public int Size;
        public string Reserved, Desktop, Title;
        public uint X, Y, XSize, YSize, XCount, YCount, Fill, Flags;
        public ushort Show, ReservedSize;
        public IntPtr Reserved2, Stdin, Stdout, Stderr;
    }
    [StructLayout(LayoutKind.Sequential)] struct BASIC_LIMITS {
        public long ProcessTime, JobTime; public uint Flags;
        public UIntPtr Min, Max; public uint ActiveLimit;
        public UIntPtr Affinity; public uint Priority, Scheduling;
    }
    [StructLayout(LayoutKind.Sequential)] struct JOB_LIMITS {
        public BASIC_LIMITS Basic;
        public ulong ReadOps, WriteOps, OtherOps, ReadBytes, WriteBytes, OtherBytes;
        public UIntPtr ProcessMemory, JobMemory, PeakProcessMemory, PeakJobMemory;
    }
    [DllImport("wtsapi32.dll", SetLastError = true)] static extern bool WTSQueryUserToken(uint session, out IntPtr token);
    [DllImport("wtsapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool WTSEnumerateSessions(IntPtr server, int reserved, int version, out IntPtr sessions, out int count);
    [DllImport("wtsapi32.dll")] static extern void WTSFreeMemory(IntPtr memory);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool GetTokenInformation(IntPtr token, int type, out int result, int size, out int returned);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool GetTokenInformation(IntPtr token, int type, out IntPtr result, int size, out int returned);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool DuplicateTokenEx(IntPtr token, uint rights, IntPtr attributes, int impersonationLevel, int tokenType, out IntPtr copy);
    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool CreateProcessAsUser(IntPtr token, string app, StringBuilder cmd, IntPtr processAttrs, IntPtr threadAttrs, bool inherit, uint flags, IntPtr env, string cwd, ref STARTUP startup, out PROCESS process);
    [DllImport("userenv.dll", SetLastError = true)] static extern bool CreateEnvironmentBlock(out IntPtr env, IntPtr token, bool inherit);
    [DllImport("userenv.dll")] static extern bool DestroyEnvironmentBlock(IntPtr env);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CreateJobObject(IntPtr attrs, string name);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetInformationJobObject(IntPtr job, int type, ref JOB_LIMITS limits, uint size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);
    [DllImport("kernel32.dll", SetLastError = true)] static extern uint ResumeThread(IntPtr thread);
    [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr process, uint code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr handle, uint timeout);
}
