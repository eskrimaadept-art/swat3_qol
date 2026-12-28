// SWAT 3 launcher: settings of the renderer / QoL mod (swat3d11.ini), the game's own mod list
// (the "Mods=" line of Swat.ini and the Mods folder) and a Play button.
// One exe for the .NET Framework that comes with Windows; the window's layout is in ui.xaml.
// Settings are saved the moment they are changed, one line at a time, so comments stay in place.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

[assembly: AssemblyTitle("SWAT 3 Launcher")]
[assembly: AssemblyVersion("2.5.3.0")]
[assembly: AssemblyFileVersion("2.5.3.0")]

static class Ini {
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool WritePrivateProfileString(string s, string k, string v, string f);
    [DllImport("kernel32", CharSet = CharSet.Unicode)] static extern int GetPrivateProfileString(string s, string k, string d, StringBuilder b, int n, string f);
    public static string Get(string file, string sec, string key, string def) {
        var b = new StringBuilder(8192);
        GetPrivateProfileString(sec, key, "", b, b.Capacity, file);
        string v = b.ToString(); int c = v.IndexOf(';'); if (c >= 0) v = v.Substring(0, c);
        v = v.Trim(); return v == "" ? def : v;
    }
    public static bool Set(string file, string sec, string key, string v) {
        if (WritePrivateProfileString(sec, key, v, file)) return true;
        MessageBox.Show("This could not be saved to " + Path.GetFileName(file) + ":\n" + new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error()).Message
            + "\n\nCheck that the file is not write-protected or open in another program.", "SWAT 3 Launcher", MessageBoxButton.OK, MessageBoxImage.Warning);
        return false;
    }
}

class Opt {
    public string Page, Group, Label, Help, Sec, Key, Def;
    public List<KeyValuePair<string, string>> Choices;     // null = on/off
    public Func<string> Get; public Action<string> Set;    // null = plain ini line
}

class Mod {
    public string Name, File, Note = "", Desc = "", Readme;
    public bool On, Missing;
    public HashSet<string> Files = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
}

class Launcher {
    const string Title = "SWAT 3 Launcher";
    readonly string dir; string exe;
    Window w; string page = "Play";
    readonly List<Opt> opts = new List<Opt>();
    readonly List<Action> refresh = new List<Action>();
    List<Mod> mods = new List<Mod>(); string selected;
    Process game;

    string P(string f) { return Path.Combine(dir, f); }
    string Cfg { get { return P("swat3d11.ini"); } }
    T F<T>(string n) where T : class { return w.FindName(n) as T; }
    Brush B(string n) { return (Brush)w.FindResource(n); }

    // ---- the settings ------------------------------------------------------------------------
    static List<KeyValuePair<string, string>> List(string s) {
        return s.Split('|').Select(x => { int i = x.IndexOf(':'); return new KeyValuePair<string, string>(x.Substring(0, i), x.Substring(i + 1)); }).ToList();
    }
    static List<KeyValuePair<string, string>> Range(int lo, int hi, int step) {
        var l = new List<KeyValuePair<string, string>>();
        for (int i = lo; i <= hi; i += step) l.Add(new KeyValuePair<string, string>(i.ToString(), i + "%"));
        return l;
    }
    string curPage, curGroup;
    Opt Add(string label, string help, string sec, string key, string def, List<KeyValuePair<string, string>> ch = null) {
        var o = new Opt { Page = curPage, Group = curGroup, Label = label, Help = help, Sec = sec, Key = key, Def = def, Choices = ch };
        o.Get = () => Ini.Get(Cfg, sec, key, def); o.Set = v => Ini.Set(Cfg, sec, key, v);
        opts.Add(o); return o;
    }
    void Define() {
        // defaults: those the mod itself uses when a line is missing (renderer/src/common.h, qol.cpp, pad.cpp, viewmodel.cpp)
        curPage = "Graphics"; curGroup = "Screen";
        Add("Display mode", "Full screen fills the monitor and is safe to alt-tab out of", "Display", "Fullscreen", "1", List("1:Full screen|0:Window"));
        Add("Mission resolution", "Menus always stay 4:3", "Game", "MissionResolution", "game", List("game:Set in the game|desktop:Same as monitor|1280x720:1280 x 720|1600x900:1600 x 900|1920x1080:1920 x 1080|2048x1152:2048 x 1152"));
        Add("Vertical sync", "Stops the picture tearing", "Display", "VSync", "1");
        Add("Frame rate limit", null, "Display", "FrameLimit", "0", List("0:No limit|30:30|60:60|75:75|90:90|100:100|120:120|144:144|165:165|240:240"));
        Add("Field of view", "Higher shows more at the sides", "Display", "FieldOfView", "0", List("0:Original|80:80\u00b0|85:85\u00b0|90:90\u00b0|95:95\u00b0|100:100\u00b0|105:105\u00b0|110:110\u00b0|115:115\u00b0|120:120\u00b0"));
        curGroup = "Quality";
        var aa = Add("Anti-aliasing", "Smoothest edges. Can't be combined with contact shadows", "Display", "MSAA", "0", List("0:Off|2:2x|4:4x|8:8x"));
        aa.Set = v => { if (v != "0") Ini.Set(Cfg, "Display", "AmbientOcclusion", "0"); Ini.Set(Cfg, "Display", "MSAA", v); };
        Add("Edge smoothing", "Lighter than anti-aliasing, and works with everything", "Display", "FXAA", "0");
        var ao = Add("Contact shadows", "Soft shading where surfaces meet. Turns anti-aliasing off", "Display", "AmbientOcclusion", "0", List("0:Off|50:Subtle|100:Normal|150:Strong"));
        ao.Get = () => Ini.Get(Cfg, "Display", "AmbientOcclusion", "0") == "0" ? "0" : Ini.Get(Cfg, "Display", "AOStrength", "100");
        ao.Set = v => { if (v != "0") { Ini.Set(Cfg, "Display", "MSAA", "0"); Ini.Set(Cfg, "Display", "AOStrength", v); } Ini.Set(Cfg, "Display", "AmbientOcclusion", v == "0" ? "0" : "1"); };
        Add("Texture detail", "Keeps floors and walls sharp at an angle", "Display", "Anisotropy", "8", List("1:Off|2:2x|4:4x|8:8x|16:16x"));
        Add("Smooth distance", "Less shimmering far away", "Display", "Mipmaps", "1");
        Add("Draw distance", "How far you can see", "Game", "DrawDistance", "2800", List("1400:Original|2100:Far|2800:Very far|4200:Maximum"));
        Add("Largest mod texture", "Raise it only if a mod says its textures are an invalid size", "Game", "MaxTextureSize", "2048", List("256:256|512:512|1024:1024|2048:2048|4096:4096"));
        curGroup = "Picture";
        Add("Sharpening", null, "Display", "Sharpen", "0", Range(0, 100, 10));
        Add("Contrast", null, "Display", "Contrast", "100", Range(50, 150, 5));
        Add("Color", null, "Display", "Saturation", "100", Range(0, 200, 10));
        Add("Brightness (gamma)", null, "Display", "Gamma", "100", Range(50, 200, 5));

        curPage = "Gameplay"; curGroup = "First person";
        Add("Show weapon", "See your own arms and gun", "Viewmodel", "Show", "0");
        Add("Weapon sway when looking", "How far the gun trails behind when you turn", "Viewmodel", "Inertia", "100", Range(0, 200, 10));
        Add("Weapon motion when walking", "How much the gun swings with your steps", "Viewmodel", "WalkMotion", "100", Range(0, 200, 10));
        Add("Lower weapon when running", "Muzzle towards the ground until you fire", "Viewmodel", "LowerWhenRunning", "1");
        Add("New M4 animations (trial)", "Smoother holding, firing and reloading; needs swat3d11_m4.anim in the game folder", "Viewmodel", "NewAnimations", "0");
        Add("Flashlight", "The real beam lights walls, floors and people alike", "Flashlight", "RealBeam", "0", List("0:Original|1:Real beam"));
        Add("Muzzle flash light", "Shots light up the room for a moment. Flickers with automatic fire", "MuzzleFlash", "Light", "0", List("0:Original|50:Subtle|100:Normal|150:Strong"));
        curGroup = "Animation";
        Add("Match steps to speed", "Feet stay planted instead of sliding when anyone walks or runs", "Animation", "MatchSteps", "1");
        curGroup = "Blood";
        Add("Bullet wounds and blood spray", "Wounds soak through clothes. Needs the game's own Blood setting on", "Blood", "Wounds", "0");
        curGroup = "Ragdolls (trial)";
        Add("Ragdoll deaths", "People who are killed fall as a real body, against walls, stairs and each other", "Ragdoll", "Deaths", "0");
        Add("Stagger before falling", "They fight for their feet, clutch the wound and writhe. Higher is longer, 0 is straight down", "Ragdoll", "Stagger", "100", Range(0, 200, 25));
        Add("Bullet push", "How hard shots knock a falling body about", "Ragdoll", "BulletPush", "100", Range(0, 300, 25));
        curGroup = "Command menu";
        Add("Menu button", null, "Controls", "ContextMenuKey", "Z", List("Z:Z|RMOUSE:Right mouse|MMOUSE:Middle mouse|XMOUSE:Mouse button 4|YMOUSE:Mouse button 5|Q:Q|TAB:Tab|NONE:Off"));
        Add("Switch team button", "Element, red team, blue team", "Controls", "TeamCycleKey", "WHEEL", List("WHEEL:Scroll wheel|XMOUSE:Mouse button 4|YMOUSE:Mouse button 5|MMOUSE:Middle mouse|TAB:Tab|NONE:Off"));
        Add("\"On my go\" button", "Right-click an order to hold it; this button sends red and blue together. Single-player", "Controls", "GoKey", "NONE", List("NONE:Off|G:G|X:X|TAB:Tab|MMOUSE:Middle mouse|XMOUSE:Mouse button 4|YMOUSE:Mouse button 5"));
        Add("Menu size", null, "Controls", "MenuSize", "70", Range(50, 150, 10));
        Add("Open at the selected team", "Off always opens the full menu", "Controls", "OpenAtSelectedTeam", "1");
        Add("Suggest reports", "Reports that fit what you are aiming at come first", "Controls", "ContextReports", "1");
        Add("Stack up in dynamic mode", null, "Controls", "DynamicStack", "1");
        curGroup = "Team and suspects";
        Add("Officer names", "Shown above each officer's head", "Nametags", "Show", "1");
        Add("Quick restrain", "Press your interact key next to someone who has complied", "QuickRestrain", "Enabled", "1");
        curGroup = "Starting up";
        Add("Skip intro videos", null, "Game", "SkipIntro", "0");
        Add("Redrawn menus", "Sharp text and full-screen pictures", "Display", "ModernMenu", "1");
        Add("Smooth menus", "Off shows the original sharp pixels", "Display", "SmoothUI", "1");

        curPage = "Controller"; curGroup = "Controller";
        Add("Use a controller", "Xbox style. Others need Steam Input or DS4Windows", "Controller", "Enabled", "1");
        Add("Look speed", null, "Controller", "LookSpeed", "100", Range(10, 300, 10));
        Add("Up and down speed", null, "Controller", "LookSpeedVertical", "70", Range(10, 300, 10));
        Add("Invert look", null, "Controller", "InvertLook", "0");
        Add("Stick dead zone", "Raise it if the view drifts by itself", "Controller", "Deadzone", "20", Range(0, 50, 5));
        Add("Swap sticks", null, "Controller", "SwapSticks", "0");
        Add("Run at full tilt", "Pushing the stick all the way runs", "Controller", "RunAtFullTilt", "1");
    }

    // ---- small pieces of the window ----------------------------------------------------------
    TextBlock Text(string s, double size = 14, string brush = "Ink") {
        return new TextBlock { Text = s, FontSize = size, Foreground = B(brush), TextWrapping = TextWrapping.Wrap };
    }
    Button Btn(string s, Action a) {
        var b = new Button { Content = s, Style = (Style)w.FindResource("Btn"), Margin = new Thickness(8, 0, 0, 0) };
        if (a != null) b.Click += delegate { a(); }; return b;
    }
    CheckBox Switch(string name, bool on, Action<bool> flip) {
        var c = new CheckBox { Style = (Style)w.FindResource("Switch"), VerticalAlignment = VerticalAlignment.Center };
        AutomationProperties.SetName(c, name); c.IsChecked = on;
        c.Checked += delegate { flip(true); }; c.Unchecked += delegate { flip(false); }; return c;
    }
    Border Row(string label, UIElement sub, UIElement control) {
        var d = new DockPanel { Margin = new Thickness(0, 9, 0, 9) };
        DockPanel.SetDock(control, Dock.Right); d.Children.Add(control);
        var s = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 20, 0) };
        s.Children.Add(Text(label, 15)); if (sub != null) s.Children.Add(sub);
        d.Children.Add(s);
        return new Border { Child = d, BorderBrush = B("Line"), BorderThickness = new Thickness(0, 0, 0, 1), Background = Brushes.Transparent };
    }
    UIElement Control(Opt o) {
        if (o.Choices == null) {
            var c = Switch(o.Label, o.Get() != "0", v => { if (v != (o.Get() != "0")) { o.Set(v ? "1" : "0"); Refresh(); } });
            refresh.Add(() => c.IsChecked = o.Get() != "0");
            return c;
        }
        var g = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        var val = new TextBlock { Width = 136, TextAlignment = TextAlignment.Center, VerticalAlignment = VerticalAlignment.Center, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
        Button less = Btn("\u25C0", null), more = Btn("\u25B6", null);
        foreach (var b in new[] { less, more }) { b.Width = 34; b.Height = 30; b.Padding = new Thickness(0); b.Margin = new Thickness(0); b.FontSize = 11; }
        AutomationProperties.SetName(less, o.Label + ": previous"); AutomationProperties.SetName(more, o.Label + ": next"); AutomationProperties.SetName(val, o.Label + ": value");
        less = Wire(less, o, -1); more = Wire(more, o, 1);
        refresh.Add(() => {
            string v = o.Get(); int i = Index(o, v);
            val.Text = i >= 0 ? o.Choices[i].Value : v;                     // something typed into the ini by hand is shown as it is
            less.IsEnabled = Next(o, -1) != null; more.IsEnabled = Next(o, 1) != null;
        });
        g.Children.Add(less); g.Children.Add(val); g.Children.Add(more);
        return g;
    }
    Button Wire(Button b, Opt o, int d) { b.Click += delegate { string n = Next(o, d); if (n != null) { o.Set(n); Refresh(); } }; return b; }
    static int Index(Opt o, string v) { return o.Choices.FindIndex(x => x.Key.Equals(v, StringComparison.OrdinalIgnoreCase)); }
    static string Next(Opt o, int d) {
        string v = o.Get(); int i = Index(o, v), n, k;
        if (i >= 0) { i += d; return i >= 0 && i < o.Choices.Count ? o.Choices[i].Key : null; }
        if (int.TryParse(v, out n) && int.TryParse(o.Choices[0].Key, out k)) {      // between two steps: go to the nearest one in that direction
            var nums = o.Choices.Select(x => int.Parse(x.Key));
            var side = d > 0 ? nums.Where(x => x > n).ToList() : nums.Where(x => x < n).Reverse().ToList();
            return side.Count > 0 ? side[0].ToString() : null;
        }
        return d > 0 ? o.Choices[0].Key : null;
    }
    void Refresh() { foreach (var a in refresh) a(); }

    // ---- pages ---------------------------------------------------------------------------------
    void Show(string p) {
        page = p; refresh.Clear();
        var rows = F<StackPanel>("Rows"); rows.Children.Clear();
        var act = F<StackPanel>("Actions"); act.Children.Clear();
        F<Border>("Detail").Visibility = Visibility.Collapsed;
        F<StackPanel>("PagePlay").Visibility = p == "Play" ? Visibility.Visible : Visibility.Collapsed;
        F<Border>("PagePanel").Visibility = p == "Play" ? Visibility.Collapsed : Visibility.Visible;
        F<TextBlock>("Heading").Text = p; F<ScrollViewer>("Scroll").ScrollToTop();
        if (p == "Play") ShowPlay();
        else if (p == "Mods") ShowMods();
        else {
            F<TextBlock>("Sub").Text = p == "Controller" ? "Choose what each button does in the game: Options, Controller, Change buttons." : "Saved as you change them. They apply the next time the game starts.";
            act.Children.Add(Btn("Restore defaults", () => {
                if (MessageBox.Show(w, "Set everything on the " + p + " page back to its default?", Title, MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
                foreach (var o in opts.Where(x => x.Page == p)) if (o.Get() != o.Def) o.Set(o.Def);
                Refresh();
            }));
            string group = null;
            foreach (var o in opts.Where(x => x.Page == p)) {
                if (o.Group != group && o.Group != p) rows.Children.Add(new TextBlock { Text = o.Group, FontFamily = (FontFamily)w.FindResource("Head"), FontSize = 18, Foreground = B("Gold"), Margin = new Thickness(0, group == null ? 4 : 22, 0, 2) });
                group = o.Group;
                rows.Children.Add(Row(o.Label, o.Help == null ? null : Text(o.Help, 12.5, "Dim"), Control(o)));
            }
            Refresh();
        }
    }

    bool Running() { return exe != null && Process.GetProcessesByName(Path.GetFileNameWithoutExtension(exe)).Length > 0; }
    void ShowPlay() {
        LoadMods();
        var on = mods.Where(m => m.On && !m.Missing).ToList();
        F<TextBlock>("PlayMods").Text = on.Count == 0 ? "No mods turned on" : on.Count == 1 ? "Mod: " + on[0].Name : on.Count + " mods: " + string.Join(", ", on.Select(m => m.Name));
        var pe = F<TextBlock>("PlayExe"); pe.Text = exe == null || exe.Equals("swat.exe", StringComparison.OrdinalIgnoreCase) ? "" : "Starts " + exe; pe.Visibility = pe.Text == "" ? Visibility.Collapsed : Visibility.Visible;
        var play = F<Button>("Play"); bool run = Running();
        play.IsEnabled = exe != null && !run; play.Content = run ? "Running" : "Play";
        string warn = exe == null ? "swat.exe isn't here. Put the launcher in your SWAT 3 folder, next to swat.exe."
            : !File.Exists(P("ddraw.dll")) ? "The graphics mod (ddraw.dll) isn't installed, so only the Mods page will change anything." : null;
        var t = F<TextBlock>("Warn"); t.Text = warn ?? ""; t.Visibility = warn == null ? Visibility.Collapsed : Visibility.Visible;
    }
    void Play() {
        if (exe == null || Running()) { ShowPlay(); return; }
        try { game = Process.Start(new ProcessStartInfo(P(exe)) { WorkingDirectory = dir, UseShellExecute = true }); }
        catch (System.ComponentModel.Win32Exception e) {
            if (e.NativeErrorCode != 1223) MessageBox.Show(w, "The game could not be started:\n" + e.Message, Title, MessageBoxButton.OK, MessageBoxImage.Warning);
            return;                                                     // 1223: the user said no to Windows' question
        }
        w.WindowState = WindowState.Minimized; ShowPlay();
    }

    // ---- mods ------------------------------------------------------------------------------------
    static readonly Regex Doc = new Regex(@"(\.(txt|cfg|html?|rtf|docx?|pdf|jbf|db|url|ini)|^readme.*)$", RegexOptions.IgnoreCase);
    readonly Dictionary<string, Mod> cache = new Dictionary<string, Mod>();
    static string Line(string cfg, string key) { var m = Regex.Match(cfg, @"^\s*" + key + @"\s+(.+?)\s*$", RegexOptions.Multiline); return m.Success ? m.Groups[1].Value : ""; }
    static string Read(Stream s) { using (var r = new StreamReader(s, Encoding.GetEncoding(1252))) return r.ReadToEnd(); }

    void Inspect(Mod m, IEnumerable<KeyValuePair<string, Func<Stream>>> files) {
        string cfg = null, readme = null; int models = 0, anims = 0, sounds = 0, pics = 0;
        foreach (var f in files) {
            string n = f.Key.Substring(f.Key.LastIndexOfAny(new[] { '/', '\\' }) + 1); if (n == "") continue;
            string l = n.ToLowerInvariant();
            if (l == "modmanager.cfg") cfg = Read(f.Value());
            else if (l.StartsWith("readme") && l.EndsWith(".txt") && readme == null) readme = Read(f.Value());
            if (Doc.IsMatch(n)) continue;
            m.Files.Add(n);
            if (l.EndsWith(".gsm")) models++; else if (l.EndsWith(".gsa")) anims++; else if (l.EndsWith(".cmp") || l.EndsWith(".wav")) sounds++;
            else if (l.EndsWith(".bmp") || l.EndsWith(".tga") || l.EndsWith(".jpg") || l.EndsWith(".gif")) pics++;
        }
        var parts = new List<string>();
        Action<int, string, string> count = (n, one, many) => { if (n > 0) parts.Add(n + " " + (n == 1 ? one : many)); };
        count(models, "model", "models"); count(anims, "animation", "animations"); count(sounds, "sound", "sounds"); count(pics, "picture", "pictures");
        m.Note = parts.Count > 0 ? string.Join(", ", parts) : m.Files.Count + " files";
        m.Desc = cfg == null ? "" : Line(cfg, "DESC"); m.Readme = readme;
    }
    void LoadMods() {
        var active = Ini.Get(P("Swat.ini"), "SWAT", "Mods", "").Split(',').Select(x => x.Trim()).Where(x => x != "").Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        var l = new List<Mod>(); string root = P("Mods");
        if (Directory.Exists(root)) foreach (string f in Directory.GetFileSystemEntries(root).OrderBy(x => x, StringComparer.OrdinalIgnoreCase)) {
            bool folder = Directory.Exists(f); string ext = Path.GetExtension(f).ToLowerInvariant();
            if (!folder && ext != ".zip" && ext != ".res") continue;
            string key = f + "|" + (folder ? Directory.GetLastWriteTimeUtc(f) : File.GetLastWriteTimeUtc(f)).Ticks; Mod m;
            if (!cache.TryGetValue(key, out m)) {
                m = new Mod { Name = folder ? Path.GetFileName(f) : Path.GetFileNameWithoutExtension(f), File = f };
                try {
                    if (folder) Inspect(m, Directory.GetFiles(f, "*", SearchOption.AllDirectories).Select(x => new KeyValuePair<string, Func<Stream>>(x, () => File.OpenRead(x))));
                    else using (var z = ZipFile.OpenRead(f)) Inspect(m, z.Entries.Select(x => new KeyValuePair<string, Func<Stream>>(x.FullName, () => x.Open())));
                } catch (Exception e) { m.Note = "Can't be opened: " + e.Message; }
                string bad = NameProblem(Path.GetFileName(f), folder); if (bad != null) m.Note = bad;
                cache[key] = m;
            }
            if (l.Any(x => x.Name.Equals(m.Name, StringComparison.OrdinalIgnoreCase))) continue;
            l.Add(m);
        }
        foreach (var m in l) m.On = active.Contains(m.Name, StringComparer.OrdinalIgnoreCase);
        foreach (string a in active) if (!l.Any(m => m.Name.Equals(a, StringComparison.OrdinalIgnoreCase)))
            l.Add(new Mod { Name = a, On = true, Missing = true, Note = "On in the game's list, but not in the Mods folder" });
        mods = l;
    }
    // the game leaves out names that are too long (0x4278f0), and a comma separates names in Swat.ini
    static string NameProblem(string n, bool folder) {
        if (n.IndexOf(',') >= 0 || n.IndexOf(';') >= 0) return "The game can't load it: rename it without commas or semicolons";
        int max = folder ? 31 : 35;
        return n.Length > max ? "The game skips it: shorten the name to " + (folder ? max : max - 4) + " characters or fewer" : null;
    }
    bool SaveMods() {
        string f = P("Swat.ini"), keep = P("Swat.ini.before-launcher");
        try { if (File.Exists(f) && !File.Exists(keep)) File.Copy(f, keep); } catch (Exception) { }
        return Ini.Set(f, "SWAT", "Mods", string.Join(",", mods.Where(m => m.On).Select(m => m.Name)));
    }
    void ShowMods() {
        LoadMods();
        F<TextBlock>("Sub").Text = "Turn on what you want, or drop a mod's .zip here.";
        var act = F<StackPanel>("Actions"); act.Children.Clear();
        act.Children.Add(Btn("Add mod", () => {
            var d = new Microsoft.Win32.OpenFileDialog { Filter = "SWAT 3 mods (*.zip;*.res)|*.zip;*.res", Multiselect = true, Title = "Choose the mod's .zip file" };
            if (d.ShowDialog(w) == true) AddMods(d.FileNames);
        }));
        act.Children.Add(Btn("Open folder", () => { Directory.CreateDirectory(P("Mods")); Process.Start("explorer.exe", "\"" + P("Mods") + "\""); }));
        act.Children.Add(Btn("Turn all off", () => { foreach (var m in mods) m.On = false; SaveMods(); ShowMods(); }));
        var rows = F<StackPanel>("Rows"); rows.Children.Clear();
        if (mods.Count == 0) rows.Children.Add(Text("No mods yet. Download a SWAT 3 mod as a .zip and add it here, without unpacking it.", 14, "Dim"));
        foreach (var x in mods) {
            var m = x; var c = Switch(m.Name, m.On, v => { m.On = v; selected = m.Name; SaveMods(); ShowMods(); });
            var sub = new StackPanel(); sub.Children.Add(Text(m.Note, 12.5, "Dim"));
            if (m.On) foreach (var o in mods.Where(q => q != m && q.On)) {
                int n = m.Files.Count(o.Files.Contains);
                if (n > 0) { var t = Text((n == 1 ? "1 file is" : n + " files are") + " also in " + o.Name + ". They may not work together.", 12.5); t.Foreground = new SolidColorBrush(Color.FromRgb(255, 217, 160)); sub.Children.Add(t); }
            }
            var row = Row(m.Name, sub, c); row.Cursor = Cursors.Hand; row.Padding = new Thickness(10, 0, 10, 0);
            if (m.Name == selected) row.Background = B("Field");
            row.MouseLeftButtonUp += delegate { selected = m.Name; ShowMods(); };
            rows.Children.Add(row);
        }
        Details(mods.FirstOrDefault(m => m.Name == selected));
    }
    void Details(Mod m) {
        var box = F<Border>("Detail"); box.Visibility = m == null || m.Missing ? Visibility.Collapsed : Visibility.Visible; if (m == null || m.Missing) return;
        var d = new DockPanel(); var b = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Orientation = Orientation.Horizontal }; DockPanel.SetDock(b, Dock.Right); d.Children.Add(b);
        if (m.Readme != null) b.Children.Add(Btn("Readme", () => Readme(m)));
        b.Children.Add(Btn("Remove", () => Remove(m)));
        foreach (Button q in b.Children) q.Background = new SolidColorBrush(Color.FromRgb(0x46, 0x40, 0x68));
        var s = new StackPanel(); s.Children.Add(new TextBlock { Text = m.Name, FontWeight = FontWeights.SemiBold });
        var t = Text(m.Desc != "" ? m.Desc : "This mod has no description" + (m.Readme != null ? ". Its readme may say more." : "."), 12.5, "Dim"); t.MaxHeight = 68; t.TextTrimming = TextTrimming.CharacterEllipsis; s.Children.Add(t);
        d.Children.Add(s); box.Child = d;
    }
    void Readme(Mod m) {
        new Window { Owner = w, Title = m.Name, Width = 700, Height = 560, WindowStartupLocation = WindowStartupLocation.CenterOwner, Background = B("Field"),
            Content = new TextBox { Text = m.Readme, IsReadOnly = true, TextWrapping = TextWrapping.Wrap, VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Background = Brushes.Transparent, Foreground = B("Ink"), BorderThickness = new Thickness(0), Padding = new Thickness(18), FontFamily = new FontFamily("Consolas") } }.ShowDialog();
    }
    void Remove(Mod m) {
        if (Running()) { MessageBox.Show(w, "Close the game first. It keeps its mods open while it runs.", Title, MessageBoxButton.OK, MessageBoxImage.Information); return; }
        if (MessageBox.Show(w, "Move " + Path.GetFileName(m.File) + " to the Recycle Bin?", Title, MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
        try {
            var ui = Microsoft.VisualBasic.FileIO.UIOption.OnlyErrorDialogs; var bin = Microsoft.VisualBasic.FileIO.RecycleOption.SendToRecycleBin;
            if (Directory.Exists(m.File)) Microsoft.VisualBasic.FileIO.FileSystem.DeleteDirectory(m.File, ui, bin); else Microsoft.VisualBasic.FileIO.FileSystem.DeleteFile(m.File, ui, bin);
            m.On = false; SaveMods();
        } catch (Exception e) { MessageBox.Show(w, "It could not be removed:\n" + e.Message, Title, MessageBoxButton.OK, MessageBoxImage.Warning); }
        ShowMods();
    }
    void AddMods(string[] files) {
        var bad = new List<string>();
        foreach (string f in files) {
            string n = Path.GetFileName(f), ext = Path.GetExtension(f).ToLowerInvariant(), to = P(Path.Combine("Mods", n)), why = NameProblem(n, false);
            try {
                if (ext != ".zip" && ext != ".res") why = "only .zip and .res files work. Unpack it and zip its contents first";
                else if (why == null) { using (var z = ZipFile.OpenRead(f)) if (z.Entries.Count == 0) why = "it is empty"; }
                if (why == null && File.Exists(to)) why = "a mod with this name is already there. Remove that one first";
                if (why == null) { Directory.CreateDirectory(P("Mods")); File.Copy(f, to); selected = Path.GetFileNameWithoutExtension(n); }
            } catch (InvalidDataException) { why = "the file is damaged or isn't really a .zip"; } catch (Exception e) { why = e.Message; }
            if (why != null) bad.Add(n + ": " + why);
        }
        F<RadioButton>("NavMods").IsChecked = true; Show("Mods");
        if (bad.Count > 0) MessageBox.Show(w, "Not added:\n\n" + string.Join("\n\n", bad), Title, MessageBoxButton.OK, MessageBoxImage.Warning);
    }

    // ---- start -------------------------------------------------------------------------------------
    Launcher(string d) {
        dir = d; Define();
        var exes = Directory.GetFiles(dir, "swat*.exe").Select(Path.GetFileName).Where(x => x.IndexOf("launcher", StringComparison.OrdinalIgnoreCase) < 0).ToList();
        exe = exes.FirstOrDefault(x => x.Equals("swat.exe", StringComparison.OrdinalIgnoreCase)) ?? exes.FirstOrDefault();
        using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream("ui.xaml")) w = (Window)XamlReader.Load(s);
        string art = P("swat3d11_launcher.jpg");
        if (File.Exists(art)) try { var b = new BitmapImage(); b.BeginInit(); b.CacheOption = BitmapCacheOption.OnLoad; b.UriSource = new Uri(art); b.EndInit(); var i = F<Image>("Art"); i.Source = b; Grid.SetColumnSpan(i, 2); } catch (Exception) { }
        double k = Math.Min(1, Math.Min(SystemParameters.WorkArea.Height / 782, SystemParameters.WorkArea.Width / 1000));
        F<Grid>("Root").LayoutTransform = new ScaleTransform(k, k); w.Width = double.NaN; w.Height = double.NaN;
        foreach (string p in new[] { "Play", "Graphics", "Gameplay", "Controller", "Mods" }) { string q = p; F<RadioButton>("Nav" + p).Checked += delegate { Show(q); }; }
        F<Button>("Play").Click += delegate { Play(); };
        F<Button>("Min").Click += delegate { w.WindowState = WindowState.Minimized; };
        F<Button>("Shut").Click += delegate { w.Close(); };
        w.MouseLeftButtonDown += (o, e) => { if (e.ButtonState == MouseButtonState.Pressed && page == "Play" || e.GetPosition(w).Y < 40) try { w.DragMove(); } catch (InvalidOperationException) { } };
        w.Activated += delegate { if (page == "Play") ShowPlay(); else if (page != "Mods") Refresh(); };      // the game may have changed them meanwhile
        var root = F<Grid>("Root");
        root.DragOver += (o, e) => { e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None; e.Handled = true; };
        root.Drop += (o, e) => { var f = e.Data.GetData(DataFormats.FileDrop) as string[]; if (f != null) w.Dispatcher.BeginInvoke(new Action(() => AddMods(f))); };
        var t = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1.5) };
        bool was = false;
        t.Tick += delegate { bool r = Running(); if (r == was) return; was = r; if (!r && game != null) { game = null; w.WindowState = WindowState.Normal; w.Activate(); } if (page == "Play") ShowPlay(); };
        t.Start();
        F<TextBlock>("Foot").Text = "Launcher 2.5.3";
    }

    [STAThread] static void Main(string[] a) {
        string d = AppDomain.CurrentDomain.BaseDirectory, start = "Play", shot = null, sel = null; string force = null; double scroll = 0;
        for (int i = 0; i + 1 < a.Length; i += 2) {                     // for testing
            if (a[i] == "-dir") d = Path.GetFullPath(a[i + 1]); else if (a[i] == "-page") start = a[i + 1]; else if (a[i] == "-shot") shot = a[i + 1];
            else if (a[i] == "-select") sel = a[i + 1]; else if (a[i] == "-exe") force = a[i + 1]; else if (a[i] == "-scroll") scroll = double.Parse(a[i + 1]);
        }
        var app = new Application();
        app.DispatcherUnhandledException += (o, e) => { MessageBox.Show("Something went wrong:\n" + e.Exception.Message, Title); e.Handled = true; };
        var l = new Launcher(d); l.selected = sel; if (force != null) l.exe = force;
        l.F<RadioButton>("Nav" + start).IsChecked = true; l.Show(start);
        if (shot != null) l.w.ContentRendered += delegate {
            l.F<ScrollViewer>("Scroll").ScrollToVerticalOffset(scroll); l.w.UpdateLayout();
            var r = new RenderTargetBitmap(1000, 782, 96, 96, PixelFormats.Pbgra32); r.Render(l.F<Grid>("Root"));
            var e = new PngBitmapEncoder(); e.Frames.Add(BitmapFrame.Create(r)); using (var s = File.Create(shot)) e.Save(s); l.w.Close();
        };
        app.Run(l.w);
    }
}
