// "Graphics" and "Controller" pages in the game's own options menu.
// The game builds its menu screens from small text scripts run through its command console
// ("prompt ..." opens a screen, "promptctrl ..." puts a text or button on it). When it runs the
// options screen's script we add two buttons; they open screens built the same way, with the game's
// own fonts, arrows and sounds. No game file is changed. Settings go to swat3d11.ini.
#include "qol.h"
#include "gamefix.h"
#include "hooks.h"
#include <stdio.h>
#include <stdarg.h>

namespace menu {

// ---- the game's console ----------------------------------------------------------------------
typedef int(__thiscall* LineFn)(void* con, char* line);
static LineFn g_line, g_script;                // the originals

static void* Console() {
    uint8_t* e = QolEngine();
    return e && Readable(e + 0x4bc, 4) ? *(void**)(e + 0x4bc) : nullptr;
}
void Con(const char* s) {
    void* c = Console();
    if (!c || !g_line) return;
    char buf[1000];
    lstrcpynA(buf, s, sizeof(buf));
    g_line(c, buf);
}
static void Conf(const char* fmt, ...) {
    char buf[1000];
    va_list ap; va_start(ap, fmt); _vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    Con(buf);
}

// ---- settings on the pages -------------------------------------------------------------------
struct Choice { int v; const char* text; };
struct Option {
    const char* label; int* val;
    const char *sec, *key;                     // in swat3d11.ini; no key = saved by pad::Save
    const Choice* list; int n;                 // fixed choices, or
    int lo, hi, step; const char* fmt;         // a range
    void (*changed)();
};
#define LIST(x) x, (int)(sizeof(x) / sizeof(x[0])), 0, 0, 0, nullptr
#define RANGE(lo, hi, step, fmt) nullptr, 0, lo, hi, step, fmt

static const Choice kOnOff[] = {{0, "OFF"}, {1, "ON"}};
static const Choice kTorch[] = {{0, "ORIGINAL"}, {1, "REAL BEAM"}};
static const Choice kFlash[] = {{0, "ORIGINAL"}, {50, "SUBTLE"}, {100, "NORMAL"}, {150, "STRONG"}};
static const Choice kDisplay[] = {{0, "WINDOW"}, {1, "FULL SCREEN"}};
static const Choice kLimit[] = {{0, "OFF"}, {30, "30"}, {60, "60"}, {75, "75"}, {90, "90"}, {100, "100"}, {120, "120"}, {144, "144"}, {165, "165"}, {240, "240"}};
static const Choice kFov[] = {{0, "NORMAL"}, {80, "80"}, {85, "85"}, {90, "90"}, {95, "95"}, {100, "100"}, {105, "105"}, {110, "110"}, {115, "115"}, {120, "120"}};
static const Choice kDist[] = {{1400, "ORIGINAL"}, {2100, "FAR"}, {2800, "VERY FAR"}, {4200, "MAXIMUM"}};
static const Choice kMsaa[] = {{0, "OFF"}, {2, "2x"}, {4, "4x"}, {8, "8x"}};
static const Choice kAniso[] = {{1, "OFF"}, {2, "2x"}, {4, "4x"}, {8, "8x"}, {16, "16x"}};
static int g_ao;                               // off / strength in one option
static const Choice kAO[] = {{0, "OFF"}, {50, "SUBTLE"}, {100, "NORMAL"}, {150, "STRONG"}};

static void Display() { be::SettingsChanged(); }
static void MsaaChanged() {                    // the two can't be used together
    if (g_cfg.msaa > 1 && g_cfg.ambientOcclusion) { g_cfg.ambientOcclusion = 0; g_ao = 0; IniWriteInt("Display", "AmbientOcclusion", 0); }
    be::SettingsChanged();
}
static void AOChanged() {
    g_cfg.ambientOcclusion = g_ao > 0;
    if (g_ao > 0) { g_cfg.aoStrength = g_ao; IniWriteInt("Display", "AOStrength", g_ao); }
    IniWriteInt("Display", "AmbientOcclusion", g_cfg.ambientOcclusion);
    if (g_ao > 0 && g_cfg.msaa > 1) { g_cfg.msaa = 0; IniWriteInt("Display", "MSAA", 0); }
    be::SettingsChanged();
}

static const Option kGraphics[] = {
    {"DISPLAY MODE", &g_cfg.fullscreen, "Display", "Fullscreen", LIST(kDisplay), Display},
    {"VERTICAL SYNC", &g_cfg.vsync, "Display", "VSync", LIST(kOnOff), nullptr},
    {"FRAME RATE LIMIT", &g_cfg.fpsLimit, "Display", "FrameLimit", LIST(kLimit), nullptr},
    {"FIELD OF VIEW", &g_cfg.fov, "Display", "FieldOfView", LIST(kFov), nullptr},
    {"DRAW DISTANCE", &g_cfg.drawDistance, "Game", "DrawDistance", LIST(kDist), GameFixDrawDistance},
    {"ANTI-ALIASING", &g_cfg.msaa, "Display", "MSAA", LIST(kMsaa), MsaaChanged},
    {"EDGE SMOOTHING", &g_cfg.fxaa, "Display", "FXAA", LIST(kOnOff), nullptr},
    {"TEXTURE DETAIL", &g_cfg.anisotropy, "Display", "Anisotropy", LIST(kAniso), nullptr},
    {"SMOOTH DISTANCE", &g_cfg.mipmaps, "Display", "Mipmaps", LIST(kOnOff), nullptr},
    {"CONTACT SHADOWS", &g_ao, nullptr, nullptr, LIST(kAO), AOChanged},
    {"SHARPENING", &g_cfg.sharpen, "Display", "Sharpen", RANGE(0, 100, 10, "%d%%"), nullptr},
    {"CONTRAST", &g_cfg.contrast, "Display", "Contrast", RANGE(50, 150, 5, "%d%%"), nullptr},
    {"COLOR", &g_cfg.saturation, "Display", "Saturation", RANGE(0, 200, 10, "%d%%"), nullptr},
    {"GAMMA", &g_cfg.gamma, "Display", "Gamma", RANGE(50, 200, 5, "%d%%"), nullptr},
    {"SMOOTH MENUS", &g_cfg.smoothUI, "Display", "SmoothUI", LIST(kOnOff), nullptr},
    {"SHOW WEAPON", &vm::g_vm.on, "Viewmodel", "Show", LIST(kOnOff), nullptr},
    {"FLASHLIGHT", &torch::g_on, "Flashlight", "RealBeam", LIST(kTorch), nullptr},
    {"MUZZLE FLASH", &flare::g_strength, "MuzzleFlash", "Light", LIST(kFlash), nullptr},
};
static const Option kController[] = {
    {"CONTROLLER", &g_pad.on, nullptr, nullptr, LIST(kOnOff), pad::Save},
    {"LOOK SPEED", &g_pad.speed, nullptr, nullptr, RANGE(10, 300, 10, "%d%%"), pad::Save},
    {"UP / DOWN SPEED", &g_pad.speedV, nullptr, nullptr, RANGE(10, 300, 10, "%d%%"), pad::Save},
    {"INVERT LOOK", &g_pad.invert, nullptr, nullptr, LIST(kOnOff), pad::Save},
    {"STICK DEAD ZONE", &g_pad.deadzone, nullptr, nullptr, RANGE(0, 50, 5, "%d%%"), pad::Save},
    {"SWAP STICKS", &g_pad.swapSticks, nullptr, nullptr, LIST(kOnOff), pad::Save},
    {"RUN AT FULL TILT", &g_pad.run, nullptr, nullptr, LIST(kOnOff), pad::Save},
};
enum { P_GRAPHICS, P_CONTROLLER, P_BUTTONS, P_COUNT, P_MISSIONS = P_COUNT };
static const int kRows[P_COUNT] = {18, 7, 16};
static const char* const kBack[P_COUNT] = {"swopt_graphics", "swopt_controller", "swopt_buttons"};   // background pictures

static void ValueText(const Option& o, char* out, int n) {
    int v = *o.val;
    for (int i = 0; i < o.n; i++) if (o.list[i].v == v) { lstrcpynA(out, o.list[i].text, n); return; }
    _snprintf(out, n, o.fmt ? o.fmt : "%d", v); out[n - 1] = 0;             // e.g. typed into the ini
}
static void Step(const Option& o, int d) {
    int v = *o.val;
    if (o.n) {
        int i;
        if (d > 0) { for (i = 0; i < o.n && o.list[i].v <= v; i++) {} if (i >= o.n) i = 0; }         // the next larger one, then round again
        else { for (i = o.n - 1; i >= 0 && o.list[i].v >= v; i--) {} if (i < 0) i = o.n - 1; }
        if (o.list == kMsaa) while (i > 0 && !be::MsaaSupported(o.list[i].v)) i = d > 0 ? 0 : i - 1;
        if (o.list == kAO && !be::AOAvailable()) i = 0;
        v = o.list[i].v;
    } else {
        v += d * o.step;
        if (v > o.hi) v = o.hi; if (v < o.lo) v = o.lo;
    }
    *o.val = v;
    if (o.key) IniWriteInt(o.sec, o.key, v);
    if (o.changed) o.changed();
}

// ---- drawing a page --------------------------------------------------------------------------
static const int kRowY = 70, kRowH = 24;
static int g_page = -1;                        // open page
static int g_id;                               // control names must be unique

static void Text(int x, int y, int x2, const char* font, const char* s, int align) {
    Conf("promptctrl \"text 6 %d %d ((swopt_t%d %d %d %d %d 255 0 255 0 1 1 0 1)%s (%s) %d 0 0 0)\"", x, y, g_id++, x, y, x2, y + 19, font, s, align);
}
static void Arrow(int x, int y, bool left, const char* cmd) {
    Conf("promptctrl \"button 6 %d %d ((swopt_a%d %d %d %d %d 0 0 0 %s 1 4 0 1)100000 0 0 (%s) (0) () (Rollover) (Rollover))\"",
         x, y, g_id++, x, y, x + 20, y + 19, left ? "op_left_arrow" : "op_right_arrow", cmd);
}
static void TextButton(int x, int y, const char* s, const char* cmd) {
    int id = g_id++;
    Conf("promptctrl \"textbutton 6 %d %d (((swopt_b%d %d %d %d %d 0 0 0 keymap_reset_background 1 3 0 1)100000 0 0 (%s) (0) (0) (Click) (Rollover))"
         "((swopt_c%d %d %d %d %d 255 0 255 0 1 1 0 1)hel_11pt_blue_gearslot (%s) 2 0 3 0)hel_11pt_blue_gearslot hel_11pt_gold_gearslot hel_11pt_blue_gearslot)\"",
         x, y, id, x, y, x + 129, y + 19, cmd, id, x, y, x + 129, y + 19, s);
}

static void Build(int page) {
    static const char* titles[P_COUNT] = {"GRAPHICS", "CONTROLLER", "CONTROLLER BUTTONS"};
    g_page = page;
    g_id = 0;
    Conf("prompt EPrompt %s %s 0 0 800 600 0", kBack[page], kBack[page]);
    Text(44, 22, 500, "baz_20pt_lt_blue_estab", titles[page], 0);
    for (int i = 0; i < kRows[page]; i++) {
        int y = kRowY + i * kRowH;
        char val[64], cmd[48];
        const char* label;
        if (page == P_BUTTONS) { label = pad::ButtonName(i); lstrcpynA(val, pad::ActionLabel(g_pad.bind[i]), sizeof(val)); }
        else {
            const Option& o = page == P_GRAPHICS ? kGraphics[i] : kController[i];
            label = o.label; ValueText(o, val, sizeof(val));
        }
        char up[64]; lstrcpynA(up, label, sizeof(up)); CharUpperA(up); CharUpperA(val);
        Text(113, y, 360, "baz_15pt_white", up, 0);
        Text(371, y, 582, "baz_15pt_white", val, 2);
        _snprintf(cmd, sizeof(cmd), "swopt step %d -1", i); Arrow(604, y, true, cmd);
        _snprintf(cmd, sizeof(cmd), "swopt step %d 1", i); Arrow(626, y, false, cmd);
    }
    Conf("promptctrl \"button 6 63 526 ((swopt_return 63 526 202 556 0 0 0 op_return_button 1 3 0 1)100000 0 0 (swopt back) (0) () (Chirp) (Rollover))\"");
    TextButton(611, 532, "DEFAULTS", "swopt defaults");
    if (page == P_CONTROLLER) TextButton(371, 300, "CHANGE BUTTONS", "swopt open 2");
    if (page == P_CONTROLLER) {
        Text(113, 360, 740, "hel_11pt_gray_general_text", pad::Connected() ? "Controller found." : "No controller found. PlayStation controllers need Steam Input or DS4Windows.", 0);
        Text(113, 382, 740, "hel_11pt_gray_general_text", "In missions, left stick moves and right stick looks. In menus, A chooses and B goes back.", 0);
        Text(113, 404, 740, "hel_11pt_gray_general_text", "Command menu: D-pad or right stick picks a line, A or right trigger gives the order, B closes it.", 0);
    }
    if (page == P_GRAPHICS) Text(210, 532, 600, "hel_11pt_gray_general_text", "Changes are saved at once.", 0);
}
// ---- custom missions: all of them on one page, instead of one by one -------------------------
// The game's table of missions; an entry: name, ..., +0x64 can be played, +0x68 title, +0x6c picture
static uint8_t** Missions(int* n) {
    *n = 0;
    uint8_t* e = QolEngine();
    uint8_t* t = e && Readable(e + 0x7e4, 4) ? *(uint8_t**)(e + 0x7e4) : nullptr;
    if (!Readable(t, 0x2c)) return nullptr;
    int c = *(int*)(t + 0x28); uint8_t** a = *(uint8_t***)(t + 0x24);
    if (c <= 0 || c > 2000 || !Readable(a, c * 4)) return nullptr;
    *n = c;
    return a;
}
static bool Playable(uint8_t* m) { return Readable(m, 0x70) && *(int*)(m + 0x64) && Readable(*(char**)m, 1); }
static const char* CurrentMission() {
    uint8_t* e = QolEngine();
    uint8_t* s = e && Readable(e + 0x774, 4) ? *(uint8_t**)(e + 0x774) : nullptr;
    const char* p = Readable(s, 0x14) ? *(const char**)(s + 0x10) : nullptr;
    return p && Readable(p, 1) ? p : "";
}
static const int kMisRows = 18, kMisPer = 36, kMisY = 71, kMisH = 24, kMisX = 44, kMisW = 262, kMisItemW = 256;
static int g_misPage, g_misShown[kMisPer], g_misCount;
static void SafeText(char* out, const char* in, int n) {           // for use inside a page script
    int k = 0;
    for (; *in && k < n - 1; in++) out[k++] = *in == '(' ? '[' : *in == ')' ? ']' : *in == '"' || *in == ';' || *in == '\n' ? ' ' : *in;
    out[k] = 0;
}
static void BuildMissions(bool atCurrent) {
    int n; uint8_t** a = Missions(&n);
    int total = 0, cur = -1;
    for (int i = 0; i < n; i++) if (Playable(a[i])) { if (!lstrcmpiA(*(char**)a[i], CurrentMission())) cur = total; total++; }
    int pages = (total + kMisPer - 1) / kMisPer;
    if (!total) return;
    if (atCurrent) g_misPage = cur < 0 ? 0 : cur / kMisPer;
    if (g_misPage >= pages) g_misPage = 0; if (g_misPage < 0) g_misPage = pages - 1;
    g_page = P_MISSIONS; g_id = 0; g_misCount = 0;
    Con("prompt EPrompt swopt_missions swopt_missions 0 0 800 600 0");
    Text(44, 22, 500, "baz_20pt_lt_blue_estab", "CUSTOM MISSIONS", 0);
    int k = -g_misPage * kMisPer;
    for (int i = 0; i < n; i++) {
        if (!Playable(a[i])) continue;
        int at = k++;
        if (at < 0 || at >= kMisPer) continue;
        const char* title = *(const char**)(a[i] + 0x68); const char* pic = *(const char**)(a[i] + 0x6c);
        char t[64], p[64];
        SafeText(t, title && Readable(title, 1) && *title && *title != '<' ? title : *(const char**)a[i], sizeof(t));
        SafeText(p, pic && Readable(pic, 1) ? pic : "", sizeof(p));
        int x = kMisX + at / kMisRows * kMisW, y = kMisY + at % kMisRows * kMisH, id = g_id++;
        const char* font = at + g_misPage * kMisPer == cur ? "hel_11pt_gold_gearslot" : "hel_11pt_blue_gearslot";
        Conf("promptctrl \"textbutton 6 %d %d (((swopt_b%d %d %d %d %d 0 0 0 swopt_item 1 3 0 1)100000 0 0 (swopt pick %d) (0) (0) (Click) (Rollover))"
             "((swopt_c%d %d %d %d %d 255 0 255 0 1 1 0 1)%s (%s) 0 0 3 0)%s hel_11pt_gold_gearslot %s)\"",
             x, y, id, x, y, x + kMisItemW, y + 21, i, id, x + 10, y + 1, x + kMisItemW, y + 21, font, t, font, font);
        g_misShown[g_misCount++] = i;
        if (*p) Conf("promptctrl \"sprite 6 594 84 (swopt_pic%d 594 84 721 179 128 128 128 %s 1 1 0 1)\"", i, p);
        if (atCurrent && at + g_misPage * kMisPer == cur) pad::FocusAt(x + 60, y + 10);
    }
    Conf("promptctrl \"button 6 63 526 ((swopt_return 63 526 202 556 0 0 0 op_return_button 1 3 0 1)100000 0 0 (swopt back) (0) () (Chirp) (Rollover))\"");
    if (pages > 1) {
        char s[32]; _snprintf(s, sizeof(s), "PAGE %d OF %d", g_misPage + 1, pages);
        Text(420, 532, 570, "baz_15pt_white", s, 2);
        Arrow(604, 532, true, "swopt page -1"); Arrow(626, 532, false, "swopt page 1");
    }
}
// The same steps as the game's own arrows
static void PickMission(int i) {
    int n; uint8_t** a = Missions(&n);
    char want[64];                                                          // test rig: always the same one
    if (g_rig && GetEnvironmentVariableA("SWAT3D11_MISSION", want, sizeof(want))) for (int k = 0; k < n; k++) if (!_stricmp(*(char**)a[k], want)) i = k;
    if (i < 0 || i >= n || !Playable(a[i])) return;
    uint8_t* e = QolEngine(); char* name = *(char**)a[i];
    void *session = *(void**)(e + 0x774), *setup = *(void**)(e + 0x7fc), *str = nullptr;
    if (!session || !setup) return;
    typedef void*(__thiscall* StrFn)(void*, const char*);
    typedef void(__thiscall* FreeFn)(void*);
    ((StrFn)0x452a20)(session, name);
    ((StrFn)0x440d20)(&str, name);
    ((StrFn)0x45bfe0)(setup, (const char*)&str);
    ((FreeFn)0x460f90)(&str);
    Log("custom mission picked from the list: %s", name);
}
// Per frame: the picture of the mission under the pointer (or the chosen one)
void Frame() {
    if (g_page != P_MISSIONS) return;
    int want = shell::ButtonCommand("swopt pick ");
    if (want < 0) { int n; uint8_t** a = Missions(&n); for (int i = 0; i < n; i++) if (Playable(a[i]) && !lstrcmpiA(*(char**)a[i], CurrentMission())) want = i; }
    char name[32]; _snprintf(name, sizeof(name), "swopt_pic%d", want);
    shell::ShowOnlySprite("swopt_pic", name);
}

static void Rebuild() { int p = g_page; Con("popprompts 1"); Build(p); }

static void Command(const char* a) {
    while (*a == ' ') a++;
    if (!strncmp(a, "open ", 5)) {
        int p = atoi(a + 5);
        if (p < 0 || p >= P_COUNT) return;
        g_ao = g_cfg.ambientOcclusion ? g_cfg.aoStrength : 0;
        if (p == P_BUTTONS) Con("popprompts 1");
        Build(p);
    } else if (!strncmp(a, "step ", 5)) {
        int row = 0, d = 0;
        if (sscanf(a + 5, "%d %d", &row, &d) != 2 || g_page < 0 || row < 0 || row >= kRows[g_page] || !d) return;
        if (g_page == P_BUTTONS) {
            int n = pad::ActionCount();
            g_pad.bind[row] = (g_pad.bind[row] + (d > 0 ? 1 : n - 1)) % n;
            pad::Save();
        } else Step(g_page == P_GRAPHICS ? kGraphics[row] : kController[row], d);
        Rebuild();
    } else if (!strncmp(a, "defaults", 8)) {
        if (g_page == P_GRAPHICS) {
            Config d;
            g_cfg.fullscreen = d.fullscreen; g_cfg.vsync = d.vsync; g_cfg.fpsLimit = d.fpsLimit; g_cfg.fov = d.fov; g_cfg.drawDistance = d.drawDistance;
            g_cfg.msaa = d.msaa; g_cfg.fxaa = d.fxaa; g_cfg.anisotropy = d.anisotropy; g_cfg.mipmaps = d.mipmaps; g_cfg.sharpen = d.sharpen;
            g_cfg.contrast = d.contrast; g_cfg.saturation = d.saturation; g_cfg.gamma = d.gamma; g_cfg.smoothUI = d.smoothUI;
            vm::g_vm.on = 0; torch::g_on = 0;
            g_ao = d.ambientOcclusion ? d.aoStrength : 0;
            for (auto& o : kGraphics) if (o.key) IniWriteInt(o.sec, o.key, *o.val);
            AOChanged();
            GameFixDrawDistance();
        } else if (g_page == P_BUTTONS) {
            PadConfig keep = g_pad; pad::Defaults();
            for (int i = 0; i < 16; i++) keep.bind[i] = g_pad.bind[i];
            g_pad = keep; pad::Save();
        } else {
            PadConfig keep = g_pad; pad::Defaults();
            for (int i = 0; i < 16; i++) g_pad.bind[i] = keep.bind[i];
            pad::Save();
        }
        Rebuild();
    } else if (!strncmp(a, "missions", 8)) BuildMissions(true);
    else if (!strncmp(a, "page ", 5)) { g_misPage += atoi(a + 5); Con("popprompts 1"); BuildMissions(false); }
    else if (!strncmp(a, "pick ", 5)) { PickMission(atoi(a + 5)); Con("popprompts 1"); g_page = -1; pad::FocusAt(250, 363); }
    else if (!strncmp(a, "back", 4)) {
        int p = g_page;
        Con("popprompts 1");
        g_page = -1;
        if (p == P_BUTTONS) Build(P_CONTROLLER);
    }
}

// ---- hooks -----------------------------------------------------------------------------------
static int __fastcall OnLine(void* con, void*, char* line) {
    if (line) {
        const char* s = line;
        while (*s == ' ' || *s == '>') s++;
        if (!strncmp(s, "swopt ", 6)) { char c[64]; lstrcpynA(c, s + 6, sizeof(c)); Command(c); return 1; }
    }
    return g_line(con, line);
}
void Typed(const char* s) { char b[256]; lstrcpynA(b, s, sizeof(b)); if (g_line && Console()) OnLine(Console(), nullptr, b); }
static int __fastcall OnScript(void* con, void*, char* file) {
    char name[64]; lstrcpynA(name, file ? file : "", sizeof(name));
    int r = g_script(con, file);
    CharLowerA(name);
    const char* f = name; while (*f == ' ') f++;
    if (!strncmp(f, "options.con", 11)) {
        g_page = -1; g_id = 1000;
        TextButton(440, 30, "GRAPHICS", "swopt open 0");
        TextButton(575, 30, "CONTROLLER", "swopt open 1");
        LogOnce("optbuttons", "options menu: Graphics and Controller buttons added");
    }
    static bool fromCallUp;                                        // controller: start on the option used most
    if (!strncmp(f, "mclogin.con", 11)) pad::FocusAt(632, 369);
    if (!strncmp(f, "mcopsops.con", 12) && fromCallUp) pad::FocusAt(405, 546);
    if (!strncmp(f, "options.con", 11)) pad::FocusAt(624, 83);
    fromCallUp = !strncmp(f, "createcustom.con", 16);
    if (fromCallUp) pad::FocusAt(400, 245);
    if (!strncmp(f, "createcustom.con", 16)) {
        g_page = -1; g_id = 1200;
        TextButton(335, 236, "MISSION LIST", "swopt missions");
    }
    return r;
}

// Sends a function to `hook`; returns a way to call the original. `n` = whole instructions at its
// start, at least 5 bytes, that can run from another address.
void* Detour(uintptr_t at, const char* expect, int n, void* hook) {
    if (!Readable((void*)at, n) || memcmp((void*)at, expect, n)) return nullptr;
    uint8_t* t = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!t) return nullptr;
    memcpy(t, (void*)at, n);
    t[n] = 0xe9; int32_t rel = (int32_t)(at + n - ((uintptr_t)t + n + 5)); memcpy(t + n + 1, &rel, 4);
    uint8_t jmp[8] = {0xe9, 0, 0, 0, 0, 0x90, 0x90, 0x90};
    rel = (int32_t)((uintptr_t)hook - (at + 5)); memcpy(jmp + 1, &rel, 4);
    DWORD old;
    if (!VirtualProtect((void*)at, n, PAGE_EXECUTE_READWRITE, &old)) return nullptr;
    memcpy((void*)at, jmp, n);
    VirtualProtect((void*)at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, n);
    return t;
}

void Init() {
    g_line = (LineFn)Detour(0x4218d0, "\xb8\x18\x14\x00\x00", 5, (void*)OnLine);
    if (g_line) g_script = (LineFn)Detour(0x422aa0, "\x6a\xff\x68\x7b\xc5\x63\x00", 7, (void*)OnScript);
    if (!g_line || !g_script) Log("options menu: this swat.exe build is not recognised - no Graphics / Controller pages, no controller buttons");
}

// ---- background pictures ---------------------------------------------------------------------
// Our own drawing in the style of the game's option screens. The game loads menu pictures by name
// from its folder, so they are written there when missing.
static uint8_t* g_bmp;
static void Px(int x, int y, int r, int g, int b) {
    if (x < 0 || y < 0 || x >= 800 || y >= 600) return;
    uint8_t* p = g_bmp + 54 + (599 - y) * 2400 + x * 3; p[0] = (uint8_t)b; p[1] = (uint8_t)g; p[2] = (uint8_t)r;
}
static void Box(int x0, int y0, int x1, int y1, int r, int g, int b) {
    for (int x = x0; x <= x1; x++) { Px(x, y0, r, g, b); Px(x, y1, r, g, b); }
    for (int y = y0; y <= y1; y++) { Px(x0, y, r, g, b); Px(x1, y, r, g, b); }
}
// One line of the mission list: normal, pointer on it, pressed, side by side
static bool WriteItem(const char* path) {
    const int w = 256 * 3, h = 21, size = 54 + w * 3 * h;
    uint8_t* b = (uint8_t*)calloc(1, size);
    if (!b) return false;
    BITMAPFILEHEADER fh = {0x4d42, (DWORD)size, 0, 0, 54};
    BITMAPINFOHEADER ih = {40, w, h, 1, 24, BI_RGB, (DWORD)(w * 3 * h), 0, 0, 0, 0};
    memcpy(b, &fh, 14); memcpy(b + 14, &ih, 40);
    static const uint8_t in[3][3] = {{8, 9, 11}, {30, 44, 66}, {52, 70, 98}}, edge[3][3] = {{40, 44, 54}, {110, 140, 180}, {170, 190, 215}};
    for (int s = 0; s < 3; s++) for (int y = 0; y < h; y++) for (int x = 0; x < 256; x++) {
        const uint8_t* c = x == 0 || y == 0 || x == 255 || y == h - 1 ? edge[s] : in[s];
        uint8_t* p = b + 54 + (h - 1 - y) * w * 3 + (s * 256 + x) * 3; p[0] = c[2]; p[1] = c[1]; p[2] = c[0];
    }
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD got = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, b, size, &got, nullptr) && got == (DWORD)size;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    free(b);
    return ok;
}
static bool WritePicture(const char* path, int rows, int button) {
    const int size = 54 + 2400 * 600;
    g_bmp = (uint8_t*)calloc(1, size);
    if (!g_bmp) return false;
    BITMAPFILEHEADER fh = {0x4d42, (DWORD)size, 0, 0, 54};
    BITMAPINFOHEADER ih = {40, 800, 600, 1, 24, BI_RGB, 2400 * 600, 0, 0, 0, 0};
    memcpy(g_bmp, &fh, 14); memcpy(g_bmp + 14, &ih, 40);
    for (int y = 0; y < 600; y++) for (int x = 0; x < 800; x++) {
        int l = 52 + (600 - y) / 60;                                         // blue-grey surround with a fine grid at the top right
        if (x > 560 && y < 60 && (x % 10 == 0 || y % 10 == 0)) l += 6 * (x - 560) / 240;
        Px(x, y, l - 6, l, l + 12);
        if (x >= 36 && x <= 768 && y >= 60 && y <= 567) { int d = (y & 1) ? 16 : 24; Px(x, y, d, d, d); }
    }
    Box(35, 59, 769, 568, 104, 112, 126); Box(36, 60, 768, 567, 66, 72, 84);
    Px(35, 59, 58, 64, 76); Px(769, 59, 58, 64, 76); Px(35, 568, 48, 54, 66); Px(769, 568, 48, 54, 66);
    for (int x = 64; x <= 740; x++) Px(x, 509, 168, 92, 48);
    for (int y = 71; y <= 509; y++) Px(740, y, 168, 92, 48);
    for (int i = 0; i < rows; i++) {
        int y0 = kRowY + i * kRowH - 3;
        for (int y = y0; y <= y0 + 22; y++) for (int x = 368; x <= 648; x++) if (x <= 585 || x >= 600) Px(x, y, 0, 0, 0);
        Box(368, y0, 585, y0 + 22, 46, 50, 60);
        for (int x = 113; x < 360; x++) if (x % 3 == 0) Px(x, y0 + 22, 46, 50, 60);
    }
    (void)button;
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD got = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, g_bmp, size, &got, nullptr) && got == (DWORD)size;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    free(g_bmp); g_bmp = nullptr;
    return ok;
}
void Early() {
    for (int p = 0; p < P_COUNT; p++) {
        char path[MAX_PATH]; _snprintf(path, MAX_PATH, "%s%s.bmp", g_dir, kBack[p]); path[MAX_PATH - 1] = 0;
        // (always written: the rows move when a version adds one)
        if (!WritePicture(path, kRows[p], 0)) Log("could not write %s (error %lu)", path, GetLastError());
    }
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH, "%sswopt_missions.bmp", g_dir); path[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES && !WritePicture(path, 0, 0)) Log("could not write %s (error %lu)", path, GetLastError());
    _snprintf(path, MAX_PATH, "%sswopt_item.bmp", g_dir); path[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES && !WriteItem(path)) Log("could not write %s (error %lu)", path, GetLastError());
}

}  // namespace menu
