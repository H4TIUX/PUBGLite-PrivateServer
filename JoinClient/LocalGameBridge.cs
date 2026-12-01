using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;

// Publishes the loopback session endpoint and live window required by the installed game.
// The lock belongs to the constructing thread and must be released on it.
internal sealed class LocalGameBridge : IDisposable {
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern IntPtr LoadLibrary(string file);
    [DllImport("kernel32.dll",CharSet=CharSet.Ansi,SetLastError=true)] static extern IntPtr GetProcAddress(IntPtr module,string symbol);
    [DllImport("kernel32.dll")] static extern bool FreeLibrary(IntPtr module);
    [DllImport("kernel32.dll")] static extern void SetLastError(uint error);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate IntPtr Construct(IntPtr storage);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate IntPtr ConstructClientLock(IntPtr storage,[MarshalAs(UnmanagedType.I1)] bool wait);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate void Destroy(IntPtr storage);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate void WritePort(IntPtr storage,int port);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate int ReadPort(IntPtr storage);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate void WriteWindow(IntPtr storage,ref IntPtr window);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate IntPtr ReadWindow(IntPtr storage);
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate byte CheckExists();
    [UnmanagedFunctionPointer(CallingConvention.Winapi)] delegate byte IsLocked(IntPtr storage);
    IntPtr module,writer,clientLock;Destroy destroy,destroyClientLock;
    T Resolve<T>(string symbol) where T:class {IntPtr p=GetProcAddress(module,symbol);if(p==IntPtr.Zero)throw new Win32Exception();return (T)(object)Marshal.GetDelegateForFunctionPointer(p,typeof(T));}
    internal LocalGameBridge(string dll,int port):this(dll,port,IntPtr.Zero) {}
    internal LocalGameBridge(string dll,int port,IntPtr window) {
        module=LoadLibrary(dll);if(module==IntPtr.Zero)throw new Win32Exception();
        try {
            if(Resolve<CheckExists>("?shm_check@shm@ipc@@YA_NXZ")()!=0)throw new InvalidOperationException("Close the current game session before joining the LAN match.");
            var create=Resolve<Construct>("?writer@shm@ipc@@YA?AVscoped_shm_writer@2@XZ");
            destroy=Resolve<Destroy>("??1scoped_shm_writer@ipc@@QEAA@XZ");
            var set=Resolve<WritePort>("?write_api_server_port@scoped_shm_writer@ipc@@QEBAXH@Z");
            writer=Marshal.AllocHGlobal(128);for(int i=0;i<128;i++)Marshal.WriteByte(writer,i,0);
            if(create(writer)==IntPtr.Zero)throw new InvalidOperationException("Could not create local IPC.");set(writer,port);
            if(window!=IntPtr.Zero){
                Resolve<WriteWindow>("?write_window_handle@scoped_shm_writer@ipc@@QEBAXAEBQEAUHWND__@@@Z")(writer,ref window);
                var createLock=Resolve<ConstructClientLock>("?lc_client_locker@mutex@ipc@@YA?AVlocker@12@_N@Z");
                destroyClientLock=Resolve<Destroy>("??1locker@mutex@ipc@@QEAA@XZ");
                clientLock=Marshal.AllocHGlobal(128);for(int i=0;i<128;i++)Marshal.WriteByte(clientLock,i,0);
                if(createLock(clientLock,false)==IntPtr.Zero || Resolve<IsLocked>("?is_locked@locker@mutex@ipc@@QEBA_NXZ")(clientLock)==0)throw new InvalidOperationException("Could not acquire the local game session lock.");
            }
        } catch {Dispose();throw;}
    }
    internal IntPtr VerifyWindow() {
        var create=Resolve<Construct>("?reader@shm@ipc@@YA?AVscoped_shm_reader@2@XZ");
        var get=Resolve<ReadWindow>("?read_window_handle@scoped_shm_reader@ipc@@QEBAPEAUHWND__@@XZ");
        var free=Resolve<Destroy>("??1scoped_shm_reader@ipc@@QEAA@XZ");
        IntPtr reader=Marshal.AllocHGlobal(128);for(int i=0;i<128;i++)Marshal.WriteByte(reader,i,0);
        try{if(create(reader)==IntPtr.Zero)throw new InvalidOperationException("Could not open local IPC.");return get(reader);}finally{free(reader);Marshal.FreeHGlobal(reader);}
    }
    internal int VerifyPort() {
        var create=Resolve<Construct>("?reader@shm@ipc@@YA?AVscoped_shm_reader@2@XZ");
        var get=Resolve<ReadPort>("?read_api_server_port@scoped_shm_reader@ipc@@QEBAHXZ");
        var free=Resolve<Destroy>("??1scoped_shm_reader@ipc@@QEAA@XZ");
        IntPtr reader=Marshal.AllocHGlobal(128);for(int i=0;i<128;i++)Marshal.WriteByte(reader,i,0);
        try{if(create(reader)==IntPtr.Zero)throw new InvalidOperationException("Could not open local IPC.");return get(reader);}finally{free(reader);Marshal.FreeHGlobal(reader);}
    }
    // The native locker destructor checks GetLastError after a successful
    // CloseHandle, which does not clear an earlier error. Clear it explicitly.
    public void Dispose(){if(clientLock!=IntPtr.Zero){if(destroyClientLock!=null){SetLastError(0);destroyClientLock(clientLock);}Marshal.FreeHGlobal(clientLock);clientLock=IntPtr.Zero;}if(writer!=IntPtr.Zero){if(destroy!=null)destroy(writer);Marshal.FreeHGlobal(writer);writer=IntPtr.Zero;}if(module!=IntPtr.Zero){FreeLibrary(module);module=IntPtr.Zero;}}
}
