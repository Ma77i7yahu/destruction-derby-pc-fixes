// Destruction Derby (Psygnosis, 1995) - Windows 95 S3D build (Diamond Stealth 3D 2000 OEM bundle) - modern PC fix installer.
// Puts the replacement AYAPI.DLL (Direct3D 9, embedded) and ayapi.ini into the game folder.
// DD.EXE is never changed. The original S3 AYAPI.DLL is kept as AYAPI_S3.DLL and put back on removal.
//
// Command line (used by the test harness):  DestructionDerbyFixSetup.exe /install <folder> | /remove <folder>
//   exit code 0 = ok, 2 = not a game folder / bad arguments, 3 = not the S3D build, 5 = error.
using System;
using System.Drawing;
using System.IO;
using System.Reflection;
using System.Security.Cryptography;
using System.Windows.Forms;

static class Setup {
    public const string Dll = "AYAPI.DLL", Kept = "AYAPI_S3.DLL", Ini = "ayapi.ini", Pak = "hdmenus.pak", Exe = "DD.EXE";
    public const string TestedExeMd5 = "d060a0dd240afa8f70a0a7656a43b16d";   // 467,456 bytes
    public const string S3DllMd5 = "c21a4f966928b7805f1718466dbab337";       // 144,080 bytes
    static readonly string[] Junk = { "ayapi.log", "ayapi_crash.log", "capture.txt" };

    public static byte[] Res(string name) {
        using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
        using (var m = new MemoryStream()) { s.CopyTo(m); return m.ToArray(); }
    }
    public static string Md5(byte[] b) {
        using (var m = MD5.Create()) return BitConverter.ToString(m.ComputeHash(b)).Replace("-", "").ToLowerInvariant();
    }
    public static string Md5File(string p) { return File.Exists(p) ? Md5(File.ReadAllBytes(p)) : null; }
    static readonly string OurDllMd5 = Md5(Res(Dll));

    public static bool IsGameFolder(string dir) {
        return !string.IsNullOrEmpty(dir) && File.Exists(Path.Combine(dir, Exe));
    }
    // The Windows S3D build ships AYAPI.DLL; the DOS version doesn't.
    public static bool IsS3DBuild(string dir) {
        return File.Exists(Path.Combine(dir, Dll)) || File.Exists(Path.Combine(dir, Kept))
            || Md5File(Path.Combine(dir, Exe)) == TestedExeMd5;
    }
    // Any version of this fix (they all contain the settings file's name; the S3 original doesn't).
    public static bool IsOurs(string dll) {
        return File.Exists(dll) && System.Text.Encoding.ASCII.GetString(File.ReadAllBytes(dll)).Contains(Ini);
    }
    public static bool OlderInstalled(string dir) { return !Installed(dir) && IsOurs(Path.Combine(dir, Dll)); }
    public static bool Installed(string dir) { return Md5File(Path.Combine(dir, Dll)) == OurDllMd5; }

    public static void Install(string dir) {
        string dll = Path.Combine(dir, Dll), kept = Path.Combine(dir, Kept), ini = Path.Combine(dir, Ini);
        if (File.Exists(dll) && !IsOurs(dll)) {   // updating an older version must leave the kept original alone
            if (File.Exists(kept)) File.Delete(kept);   // an older copy; the one in use is the real one
            File.Move(dll, kept);
        }
        File.WriteAllBytes(dll, Res(Dll));
        File.WriteAllBytes(Path.Combine(dir, Pak), Res(Pak));
        if (!File.Exists(ini)) File.WriteAllBytes(ini, Res(Ini));   // keep the player's own settings
        Directory.CreateDirectory(Path.Combine(dir, "MUSIC"));
    }

    public static void Remove(string dir) {
        string dll = Path.Combine(dir, Dll), kept = Path.Combine(dir, Kept);
        if (IsOurs(dll)) File.Delete(dll);
        if (File.Exists(kept) && !File.Exists(dll)) File.Move(kept, dll);
        foreach (var f in new[] { Ini, Pak }) {
            var p = Path.Combine(dir, f);
            if (File.Exists(p)) File.Delete(p);
        }
        foreach (var f in Junk) {
            var p = Path.Combine(dir, f);
            if (File.Exists(p)) File.Delete(p);
        }
        // MUSIC is left alone: it holds the player's own tracks.
    }
}

class SetupForm : Form {
    readonly TextBox folder = new TextBox();
    readonly Label status = new Label();
    readonly Button install = new Button(), remove = new Button();

    SetupForm() {
        Text = "Destruction Derby - Modern PC Fix";
        Font = new Font("Segoe UI", 9f);
        AutoScaleMode = AutoScaleMode.Dpi;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = false;
        StartPosition = FormStartPosition.CenterScreen;
        AutoSize = true; AutoSizeMode = AutoSizeMode.GrowAndShrink;
        Padding = new Padding(10);

        var root = new FlowLayoutPanel { FlowDirection = FlowDirection.TopDown, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, WrapContents = false };
        Controls.Add(root);
        var fl = new FlowLayoutPanel { AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, WrapContents = false, Margin = new Padding(0) };
        fl.Controls.Add(new Label { Text = "Game folder:", AutoSize = true, Margin = new Padding(0, 7, 4, 0) });
        folder.Width = 470; folder.Margin = new Padding(0, 3, 4, 0);
        folder.Leave += (s, e) => LoadFolder();
        fl.Controls.Add(folder);
        var browse = new Button { Text = "Browse...", AutoSize = true };
        browse.Click += (s, e) => {
            using (var d = new FolderBrowserDialog { Description = "Select the Destruction Derby folder (the one with DD.EXE and AYAPI.DLL)" }) {
                if (Directory.Exists(folder.Text)) d.SelectedPath = folder.Text;
                if (d.ShowDialog(this) == DialogResult.OK) { folder.Text = d.SelectedPath; LoadFolder(); }
            }
        };
        fl.Controls.Add(browse);
        root.Controls.Add(fl);
        status.AutoSize = true; status.MaximumSize = new Size(640, 0); status.Margin = new Padding(0, 4, 0, 6);
        root.Controls.Add(status);

        var info = new TextBox { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, Size = new Size(640, 230), BackColor = SystemColors.Info };
        info.Text =
            "For the Windows 95 S3D version of Destruction Derby (bundled with Diamond Stealth 3D 2000 cards). " +
            "It runs on modern Windows with any graphics card: no S3 ViRGE card or drivers needed.\r\n\r\n" +
            "- Drawn with Direct3D 9 at your screen's resolution, with smooth (filtered) textures.\r\n" +
            "- Widescreen races: a wider view that fills the screen (menus stay 4:3).\r\n" +
            "- Smooth, sharp GPU-drawn road and grass instead of the 320 x 200 software road.\r\n" +
            "- Steady scenery: walls, buildings and cars no longer wobble, and their textures no longer bend.\r\n" +
            "- Sharper menu pictures and lettering.\r\n" +
            "- Cars always use their full-detail models.\r\n" +
            "- No CD needed. CD music plays from MUSIC\\Track02.wav ... Track15.wav (or .mp3) if you add them.\r\n" +
            "- Fixes the crash on leaving the attract demo on Windows NT/10/11.\r\n\r\n" +
            "Files added to the game folder: AYAPI.DLL (replacement), hdmenus.pak (menu pictures) and ayapi.ini (settings). The original AYAPI.DLL is kept " +
            "as AYAPI_S3.DLL. DD.EXE is not changed. \"Remove\" puts everything back.";
        root.Controls.Add(info);

        var bl = new FlowLayoutPanel { AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, WrapContents = false, Margin = new Padding(0, 8, 0, 0) };
        install.Text = "Install"; install.AutoSize = true; install.Click += (s, e) => DoInstall();
        remove.Text = "Remove"; remove.AutoSize = true; remove.Click += (s, e) => DoRemove();
        var close = new Button { Text = "Close", AutoSize = true }; close.Click += (s, e) => Close();
        bl.Controls.AddRange(new Control[] { install, remove, close });
        root.Controls.Add(bl);

        folder.Text = FindGame();
        LoadFolder();
    }

    static string FindGame() {
        var here = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
        if (Setup.IsGameFolder(here)) return here;
        var subs = new[] { @"Psygnosis\Destruction Derby", @"Destruction Derby", @"DDERBY", @"DD", @"Game Files\Psygnosis\Destruction Derby", @"Games\Destruction Derby" };
        foreach (var pf in new[] { Environment.GetEnvironmentVariable("ProgramFiles(x86)"), Environment.GetEnvironmentVariable("ProgramFiles") }) {
            if (string.IsNullOrEmpty(pf)) continue;
            foreach (var sub in subs) {
                var p = Path.Combine(pf, sub);
                if (Setup.IsGameFolder(p)) return p;
            }
        }
        foreach (var dr in DriveInfo.GetDrives()) {
            if (dr.DriveType != DriveType.Fixed) continue;
            foreach (var sub in subs) {
                var p = Path.Combine(dr.RootDirectory.FullName, sub);
                if (Setup.IsGameFolder(p)) return p;
            }
        }
        return "";
    }

    string Dir { get { return folder.Text.Trim().Trim('"'); } }

    void LoadFolder() {
        install.Enabled = remove.Enabled = false;
        if (!Setup.IsGameFolder(Dir)) {
            status.ForeColor = Color.DarkRed;
            status.Text = Dir.Length == 0 ? "Choose the folder where Destruction Derby is installed." : "There's no DD.EXE in that folder.";
            return;
        }
        if (!Setup.IsS3DBuild(Dir)) {
            status.ForeColor = Color.DarkRed;
            status.Text = "That folder has no AYAPI.DLL, so it isn't the Windows S3D version of Destruction Derby (the DOS version won't work with this).";
            return;
        }
        string note = "";
        try {
            if (Setup.Md5File(Path.Combine(Dir, Setup.Exe)) != Setup.TestedExeMd5)
                note = " Your DD.EXE is a different version from the one this was tested with; it may not work.";
        } catch { }
        install.Enabled = true;
        if (Setup.Installed(Dir)) {
            remove.Enabled = true;
            status.ForeColor = Color.DarkGreen;
            status.Text = "The fix is installed. Install again to update it (your ayapi.ini settings are kept)." + note;
        } else if (Setup.OlderInstalled(Dir)) {
            remove.Enabled = true;
            status.ForeColor = Color.DarkGreen;
            status.Text = "Another version of this fix is installed. Install to update it (your ayapi.ini settings are kept)." + note;
        } else {
            remove.Enabled = File.Exists(Path.Combine(Dir, Setup.Kept)) || File.Exists(Path.Combine(Dir, Setup.Ini));
            status.ForeColor = SystemColors.ControlText;
            status.Text = "Ready to install." + note;
        }
    }

    bool Try(Action a) {
        try { a(); return true; }
        catch (UnauthorizedAccessException ex) {
            MessageBox.Show(this, "Windows denied access to the game folder. Right-click the installer and choose \"Run as administrator\".\r\n\r\n" + ex.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
        } catch (IOException ex) {
            MessageBox.Show(this, "Couldn't change the game folder. Close Destruction Derby if it's running and try again.\r\n\r\n" + ex.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
        }
        return false;
    }

    void DoInstall() {
        if (Try(() => Setup.Install(Dir)))
            MessageBox.Show(this, "Installed.\r\n\r\nStart DD.EXE as usual. Settings are in ayapi.ini in the game folder.\r\n\r\n" +
                "For music, put the CD's audio tracks in the MUSIC folder as Track02.wav ... Track15.wav (or .mp3).", Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
        LoadFolder();
    }

    void DoRemove() {
        if (Try(() => Setup.Remove(Dir)))
            MessageBox.Show(this, "Removed. The original S3 AYAPI.DLL is back in place.", Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
        LoadFolder();
    }

    [STAThread]
    static int Main(string[] args) {
        if (args.Length > 0) {
            try {
                if (args.Length != 2 || !Setup.IsGameFolder(args[1])) return 2;
                if (args[0] == "/install") { if (!Setup.IsS3DBuild(args[1])) return 3; Setup.Install(args[1]); }
                else if (args[0] == "/remove") Setup.Remove(args[1]);
                else return 2;
                return 0;
            } catch { return 5; }
        }
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Application.Run(new SetupForm());
        return 0;
    }
}
