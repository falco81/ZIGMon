using System;
using System.IO;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Tests;

/// <summary>(1.4.9) The deck's open file as the plugin reads it: plain UTF-8 JSON, and a move refused for a moment tried again.</summary>
public class DeckOpenFileSaveTests
{
    private static string NewFolder() => Path.Combine(Path.GetTempPath(), "zn-deckopen-" + Guid.NewGuid().ToString("N"));

    [Fact]
    public void Written_without_a_byte_order_mark()
    {
        string dir = NewFolder();
        try
        {
            Assert.True(DeckOpenFile.Save(dir, DeckOpenFile.Write(new[] { "power" }, Array.Empty<string>())));
            byte[] b = File.ReadAllBytes(Path.Combine(dir, DeckOpenFile.FileName));
            Assert.Equal((byte)'{', b[0]);   // 1.4.8 wrote EF BB BF first, and the plugin's JSON.parse refused the whole file
            Assert.False(File.Exists(Path.Combine(dir, DeckOpenFile.FileName + ".tmp")));
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }

    [Fact]
    public void A_move_refused_for_a_moment_is_tried_again()
    {
        string dir = NewFolder();
        try
        {
            int calls = 0, paused = 0;
            bool ok = DeckOpenFile.Save(dir, "{}", (from, to) =>
            {
                if (++calls < 3) throw new IOException("in use");
                File.Move(from, to, true);
            }, ms => paused += ms);
            Assert.True(ok);
            Assert.Equal(3, calls);
            Assert.True(paused > 0 && paused < 100, paused.ToString());
            Assert.Equal("{}", File.ReadAllText(Path.Combine(dir, DeckOpenFile.FileName)));

            calls = 0;
            Assert.False(DeckOpenFile.Save(dir, "{}", (_, _) => { calls++; throw new UnauthorizedAccessException(); }, _ => { }));
            Assert.Equal(4, calls);
        }
        finally { try { Directory.Delete(dir, true); } catch (IOException) { } }
    }
}
