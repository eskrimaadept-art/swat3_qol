// The game's menu screens: finding what can be clicked (so a controller can jump from option to
// option), and the redrawn main menu (picture over the whole screen, sharp text).
// Two kinds of buttons exist: the ones built into the old screens (main menu, map, gear), and the
// controls of prompt pages. Every one of them is in the game's list of live objects.
#include "qol.h"
#include "hooks.h"
#include <math.h>
#include <stdio.h>

namespace shell {

enum : uintptr_t {
    VT_MENUBTN = 0x6612ec, VT_BUTTON = 0x663b9c, VT_SEMAPHORE = 0x6639a0, VT_DROPITEM = 0x664024, VT_TEXT = 0x663ce0,
    VT_SPRITE = 0x663a44, VT_PULLDOWN = 0x663f7c, VT_PROMPT = 0x663b04,
};
static uint32_t U(const void* p, int off) { return *(const uint32_t*)((const uint8_t*)p + off); }
static const char* Str(const void* o, int off) {                 // a string pointer inside an object, or ""
    const char* s = (const char*)U(o, off);
    return s && Readable(s, 16) ? s : "";
}

// ---- main menu buttons -----------------------------------------------------------------------
// Known by where the game puts them; moved to a bar under the logo. No two may share a place.
struct MenuItem { int x, y; const char* label; int parent, nx, ny; int w, h; };
static const int kBarY = 512, kSubY = 474, kItemW = 150;
static const MenuItem kItems[] = {
    {278, 182, "MISSION", -1, 25, kBarY, kItemW, 34}, {256, 218, "CAREER", -1, 175, kBarY, kItemW, 34},
    {179, 253, "MULTIPLAYER", -1, 325, kBarY, kItemW, 34}, {73, 71, "OPTIONS", -1, 475, kBarY, kItemW, 34},
    {179, 289, "OVER & OUT", -1, 625, kBarY, kItemW, 34},
    {456, 146, "STANDARD", 0, 25, kSubY, kItemW, 29}, {455, 177, "CUSTOM", 0, 175, kSubY, kItemW, 29},
    {450, 208, "NEW", 1, 176, kSubY, kItemW, 29}, {441, 239, "RESTORE", 1, 326, kSubY, kItemW, 29},
    {428, 271, "LAN", 2, 324, kSubY, kItemW, 29}, {409, 302, "INTERNET", 2, 475, kSubY, kItemW, 29}, {385, 333, "SWAT3.COM", 2, 625, kSubY, kItemW, 29},
};
static const int kItemCount = sizeof(kItems) / sizeof(kItems[0]);
static bool g_itemUp[kItemCount];              // on screen now
static bool g_main;                            // the main menu is showing
static bool g_restyle;                         // ... and we draw it
static uint32_t g_handles[kItemCount];

static Art g_art;
static bool Modern() { return g_cfg.modernMenu && g_art.w > 0; }

static void* g_cursorSurf;
static int g_curX = -1, g_curY = -1;

// ---- what can be clicked now -----------------------------------------------------------------
static Vec<Target> g_targets;
static DWORD g_scanTick;
static int g_prompts;
static Target g_openList;                      // head of the opened drop-down list (obj set)
static void* g_missionPage;                    // top page, when it is one of the pages shown in a mission

static bool Sane(const RECT& r) {
    int vw, vh; be::GetVirtualMode(&vw, &vh);
    return r.left >= -2 && r.top >= -2 && r.right <= vw + 2 && r.bottom <= vh + 2 && r.right - r.left > 4 && r.bottom - r.top > 4;
}
static void Add(const RECT& r, void* obj, bool prompt, bool arrow) {
    if (!Sane(r)) return;
    for (auto& t : g_targets) if (!memcmp(&t.r, &r, sizeof(r))) return;
    Target t = {}; t.r = r; t.obj = obj; t.prompt = prompt; t.arrow = arrow;
    t.cx = (r.left + r.right) / 2; t.cy = (r.top + r.bottom) / 2; t.show = r;
    g_targets.push(t);
}
static bool HasCommand(void* o, const char* start) {              // does this control run a command that starts like this?
    if (!Readable(o, 0xec)) return false;
    size_t n = strlen(start);
    for (int off = 0x40; off < 0xec; off += 4) { const char* s = Str(o, off); if (*s && !strncmp(s, start, n)) return true; }
    return false;
}

static void ScanPrompt(uint8_t* p) {
    int n = (int)U(p, 0x38); void** c = (void**)U(p, 0x34);
    if (n <= 0 || n > 400 || !Readable(c, n * 4)) return;
    Vec<RECT> texts;
    // an opened drop-down list (+0x100 it is one, not a list that always shows; +0x110 open): only its lines count
    const char* list = nullptr;
    for (int i = 0; i < n; i++) if (Readable(c[i], 0x114) && U(c[i], 0) == VT_PULLDOWN && U(c[i], 0x24) && U(c[i], 0x100) == 1 && U(c[i], 0x110) == 1) {
        list = Str(c[i], 0x8c);
        RECT r = *(RECT*)((uint8_t*)c[i] + 0x60);
        g_openList = {}; g_openList.r = g_openList.show = r; g_openList.cx = (r.left + r.right) / 2; g_openList.cy = (r.top + r.bottom) / 2; g_openList.obj = c[i];
    }
    for (int i = 0; i < n; i++) {
        uint8_t* o = (uint8_t*)c[i];
        if (!Readable(o, 0xec) || !U(o, 0x24)) continue;
        uint32_t vt = U(o, 0); RECT r = *(RECT*)(o + 0x60);
        if (vt == VT_MENUBTN) {                                    // the menu in a mission, "Are you sure?"
            const int* q = (const int*)(o + 0x28);
            if (o[0x9c]) { r = {q[0], q[1], q[0] + q[2], q[1] + q[3]}; Add(r, o, true, false); g_missionPage = p; }
            continue;
        }
        if (vt == VT_TEXT) { texts.push(r); continue; }
        if (vt == VT_SPRITE || vt == VT_PULLDOWN || vt < 0x650000 || vt > 0x680000) continue;
        if (list && (vt != VT_DROPITEM || strncmp(Str(o, 0x8c), list, strlen(list)))) continue;
        Add(r, o, true, (vt == VT_BUTTON || vt == VT_SEMAPHORE) && r.right - r.left <= 24 && r.bottom - r.top <= 24);
    }
    // a pair of small arrows next to each other is one option: left / right change it
    for (int i = 0; i < (int)g_targets.size(); i++) {
        Target& a = g_targets[i];
        if (!a.arrow || a.pair) continue;
        for (int j = 0; j < (int)g_targets.size(); j++) {
            Target& b = g_targets[j];
            if (j == i || !b.arrow || b.pair || abs(a.r.top - b.r.top) > 2) continue;
            int gap = b.r.left - a.r.right;
            if (gap < -3 || gap > 12) continue;
            a.pair = 1; b.pair = 2;                                // a = left arrow (kept), b = right arrow
            a.lx = a.cx; a.rx = b.cx;
            UnionRect(&a.show, &a.r, &b.r);
            for (auto& t : texts) if (t.top < a.show.bottom - 4 && t.bottom > a.show.top + 4 && t.left < a.show.left && t.right <= a.show.left + 4 && a.show.left - t.left < 560) a.show.left = t.left - 6;
            a.cx = a.rx;
            break;
        }
    }
    int k = 0;
    for (int i = 0; i < (int)g_targets.size(); i++) if (g_targets[i].pair != 2) g_targets[k++] = g_targets[i];
    g_targets.n = k;
}

static void Scan() {
    g_targets.n = 0; g_main = false; g_prompts = 0; g_missionPage = nullptr; g_openList.obj = nullptr;
    for (auto& u : g_itemUp) u = false;
    uint8_t* e = QolEngine();
    if (!e || !Readable(e + 0x73c, 4)) return;
    uint8_t* mgr = (uint8_t*)U(e, 0x73c);
    uint8_t* top = nullptr;
    if (Readable(mgr, 0x40)) {
        int n = (int)U(mgr, 0x38); void** p = (void**)U(mgr, 0x34);
        if (n > 0 && n < 64 && Readable(p, n * 4) && Readable(p[n - 1], 0x70)) { top = (uint8_t*)p[n - 1]; g_prompts = n; }
    }
    uint8_t* reg = Readable((void*)0x6cad18, 4) ? *(uint8_t**)0x6cad18 : nullptr;
    if (top) ScanPrompt(top);
    if (ctx::InGame() || !Readable(reg, 12)) return;
    int n = (int)U(reg, 8); void** a = (void**)U(reg, 4);
    if (n <= 0 || n > 20000 || !Readable(a, n * 4)) return;
    for (int i = 0; i < n; i++) {
        uint8_t* o = (uint8_t*)a[i];
        if (!o || !Readable(o, 0xc0) || U(o, 0) != VT_MENUBTN) continue;
        int* q = (int*)(o + 0x28);                                 // x, y, w, h
        for (int m = 0; m < kItemCount; m++) {
            const MenuItem& it = kItems[m];
            bool orig = q[0] == it.x && q[1] == it.y && (q[2] > 160), moved = q[0] == it.nx && q[1] == it.ny && q[2] == it.w;
            if (!orig && !moved) continue;
            if (orig && Modern()) { q[0] = it.nx; q[1] = it.ny; q[2] = it.w; q[3] = it.h < q[3] ? it.h : q[3]; }
            g_handles[m] = U(o, 0x40) & 0xffff;
            if (U(o, 0x24)) { g_itemUp[m] = true; if (m == 0) g_main = true; }
            break;
        }
        if (top || !U(o, 0x24) || !o[0x9c]) continue;
        if (!*Str(o, 0xa0)) continue;                              // no click sound: areas of the map, pictures
        RECT r = {q[0], q[1], q[0] + q[2], q[1] + q[3]};
        Add(r, o, false, false);
    }
    // the map: districts light up too, but the missions are the dots on them
    if (!top) {
        RECT dots = {}; int n = 0;
        auto dot = [](const Target& t) { return t.r.right - t.r.left <= 12 && t.r.bottom - t.r.top <= 12; };
        for (auto& t : g_targets) if (dot(t)) { UnionRect(&dots, &dots, &t.r); n++; }
        for (auto& t : g_targets) { POINT c = {t.cx, t.cy}; t.drop = n >= 5 && !dot(t) && PtInRect(&dots, c); }
        int k = 0;
        for (int i = 0; i < (int)g_targets.size(); i++) if (!g_targets[i].drop) g_targets[k++] = g_targets[i];
        g_targets.n = k;
    }
    if (!g_main) for (auto& u : g_itemUp) u = false;
}
const Vec<Target>& Targets() {
    DWORD t = GetTickCount();
    if (t - g_scanTick >= 15) { g_scanTick = t; Scan(); }
    return g_targets;
}
bool PromptOpen() { Targets(); return g_prompts > 0; }

const Target* At(int x, int y) {                                   // the smallest one here
    const Target* best = nullptr; int area = 0;
    POINT p = {x, y};
    for (auto& t : Targets()) {
        RECT r = t.r; if (t.pair) { r = t.show; }
        if (!PtInRect(&r, p)) continue;
        int s = (r.right - r.left) * (r.bottom - r.top);
        if (!best || s < area) { best = &t; area = s; }
    }
    return best;
}
const Target* Nearest(int x, int y) {
    const Target* best = nullptr; double d0 = 0;
    for (auto& t : Targets()) { double dx = t.cx - x, dy = t.cy - y, d = dx * dx + dy * dy; if (!best || d < d0) { best = &t; d0 = d; } }
    return best;
}
const Target* Next(const Target& from, int dx, int dy) {
    const Target* best = nullptr; double s0 = 0;
    const RECT& f = from.show;
    for (auto& t : Targets()) {
        if (t.obj == from.obj) continue;
        const RECT& r = t.show;
        double ahead, side;                                        // gap in the direction, and how far off the line
        int fx = (f.left + f.right) / 2, fy = (f.top + f.bottom) / 2, tx = (r.left + r.right) / 2, ty = (r.top + r.bottom) / 2;
        if (dx) {
            if ((tx - fx) * dx <= 3) continue;
            ahead = dx > 0 ? r.left - f.right : f.left - r.right;
            side = r.top > f.bottom ? r.top - f.bottom : f.top > r.bottom ? f.top - r.bottom : 0;
            if (side == 0) side = abs(ty - fy) * 0.15; else side += 12;
        } else {
            if ((ty - fy) * dy <= 3) continue;
            ahead = dy > 0 ? r.top - f.bottom : f.top - r.bottom;
            side = r.left > f.right ? r.left - f.right : f.left > r.right ? f.left - r.right : 0;
            if (side == 0) side = abs(r.left - f.left) * 0.1; else side += 12;
        }
        if (ahead < -8 && side >= 12) continue;                    // on another line, not beside / above it
        if (ahead < -8) ahead = (dx ? abs(tx - fx) : abs(ty - fy)) + 20.0;          // overlapping
        double s = (ahead < 0 ? 0 : ahead) + side * 2.5;
        if (!best || s < s0) { best = &t; s0 = s; }
    }
    return best;
}
int ButtonCommand(const char* start) {
    const Target* t = At(g_curX, g_curY);
    if (!t || !t->prompt || !Readable(t->obj, 0xec)) return -1;
    size_t n = strlen(start);
    for (int off = 0x40; off < 0xec; off += 4) { const char* s = Str(t->obj, off); if (*s && !strncmp(s, start, n)) return atoi(s + n); }
    return -1;
}
void ShowOnlySprite(const char* prefix, const char* name) {
    uint8_t* e = QolEngine(); uint8_t* mgr = e ? (uint8_t*)U(e, 0x73c) : nullptr;
    if (!Readable(mgr, 0x40)) return;
    int n = (int)U(mgr, 0x38); void** p = (void**)U(mgr, 0x34);
    if (n <= 0 || n > 64 || !Readable(p, n * 4) || !Readable(p[n - 1], 0x70)) return;
    uint8_t* top = (uint8_t*)p[n - 1];
    int c = (int)U(top, 0x38); void** a = (void**)U(top, 0x34);
    if (c <= 0 || c > 400 || !Readable(a, c * 4)) return;
    size_t k = strlen(prefix);
    for (int i = 0; i < c; i++) {
        if (!Readable(a[i], 0x90) || U(a[i], 0) != VT_SPRITE) continue;
        const char* s = Str(a[i], 0x8c);                           // the control's name
        if (!strncmp(s, prefix, k)) *(int*)((uint8_t*)a[i] + 0x24) = !strcmp(s, name);
    }
}
// What the B button clicks: the page's own cancel / return, or "Main" on the old screens
const Target* BackTarget() {
    Targets();
    if (g_openList.obj) return &g_openList;                        // close the list
    if (g_missionPage && g_targets.size() == 2) return &g_targets[1];               // No
    if (g_prompts) {
        for (auto& t : g_targets) if (t.prompt && HasCommand(t.obj, "swopt back")) return &t;
        for (auto& t : g_targets) if (t.prompt && Readable(t.obj, 0x90)) {          // by the control's name or its picture's
            char s[80]; _snprintf(s, sizeof(s), "%.38s %.38s", Str(t.obj, 0x8c), Str(t.obj, 0x84)); s[79] = 0; CharLowerA(s);
            if (strstr(s, "cancel") || strstr(s, "return") || strstr(s, "goodtogo")) return &t;
        }
        // never a "semaphore" button: those do something first (New Career: Select)
        for (auto& t : g_targets) if (t.prompt && U(t.obj, 0) == VT_BUTTON && HasCommand(t.obj, "popprompts 1")) return &t;
        return nullptr;
    }
    if (g_main) {
        for (int m = 5; m < kItemCount; m++) if (g_itemUp[m])                       // close the open submenu
            for (auto& t : g_targets) { const MenuItem& p = kItems[kItems[m].parent]; if ((t.r.left == p.nx && t.r.top == p.ny) || (t.r.left == p.x && t.r.top == p.y)) return &t; }
        return nullptr;
    }
    for (auto& t : g_targets) if (!t.prompt && t.r.left == 532 && t.r.top == 476) return &t;
    return nullptr;
}
bool OnMainMenu() { Targets(); return g_main && !g_prompts; }
const Target* Submenu() {                                          // first entry of the open one
    if (!OnMainMenu()) return nullptr;
    for (int m = 5; m < kItemCount; m++) if (g_itemUp[m])
        for (auto& t : g_targets) if ((t.r.left == kItems[m].nx && t.r.top == kItems[m].ny) || (t.r.left == kItems[m].x && t.r.top == kItems[m].y)) return &t;
    return nullptr;
}
void* MissionPage() { Targets(); return g_missionPage; }
const Target* First(int x, int y) {
    if (MissionPage() && g_targets.size() > 1) return &g_targets[1];               // Resume; No
    if (!OnMainMenu()) return Nearest(x, y);
    return Modern() ? Nearest(kItems[0].nx, kItems[0].ny) : Nearest(kItems[0].x + 90, kItems[0].y);
}

// ---- the redrawn main menu -------------------------------------------------------------------
static be::Tex* g_artTex;
static bool ArtReady() {
    if (!g_artTex && g_art.px) {
        g_artTex = be::TexCreate(g_art.w, g_art.h, true);
        if (g_artTex) be::TexUpload(g_artTex, g_art.px, g_art.w * 4);
        free(g_art.px); g_art.px = nullptr;
    }
    return g_artTex != nullptr;
}
struct Label { be::Tex* t; int w, h; };
static Label g_labels[kItemCount][3];          // normal, chosen, submenu open
static int g_labelScale;

static be::Tex* MakeLabel(const MenuItem& it, int state, int w, int h) {
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    uint32_t* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
    be::Tex* tex = nullptr;
    if (bmp && bits) {
        bool sub = it.parent >= 0;
        HFONT f = nullptr;
        for (double size = sub ? 0.60 : 0.68; size > 0.3; size -= 0.03) {              // as large as fits
            if (f) DeleteObject(f);
            f = CreateFontA(-(int)(h * size), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, ANTIALIASED_QUALITY, 0, "Bahnschrift SemiCondensed");
            HGDIOBJ was = SelectObject(dc, f);
            SetTextCharacterExtra(dc, h / 24 + 1);
            SIZE sz; GetTextExtentPoint32A(dc, it.label, (int)strlen(it.label), &sz);
            SelectObject(dc, was);
            if (sz.cx <= w * 0.94) break;
        }
        HGDIOBJ ob = SelectObject(dc, bmp), of = SelectObject(dc, f);
        memset(bits, 0, (size_t)w * h * 4);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, 0xffffff);
        SetTextCharacterExtra(dc, h / 24 + 1);
        RECT r = {0, 0, w, h - h / 10};
        DrawTextA(dc, it.label, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        GdiFlush();
        Vec<uint32_t> px; px.resize(w * h);
        int tr = 206, tg = 214, tb = 224;                         // light grey; chosen: the logo's yellow
        if (state) { tr = 255; tg = 214; tb = 40; }
        int bar = h / 14 < 2 ? 2 : h / 14;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            int a = bits[y * w + x] & 255;
            int sh = 0;                                           // soft dark edge so text stays readable on the picture
            int o = h / 26 + 1;
            for (int dy = -o; dy <= o; dy += o) for (int dx = -o; dx <= o; dx += o) { int X = x + dx, Y = y + dy; if (X >= 0 && Y >= 0 && X < w && Y < h) { int q = bits[Y * w + X] & 255; if (q > sh) sh = q; } }
            int back = sub ? 150 : 0;                             // dark plate behind submenu entries
            if (sub && (x < 2 || x >= w - 2)) back = 0;
            double edge = x < w / 2 ? x : w - 1 - x; edge = edge / (w * 0.30); if (edge > 1) edge = 1;
            if (state == 1 && !sub) back = (int)(110 * edge);
            int shade = sh * 170 / 255; if (shade < back) shade = back;
            int cr = tr, cg = tg, cb = tb, cov = a;
            if (state && y >= h - bar && cov < (int)(255 * edge)) cov = (int)(255 * edge);     // underline, fading out at the ends
            int alpha = cov + shade * (255 - cov) / 255;
            if (alpha > 0) { cr = cr * cov / alpha; cg = cg * cov / alpha; cb = cb * cov / alpha; }
            px[y * w + x] = ((uint32_t)alpha << 24) | (cr << 16) | (cg << 8) | cb;
        }
        tex = be::TexCreate(w, h, false);
        if (tex) be::TexUpload(tex, px.p, w * 4);
        SelectObject(dc, of); SelectObject(dc, ob); DeleteObject(f); DeleteObject(bmp);
    }
    DeleteDC(dc);
    return tex;
}
static void DrawItem(int m, int state) {
    be::Mapping mp = be::GetMapping();
    int key = (int)(mp.scale * 1000);
    if (key != g_labelScale) {
        g_labelScale = key;
        for (auto& row : g_labels) for (auto& l : row) { if (l.t) be::TexDestroy(l.t); l.t = nullptr; }
    }
    const MenuItem& it = kItems[m];
    Label& l = g_labels[m][state];
    if (!l.t) { l.w = (int)(it.w * mp.scale + 0.5); l.h = (int)(it.h * mp.scale + 0.5); l.t = MakeLabel(it, state, l.w, l.h); }
    if (!l.t) return;
    RECT s = {0, 0, l.w, l.h}, d = {it.nx, it.ny, it.nx + it.w, it.ny + it.h};
    be::Blit(l.t, l.w, l.h, s, d, true);
}

void CursorPolled(int x, int y) { g_curX = x; g_curY = y; }

// Every picture the game copies to the screen; true = we drew something else (or nothing) instead.
bool HaveArt() { return Modern(); }
// A picture over the whole screen, cut to fit; the game's part of the screen and the bars beside it.
void DrawArt(be::Tex* t, int aw, int ah, int sides) {
    be::Mapping m = be::GetMapping();
    int ow, oh; be::GetOutputSize(&ow, &oh);
    double k = ow / (double)aw > oh / (double)ah ? ow / (double)aw : oh / (double)ah;
    double ax = (ow - aw * k) / 2, ay = (oh - ah * k) / 2;
    be::SetBackdrop(t, (float)ax, (float)ay, (float)(aw * k), (float)(ah * k), sides);
    double u0 = (m.offX - ax) / k, v0 = (m.offY - ay) / k, u1 = (m.offX + 800 * m.scale - ax) / k, v1 = (m.offY + 600 * m.scale - ay) / k;
    RECT s = {(LONG)(u0 * 16 + 0.5), (LONG)(v0 * 16 + 0.5), (LONG)(u1 * 16 + 0.5), (LONG)(v1 * 16 + 0.5)}, all = {0, 0, 800, 600};
    if (sides == 255) be::Blit(t, aw * 16, ah * 16, s, all, false);
}
bool OnBlit(void* src, int srcW, int srcH, const RECT& sr, const RECT& d) {
    int w = d.right - d.left, h = d.bottom - d.top;
    if (srcW == 32 && srcH == 32 && w <= 32 && h <= 32) {          // the pointer
        if (d.left == g_curX && d.top == g_curY) g_cursorSurf = src;
        pages::Flush();
        return src == g_cursorSurf && pad::HidePointer();
    }
    int vw, vh; be::GetVirtualMode(&vw, &vh);
    if (vw != 800 || vh != 600) return false;
    if (w >= 800 && h >= 600 && srcW == 800 && srcH == 600 && pages::Background()) return true;
    if (pages::OnBlit(src, srcW, srcH, sr, d)) return true;
    if (ctx::InGame()) return false;
    if (w >= 800 && h >= 600 && srcW == 800 && srcH == 600) {      // a screen's background
        static void* menuPicture;
        g_scanTick = 0; Targets();
        if (g_main && !g_prompts) menuPicture = src;
        g_restyle = g_main && Modern() && ArtReady();
        if (!g_restyle) return false;
        // A page over the main menu: the game made one picture of the darkened menu and the page.
        // Keep it, and continue the picture to its left and right.
        bool page = src != menuPicture;
        DrawArt(g_artTex, g_art.w, g_art.h, page ? 164 : 255);
        if (page) return false;
        return true;
    }
    if (g_restyle) for (int m = 0; m < kItemCount; m++) {
        if (d.left != kItems[m].nx || d.top != kItems[m].ny) continue;
        POINT p = {g_curX, g_curY}; RECT r = {kItems[m].nx, kItems[m].ny, kItems[m].nx + kItems[m].w, kItems[m].ny + kItems[m].h};
        int state = !g_prompts && PtInRect(&r, p) ? 1 : 0;
        if (!state && kItems[m].parent < 0) for (int q = 5; q < kItemCount; q++) if (g_itemUp[q] && kItems[q].parent == m) state = 2;
        DrawItem(m, state);
        return true;
    }
    return false;
}

// The game only counts a click where a button's picture is solid; ours are plain rectangles.
typedef int(__thiscall* SolidFn)(void*, uint32_t, POINT*);
static SolidFn g_solid;
static int __fastcall OnSolid(void* self, void*, uint32_t handle, POINT* p) {
    if (g_restyle && g_main && p) for (int m = 0; m < kItemCount; m++) if (g_handles[m] == (handle & 0xffff))
        return p->x >= 0 && p->y >= 0 && p->x < kItems[m].w && p->y < kItems[m].h;
    return g_solid(self, handle, p);
}

// A picture file through Windows' own GDI+ (jpg, png, bmp)
bool LoadPicture(const char* path, Art* out) {
    HMODULE g = LoadLibraryA("gdiplus.dll");
    if (!g) return false;
    struct StartIn { UINT32 ver; void* cb; BOOL a, b; } in = {1, nullptr, FALSE, FALSE};
    struct Data { UINT w, h; INT stride; INT fmt; void* scan0; UINT_PTR res; } bd = {};
    typedef int(WINAPI * StartFn)(ULONG_PTR*, const void*, void*);
    typedef int(WINAPI * FileFn)(const WCHAR*, void**);
    typedef int(WINAPI * SizeFn)(void*, UINT*);
    typedef int(WINAPI * LockFn)(void*, const RECT*, UINT, INT, Data*);
    typedef int(WINAPI * UnlockFn)(void*, Data*);
    typedef int(WINAPI * FreeFn)(void*);
    StartFn start = (StartFn)GetProcAddress(g, "GdiplusStartup");
    FileFn file = (FileFn)GetProcAddress(g, "GdipCreateBitmapFromFile");
    SizeFn gw = (SizeFn)GetProcAddress(g, "GdipGetImageWidth"), gh = (SizeFn)GetProcAddress(g, "GdipGetImageHeight");
    LockFn lock = (LockFn)GetProcAddress(g, "GdipBitmapLockBits");
    UnlockFn unlock = (UnlockFn)GetProcAddress(g, "GdipBitmapUnlockBits");
    FreeFn dispose = (FreeFn)GetProcAddress(g, "GdipDisposeImage");
    ULONG_PTR token = 0; void* bmp = nullptr;
    WCHAR wp[MAX_PATH]; MultiByteToWideChar(CP_ACP, 0, path, -1, wp, MAX_PATH);
    if (!start || !file || !gw || !gh || !lock || !unlock || !dispose || start(&token, &in, nullptr) || file(wp, &bmp) || !bmp) return false;
    UINT w = 0, h = 0; gw(bmp, &w); gh(bmp, &h);
    bool ok = false;
    RECT r = {0, 0, (LONG)w, (LONG)h};                             // GDI+ wants x, y, width, height
    if (w >= 16 && h >= 16 && w <= 8192 && h <= 8192 && !lock(bmp, &r, 1, 0x26200a, &bd)) {      // read, 32-bit ARGB
        out->px = (uint32_t*)malloc((size_t)w * h * 4);
        if (out->px) {
            for (UINT y = 0; y < h; y++) {
                const uint32_t* s = (const uint32_t*)((uint8_t*)bd.scan0 + (ptrdiff_t)y * bd.stride);
                for (UINT x = 0; x < w; x++) out->px[y * w + x] = s[x] | 0xff000000;
            }
            out->w = (int)w; out->h = (int)h; ok = true;
        }
        unlock(bmp, &bd);
    }
    dispose(bmp);
    return ok;
}

void Init() {
    char path[MAX_PATH]; _snprintf(path, MAX_PATH, "%sswat3d11_menu.jpg", g_dir); path[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return;
    g_solid = (SolidFn)menu::Detour(0x55f540, "\x8b\x44\x24\x04\x8b\x49\x30", 7, (void*)OnSolid);
    if (!g_solid) { Log("main menu: this swat.exe build is not recognised - original main menu"); return; }
    if (LoadPicture(path, &g_art)) Log("main menu picture: %dx%d", g_art.w, g_art.h);
    else Log("main menu picture could not be read: %s", path);
}

// ---- the frame around the chosen option ------------------------------------------------------
void DrawFocus() {
    if (!pad::HidePointer()) return;
    const Target* t = At(g_curX, g_curY);
    if (!t || (g_main && !g_prompts && g_restyle)) return;
    static be::Tex *line, *glow;
    if (!line) {
        uint32_t c = 0xffffd628, g = 0x26261f06;                   // premultiplied
        line = be::TexCreate(1, 1, false); if (line) be::TexUpload(line, &c, 4);
        glow = be::TexCreate(1, 1, false); if (glow) be::TexUpload(glow, &g, 4);
    }
    int x0, y0, x1, y1;
    VirtToOut(t->show.left - 2, t->show.top - 2, &x0, &y0); VirtToOut(t->show.right + 2, t->show.bottom + 2, &x1, &y1);
    int k = (y1 - y0) > 0 ? (int)(be::GetMapping().scale * 1.3 + 0.5) : 1; if (k < 1) k = 1;
    be::OverlayAdd(glow, x0, y0, x1 - x0, y1 - y0);
    be::OverlayAdd(line, x0, y0, x1 - x0, k); be::OverlayAdd(line, x0, y1 - k, x1 - x0, k);
    be::OverlayAdd(line, x0, y0, k, y1 - y0); be::OverlayAdd(line, x1 - k, y0, k, y1 - y0);
}

}  // namespace shell
