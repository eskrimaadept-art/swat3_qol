// The game's menu pages redrawn at the screen's own resolution: a picture over the whole screen,
// panels, buttons and text. The game still lays out and runs its pages; we only draw other
// pictures in the places where it draws its own. Which picture is which comes from the page's
// list of controls; which letter is which from the marks in the game's font strips.
#include "qol.h"
#include "frontend.h"
#include <math.h>
#include <stdio.h>

namespace pages {

static uint32_t U(const void* p, int off) { return *(const uint32_t*)((const uint8_t*)p + off); }
static const char* Str(const void* o, int off) { const char* s = (const char*)U(o, off); return s && Readable(s, 2) ? s : ""; }

// ---- a picture being painted, sizes in game pixels, drawn at output resolution -----------------
struct Canvas {
    Vec<uint32_t> px; int w = 0, h = 0; double k = 1;             // straight alpha
    void Init(double gw, double gh, double scale) { k = scale; w = (int)(gw * k + 0.5); h = (int)(gh * k + 0.5); px.n = 0; px.resize(w * h); }
    void Put(int x, int y, uint32_t c, int a) {                    // c over what is there
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
        uint32_t& d = px[y * w + x];
        int da = d >> 24, oa = a + da * (255 - a) / 255;
        int r = 0;
        for (int s = 0; s < 24; s += 8) { int v = (((c >> s) & 255) * a + ((d >> s) & 255) * da * (255 - a) / 255) / oa; r |= (v > 255 ? 255 : v) << s; }
        d = ((uint32_t)oa << 24) | r;
    }
    void Rect(double x0, double y0, double x1, double y1, uint32_t c, int a) {
        int X0 = (int)(x0 * k + 0.5), Y0 = (int)(y0 * k + 0.5), X1 = (int)(x1 * k + 0.5), Y1 = (int)(y1 * k + 0.5);
        for (int y = Y0; y < Y1; y++) for (int x = X0; x < X1; x++) Put(x, y, c, a);
    }
    void Frame(double x0, double y0, double x1, double y1, uint32_t c, int a) {
        double t = floor(k * 0.8 + 0.5); if (t < 1) t = 1; t /= k;
        Rect(x0, y0, x1, y0 + t, c, a); Rect(x0, y1 - t, x1, y1, c, a); Rect(x0, y0 + t, x0 + t, y1 - t, c, a); Rect(x1 - t, y0 + t, x1, y1 - t, c, a);
    }
    void Triangle(const double* p, uint32_t c, int a) {            // x,y three times
        double lo = p[1], hi = p[1]; for (int i = 1; i < 3; i++) { if (p[i * 2 + 1] < lo) lo = p[i * 2 + 1]; if (p[i * 2 + 1] > hi) hi = p[i * 2 + 1]; }
        double le = p[0], ri = p[0]; for (int i = 1; i < 3; i++) { if (p[i * 2] < le) le = p[i * 2]; if (p[i * 2] > ri) ri = p[i * 2]; }
        for (int y = (int)(lo * k) - 1; y <= (int)(hi * k) + 1; y++) for (int x = (int)(le * k) - 1; x <= (int)(ri * k) + 1; x++) {
            int in = 0;
            for (int s = 0; s < 16; s++) {
                double X = (x + (s % 4 + 0.5) / 4) / k, Y = (y + (s / 4 + 0.5) / 4) / k; bool pos = false, neg = false;
                for (int i = 0; i < 3; i++) { int j = (i + 1) % 3; double v = (p[j * 2] - p[i * 2]) * (Y - p[i * 2 + 1]) - (p[j * 2 + 1] - p[i * 2 + 1]) * (X - p[i * 2]); if (v > 0) pos = true; if (v < 0) neg = true; }
                if (!(pos && neg)) in++;
            }
            Put(x, y, c, a * in / 16);
        }
    }
    void Disc(double cx, double cy, double r, uint32_t c, int a) {
        for (int y = (int)((cy - r) * k) - 1; y <= (int)((cy + r) * k) + 1; y++) for (int x = (int)((cx - r) * k) - 1; x <= (int)((cx + r) * k) + 1; x++) {
            double dx = x + 0.5 - cx * k, dy = y + 0.5 - cy * k, in = r * k - sqrt(dx * dx + dy * dy) + 0.5;
            Put(x, y, c, in >= 1 ? a : in <= 0 ? 0 : (int)(a * in));
        }
    }
    void Line(double x0, double y0, double x1, double y1, double t, uint32_t c, int a) {
        double dx = x1 - x0, dy = y1 - y0, l = sqrt(dx * dx + dy * dy); if (l <= 0) return;
        double nx = -dy / l * t / 2, ny = dx / l * t / 2;
        double p[6] = {x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny}, q[6] = {x0 + nx, y0 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny};
        Triangle(p, c, a); Triangle(q, c, a);
    }
    // cap = height of a capital letter, base = baseline; align 0 left (x), 1 centre on x, 2 right edge at x.
    // fitW: the width it should take (0 = natural); within limits the letters are made wider or narrower.
    void Text(const char* s, double x, double base, double cap, uint32_t c, int a, int align, double fitW = 0, int weight = FW_SEMIBOLD, double space = 0) {
        HDC dc = CreateCompatibleDC(nullptr);
        BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        int em = (int)(cap * k / 0.70 + 0.5); if (em < 6) em = 6;             // Bahnschrift: capitals are 0.70 of the size
        auto font = [&](int width) { return CreateFontA(-em, width, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, ANTIALIASED_QUALITY, 0, "Bahnschrift SemiCondensed"); };
        HFONT f = font(0); HGDIOBJ of = SelectObject(dc, f);
        int n = (int)strlen(s), extra = (int)(space * k + 0.5);
        SetTextCharacterExtra(dc, extra);
        SIZE z; GetTextExtentPoint32A(dc, s, n, &z);
        TEXTMETRICA tm; GetTextMetricsA(dc, &tm);
        if (fitW > 0 && z.cx > 0) {
            double r = fitW * k / z.cx; if (r > 1.12) r = 1.12;
            int aw = (int)(tm.tmAveCharWidth * r + 0.5), old = tm.tmAveCharWidth;
            for (; aw > 1 && (aw != old || z.cx > fitW * k + k * 4); aw--) {    // narrower until it fits
                HFONT g = font(aw); SelectObject(dc, g); DeleteObject(f); f = g; old = aw;
                GetTextExtentPoint32A(dc, s, n, &z); GetTextMetricsA(dc, &tm);
                if (z.cx <= fitW * k + k * 4) break;
            }
        }
        int pad = 4, W = z.cx + pad * 2, H = tm.tmHeight + pad * 2;
        bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
        uint32_t* b = nullptr; HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&b, nullptr, 0);
        if (bmp && b) {
            HGDIOBJ ob = SelectObject(dc, bmp);
            memset(b, 0, (size_t)W * H * 4);
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, 0xffffff); SetTextAlign(dc, TA_BASELINE | TA_LEFT);
            TextOutA(dc, pad, pad + tm.tmAscent, s, n); GdiFlush();
            int X = (int)(x * k + 0.5) - (align == 1 ? z.cx / 2 : align == 2 ? z.cx : 0) - pad, Y = (int)(base * k + 0.5) - tm.tmAscent - pad;
            int sh = (int)(k * 0.7 + 0.5); if (sh < 1) sh = 1;
            for (int y = 0; y < H; y++) for (int i = 0; i < W; i++) { int v = b[y * W + i] & 255; if (v) Put(X + i + sh, Y + y + sh, 0, v * a / 255 * 6 / 10); }
            for (int y = 0; y < H; y++) for (int i = 0; i < W; i++) { int v = b[y * W + i] & 255; if (v) Put(X + i, Y + y, c, v * a / 255); }
            SelectObject(dc, ob);
        }
        if (bmp) DeleteObject(bmp);
        SelectObject(dc, of); DeleteObject(f); DeleteDC(dc);
    }
    be::Tex* Make() { be::Tex* t = w > 0 && h > 0 ? be::TexCreate(w, h, false) : nullptr; if (t) be::TexUpload(t, px.p, w * 4); return t; }
};

// ---- finished pictures, kept -------------------------------------------------------------------
struct Kept { char key[120]; be::Tex* t; int w, h; double gw, gh; DWORD used; };
static Kept g_kept[400];
static double g_scale;
static Kept* Find(const char* key) {
    DWORD now = GetTickCount(); Kept* old = &g_kept[0];
    for (auto& e : g_kept) {
        if (e.t && !strcmp(e.key, key)) { e.used = now; return &e; }
        if (!e.t) { if (old->t) old = &e; } else if (old->t && now - e.used > now - old->used) old = &e;
    }
    if (old->t) be::TexDestroy(old->t);
    old->t = nullptr; lstrcpynA(old->key, key, sizeof(old->key)); old->used = now;
    return old;
}
static void Store(Kept* e, Canvas& c, double gw, double gh) { e->t = c.Make(); e->w = c.w; e->h = c.h; e->gw = gw; e->gh = gh; }
static void Draw(Kept* e, int x, int y) {                          // drawn where the game draws, in game pixels
    if (!e->t) return;
    RECT s = {0, 0, e->w, e->h}, d = {x, y, x + (LONG)(e->gw + 0.5), y + (LONG)(e->gh + 0.5)};
    be::Blit(e->t, e->w, e->h, s, d, true);
}

// ---- pictures over the whole screen --------------------------------------------------------------
struct Picture { const char* file; int bright; shell::Art art; be::Tex* t; bool tried; };
static Picture g_pics[] = {{"swat3d11_settings", 185, {}, nullptr, false}, {"swat3d11_menu", 110, {}, nullptr, false}, {"swat3d11_planning", 165, {}, nullptr, false}, {"swat3d11_debrief", 190, {}, nullptr, false}};
static Picture* Pic(int i) {
    Picture& p = g_pics[i];
    if (!p.tried) {
        p.tried = true;
        static const char* ext[] = {"jpg", "png"};
        for (auto x : ext) {
            char path[MAX_PATH]; _snprintf(path, MAX_PATH, "%s%s.%s", g_dir, p.file, x); path[MAX_PATH - 1] = 0;
            if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES || !shell::LoadPicture(path, &p.art)) continue;
            for (int n = 0; n < p.art.w * p.art.h; n++) {
                uint32_t c = p.art.px[n];
                p.art.px[n] = 0xff000000 | ((c >> 16 & 255) * p.bright / 255) << 16 | ((c >> 8 & 255) * p.bright / 255) << 8 | (c & 255) * p.bright / 255;
            }
            p.t = be::TexCreate(p.art.w, p.art.h, true);
            if (p.t) be::TexUpload(p.t, p.art.px, p.art.w * 4);
            free(p.art.px); p.art.px = nullptr;
            Log("page picture %s: %dx%d", p.file, p.art.w, p.art.h);
            break;
        }
    }
    return p.t ? &p : nullptr;
}

// ---- the pages -----------------------------------------------------------------------------------
enum { VT_TEXT = 0x663ce0 };
struct Ctl { RECT r; const char* pic; bool text; };
static Vec<Ctl> g_ctls;
static bool g_page, g_menu;                    // redrawn page / any menu screen, this frame
static char g_name[40];

static const uint32_t kLine = 0x5a6880, kAccent = 0xffd628, kLabel = 0xd2dae6;

static bool ReadPage() {                       // the page on top: its name and controls
    g_ctls.n = 0; g_name[0] = 0;
    uint8_t* e = QolEngine();
    uint8_t* m = e && Readable(e + 0x73c, 4) ? (uint8_t*)U(e, 0x73c) : nullptr;
    if (!Readable(m, 0x40)) return false;
    int n = (int)U(m, 0x38); void** p = (void**)U(m, 0x34);
    if (n <= 0 || n > 64 || !Readable(p, n * 4) || !Readable(p[n - 1], 0x70)) return false;
    uint8_t* top = (uint8_t*)p[n - 1];
    int c = (int)U(top, 0x38); void** a = (void**)U(top, 0x34);
    if (c <= 0 || c > 400 || !Readable(a, c * 4)) return false;
    const char* name = Str(top, 0x68); lstrcpynA(g_name, name, sizeof(g_name));
    for (int i = 0; i < c; i++) {
        uint8_t* o = (uint8_t*)a[i];
        if (!Readable(o, 0x90) || !U(o, 0x24)) continue;
        uint32_t vt = U(o, 0);
        if (vt < 0x660000 || vt > 0x668000 || vt == 0x6612ec) continue;
        Ctl t; t.r = *(RECT*)(o + 0x60); t.pic = Str(o, 0x84); t.text = vt == VT_TEXT;
        g_ctls.push(t);
    }
    return true;
}
static bool Is(const char* s) { return !lstrcmpiA(g_name, s); }
static bool Starts(const char* s) { return !_strnicmp(g_name, s, strlen(s)); }
static bool Debrief() { return Starts("coopdebrief") || Starts("careerdebrief") || Is("deathmatchdebrief") || Is("lmsdebrief") || Starts("teamdeathmatchdebrief"); }
static bool Known() { return Debrief() || Is("Options") || Starts("Keymap_") || Starts("custom_chat") || Is("NewCareer") || Is("RestoreCareer") || Starts("swopt_") || Starts("MCOps"); }

static void Title(Canvas& c, const char* s) { c.Text(s, 44, 43, 21, 0xf2f5fa, 255, 0, 0, FW_BOLD, 1.5); }
static void Cell(Canvas& c, double x0, double y0, double x1, double y1) { c.Rect(x0, y0, x1, y1, 0x000000, 130); c.Frame(x0, y0, x1, y1, kLine, 120); }
static void Tab(Canvas& c, double x, const char* s) { c.Rect(x, 94, x + 83, 116, 0x8a6a10, 255); c.Frame(x, 94, x + 83, 116, kAccent, 235); c.Text(s, x + 41.5, 109, 8.4, 0xffffff, 255, 1, 0, FW_SEMIBOLD, 0.4); }
static void PaintPlanning(Canvas& c) {         // mission planning in single player: Ops, Mission, Gear, Weapons
    c.Rect(36, 60, 769, 588, 0x060a12, 168); c.Frame(36, 60, 769, 588, 0x8090a8, 150);
    c.Rect(36, 57, 769, 60, kAccent, 235);
    c.Rect(47, 122, 758, 123, kLine, 200);
    c.Rect(47, 484, 520, 485, kLine, 200);
    Title(c, "OPERATIONS");
    Cell(c, 459, 94, 699, 116);
    if (Is("MCOpsOps")) {
        static const struct { const char* s; uint32_t c; } team[] = {{"ELEMENT", 0x5d4a78}, {"R1", 0x9c2233}, {"R2", 0x9c2233}, {"B1", 0x28559a}, {"B2", 0x28559a}};
        static const int top[] = {149, 216, 282, 349, 415};
        for (int e = 0; e < 2; e++) for (int i = 0; i < 5; i++) {
            int x = e ? 247 : 48, y = top[i];
            char t[16]; if (i) lstrcpynA(t, team[i].s, 16); else _snprintf(t, 16, "ELEMENT %d", e + 1);
            Cell(c, x - 1, y - 1, x + 49, y + 50);
            c.Rect(x + 49, y + 14, x + 191, y + 32, team[i].c, 235); c.Text(t, x + 185, y + 27, 7.6, 0xffffff, 255, 2, 0, FW_SEMIBOLD, 0.4);
            c.Rect(x + 49, y + 32, x + 191, y + 50, 0x000000, 150); c.Frame(x + 49, y + 14, x + 191, y + 50, team[i].c, 255);
        }
        Cell(c, 443, 144, 686, 336); c.Rect(443, 144, 686, 163, 0x33435e, 200);
    } else if (Is("MCOpsMap")) {
        Cell(c, 70, 149, 318, 332);
        c.Rect(340, 151, 705, 173, 0x33435e, 200); Cell(c, 340, 151, 705, 300);
        for (int i = 0; i < 2; i++) {
            int y = 310 + i * 27;
            Cell(c, 340, y, 470, y + 20); Cell(c, 536, y, 666, y + 20);
            c.Text(i ? "E2" : "E1", 524.5, y + 13.8, 7.6, kLabel, 255, 1);
        }
    } else {
        bool gear = Is("MCOpsGear");
        if (gear) Tab(c, 51, "GEAR"); else Tab(c, 143, "WEAPONS");
        static const uint32_t col[] = {0x5d4a78, 0x9c2233, 0x9c2233, 0x28559a, 0x28559a};
        for (int i = 0; i < 10; i++) { double y = 135 + i * 17 + (i > 4 ? 4 : 0); c.Rect(50, y, 178, y + 16, col[i % 5], 105); c.Frame(50, y, 178, y + 16, col[i % 5], 200); }
        Cell(c, 158, 315, 179, 350);
        if (gear) {
            for (int i = 0; i < 12; i++) Cell(c, 181, 135 + i * 18, 391, 153 + i * 18);
            Cell(c, 398, 135, 538, 351); Cell(c, 545, 134, 633, 200);
            for (int i = 0; i < 8; i++) Cell(c, 545, 207 + i * 18, 684, 225 + i * 18);
            Cell(c, 688, 315, 709, 350);
        } else {
            for (int i = 0; i < 11; i++) Cell(c, 181, 152 + i * 18, 391, 170 + i * 18);
            Cell(c, 395, 134, 705, 232); Cell(c, 395, 277, 705, 350);
        }
    }
}
// ---- the debriefing: custom missions, career (alone and together), deathmatches ----
static Vec<int> g_rows;                        // tops of the lines of numbers on its first page
enum { kRow = 13 };
static void ReadRows() {
    g_rows.n = 0;
    if (!Is("coopdebrief") && !Is("careerdebrief") && !Is("careerdebrief_sp")) return;
    static const int count[] = {4, 4, 5, 2};
    int y[40], n = 0;
    for (auto& t : g_ctls) if (t.text && t.r.left >= 583 && t.r.left <= 596 && t.r.top < 312 && n < 40) y[n++] = t.r.top;
    if (n != 15) return;
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && y[j] < y[j - 1]; j--) { int q = y[j]; y[j] = y[j - 1]; y[j - 1] = q; }
    for (int g = 0, i = 0; g < 4; i += count[g++]) for (int k = 0; k < count[g]; k++) g_rows.push(y[i] + 1 + k * kRow);
}
static bool HasPic(const char* s) { for (auto& t : g_ctls) if (!lstrcmpiA(t.pic, s)) return true; return false; }
static void Head(Canvas& c, const char* s, double x, double base) { c.Text(s, x, base, 8.6, kAccent, 255, 0, 0, FW_SEMIBOLD, 0.6); }
static void Table(Canvas& c, const char* head, double x, double y, int n, double h, double w1, double x2, double w2) {
    if (head) Head(c, head, x, y - 5);
    for (int i = 0; i < n; i++) { Cell(c, x, y + i * h, x + w1, y + (i + 1) * h); Cell(c, x2, y + i * h, x2 + w2, y + (i + 1) * h); }
}
static void PaintDebrief(Canvas& c) {
    bool career = Starts("career"), dm = !career && !Starts("coop"), team = Starts("team");
    c.Rect(8, 10, 792, 324, 0x060a12, 176); c.Frame(8, 10, 792, 324, 0x8090a8, 150); c.Rect(8, 7, 792, 10, kAccent, 235);
    c.Rect(8, 324, 792, 376, 0x060a12, 120);
    c.Rect(8, 376, 792, 592, 0x060a12, 176); c.Frame(8, 376, 792, 592, 0x8090a8, 150);
    if (career) c.Text("DEBRIEFING", 782, g_rows.n ? 29 : 38, g_rows.n ? 13 : 17, 0xf2f5fa, 255, 2, 0, FW_BOLD, 1.5);
    else c.Text("DEBRIEFING", dm && !team ? 112 : 284, 358, 15, 0xf2f5fa, 255, 0, 0, FW_BOLD, 1.2);
    c.Rect(dm ? 456 : 440, 336, 788, 370, 0x000000, 150); c.Frame(dm ? 456 : 440, 336, 788, 370, kLine, 200);
    c.Text(dm ? "WINNER" : "MISSION OUTCOME", dm ? 468 : 452, 358, 9.5, kLabel, 255, 0, 0, FW_SEMIBOLD, 0.8);

    if (Is("coopdebrief") || Is("careerdebrief") || Is("careerdebrief_sp")) {
        Cell(c, 17, 25, 498, 45); Cell(c, 17, 54, 498, 312);
        static const char* heads[] = {"HOSTAGES", "CIVILIANS", "SUSPECTS", "OFFICERS"};
        static const int first[] = {0, 4, 8, 13, 15};
        if (g_rows.n == 15) for (int g = 0; g < 4; g++) Table(c, heads[g], 583, g_rows[first[g]], first[g + 1] - first[g], kRow, 128, 722, 50);
    } else if (dm) {
        Cell(c, 200, 12, 784, 312);
        for (auto& t : g_ctls) if (!t.text && t.r.left == 13 && t.r.right == 188) {
            c.Rect(204, t.r.bottom + 1, 780, t.r.bottom + 2, kLine, 80);
        }
    } else if (Starts("careerdebrief_squad") || Starts("careerdebrief_sp_squad")) {
        Table(c, "CAREER TOTALS", 56, 185, 6, 15, 129, 194, 50);
        Table(c, "SUSPECTS", 302, 114, 5, 15, 129, 440, 50); Table(c, "OFFICERS", 302, 243, 2, 15, 129, 440, 50);
        Table(c, "CIVILIANS", 564, 116, 4, 15, 129, 702, 50); Table(c, "HOSTAGES", 564, 213, 4, 15, 129, 702, 50);
    } else {                                                       // one element: five officers
        static const struct { const char* s; uint32_t c; } team5[] = {{"LEADER", 0x5d4a78}, {"R1", 0x9c2233}, {"R2", 0x9c2233}, {"B1", 0x28559a}, {"B2", 0x28559a}};
        Title(c, strstr(g_name, "_e2") ? "ELEMENT 2" : "ELEMENT 1");
        for (int i = 0; i < 6; i++) Cell(c, 12, 157 + i * 15, 142, 172 + i * 15);
        if (career) Cell(c, 12, 247, 142, 263);
        Cell(c, 150, 157, 191, 172);
        for (int i = 0; i < 5; i++) {
            double x = 150 + i * 129.25;
            c.Rect(x + 20, 67, x + 122, 117, 0x000000, 130); c.Frame(x + 20, 67, x + 122, 117, kLine, 160);
            c.Rect(x, 117, x + 122, 134, team5[i].c, 235); c.Text(team5[i].s, x + 116, 129.5, 7.6, 0xffffff, 255, 2, 0, FW_SEMIBOLD, 0.4);
            c.Rect(x, 134, x + 122, 153, 0x000000, 150); c.Frame(x, 117, x + 122, 153, team5[i].c, 255);
            for (int k = 0; k < 5; k++) Cell(c, x, 172 + k * 15, x + 41, 187 + k * 15);
            c.Rect(x + 41, 172, x + 122, 247, 0x000000, 130); c.Frame(x + 41, 172, x + 122, 247, kLine, 120);
            if (career) Cell(c, x, 247, x + 122, 263);
        }
    }
    bool chat = false, names = false;                              // the lower half: radio, players, the mission
    for (auto& t : g_ctls) { if (t.r.left == 18 && t.r.top == 387) chat = true; if (t.r.left == 453 && t.r.top == 385) names = true; }
    if (Starts("careerdebrief_sp") || HasPic("debrief_chat_fill")) chat = names = false;
    if (chat) { Cell(c, 15, 385, 426, 524); Cell(c, 15, 527, 426, 546); }
    if (names) for (int i = 0; i < 10; i++) Cell(c, 452, 385 + i * 16.1, 579, 385 + (i + 1) * 16.1);
    c.Rect(584, 384, 585, 546, kLine, 200);
    Head(c, "MISSION", 594, 409);
    c.Rect(650, 416, 781, 515, 0x000000, 255); c.Frame(650, 416, 781, 515, 0x8090a8, 200);
    Cell(c, 587, 521, 782, 543);
    c.Rect(17, 549, 783, 550, kLine, 200);
}
static void Paint(Canvas& c) {
    if (Debrief()) return PaintDebrief(c);
    if (Starts("MCOps")) return PaintPlanning(c);
    c.Rect(36, 60, 769, 568, 0x060a12, 176); c.Frame(36, 60, 769, 568, 0x8090a8, 150);
    c.Rect(36, 57, 769, 60, kAccent, 235);
    c.Rect(52, 510, 753, 511, kLine, 200);
    if (Is("Options")) {
        static const char* rows[] = {"GRAPHIC RESOLUTION", "3D ADAPTER", "DETAIL LEVEL", "SOUND VOLUME", "DIALOGUE VOLUME", "MUSIC VOLUME", "DIFFICULTY LEVEL", "INVERT MOUSE", "BLOOD", "BRIGHTNESS", "MOUSE SPEED", "OFFICER AI", "SUSPECT AI"};
        Title(c, "OPTIONS");
        for (int i = 0; i < 13; i++) { double y = 74 + i * 32.92; c.Text(rows[i], 113, y + 14.5, 9.5, kLabel, 255, 0, 0, FW_SEMIBOLD, 0.5); c.Rect(113, y + 22, 648, y + 23, kLine, 70); }
    } else if (Starts("Keymap_")) Title(c, "KEYBOARD MAPPING");
    else if (Starts("custom_chat")) {
        Title(c, strchr(g_name, '1') ? "CUSTOM CHAT: CO-OP" : strchr(g_name, '2') ? "CUSTOM CHAT: DEATHMATCH" : "CUSTOM CHAT: TEAM DEATHMATCH");
        static const struct { int x0, x1; const char* s; } col[] = {{61, 221, "MENU TEXT"}, {229, 490, "CHAT TEXT"}, {498, 625, "AUDIO FILE"}, {633, 736, "SEND TO"}};
        for (int t = 0; t < 2; t++) {
            int y = 90 + t * 225;
            c.Text(t ? "SWAT OFFICER" : "SWAT LEADER", 61, y - 6, 9, kAccent, 255, 0, 0, FW_SEMIBOLD, 0.5);
            for (auto& q : col) {
                c.Rect(q.x0, y, q.x1, y + 15, 0x33435e, 230); c.Text(q.s, (q.x0 + q.x1) / 2.0, y + 11, 7, 0xffffff, 255, 1);
                for (int i = 0; i < 9; i++) Cell(c, q.x0, y + 16 + i * 18, q.x1, y + 34 + i * 18);
            }
        }
    } else if (Is("NewCareer") || Is("RestoreCareer")) {
        Title(c, Is("NewCareer") ? "NEW CAREER" : "RESTORE CAREER");
        for (int i = 0; i < 16; i++) Cell(c, 225, 75 + i * 20, 586, 95 + i * 20);
    }
    for (auto& t : g_ctls) if (t.text) {                           // boxes for the values
        if (t.r.left >= 369 && t.r.left <= 375 && t.r.right == 582) Cell(c, 368, t.r.top - 3, 586, t.r.top + 20);
        if (Starts("Keymap_") && t.r.left == 132) Cell(c, 127, t.r.top - 1, 349, t.r.top + 14);
    }
}

// ---- buttons ---------------------------------------------------------------------------------------
enum { K_BUTTON, K_LEFT, K_RIGHT, K_UP, K_DOWN, K_BOX, K_GREY, K_HEAD, K_TAB, K_CHECK, K_ROWS, K_SEAL, K_AMMO, K_NOTHING };
struct Look { const char* pic; int kind; const char* label; double x0, x1; };   // x0..x1: only this part of its place (0 = all)
static const Look kLooks[] = {
    {"op_return_button", K_BUTTON, "Return"}, {"op_chat_button", K_BUTTON, "Custom Chat"}, {"op_keymap_button", K_BUTTON, "Keyboard Mapping"}, {"op_credits_button", K_BUTTON, "Credits"},
    {"keymap_move_button", K_BUTTON, "Movement"}, {"keymap_weapons_button", K_BUTTON, "Weapons"}, {"keymap_misc_button", K_BUTTON, "Misc."}, {"keymap_go_button", K_BUTTON, "Good to Go!"},
    {"cc_good_button", K_BUTTON, "Good to Go!"}, {"cc_tdmbutton", K_BUTTON, "Team D-Match"}, {"cc_dmbutton", K_BUTTON, "Deathmatch"}, {"cc_coopbutton", K_BUTTON, "CO-OP"},
    {"restore_cancel_button", K_BUTTON, "Cancel"}, {"nc_select_button", K_BUTTON, "Select"}, {"crea_ok_button", K_BUTTON, "O.K."}, {"mc_cu_cancel_button", K_BUTTON, "Cancel"},
    {"ll_new_button", K_BUTTON, "New Officer"}, {"ll_edit_button", K_BUTTON, "Edit Officer"}, {"ll_delete_button", K_BUTTON, "Delete Officer"}, {"crea_cancel_button", K_BUTTON, "Cancel"},
    {"ll_go_button", K_BUTTON, "Go!"}, {"ll_cancel_button", K_BUTTON, "Cancel"},
    {"op_left_arrow", K_LEFT, ""}, {"op_right_arrow", K_RIGHT, ""}, {"mc_cu_arrow_left", K_LEFT, ""}, {"mc_cu_arrow_right", K_RIGHT, ""},
    {"scroll_arrow_up", K_UP, ""}, {"scroll_arrow_down", K_DOWN, ""},
    {"keymap_reset_background", K_BOX, ""}, {"keymap_default", K_BOX, ""}, {"cc_dropdown_button", K_BOX, ""}, {"swopt_item", K_BOX, ""},
    {"op_graphicres_grey", K_GREY, "GRAPHIC RESOLUTION"}, {"op_3d_adapt_grey", K_GREY, "3D ADAPTER"}, {"op_detail_lev_grey", K_GREY, "DETAIL LEVEL"},
    {"scroll_arrow_up_4cel", K_UP, ""}, {"scroll_arrow_down_4cel", K_DOWN, ""},
    {"keymap_weapons", K_HEAD, "WEAPONS"}, {"keymap_misc", K_HEAD, "MISCELLANEOUS"}, {"keymap_movement", K_HEAD, "MOVEMENT"},
};
static const Look kPlanning[] = {              // only on the redrawn planning pages: elsewhere the old background shows around them
    {"ops_ops_button", K_TAB, "OPS"}, {"ops_map_button", K_TAB, "MISSION"}, {"ops_gear_button", K_TAB, "GEAR"}, {"ops_go_button", K_TAB, "GO! GO! GO!"},
    {"ops_main_button", K_BUTTON, "Main", 5, 109}, {"ops_callup_button", K_BUTTON, "Call Up", 0, 104}, {"save_button", K_BUTTON, "Save", 10, 84}, {"eagle", K_SEAL, "OPTIONS"},
    {"wp_button", K_BUTTON, "WEAPONS"}, {"gear-button", K_BUTTON, "GEAR"}, {"primary_button", K_BUTTON, "PRIMARY"}, {"secondary_button", K_BUTTON, "SECONDARY"}, {"tacaid_button", K_BUTTON, "TACTICAL AID"},
    {"apply_all_btn", K_BOX, ""}, {"ops_button_random", K_BUTTON, "RANDOM"}, {"ops_button_check", K_CHECK, ""},
    {"crea_arrow_left", K_LEFT, ""}, {"crea_arrow_right", K_RIGHT, ""}, {"gear_lfield_larrow_4cel", K_LEFT, ""}, {"gear_lfield_rarrow_4cel", K_RIGHT, ""},
    {"ops-coop_l-arrow", K_LEFT, ""}, {"ops-coop_r-arrow", K_RIGHT, ""},
    {"ops_coop_fields", K_ROWS, ""}, {"ops_kill_field", K_ROWS, ""}, {"wp_ammoslot", K_AMMO, ""},
};
static const Look kDebrief[] = {
    {"dbrf-main-button", K_BUTTON, "Main"}, {"dbrf-callup-button", K_BUTTON, "Call Up"}, {"dbrf-replay-button", K_BUTTON, "Replay"}, {"dbrf-ops-button", K_BUTTON, "Ops"}, {"dbrf-hq-button", K_BUTTON, "H.Q."},
    {"dbrf-mission-button", K_TAB, "MISSION"}, {"dbrf-elem1-button", K_TAB, "ELEMENT 1"}, {"dbrf-elem2-button", K_TAB, "ELEMENT 2"}, {"dbrf-squad-button", K_TAB, "CAREER"},
    {"debrief_chat_fill", K_NOTHING, ""},
};
static const Look kTeams[] = { {"dbrf-elem1-button", K_TAB, "GOOD GUYS"}, {"dbrf-elem2-button", K_TAB, "BAD GUYS"} };
static void PaintLook(Canvas& c, const Look& l, int state, double w, double h) {
    static const uint32_t ink[4] = {0xe6ebf3, 0xffd628, 0xffffff, 0x6a7280};
    if (l.kind == K_CHECK) {                   // off, off + mouse, on, off + disabled, on + disabled, on + mouse
        bool on = state == 2 || state >= 4, hot = state == 1 || state == 5, dead = state == 3 || state == 4;
        double x = 4, y = 9, n = 14;
        c.Rect(x, y, x + n, y + n, hot ? 0x3b4a68 : 0x05080e, 230); c.Frame(x, y, x + n, y + n, hot ? kAccent : dead ? 0x3a4252 : 0x8494b0, 235);
        if (on) { uint32_t q = dead ? 0x6a7280 : kAccent; c.Line(x + 2.6, y + 7, x + 5.8, y + 10.6, 2.2, q, 255); c.Line(x + 5.4, y + 10.8, x + 11.8, y + 3, 2.2, q, 255); }
        return;
    }
    if (state > 3) state = 3;
    uint32_t t = ink[state];
    if (l.kind == K_TAB) {
        static const uint32_t in[4] = {0x1c2638, 0x3b4a68, 0x8a6a10, 0x141a26}, edge[4] = {0x8494b0, 0xffd628, 0xffd628, 0x3a4252};
        c.Rect(0, 0, w - 1, h, in[state], 240); c.Frame(0, 0, w - 1, h, edge[state], 235);
        if (state == 2) c.Rect(0, 0, w - 1, 3, kAccent, 255);
        c.Text(l.label, (w - 1) / 2, h / 2 + 5, w < 80 ? 8.6 : 10.4, t, 255, 1, strlen(l.label) > 8 ? w - (w < 80 ? 8 : 14) : 0, FW_BOLD, 0.4);
        return;
    }
    if (l.kind == K_SEAL) {
        double cx = w / 2, cy = h / 2, r = h / 2 - 2;
        c.Disc(cx, cy, r, state ? kAccent : 0x8494b0, 255); c.Disc(cx, cy, r - 1.6, state == 1 ? 0x3b4a68 : state == 2 ? 0x8a6a10 : 0x1c2638, 255);
        c.Text(l.label, cx, cy + 4.4, 9, t, 255, 1, 0, FW_BOLD, 0.4);
        return;
    }
    if (l.kind == K_ROWS) {                    // one line every 28: name, number, arrows
        for (double y = 0; y + 20 < h; y += 28) { c.Rect(0, y, w - 1, y + 25, 0x26324a, 235); c.Frame(0, y, w - 1, y + 25, kLine, 200); c.Rect(90, y + 4, 129, y + 21, 0, 170); }
        return;
    }
    if (l.kind == K_AMMO) {
        for (int i = 0; i < 2; i++) { double y = 4 + i * 18; c.Rect(1, y, w - 1, y + 18, 0, 130); c.Frame(1, y, w - 1, y + 18, kLine, 120); c.Rect(193, y, 194, y + 18, kLine, 120); c.Rect(216, y, 217, y + 18, kLine, 120); }
        return;
    }
    if (l.x1 > 0) { Look q = l; q.x0 = q.x1 = 0; Canvas in; in.Init(l.x1 - l.x0, h, c.k); PaintLook(in, q, state, l.x1 - l.x0, h); int o = (int)(l.x0 * c.k + 0.5);
        for (int y = 0; y < in.h; y++) for (int x = 0; x < in.w; x++) c.Put(x + o, y, in.px[y * in.w + x], in.px[y * in.w + x] >> 24); return; }
    if (l.kind == K_BUTTON || l.kind == K_BOX) {
        static const uint32_t in[4] = {0x26324a, 0x3b4a68, 0x8a6a10, 0x141a26}, edge[4] = {0x8494b0, 0xffd628, 0xffd628, 0x3a4252};
        bool box = l.kind == K_BOX;
        c.Rect(0, 0, w - 1, h, box && !state ? 0x05080e : in[state], box ? (state ? 228 : 150) : 255);
        c.Frame(0, 0, w - 1, h, edge[state], box && !state ? 110 : 235);
        if (*l.label) c.Text(l.label, (w - 1) / 2, h / 2 + h * 0.19, h * 0.38, t, 255, 1, 0, FW_SEMIBOLD, 0.4);
    } else if (l.kind <= K_DOWN) {
        double cx = w / 2, cy = h / 2, r = (w < h ? w : h) * 0.5; uint32_t col = state ? t : 0xa9b8d2;
        if (l.kind == K_UP || l.kind == K_DOWN) { double s = l.kind == K_UP ? 1 : -1; r = h * 0.42; double p[6] = {cx, cy - s * r, cx - r * 1.5, cy + s * r, cx + r * 1.5, cy + s * r}; c.Triangle(p, col, 255); }
        else {
            c.Rect(cx - r, cy - r, cx + r, cy + r, state == 1 ? 0x3b4a68 : 0x26324a, state == 3 ? 90 : 220); c.Frame(cx - r, cy - r, cx + r, cy + r, state == 1 ? kAccent : kLine, 200);
            double s = l.kind == K_LEFT ? 1 : -1, q = r * 0.5; double p[6] = {cx - s * q, cy, cx + s * q * 0.7, cy - q * 1.1, cx + s * q * 0.7, cy + q * 1.1}; c.Triangle(p, col, 255);
        }
    } else if (l.kind == K_GREY) { c.Rect(0, 0, w, h, 0x0a0e16, 255); c.Text(l.label, 0, h - 1.5, 9.5, 0x6a7280, 255, 0, 0, FW_SEMIBOLD, 0.5); }
    else c.Text(l.label, 2, h - 5, 9.5, kAccent, 255, 0, 0, FW_SEMIBOLD, 0.5);
}
// The debriefing's pictures that only hold a word or a colour: the outcome, and the plates behind names
static bool Plate(void* src, const RECT& s, const RECT& d) {
    int w = d.right - d.left, h = d.bottom - d.top;
    if (((w == 55 && h == 48) || (w == 48 && h == 48) || (w == 37 && h == 63))) {   // no face, badge or medal: a black picture
        for (int y = 4; y < h && s.top + y < s.bottom; y += 5) for (int x = 2; x < w && s.left + x < s.right; x += 4) if (SurfacePixel(src, s.left + x, s.top + y) & 0xf0f0f0) return false;
        return true;
    }
    bool outcome = d.left == 637 && d.top == 341, plate = d.left == 13 && w == 175 && h == 18;
    if ((!outcome && !plate) || s.right - s.left != w) return false;
    if (outcome && (Starts("dea") || Starts("lms") || Starts("team"))) return false;
    int r = 0, g = 0, b = 0, n = 0;
    for (int y = 3; y < h - 3; y++) for (int x = 4; x < (outcome ? w - 4 : 44); x++) {
        uint32_t p = SurfacePixel(src, s.left + x, s.top + y); int R = p >> 16 & 255, G = p >> 8 & 255, B = p & 255;
        if (outcome && R < 110 && G < 110 && B < 110) continue;
        r += R; g += G; b += B; n++;
    }
    if (!n) return false;
    uint32_t col = outcome ? (r > b ? 0xff4a3c : 0x58d08a) : (uint32_t)(r / n) << 16 | (g / n) << 8 | (b / n);
    char key[120]; _snprintf(key, sizeof(key), "o|%d|%06x|%d|%d", outcome, col, w, h);
    Kept* e = Find(key);
    if (!e->t) {
        Canvas c; c.Init(w, h, g_scale);
        if (outcome) c.Text(r > b ? "FAILED" : "SUCCESSFUL", w - 6, 18, 12.5, col, 255, 2, 0, FW_BOLD, 1);
        else { c.Rect(0, 0, w, h, 0x000000, 150); c.Rect(0, 0, 46, h, col, 235); c.Frame(0, 0, w, h, col, 255); }
        Store(e, c, w, h);
    }
    Draw(e, d.left, d.top);
    return true;
}
static bool Button(int srcW, const RECT& s, const RECT& d) {
    int w = d.right - d.left, h = d.bottom - d.top;
    for (auto& t : g_ctls) {
        if (t.r.left != d.left || t.r.top != d.top || !*t.pic) continue;
        if (t.text && g_page && !lstrcmpiA(t.pic, "gttag")) return true;   // the plate behind the game type: ours is there
        if (t.text) continue;
        const Look* hit = nullptr;
        if (g_page && Debrief()) {
            if (Starts("team")) for (auto& l : kTeams) if (!lstrcmpiA(l.pic, t.pic)) { hit = &l; break; }
            if (!hit) for (auto& l : kDebrief) if (!lstrcmpiA(l.pic, t.pic)) { hit = &l; break; }
            if (hit && hit->kind == K_NOTHING) return true;
        }
        if (g_page && !hit) for (auto& l : kPlanning) if (!lstrcmpiA(l.pic, t.pic)) { hit = &l; break; }
        if (!hit) for (auto& l : kLooks) if (!lstrcmpiA(l.pic, t.pic)) { hit = &l; break; }
        if (hit) {
            const Look& l = *hit;
            int frames = (int)((double)srcW / (w > 0 ? w : 1) + 0.5); if (frames < 1) frames = 1;
            int state = (int)((s.left + 2) * frames / srcW); if (state < 0) state = 0; if (state > 5) state = 5;
            char key[120]; _snprintf(key, sizeof(key), "b|%s|%.12s|%d|%d|%d", l.pic, l.label, state, w, h); key[119] = 0;
            Kept* e = Find(key);
            if (!e->t) { Canvas c; c.Init(w, h, g_scale); PaintLook(c, l, state, w, h); Store(e, c, w, h); }
            Draw(e, d.left, d.top);
            return true;
        }
    }
    return false;
}

// ---- text --------------------------------------------------------------------------------------------
// The game copies letter by letter from strips. Letters in a row are collected and drawn as one line.
struct Strip { void* s; int w, h, n; short at[240]; int top, base; uint32_t color; bool ok; };
static Strip g_strips[24]; static int g_stripNext;
static Strip* StripOf(void* s, int w, int h) {
    for (auto& e : g_strips) if (e.s == s && e.w == w && e.h == h) return &e;
    Strip& e = g_strips[g_stripNext++ % 24];
    e = {}; e.s = s; e.w = w; e.h = h;
    for (int x = 0; x < w && e.n < 240; x++) {                     // the marks: dark yellow pixels in the first row
        uint32_t c = SurfacePixel(s, x, 0); int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
        if (r > 30 && abs(r - g) < 14 && b < 24) e.at[e.n++] = (short)x;
    }
    if (e.n < 96) {                                                // other fonts mark with other colours, on a purple row
        int purple = 0, other = 0;
        for (int x = 0; x < w; x++) { uint32_t c = SurfacePixel(s, x, 0); if ((c >> 16 & 255) > 240 && (c >> 8 & 255) < 12 && (c & 255) > 240) purple++; else other++; }
        if (purple < w * 3 / 4 || other < 200 || other > 235) return &e;
        e.n = 0;
        for (int x = 0; x < w && e.n < 240; x++) { uint32_t c = SurfacePixel(s, x, 0); if (!((c >> 16 & 255) > 240 && (c >> 8 & 255) < 12 && (c & 255) > 240)) e.at[e.n++] = (short)x; }
    }
    int peak = 0;
    auto lum = [&](int x, int y) { uint32_t c = SurfacePixel(s, x, y); int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255; return r > 240 && g < 12 && b > 240 ? 0 : r > g ? (r > b ? r : b) : (g > b ? g : b); };
    int x0 = e.at['H' - 32], x1 = e.at['H' - 31]; e.top = h; e.base = 0;
    for (int y = 1; y < h; y++) for (int x = x0; x < x1; x++) if (lum(x, y) > peak) peak = lum(x, y);
    int n = 0, sr = 0, sg = 0, sb = 0;
    for (int y = 1; y < h; y++) for (int x = x0; x < x1; x++) if (lum(x, y) * 10 >= peak * 6) {
        if (y < e.top) e.top = y; if (y + 1 > e.base) e.base = y + 1;
        if (lum(x, y) * 10 >= peak * 8) { uint32_t c = SurfacePixel(s, x, y); sr += c >> 16 & 255; sg += c >> 8 & 255; sb += c & 255; n++; }
    }
    if (n && e.base - e.top >= 5) { e.color = (sr / n) << 16 | (sg / n) << 8 | (sb / n); e.ok = true; }
    return &e;
}
static bool g_sheet;                           // these letters come from a hidden picture: its spaces are letters too
static struct { Strip* s; char t[160]; int n, x0, x1, y; } g_run;
void Flush() {
    if (!g_run.n) return;
    int n = g_run.n; g_run.n = 0; g_run.t[n] = 0;
    while (n && g_run.t[n - 1] == ' ') g_run.t[--n] = 0;
    if (!n) return;
    if (g_page && Starts("MCOps") && g_run.y >= 484 && g_run.y < 516 && g_run.x0 < 470) return;   // names above the tabs: they are on the tabs now
    Strip& s = *g_run.s;
    if (g_page && Debrief()) {
        if (g_run.y >= 311 && g_run.y < 334 && g_run.x1 < 372) return;   // these are on the tabs too
        if (g_run.x0 >= 583) for (int i = 0; i < g_rows.n; i++) {      // names and numbers on one line
            int dy = (int)floor(g_rows[i] + (kRow + s.base - s.top) / 2.0 - s.base - g_run.y + 0.5);
            if (abs(dy) <= 6) { g_run.y += dy; break; }
        }
    }
    double w = g_run.x1 - g_run.x0, cap = s.base - s.top;
    if (g_page && Starts("swopt_") && g_run.y < 30 && g_run.x0 < 60) {     // our own pages' titles, like the game's pages
        char key[120]; _snprintf(key, sizeof(key), "h|%.100s", g_run.t); key[119] = 0;
        Kept* e = Find(key);
        if (!e->t) { Canvas c; c.Init(500, 56, g_scale); Title(c, g_run.t); Store(e, c, 500, 56); }
        Draw(e, 0, 0);
        return;
    }
    int align = 1;                                                 // at the left edge of its control: keep it there
    for (auto& t : g_ctls) if (g_run.x0 >= t.r.left - 2 && g_run.x0 - t.r.left < 13 && g_run.y >= t.r.top - 6 && g_run.y < t.r.bottom) align = 0;
    uint32_t sum = 0; for (int i = 0; i < n; i++) sum = sum * 31 + (uint8_t)g_run.t[i];   // the key holds only the start of long lines
    char key[120]; _snprintf(key, sizeof(key), "t|%06x|%d|%d|%d|%d|%x|%.70s", s.color, (int)cap, (int)w, s.top, align, sum, g_run.t); key[119] = 0;
    Kept* e = Find(key);
    double gw = w + 12, gh = s.h + 6;
    if (!e->t) {
        Canvas c; c.Init(gw, gh, g_scale);
        c.Text(g_run.t, align ? gw / 2 : 6, s.base + 3, cap, s.color, 255, align, w);
        Store(e, c, gw, gh);
    }
    Draw(e, g_run.x0 - 6, g_run.y - 3);
}
static bool Letter(void* src, int srcW, int srcH, const RECT& s, const RECT& d) {
    if (srcW < 1000 || srcH > 40) return false;
    Strip* e = StripOf(src, srcW, srcH);
    if (!e->ok) return false;
    int k = -1;
    for (int i = 0; i < e->n && i < 224; i++) if (abs(e->at[i] - s.left) <= 1) { k = i; break; }
    if (k < 0) return false;
    int y = d.top - s.top;
    if (g_page && d.left >= 200 && d.top < 312 && (Is("deathmatchdebrief") || Is("lmsdebrief") || Starts("teamdeathmatchdebrief")) && ((k == 0 && !(g_run.n && g_run.t[g_run.n - 1] > '9')) || k > 94)) { Flush(); return true; }   // columns of numbers: each on its own
    if (g_run.n && (g_run.s != e || g_run.y != y || d.left < g_run.x1 - 2 || d.left - g_run.x1 > 16 || g_run.n > 150)) Flush();
    if (!g_run.n) { g_run.s = e; g_run.y = y; g_run.x0 = d.left; }
    else if (!g_sheet && d.left - g_run.x1 >= 4 && g_run.t[g_run.n - 1] != ' ') g_run.t[g_run.n++] = ' ';
    g_run.t[g_run.n++] = (char)(32 + k);
    g_run.x1 = d.right;
    return true;
}

// Text that scrolls is written on a hidden picture first, which is then copied to the screen: remember its letters.
struct Sheet { void* s; int w, h; struct L { void* src; int sw, sh; RECT s, d; }; Vec<L> l; };
static Sheet g_sheets[6]; static int g_sheetNext;
static Sheet* SheetOf(void* s) { for (auto& e : g_sheets) if (e.s == s) return &e; return nullptr; }
void SheetClear(void* s) { if (Sheet* e = SheetOf(s)) { e->s = nullptr; e->l.n = 0; } }
void SheetFill(void* s, const RECT& d, int w, int h) { if (d.left <= 0 && d.top <= 0 && d.right >= w && d.bottom >= h) SheetClear(s); }
void SheetBlit(void* dst, int dw, int dh, void* src, int sw, int sh, const RECT& s, const RECT& d) {
    if (sw < 1000 || sh > 40 || !g_cfg.modernMenu || ctx::InGame()) { if (!(sw >= 1000 && sh <= 40)) SheetFill(dst, d, dw, dh); return; }
    if (dw < 100 || dh < 40 || dw >= 800) return;
    Sheet* e = SheetOf(dst);
    if (!e) { e = &g_sheets[g_sheetNext++ % 6]; e->s = dst; e->w = dw; e->h = dh; e->l.n = 0; }
    if (e->l.n >= 6000) return;
    Sheet::L l = {src, sw, sh, s, d}; e->l.push(l);
}
static bool Letter(void* src, int srcW, int srcH, const RECT& s, const RECT& d);
static bool SheetShow(void* src, int srcW, int srcH, const RECT& s, const RECT& d) {
    Sheet* e = SheetOf(src);
    if (!e || !e->l.n || e->w != srcW || e->h != srcH) return false;
    for (int i = 0; i < e->l.n; i++) { auto& l = e->l[i]; if (!StripOf(l.src, l.sw, l.sh)->ok) return false; }   // a font we cannot read: as it was
    g_sheet = true;
    for (int i = 0; i < e->l.n; i++) {
        auto& l = e->l[i]; Strip* f = StripOf(l.src, l.sw, l.sh);
        int y = l.d.top - l.s.top;
        if (y + f->top < s.top || y + f->base > s.bottom) continue;  // only whole lines
        RECT q = {l.d.left + d.left - s.left, l.d.top + d.top - s.top, l.d.right + d.left - s.left, l.d.bottom + d.top - s.top};
        Letter(l.src, l.sw, l.sh, l.s, q);
    }
    Flush(); g_sheet = false;
    return true;
}

// ---- called while the game draws ---------------------------------------------------------------------
bool Background() {                            // the game draws a screen's 800x600 background
    Flush();
    g_page = g_menu = false;
    if (!g_cfg.modernMenu || !shell::HaveArt()) return false;
    double k = be::GetMapping().scale;
    if (k != g_scale) { g_scale = k; for (auto& e : g_kept) if (e.t) { be::TexDestroy(e.t); e.t = nullptr; } }
    g_menu = true;
    if (!ReadPage() || !Known()) return false;
    Picture* p = Debrief() ? Pic(3) : Starts("MCOps") ? Pic(2) : nullptr;
    if (!p) p = Pic(0); if (!p) p = Pic(1);
    if (!p) return false;
    g_page = true;
    if (Debrief()) ReadRows(); else g_rows.n = 0;
    shell::DrawArt(p->t, p->art.w, p->art.h, 255);
    uint32_t sum = 0;                                              // the boxes follow the page's texts
    for (auto& t : g_ctls) if (t.text || Debrief()) sum = sum * 31 + t.r.left * 7 + t.r.top;
    char key[120]; _snprintf(key, sizeof(key), "p|%s|%x", g_name, sum);
    Kept* e = Find(key);
    if (!e->t) { Canvas c; c.Init(800, 600, g_scale); Paint(c); Store(e, c, 800, 600); }
    Draw(e, 0, 0);
    return true;
}
bool OnBlit(void* src, int srcW, int srcH, const RECT& s, const RECT& d) {
    if (!g_menu) return false;
    if (Letter(src, srcW, srcH, s, d)) return true;
    Flush();
    if (g_page && SheetShow(src, srcW, srcH, s, d)) return true;
    if (g_page && Debrief() && Plate(src, s, d)) return true;
    return Button(srcW, s, d);
}
bool OnFill(const RECT& d) {                   // black behind a value: our boxes are there already
    if (!g_menu) return false;
    Flush();
    if (g_page) for (auto& t : g_ctls) if (t.text && t.r.left == d.left && t.r.top == d.top) return true;
    return false;
}
void FrameEnd() { Flush(); g_page = g_menu = false; }

}  // namespace pages
