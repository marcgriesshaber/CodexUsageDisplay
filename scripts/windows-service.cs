// Compiled with the in-box .NET Framework compiler at install time. No shell is
// involved at boot. SCM runs only this Program Files binary as LocalSystem;
// Node, providers and every update run in the interactive owner's limited token.
using System;
using System.Collections.Generic;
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
        bool reportedWaiting = false;
        DateTime lastChildExit = DateTime.MinValue;
        try {
            while (!stopping.WaitOne(0)) {
                try {
                    if (process != IntPtr.Zero) {
                        if (WaitForSingleObject(process, 0) != 258) {
                            uint code;
                            if (GetExitCodeProcess(process, out code) && DateTime.UtcNow - lastChildExit >= TimeSpan.FromMinutes(1)) {
                                Report("The owner companion process exited (code " + code + ").");
                                lastChildExit = DateTime.UtcNow;
                            }
                            CloseHandle(job); CloseHandle(process); job = process = IntPtr.Zero;
                        } else if (!StillOwner(session)) {
                            CloseHandle(job); CloseHandle(process); job = process = IntPtr.Zero;
                        }
                    }
                    if (process == IntPtr.Zero) {
                        IntPtr token = FindOwner(out session);
                        if (token != IntPtr.Zero) {
                            try { Start(token, out job, out process); }
                            finally { CloseHandle(token); }
                            reportedWaiting = false;
                        } else if (!reportedWaiting) {
                            Report("Waiting for the configured owner's Windows sign-in session.");
                            reportedWaiting = true;
                        }
                    }
                } catch (Win32Exception error) {
                    Report("Could not start the owner companion (Windows error " + error.NativeErrorCode + ").");
                    if (stopping.WaitOne(30000)) break;
                }
                stopping.WaitOne(3000);
            }
        } finally {
            if (job != IntPtr.Zero) CloseHandle(job); // Kill the entire owner worker tree, including provider helpers.
            if (process != IntPtr.Zero) CloseHandle(process);

        }
    }

    void Report(string message)
    {
        try { EventLog.WriteEntry(message); }
        catch (Exception) { /* Event Log may be restricted by policy. */ }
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

    static bool IsLimited(IntPtr token)
    {
        using (var identity = new WindowsIdentity(token)) {
            if (new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator)) return false;
        }
        int size;
        GetTokenInformationBuffer(token, 25, IntPtr.Zero, 0, out size); // TokenIntegrityLevel
        if (size <= 0) throw new Win32Exception();
        IntPtr buffer = Marshal.AllocHGlobal(size);
        try {
            if (!GetTokenInformationBuffer(token, 25, buffer, size, out size)) throw new Win32Exception();
            var sid = new SecurityIdentifier(Marshal.ReadIntPtr(buffer)).Value;
            return sid.StartsWith("S-1-16-", StringComparison.Ordinal) && int.Parse(sid.Substring(7)) <= 8192;
        } finally { Marshal.FreeHGlobal(buffer); }
    }

    static IntPtr Restrict(IntPtr token)
    {
        // A built-in Administrator or a UAC-disabled machine has no linked
        // non-elevated token. Make its elevated groups deny-only and remove
        // privileges explicitly; LUA_TOKEN cannot launch on the built-in admin.
        var disabled = new List<byte[]>();
        string account;
        using (var identity = new WindowsIdentity(token)) {
            account = identity.User.Value;
            foreach (SecurityIdentifier group in identity.Groups) {
                string sid = group.Value;
                switch (sid) {
                    case "S-1-1-0": case "S-1-2-0": case "S-1-2-1": // Everyone, local, console
                    case "S-1-5-4": case "S-1-5-11": case "S-1-5-14": case "S-1-5-15":
                    case "S-1-5-32-545": // BUILTIN Users
                        continue;
                }
                if (sid.StartsWith("S-1-16-", StringComparison.Ordinal) || sid.StartsWith("S-1-5-5-", StringComparison.Ordinal)) continue;
                var bytes = new byte[group.BinaryLength];
                group.GetBinaryForm(bytes, 0);
                disabled.Add(bytes);
            }
        }
        IntPtr limited = IntPtr.Zero;
        IntPtr disabledBuffer = IntPtr.Zero;
        IntPtr label = IntPtr.Zero;
        try {
            int entrySize = Marshal.SizeOf(typeof(INTEGRITY_LABEL));
            int listSize = entrySize * disabled.Count;
            int bytesSize = 0;
            foreach (var group in disabled) bytesSize += group.Length;
            disabledBuffer = Marshal.AllocHGlobal(listSize + bytesSize);
            IntPtr next = IntPtr.Add(disabledBuffer, listSize);
            for (int i = 0; i < disabled.Count; i++) {
                Marshal.Copy(disabled[i], 0, next, disabled[i].Length);
                Marshal.StructureToPtr(new INTEGRITY_LABEL { Sid = next }, IntPtr.Add(disabledBuffer, i * entrySize), false);
                next = IntPtr.Add(next, disabled[i].Length);
            }
            if (!CreateRestrictedToken(token, 1, (uint)disabled.Count, disabledBuffer, 0, IntPtr.Zero, 0, IntPtr.Zero, out limited))
                throw new Win32Exception(); // DISABLE_MAX_PRIVILEGE
            var sid = new SecurityIdentifier("S-1-16-8192"); // Medium integrity
            var bytes = new byte[sid.BinaryLength];
            sid.GetBinaryForm(bytes, 0);
            int header = Marshal.SizeOf(typeof(INTEGRITY_LABEL));
            label = Marshal.AllocHGlobal(header + bytes.Length);
            IntPtr sidBuffer = IntPtr.Add(label, header);
            Marshal.Copy(bytes, 0, sidBuffer, bytes.Length);
            Marshal.StructureToPtr(new INTEGRITY_LABEL { Sid = sidBuffer, Attributes = 0x20 }, label, false);
            if (!SetTokenInformation(limited, 25, label, header + bytes.Length)) throw new Win32Exception();
            SetOwnerObjectAcl(limited, account);
            if (!IsLimited(limited)) throw new Win32Exception(5);
            return limited;
        } catch { if (limited != IntPtr.Zero) CloseHandle(limited); throw; }
        finally {
            if (label != IntPtr.Zero) Marshal.FreeHGlobal(label);
            if (disabledBuffer != IntPtr.Zero) Marshal.FreeHGlobal(disabledBuffer);
        }
    }

    static void SetOwnerObjectAcl(IntPtr token, string account)
    {
        // The admin token's default DACL can depend on the groups just disabled.
        // Allow this user to query its own token and create child-process/IPC
        // objects. This changes only the replacement token's default ACL.
        IntPtr descriptor, buffer = IntPtr.Zero;
        uint bytes;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptor("D:P(A;;GA;;;SY)(A;;GA;;;" + account + ")", 1,
            out descriptor, out bytes)) throw new Win32Exception();
        try {
            bool present, defaulted;
            IntPtr dacl;
            if (!GetSecurityDescriptorDacl(descriptor, out present, out dacl, out defaulted) || !present || dacl == IntPtr.Zero)
                throw new Win32Exception();
            buffer = Marshal.AllocHGlobal(IntPtr.Size);
            Marshal.WriteIntPtr(buffer, dacl);
            if (!SetTokenInformation(token, 6, buffer, IntPtr.Size)) throw new Win32Exception(); // TokenDefaultDacl
        } finally {
            if (buffer != IntPtr.Zero) Marshal.FreeHGlobal(buffer);
            LocalFree(descriptor);
        }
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
                    if (!IsLimited(token)) {
                        int size;
                        IntPtr linked;
                        if (GetTokenInformation(token, 19, out linked, IntPtr.Size, out size)) {
                            bool acceptable = false;
                            try { acceptable = Matches(linked) && IsLimited(linked); }
                            finally {
                                if (acceptable) { CloseHandle(token); token = linked; }
                                else CloseHandle(linked);
                            }
                        }
                        if (!IsLimited(token)) {
                            var limited = Restrict(token);
                            CloseHandle(token); token = limited;
                        }
                    }
                    if (!Matches(token) || !IsLimited(token)) throw new Win32Exception(5);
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
            var startup = new STARTUP { Size = Marshal.SizeOf(typeof(STARTUP)) };
            var command = new StringBuilder(Quote(node) + " " + Quote(entry) + " --windows-service " + Quote(config) +
                " --transport=wifi --interval-ms=300000 --bind=0.0.0.0 --port=8787 --owner-auth-only");
            // Let the owner's token select its desktop; do not allocate a console
            // or inherit any SYSTEM handles. Resume only inside the service job.
            const uint detachedUnicodeSuspended = 0x8 | 0x400 | 0x4;
            if (!CreateProcessAsUser(token, node, command, IntPtr.Zero, IntPtr.Zero, false, detachedUnicodeSuspended,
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
    [StructLayout(LayoutKind.Sequential)] struct INTEGRITY_LABEL { public IntPtr Sid; public uint Attributes; }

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
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool GetTokenInformation(IntPtr token, int type, out IntPtr result, int size, out int returned);
    [DllImport("advapi32.dll", EntryPoint = "GetTokenInformation", SetLastError = true)] static extern bool GetTokenInformationBuffer(IntPtr token, int type, IntPtr result, int size, out int returned);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool SetTokenInformation(IntPtr token, int type, IntPtr info, int size);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool ConvertStringSecurityDescriptorToSecurityDescriptor(string sddl, uint revision, out IntPtr descriptor, out uint size);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool GetSecurityDescriptorDacl(IntPtr descriptor, out bool present, out IntPtr dacl, out bool defaulted);

    [DllImport("advapi32.dll", SetLastError = true)] static extern bool CreateRestrictedToken(IntPtr token, uint flags, uint disabledCount, IntPtr disabled, uint privilegeCount, IntPtr privileges, uint restrictedCount, IntPtr restricted, out IntPtr limited);
    [DllImport("advapi32.dll", SetLastError = true)] static extern bool DuplicateTokenEx(IntPtr token, uint rights, IntPtr attributes, int impersonationLevel, int tokenType, out IntPtr copy);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool CreateProcessAsUser(IntPtr token, string app, StringBuilder cmd, IntPtr processAttrs, IntPtr threadAttrs, bool inherit, uint flags, IntPtr env, string cwd, ref STARTUP startup, out PROCESS process);
    [DllImport("userenv.dll", SetLastError = true)] static extern bool CreateEnvironmentBlock(out IntPtr env, IntPtr token, bool inherit);
    [DllImport("userenv.dll")] static extern bool DestroyEnvironmentBlock(IntPtr env);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CreateJobObject(IntPtr attrs, string name);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool SetInformationJobObject(IntPtr job, int type, ref JOB_LIMITS limits, uint size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);
    [DllImport("kernel32.dll", SetLastError = true)] static extern uint ResumeThread(IntPtr thread);
    [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr process, uint code);
    [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr process, out uint code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr handle, uint timeout);
    [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr buffer);

}
