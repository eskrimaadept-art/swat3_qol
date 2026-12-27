// Controller support. The game only knows mouse and keyboard, so the controller is turned into what
// it understands: in a mission the right stick becomes mouse movement and buttons become the game's
// own commands (the same "btn +fire" its key bindings use); in menus the sticks move the pointer.
// XInput controllers (Xbox and compatible). PlayStation controllers work through Steam Input or DS4Windows.
#include "qol.h"
#include "hooks.h"
#include <math.h>
#include <stdio.h>

PadConfig g_pad;

namespace pad {

enum { B_A, B_B, B_X, B_Y, B_LB, B_RB, B_LT, B_RT, B_UP, B_DOWN, B_LEFT, B_RIGHT, B_L3, B_R3, B_BACK, B_START, B_COUNT };
static const struct { const char* ini; const char* name; const char* def; } kButtons[B_COUNT] = {
    {"A", "A", "usegeneric"}, {"B", "B", "crouch"}, {"X", "X", "reload"}, {"Y", "Y", "@weapon"},
    {"LB", "Left bumper", "templeanleft"}, {"RB", "Right bumper", "templeanright"},
    {"LT", "Left trigger", "@orders"}, {"RT", "Right trigger", "fire"},
    {"Up", "D-pad up", "comply"}, {"Down", "D-pad down", "flashlight"}, {"Left", "D-pad left", "@team"}, {"Right", "D-pad right", "flashbang"},
    {"LS", "Left stick click", "movefast"}, {"RS", "Right stick click", "zoom"}, {"Back", "Back / View", "mstatusprompt"}, {"Start", "Start / Menu", "quitprompt"}};

// What a button can do: the game's command name, or one of ours (@)
static const struct { const char* cmd; const char* label; } kActions[] = {
    {"", "Nothing"}, {"fire", "Fire"}, {"usegeneric", "Interact"}, {"@orders", "Command menu"}, {"@team", "Switch team"}, {"@go", "Go (held orders)"},
    {"comply", "Shout for compliance"}, {"reload", "Reload"}, {"@weapon", "Switch weapon"}, {"gun1", "Primary weapon"}, {"gun2", "Sidearm"},
    {"ammo1", "Ammo type 1"}, {"ammo2", "Ammo type 2"}, {"zoom", "Zoom"}, {"flashlight", "Flashlight"}, {"movefast", "Run"}, {"crouch", "Crouch / stand"},
    {"templeanleft", "Lean left"}, {"templeanright", "Lean right"}, {"llean", "Lean left and stay"}, {"rlean", "Lean right and stay"}, {"nolean", "Stop leaning"},
    {"flashbang", "Flashbang"}, {"csgas", "CS gas"}, {"chemlite", "Lightstick"}, {"semtex", "Breaching charge"}, {"toolkit", "Toolkit"},
    {"handcuffs", "Handcuffs"}, {"optiwand", "Optiwand"}, {"stealth", "Stealth mode"}, {"dynamic", "Dynamic mode"},
    {"remoteview", "Officer camera"}, {"mstatusprompt", "Mission status"}, {"weaponstatus", "Weapon status"}, {"crsttoggle", "Crosshair on / off"},
    {"quitprompt", "Pause menu"}};
static const int kActionCount = sizeof(kActions) / sizeof(kActions[0]);

const char* ButtonName(int b) { return kButtons[b].name; }
int ActionCount() { return kActionCount; }
const char* ActionLabel(int a) { return kActions[a].label; }
static int ActionByName(const char* s) {
    if (!_stricmp(s, "none")) return 0;
    for (int i = 0; i < kActionCount; i++) if (!_stricmp(kActions[i].cmd, s)) return i;
    return -1;
}
const char* LabelFor(const char* action) {
    int a = ActionByName(action);
    for (int i = 0; i < B_COUNT; i++) if (g_pad.bind[i] == a) return kButtons[i].name;
    return nullptr;
}

// ---- XInput ----------------------------------------------------------------------------------
struct XGamepad { uint16_t buttons; uint8_t lt, rt; int16_t lx, ly, rx, ry; };
struct XState { uint32_t packet; XGamepad pad; };
typedef DWORD(WINAPI* XGetStateFn)(DWORD, XState*);
static XGetStateFn g_get;
static int g_index = -1;
static DWORD g_nextLook;                     // when to look for a controller again
static DWORD g_lastPad, g_lastOther;

static bool ReadPad(rig::Pad* s) {
    if (rig::g_padState.on) { *s = rig::g_padState; return true; }
    if (!g_get) return false;
    XState x = {};
    if (g_index < 0) {                       // asking about missing controllers is slow: not every frame
        DWORD now = GetTickCount();
        if ((int)(now - g_nextLook) < 0) return false;
        g_nextLook = now + 2000;
        for (int i = 0; i < 4; i++) if (g_get(i, &x) == ERROR_SUCCESS) { g_index = i; Log("controller %d connected", i + 1); break; }
        if (g_index < 0) return false;
    } else if (g_get(g_index, &x) != ERROR_SUCCESS) { Log("controller %d disconnected", g_index + 1); g_index = -1; return false; }
    auto axis = [](int16_t v) { float f = v / 32767.f; return f < -1 ? -1.f : f; };
    s->buttons = x.pad.buttons;
    s->lx = axis(x.pad.lx); s->ly = axis(x.pad.ly); s->rx = axis(x.pad.rx); s->ry = axis(x.pad.ry);
    s->lt = x.pad.lt / 255.f; s->rt = x.pad.rt / 255.f;
    return true;
}
bool Connected() { return g_index >= 0 || rig::g_padState.on; }
void OtherInput() { g_lastOther = GetTickCount(); }
bool InUse() { return g_pad.on && g_lastPad && (int)(g_lastPad - g_lastOther) >= 0 && Connected(); }

// ---- commands --------------------------------------------------------------------------------
static bool g_held[B_COUNT];                 // buttons we act on right now
static bool g_btnDown[B_COUNT];              // "btn +" sent and not yet taken back
static bool g_dir[5];                        // up, down, left, right, run
static bool g_click, g_secondary;
static bool g_pointer = true;                // menus: the pointer is in use (mouse or right stick), not the option frame
static DWORD g_navNext;

static void Btn(const char* cmd, bool down) {
    char line[64];
    _snprintf(line, sizeof(line), "btn %c%s", down ? '+' : '-', cmd); line[sizeof(line) - 1] = 0;
    menu::Con(line);
}
// The game's crouch command only goes down; "stand" gets up again
static bool Crouched() {
    const Vec<tags::CharView>* cs = tags::Chars(nullptr);
    const tags::CharView* me = nullptr;              // the one the camera is in
    if (cs) for (auto& c : *cs) if (c.dist < 40 && (!me || c.dist < me->dist)) me = &c;
    return me && Readable(me->c + 0x9f0, 4) && *(float*)(me->c + 0x9f0) < -6;      // eye offset: 0 standing, -12 crouched
}
static void Action(int b, bool down) {
    const char* c = kActions[g_pad.bind[b]].cmd;
    if (!c[0]) return;
    if (c[0] == '@') {
        if (!down) return;
        if (!strcmp(c, "@orders")) ctx::MenuKey();
        else if (!strcmp(c, "@team")) ctx::CycleTeam();
        else if (!strcmp(c, "@go")) ctx::Go();
        else if (!strcmp(c, "@weapon")) { g_secondary = !g_secondary; const char* g = g_secondary ? "gun2" : "gun1"; Btn(g, true); Btn(g, false); }
        return;
    }
    if (down && !strcmp(c, "usegeneric") && qc::Interact(true)) return;
    if (!strcmp(c, "crouch")) {
        if (down) { const char* s = Crouched() ? "stand" : "crouch"; Btn(s, true); Btn(s, false); }
        return;
    }
    if (!strcmp(c, "gun1") && down) g_secondary = false;
    if (!strcmp(c, "gun2") && down) g_secondary = true;
    if (down) { g_btnDown[b] = true; Btn(c, true); }
    else if (g_btnDown[b]) { g_btnDown[b] = false; Btn(c, false); }
}
static const char* kDirCmd[5] = {"up", "down", "left", "right", "movefast"};
static void Dir(int i, bool on) { if (g_dir[i] != on) { g_dir[i] = on; Btn(kDirCmd[i], on); } }

static void ReleaseAll() {
    for (int i = 0; i < 5; i++) Dir(i, false);
    for (int b = 0; b < B_COUNT; b++) if (g_btnDown[b]) Action(b, false);
    if (g_click) { g_click = false; HooksMouseButton(false); }
}

// Stick with a round deadzone: x, y keep their direction, the length runs 0..1 outside the deadzone
static float Stick(float& x, float& y) {
    float m = sqrtf(x * x + y * y), dz = g_pad.deadzone / 100.f;
    if (m <= dz) { x = y = 0; return 0; }
    float n = (m - dz) / (0.98f - dz); if (n > 1) n = 1;
    x = x / m * n; y = y / m * n;
    return n;
}

static float LookSensitivity() {              // radians the game turns per pixel of mouse movement (its mouse speed option)
    uint8_t* e = QolEngine();
    float s = e && Readable(e + 0x678, 4) ? *(float*)(e + 0x678) : 0;
    return s >= 0.0001f && s <= 0.1f ? s : 0.003f;
}
static bool GameInverted() { uint8_t* e = QolEngine(); return e && Readable(e + 0x55c, 4) && *(int*)(e + 0x55c) != 0; }

enum Mode { M_OFF, M_MENU, M_GAME, M_ORDERS };
static Mode g_mode;

// ---- menus: from option to option --------------------------------------------------------------
static bool g_stickPointer;                  // ... moved there with the right stick
static DWORD g_menuNext, g_quiet;            // key repeat; no jumping while a click changes the screen
static int g_menuDx, g_menuDy;
static struct { int phase, x, y; DWORD t; } g_tap;       // a click we make ourselves: move, press, release
static struct { int x, y; DWORD t; } g_focus;

static void PutOn(int x, int y) { HooksSetCursor(x, y); }
static void Tap(int x, int y) { g_tap = {1, x, y, GetTickCount()}; PutOn(x, y); }
void FocusAt(int x, int y) { g_focus = {x, y, GetTickCount()}; if (!g_focus.t) g_focus.t = 1; }
bool HidePointer() { return g_pad.on && g_mode == M_MENU && !g_pointer && Connected() && shell::Targets().size() > 0; }

static void MenuPoll(const bool* now_, const bool* pressed, const bool* released, float mx, float my, float mm, float lx, float ly, float lm, double dt) {
    DWORD t = GetTickCount();
    int w, h; be::GetVirtualMode(&w, &h);
    int cx = 0, cy = 0; HooksCursor(&cx, &cy);
    if (!g_pointer && HooksPointerMoved()) { g_pointer = true; g_stickPointer = false; }       // the mouse was moved
    if (g_tap.phase) {                                                // our own click under way
        if (g_tap.phase == 1 && t - g_tap.t >= 25) { HooksMouseButton(true); g_tap.phase = 2; g_tap.t = t; }
        else if (g_tap.phase == 2 && t - g_tap.t >= 35) { HooksMouseButton(false); g_tap.phase = 3; g_tap.t = t; }
        else if (g_tap.phase == 3 && t - g_tap.t >= 25) { g_tap.phase = 0; g_quiet = t + 60; }
        return;
    }
    if (lm > 0) {                                                     // right stick: the free pointer
        double v = h * 1.15 * pow(lm, 1.2) * dt;
        HooksMoveCursor(lx * v, -ly * v);
        g_pointer = g_stickPointer = true;
    }
    int dx = now_[B_LEFT] ? -1 : now_[B_RIGHT] ? 1 : 0, dy = now_[B_UP] ? -1 : now_[B_DOWN] ? 1 : 0;
    if (!dx && !dy && mm > 0.45f) { if (fabsf(mx) > fabsf(my) * 1.2f) dx = mx > 0 ? 1 : -1; else if (fabsf(my) > fabsf(mx) * 1.2f) dy = my > 0 ? -1 : 1; else { dx = g_menuDx; dy = g_menuDy; } }
    if (dx) dy = 0;
    bool step = false;
    const bool wake = pressed[B_A] && g_pointer && !g_stickPointer && !shell::At(cx, cy);         // from the mouse to the controller
    if (dx != g_menuDx || dy != g_menuDy) { step = dx || dy; g_menuNext = t + 380; g_menuDx = dx; g_menuDy = dy; }
    else if ((dx || dy) && (int)(t - g_menuNext) >= 0) { step = true; g_menuNext = t + 110; }

    static int sub;                                                   // a submenu opened: into it
    const shell::Target* s = shell::Submenu();
    if ((s ? s->r.left : 0) != sub) {
        sub = s ? s->r.left : 0;
        if (s && !g_pointer) { PutOn(s->cx, s->cy); return; }
    }
    static void* page;                                                // a page in a mission: never start on Yes
    if (shell::MissionPage() != page) {
        page = shell::MissionPage();
        const shell::Target* f = page && !g_pointer ? shell::First(cx, cy) : nullptr;
        if (f) { PutOn(f->cx, f->cy); return; }
    }
    if (g_focus.t && !g_pointer) {                                    // a page asked for its option
        const shell::Target* f = shell::At(g_focus.x, g_focus.y);
        if (f && t - g_focus.t > 40) { PutOn(f->cx, f->cy); cx = f->cx; cy = f->cy; g_focus.t = 0; }
        else if (t - g_focus.t > 800) g_focus.t = 0;
    }
    const shell::Target* at = shell::At(cx, cy);
    if (wake) {
        const shell::Target* n = shell::First(cx, cy);
        if (n) { g_pointer = false; PutOn(n->cx, n->cy); return; }
    }
    if (step) {
        bool was = g_pointer;
        if (at && !was && at->pair && dx) { Tap(dx < 0 ? at->lx : at->rx, at->cy); return; }
        const shell::Target* n = !at ? (shell::First(cx, cy)) : was ? at : shell::Next(*at, dx, dy);
        if (n || at) { if (!n) n = at; g_pointer = false; PutOn(n->cx, n->cy); at = n; }
    } else if (!g_pointer && !at && (int)(t - g_quiet) > 200) {       // the screen changed under us
        const shell::Target* n = shell::First(cx, cy);
        if (n) { PutOn(n->cx, n->cy); at = n; }
    }
    if (pressed[B_A]) {
        if (at && at->pair && !g_pointer) Tap(at->rx, at->cy);
        else { g_click = true; HooksMouseButton(true); }
    }
    if (released[B_A] && g_click) { g_click = false; HooksMouseButton(false); g_quiet = t; }
    if (pressed[B_B] || pressed[B_START] || pressed[B_BACK]) {
        const shell::Target* b = shell::BackTarget();
        if (b) Tap(b->cx, b->cy);
        else if (!shell::OnMainMenu()) { HooksKey(VK_ESCAPE, true); HooksKey(VK_ESCAPE, false); }
    }
}

static void Poll() {
    static LARGE_INTEGER freq, last;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    double dt = last.QuadPart ? (double)(now.QuadPart - last.QuadPart) / freq.QuadPart : 0;
    if (dt && dt < 0.001) return;
    last = now;
    if (dt > 0.1) dt = 0.1;

    rig::Pad s = {};
    bool ok = g_pad.on && HooksFocused() && ReadPad(&s);
    Mode mode = !ok ? M_OFF : ctx::Active() ? M_ORDERS : HooksMouseLook() && ctx::InGame() ? M_GAME : M_MENU;
    static const uint16_t bits[B_COUNT] = {0x1000, 0x2000, 0x4000, 0x8000, 0x100, 0x200, 0, 0, 1, 2, 4, 8, 0x40, 0x80, 0x20, 0x10};
    bool now_[B_COUNT];
    for (int b = 0; b < B_COUNT; b++) now_[b] = ok && (s.buttons & bits[b]) != 0;
    now_[B_LT] = ok && s.lt > (g_held[B_LT] ? 0.3f : 0.45f);
    now_[B_RT] = ok && s.rt > (g_held[B_RT] ? 0.3f : 0.45f);

    if (mode != g_mode) {
        LogV(2, "controller mode %d -> %d", g_mode, mode);
        ReleaseAll();
        if (g_tap.phase == 2) HooksMouseButton(false);
        g_tap.phase = 0;
        g_mode = mode;
        if (mode == M_MENU) { g_pointer = !InUse(); g_stickPointer = false; HooksPointerSeen(); }
        g_navNext = 0;
    }
    float mx = s.lx, my = s.ly, lx = s.rx, ly = s.ry;
    if (g_pad.swapSticks) { mx = s.rx; my = s.ry; lx = s.lx; ly = s.ly; }
    float mm = Stick(mx, my), lm = Stick(lx, ly);
    bool any = mm > 0 || lm > 0;
    for (int b = 0; b < B_COUNT; b++) any |= now_[b];
    if (any) g_lastPad = GetTickCount();

    bool pressed[B_COUNT], released[B_COUNT];
    for (int b = 0; b < B_COUNT; b++) { pressed[b] = now_[b] && !g_held[b]; released[b] = !now_[b] && g_held[b]; g_held[b] = now_[b]; }

    switch (mode) {
    case M_OFF: break;
    case M_GAME:
    case M_ORDERS: {
        // moving works with the command menu open too
        Dir(0, my > 0.38f); Dir(1, my < -0.38f); Dir(2, mx < -0.38f); Dir(3, mx > 0.38f);
        Dir(4, g_pad.run && mm > (g_dir[4] ? 0.8f : 0.93f));
        if (mode == M_ORDERS) {
            int d = now_[B_UP] || ly > 0.5f ? -1 : now_[B_DOWN] || ly < -0.5f ? 1 : 0;
            DWORD t = GetTickCount();
            if (!d) g_navNext = 0;
            else if (!g_navNext || (int)(t - g_navNext) >= 0) { ctx::Nav(d); g_navNext = t + (g_navNext ? 110 : 350); if (!g_navNext) g_navNext = 1; }
            if (pressed[B_A] || pressed[B_RT]) ctx::Accept();
            else if (pressed[B_B]) ctx::Cancel();
            else if (pressed[B_X]) ctx::Keep();
            else if (pressed[B_Y] && ctx::Go()) {}
            else for (int b = 0; b < B_COUNT; b++) if (pressed[b] && kActions[g_pad.bind[b]].cmd[0] == '@') { Action(b, true); break; }
            break;
        }
        for (int b = 0; b < B_COUNT; b++) if (pressed[b]) Action(b, true); else if (released[b]) Action(b, false);
        if (lm > 0) {
            // gentle near the middle for aiming, quick at the edge; 100% = 3 radians a second at the edge
            double k = pow(lm, 0.9) * 3.0 * dt / LookSensitivity();         // stick length ^ 1.9 in all
            double dy = -ly * k * g_pad.speedV / 100.0 * (g_pad.invert ? -1 : 1) * (GameInverted() ? -1 : 1);
            g_lookX += lx * k * g_pad.speed / 100.0;
            g_lookY += dy;
        }
        break; }
    case M_MENU: MenuPoll(now_, pressed, released, mx, my, mm, lx, ly, lm, dt); break;
    }
}

// ---- settings --------------------------------------------------------------------------------
void Defaults() {
    PadConfig d;
    for (int b = 0; b < B_COUNT; b++) d.bind[b] = ActionByName(kButtons[b].def);
    g_pad = d;
}
void Save() {
    const PadConfig& p = g_pad;
    IniWriteInt("Controller", "Enabled", p.on);
    IniWriteInt("Controller", "LookSpeed", p.speed);
    IniWriteInt("Controller", "LookSpeedVertical", p.speedV);
    IniWriteInt("Controller", "InvertLook", p.invert);
    IniWriteInt("Controller", "Deadzone", p.deadzone);
    IniWriteInt("Controller", "SwapSticks", p.swapSticks);
    IniWriteInt("Controller", "RunAtFullTilt", p.run);
    for (int b = 0; b < B_COUNT; b++) { char k[32]; _snprintf(k, sizeof(k), "Button%s", kButtons[b].ini); IniWrite("Controller", k, p.bind[b] ? kActions[p.bind[b]].cmd : "none"); }
}
static int Between(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void Init() {
    Defaults();
    PadConfig& p = g_pad;
    p.on = IniInt("Controller", "Enabled", p.on);
    p.speed = Between(IniInt("Controller", "LookSpeed", p.speed), 10, 400);
    p.speedV = Between(IniInt("Controller", "LookSpeedVertical", p.speedV), 10, 400);
    p.invert = IniInt("Controller", "InvertLook", p.invert);
    p.deadzone = Between(IniInt("Controller", "Deadzone", p.deadzone), 0, 60);
    p.swapSticks = IniInt("Controller", "SwapSticks", p.swapSticks);
    p.run = IniInt("Controller", "RunAtFullTilt", p.run);
    for (int b = 0; b < B_COUNT; b++) {
        char k[32], v[64]; _snprintf(k, sizeof(k), "Button%s", kButtons[b].ini);
        IniStr("Controller", k, "", v, sizeof(v));
        if (!v[0]) continue;
        int a = ActionByName(v);
        if (a >= 0) p.bind[b] = a; else Log("controller: Button%s=%s not recognised - default kept", kButtons[b].ini, v);
    }
    const char* dlls[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"};
    const char* found = "none";
    for (auto d : dlls) {
        HMODULE m = LoadLibraryA(d);
        g_get = m ? (XGetStateFn)GetProcAddress(m, "XInputGetState") : nullptr;
        if (g_get) { found = d; break; }
    }
    g_onCursorPoll = Poll;
    Log("controller support: %s (%s)", p.on ? "on" : "off", found);
}

}  // namespace pad
