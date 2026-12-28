// "On my go": an order from the command menu is kept instead of sent, its team stacks up at the door, and
// one key sends every order kept. The menu hands each order to the game at one call (0x48b721 -> 0x4898f0,
// thiscall on the player's character) as 0x44 bytes: command, two entity references (index + generation),
// a pointer to the point aimed at, and which teams it is for. Included by ctxmenu.cpp.
struct Order { int cmd; uint8_t refA[0x18], refB[0x18]; const float* at; int red, blue; float due; };   // red / blue: low byte counts; due: game time it is passed on (after the spoken line)
static_assert(sizeof(Order) == 0x44, "order size");
struct Speech { char who[64], verb[64], mode[64]; int voice, a, b, channel, flag; };
struct Held { bool on; Order o; float at[3]; Speech say; char label[64]; int id; };
static Held g_held[2];                                 // red, blue; an order for both has the same id in both
static uint8_t* g_heldMe, *g_heldMenu, *g_heldBy;       // the leader, their menu, and the object the game sent the order through
static float g_heldTime;
static bool g_keep, g_kept, g_goOn;                    // g_keep: the next order is kept
static Speech g_said;
static char g_keepLabel[64], g_parent[64];
static Speech g_sayNext; static DWORD g_sayAt;
static DWORD g_goTick;

typedef bool(__thiscall* SendFn)(void*, Order);
typedef float(__cdecl* SayFn)(const char*, const char*, const char*, int, int, int, int, int);
static const SendFn kSend = (SendFn)0x4898f0;
static const SayFn kSay = (SayFn)0x42e5a0;
static float GameTime() { return *(float*)0x6b044c; }
static uint8_t* Player() { uint8_t* p = g_menu && Readable(g_menu + 0x3c, 4) ? *(uint8_t**)(g_menu + 0x3c) : nullptr; return p && Readable(p + 0x48, 4) ? *(uint8_t**)(p + 0x48) : nullptr; }

static bool Entry(int c) { return (c >= 8 && c <= 0xd) || c == 0x20 || c == 0x21; }         // orders that go through a door
static bool CanKeep(int c) { return g_goOn && (Entry(c) || (c >= 0xf && c <= 0x12) || (c >= 0x15 && c <= 0x1a) || (c >= 0x1d && c <= 0x1f)); }
static bool AnyHeld() { return g_held[0].on || g_held[1].on; }
static void DropHeld(const char* why) { if (AnyHeld()) Log("on my go: dropped (%s)", why); g_held[0].on = g_held[1].on = false; g_sayAt = 0; }

static bool __fastcall OnSend(void* me, void*, Order o) {
    bool red = (o.red & 255) != 0, blue = (o.blue & 255) != 0;
    if (g_keep && CanKeep(o.cmd)) {
        static int id; id++;
        for (int t = 0; t < 2; t++) {
            if (t ? !blue : !red) continue;
            Held& h = g_held[t]; h.on = true; h.o = o; h.id = id; h.say = g_said;
            memcpy(h.at, o.at, 12); lstrcpynA(h.label, g_keepLabel, sizeof(h.label));
        }
        g_heldMe = Player(); g_heldBy = (uint8_t*)me; g_heldMenu = g_menu; g_heldTime = GameTime(); g_kept = true;
        Log("on my go: kept order %d (%s) red %d blue %d at %.0f %.0f %.0f  leader %p via %p", o.cmd, g_keepLabel, red, blue, o.at[0], o.at[1], o.at[2], g_heldMe, me);
        if (o.cmd >= 0x20 || !Entry(o.cmd)) return true;   // (stealth clears are only offered to a team already stacked up)
        o.cmd = 0x1c;                                  // line up at the door while waiting
        return kSend(me, o);
    }
    if (o.cmd >= 8 && o.cmd <= 0x21) { if (red) g_held[0].on = false; if (blue) g_held[1].on = false; }     // a new order replaces it
    return kSend(me, o);
}
static float __cdecl OnSay(const char* who, const char* verb, const char* mode, int voice, int a, int b, int channel, int flag) {
    if (!g_keep) return kSay(who, verb, mode, voice, a, b, channel, flag);
    lstrcpynA(g_said.who, who, 64); lstrcpynA(g_said.verb, verb, 64); lstrcpynA(g_said.mode, mode, 64);
    g_said.voice = voice; g_said.a = a; g_said.b = b; g_said.channel = channel; g_said.flag = flag;
    return 0;
}
static float Say(const Speech& s) { return kSay(s.who, s.verb, s.mode, s.voice, s.a, s.b, s.channel, s.flag); }

bool Go() {
    uint8_t* me = Player();
    if (!AnyHeld() || !InGame() || !me) return false;
    if (g_open) Close(true);
    if (me != g_heldMe) { DropHeld("another officer now leads"); return true; }
    Held a = g_held[0], b = g_held[1];
    DropHeld("sent");
    SpeechMute(0);
    if (a.on && b.on && a.id == b.id) b.on = false;    // one order for both teams
    else { if (a.on) a.o.blue = 0; if (b.on) b.o.red = 0; }
    float t = 0;
    Held* both[2] = {&a, &b};
    for (Held* h : both) if (h->on) {
        // the officers' side reads one order per game step from a single slot: the second one follows a moment later
        h->o.at = h->at; h->o.due = GameTime() + (h == &b && a.on ? 0.25f : 0);
        kSend(g_heldBy, h->o);
        Log("on my go: sent order %d (%s) red %d blue %d", h->o.cmd, h->label, h->o.red & 255, h->o.blue & 255);
        if (h == &a || !a.on) t = Say(h->say);
        else { g_sayNext = h->say; g_sayAt = GetTickCount() + (DWORD)((t > 0.2f && t < 8 ? t : 1.5f) * 1000); if (!g_sayAt) g_sayAt = 1; }
    }
    g_goTick = GetTickCount(); if (!g_goTick) g_goTick = 1;
    return true;
}
static int HoldKey() {                                 // the button that keeps the highlighted order: the right one unless it is taken
    static const int keys[4] = {2, 4, 6, 5};
    for (int k : keys) if (k != g_qol.menuKey && k != g_qol.cycleKey && k != g_qol.elementKey && k != g_qol.redKey && k != g_qol.blueKey && k != g_qol.goKey) return k;
    return 0;
}
static void HeldFrame() {
    if (!AnyHeld() && !g_sayAt && !g_goTick) return;
    if (AnyHeld()) {
        if (g_menu != g_heldMenu || GameTime() < g_heldTime - 0.5f) DropHeld("the mission ended");
        else g_heldTime = GameTime();
    }
    if (g_sayAt && (int)(GetTickCount() - g_sayAt) >= 0) { g_sayAt = 0; if (InGame()) Say(g_sayNext); }
    int vw, vh; be::GetVirtualMode(&vw, &vh);
    int ow, oh; be::GetOutputSize(&ow, &oh);
    int x, y; VirtToOut(vw / 2.0, vh * 0.80, &x, &y);
    int fh = oh / 50; if (fh < 13) fh = 13;
    if (g_goTick) {
        if (GetTickCount() - g_goTick < 1000) OverlayText("Go", hud::Ref(hud::kTitle), oh / 30, x, y, 1); else g_goTick = 0;
    }
    if (!AnyHeld()) return;
    char s[64], k[24];
    const char* pb = pad::InUse() ? pad::LabelFor("@go") : nullptr;
    _snprintf(s, sizeof(s), "\x01%s\x06Go", pad::InUse() ? pb ? pb : "MENU + Y" : KeyName(g_qol.goKey, k, sizeof(k))); s[63] = 0;
    OverlayText(s, hud::Ref(hud::kText), fh, x, y, 1); y += fh * 3 / 2;
    bool both = g_held[0].on && g_held[1].on && g_held[0].id == g_held[1].id;
    for (int t = 0; t < 2; t++) {
        if (!g_held[t].on || (both && t)) continue;
        char r[48]; _snprintf(r, sizeof(r), ":  %s", g_held[t].label); r[47] = 0; TeamText(s, sizeof(s), both ? 0 : t + 1, r);
        OverlayText(s, hud::Ref(hud::kTitle), fh, x, y, 1); y += fh * 3 / 2;
    }
}
static void InitHeld() {
    struct { uintptr_t at, was; void* now; } calls[] = {{0x48b721, 0x4898f0, (void*)OnSend}, {0x48b67b, 0x42e5a0, (void*)OnSay}};
    bool ok = g_qol.goKey != 0;
    for (auto& c : calls) ok = ok && Readable((void*)c.at, 5) && *(uint8_t*)c.at == 0xe8 && c.at + 5 + *(int*)(c.at + 1) == c.was;
    if (!ok) { Log("on my go: %s", g_qol.goKey ? "this swat.exe build is not recognised - off" : "off"); return; }
    for (auto& c : calls) { int rel = (int)((uintptr_t)c.now - (c.at + 5)); WriteCode(c.at + 1, &rel, 4); }
    g_goOn = true;
    char k[24], h[24]; Log("on my go: %s sends, %s keeps an order", KeyName(g_qol.goKey, k, 24), KeyName(HoldKey(), h, 24));
}
