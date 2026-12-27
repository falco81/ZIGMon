// (Pi, 1.12.0, the fourth bug hunt) the elevated SD helper's folders held open while it works. Each folder from the
// profile down to the answer folder and the backup's folder is opened with FILE_FLAG_BACKUP_SEMANTICS (a folder) and
// FILE_FLAG_OPEN_REPARSE_POINT (the junction or link itself, never its target), shared for reading and writing but not
// for deleting, so it cannot be renamed, removed or replaced by a junction while the handle is open; a reparse point is
// refused on the handle itself. A leaf file is made with CREATE_NEW and FILE_FLAG_OPEN_REPARSE_POINT: only if absent,
// never through a link.
using System;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using ZigmonNotifier.Core.SdCard;

namespace ZigmonNotifier.SdCard;

internal sealed class WindowsFolderPins : IFolderPins
{
    const uint GENERIC_READ = 0x80000000, GENERIC_WRITE = 0x40000000, FILE_READ_ATTRIBUTES = 0x80;
    const uint FILE_SHARE_READ = 1, FILE_SHARE_WRITE = 2, OPEN_EXISTING = 3, CREATE_NEW = 1;
    const uint FILE_FLAG_BACKUP_SEMANTICS = 0x02000000, FILE_FLAG_OPEN_REPARSE_POINT = 0x00200000;
    const uint FILE_ATTRIBUTE_DIRECTORY = 0x10, FILE_ATTRIBUTE_REPARSE_POINT = 0x400;

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);

    [StructLayout(LayoutKind.Sequential)]
    struct BY_HANDLE_FILE_INFORMATION
    {
        public uint Attributes; public long Created, Accessed, Written;
        public uint Volume, SizeHigh, SizeLow, Links, IndexHigh, IndexLow;
    }
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetFileInformationByHandle(SafeFileHandle h, out BY_HANDLE_FILE_INFORMATION info);

    public IDisposable? Pin(string folder)
    {
        var h = CreateFileW(@"\\?\" + Path.GetFullPath(folder), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero,
                            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, IntPtr.Zero);
        if (h.IsInvalid) { h.Dispose(); return null; }
        if (!GetFileInformationByHandle(h, out var info) || (info.Attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0
            || (info.Attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
        {
            h.Dispose();
            return null;
        }
        return h;
    }

    public Stream NewFile(string path)
    {
        var h = CreateFileW(@"\\?\" + Path.GetFullPath(path), GENERIC_READ | GENERIC_WRITE, 0, IntPtr.Zero, CREATE_NEW,
                            FILE_FLAG_OPEN_REPARSE_POINT, IntPtr.Zero);
        if (h.IsInvalid)
        {
            int err = Marshal.GetLastWin32Error();
            h.Dispose();
            throw new IOException("cannot make " + Path.GetFileName(path) + " (Windows error " + err + ")");
        }
        return new FileStream(h, FileAccess.ReadWrite);
    }
}
