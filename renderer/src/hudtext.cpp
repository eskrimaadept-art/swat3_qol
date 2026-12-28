// Text in the look of the game's own order list (top left in a mission): Helvetica-like letters with a
// dark shadow to the lower right, amber titles, steel-blue lines, keys as small blue plates. Drawn by us at
// the real screen resolution; none of the game's pictures are used.
#include "qol.h"

namespace hud {

static HFONT FontFor(int h, bool plate) {
    static struct { int h; bool p; HFONT f; } cache[12]; static int next;
    for (auto& c : cache) if (c.f && c.h == h && c.p == plate) return c.f;
    auto& c = cache[next++ % 12];
    if (c.f) DeleteObject(c.f);
    auto make = [&](int width) { return CreateFontA(-h, width, 0, 0, plate ? FW_BOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, ANTIALIASED_QUALITY, 0, "Arial"); };
    c.h = h; c.p = plate; c.f = make(0);
    HDC dc = CreateCompatibleDC(nullptr); HGDIOBJ old = SelectObject(dc, c.f);   // a little wider, as the game's
    TEXTMETRICA tm; GetTextMetricsA(dc, &tm); SelectObject(dc, old); DeleteDC(dc);
    int wide = (tm.tmAveCharWidth * (plate ? 112 : 106) + 50) / 100;
    if (wide > tm.tmAveCharWidth) { DeleteObject(c.f); c.f = make(wide); }
    return c.f;
}
static int Width(const char* s, int n, int h, bool plate) {
    HDC dc = CreateCompatibleDC(nullptr); HGDIOBJ old = SelectObject(dc, FontFor(h, plate));
    SIZE z = {}; GetTextExtentPoint32A(dc, s, n, &z); SelectObject(dc, old); DeleteDC(dc);
    return z.cx;
}

void Canvas::Init(int w_, int h_) { w = w_; h = h_; px.resize(w * h); memset(px.p, 0, (size_t)w * h * 4); }
void Canvas::Put(int x, int y, uint32_t rgb, int a) {
    if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
    if (a > 255) a = 255;
    uint32_t& p = px[y * w + x]; uint32_t o = 0;
    for (int s = 0; s < 32; s += 8) { uint32_t c = s == 24 ? 255 : rgb >> s & 255; o |= (c * a / 255 + (p >> s & 255) * (255 - a) / 255) << s; }
    p = o;
}
void Canvas::Fill(int x0, int y0, int x1, int y1, uint32_t rgb, int a, int a1) {
    if (a1 < 0) a1 = a;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) Put(x, y, rgb, a + (a1 - a) * (x - x0) / (x1 - x0));
}
// (x, y) = top left of the line box, which is fh high
void Canvas::Text(int x, int y, const char* s, int n, int fh, uint32_t rgb, bool plate, bool rimmed) {
    int tw = Width(s, n, fh, plate), m = fh / 4 + 2, mw = tw + 2 * m, mh = fh * 5 / 4 + 2 * m;
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = mw; bi.bmiHeader.biHeight = -mh; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    uint32_t* bits = nullptr; HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
    if (!bmp || !bits) { if (bmp) DeleteObject(bmp); DeleteDC(dc); return; }
    HGDIOBJ ob = SelectObject(dc, bmp), of = SelectObject(dc, FontFor(fh, plate));
    memset(bits, 0, (size_t)mw * mh * 4);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, 0xffffff); SetTextAlign(dc, TA_BASELINE);
    TextOutA(dc, m, m + fh * 86 / 100, s, n); GdiFlush();
    auto at = [&](int i, int j) { return i < 0 || j < 0 || i >= mw || j >= mh ? 0 : (int)(bits[j * mw + i] & 255); };
    int d = (fh + 8) / 16, r = fh >= 26 ? 2 : 1; if (d < 1) d = 1;
    for (int j = 0; j < mh; j++) for (int i = 0; i < mw; i++) {        // shadow, with a faint rim so that it reads on white walls
        int hard = 0, rim = 0;
        for (int k = 1; k <= d; k++) { int v = at(i - k, j - k); if (v > hard) hard = v; }
        if (rimmed) for (int b = -r; b <= r; b++) for (int a = -r; a <= r; a++) rim += at(i + a, j + b);
        rim = rim * 2 / (3 * r); if (rim > 185) rim = 185;
        int v = !rimmed ? hard / 2 : hard * 235 / 255 > rim ? hard * 235 / 255 : rim;
        Put(x + i - m, y + j - m, 0x0a0c10, v);
    }
    for (int j = 0; j < mh; j++) for (int i = 0; i < mw; i++) { int v = at(i, j); Put(x + i - m, y + j - m, rgb, v * (510 - v) / 255); }   // fuller edges: thin letters stay readable
    SelectObject(dc, ob); SelectObject(dc, of); DeleteObject(bmp); DeleteDC(dc);
}

static int PlateH(int fh) { return fh + 1; }
static int PlateFont(int fh) { int h = (fh * 78 + 50) / 100; return h < 8 ? 8 : h; }
static int PlateW(const char* s, int n, int fh) { int ph = PlateH(fh), t = n ? Width(s, n, PlateFont(fh), true) + fh / 2 : 0; return t > ph * 11 / 10 ? t : ph * 11 / 10; }

// A line: any number of plates (kKey.. + label + kEnd), then text. Returns its width; draws when c is given.
int Line(Canvas* c, int x, int y, const char* s, int fh, uint32_t rgb, uint32_t how) {
    static const uint32_t face[5] = {0x4a8cd8, 0xc8362e, 0x2f56d6, 0xc88a34, 0x66666a};
    int x0 = x;
    while (*s >= kKey && *s <= kOff) {
        int kind = *s++ - kKey, n = 0; while (s[n] && s[n] != kEnd) n++;
        int w = PlateW(s, n, fh), h = PlateH(fh), d = (fh + 8) / 14; if (d < 1) d = 1;
        if (c) {
            c->Fill(x + d, y + d, x + w + d, y + h + d, 0x080a0e, 215);
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                uint32_t f = face[kind];
                if (kind == 3 && n == 0) f = kTitle;                              // the whole element: gold, as its name
                int light = 100 + (j < d || i < d ? 22 : 0) - (j >= h - d || i >= w - d ? 24 : 0) - (j / d % 2 ? 7 : 0);   // edges, and the game's fine stripes
                uint32_t o = 0;
                for (int b = 0; b < 24; b += 8) { int v = (int)(f >> b & 255) * light / 100; o |= (uint32_t)(v > 255 ? 255 : v) << b; }
                c->Put(x + i, y + j, o, 255);
            }
            int pf = PlateFont(fh);
            if (n) c->Text(x + (w - Width(s, n, pf, true)) / 2, y + (h - pf) / 2 + (h - pf) % 2, s, n, pf, kind == 4 ? 0xb4b4b4 : 0xffffff, true, false);
        }
        x += w + fh * 7 / 10;
        s += n; if (*s) s++;
    }
    int n = (int)strlen(s);
    const bool bold = how == kBold;
    if (n) { if (c) c->Text(x, y, s, n, fh, rgb, bold, true); x += Width(s, n, fh, bold); }
    else x -= fh * 7 / 10;
    return x - x0;
}
}  // namespace hud
