// Hand animations made for first person (part of viewmodel.cpp).
// A file next to ddraw.dll says where the officer's arm bones, the weapon and its magazine are before
// the camera at every moment; tools/convert_arms.py makes it from an animation pack. The officer's own
// arms and the game's own weapon are drawn there, so mods that replace either keep working.
namespace hands {

enum { DRAW, HOLSTER, FIRE, RELOAD, RELOAD_EMPTY, CLIPS };
struct Clip { char name[16]; int frames; float fps; const Mat* data; float Length() const { return (frames - 1) / fps; } };
struct Pose { Mat bone[64]; Mat gun, mag; Mat gunFromWorld, magazine; };   // all in camera space
static V3 g_push = {0.6f, 0.4f, 7};                                // held further out than the pack does: the game's stock is bulky up close
static float g_fov = 56;                                         // height of the view the hands are drawn with, degrees
static int g_on, g_bones, g_clipAsked = -1; static float g_stop = -1; static bool g_id;
static uint8_t g_ids[64]; static bool g_want[200];
static Clip g_clip[CLIPS]; static uint8_t* g_file;

static bool Load() {
    static int tried;
    if (tried) return tried == 1;
    tried = 2;
    char path[MAX_PATH]; GetModuleFileNameA(nullptr, path, MAX_PATH);
    char* e = strrchr(path, '\\'); if (!e) return false;
    strcpy(e + 1, "swat3d11_m4.anim");
    FILE* f = fopen(path, "rb");
    if (!f) { Log("hands: no swat3d11_m4.anim next to the game - the usual arms are used"); return false; }
    fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
    g_file = size > 16 && size < 50000000 ? (uint8_t*)malloc(size) : nullptr;
    bool ok = g_file && fread(g_file, 1, size, f) == (size_t)size && !memcmp(g_file, "S3VMAN1", 8);
    fclose(f);
    if (ok) {
        g_bones = *(int*)(g_file + 8); int n = *(int*)(g_file + 12); long p = 16 + g_bones;
        ok = g_bones > 0 && g_bones <= 60 && n == CLIPS && p < size;
        for (int i = 0; ok && i < g_bones; i++) { g_ids[i] = g_file[16 + i]; ok = g_ids[i] < 52; g_want[g_ids[i]] = true; }
        for (int i = 0; ok && i < n; i++) {
            ok = p + 24 <= size; if (!ok) break;
            Clip& c = g_clip[i]; memcpy(c.name, g_file + p, 16); c.name[15] = 0; memcpy(&c.frames, g_file + p + 16, 4); memcpy(&c.fps, g_file + p + 20, 4);
            p += 24; c.data = (const Mat*)(g_file + p);
            ok = c.frames > 1 && c.frames < 10000 && c.fps > 1 && c.frames <= (size - p) / ((g_bones + 2) * (long)sizeof(Mat));
            p += c.frames * (g_bones + 2) * (long)sizeof(Mat);
        }
    }
    if (!ok) { Log("hands: swat3d11_m4.anim could not be read"); return false; }
    Log("hands: %d bones, reload %.2f s", g_bones, g_clip[RELOAD].Length());
    tried = 1;
    return true;
}
void Init() { g_on = IniInt("Viewmodel", "NewAnimations", 0); }

static void Sample(const Clip& c, float t, Pose* o) {
    float f = t * c.fps; if (f < 0) f = 0; if (f > c.frames - 1.001f) f = c.frames - 1.001f;
    int i = (int)f; f -= i; int n = g_bones + 2; const Mat *a = c.data + i * n, *b = a + n;
    for (int k = 0; k < g_bones; k++) o->bone[g_ids[k]] = Mix(a[k], b[k], f);
    o->gun = Mix(a[n - 2], b[n - 2], f); o->mag = Mix(a[n - 1], b[n - 1], f);
}
static void Blend(Pose* a, const Pose& b, float k) {
    for (int i = 0; i < g_bones; i++) { Mat& m = a->bone[g_ids[i]]; m = Mix(m, b.bone[g_ids[i]], k); }
    a->gun = Mix(a->gun, b.gun, k); a->mag = Mix(a->mag, b.mag, k);
}

// Where in the weapon's own space the animation takes hold: the line of the barrel, above the middle of the magazine
static bool Grip(const Skin& s, const Shape& sh, int muzzle, V3* at) {
    static uint8_t* mesh; static int count; static V3 grip; static bool good;
    int npos = At<int>(s.mesh, 0x38);
    if (mesh != s.mesh || count != npos) {
        mesh = s.mesh; count = npos; good = false;
        const V3* rest = At<V3*>(s.mesh, 0x3c); const uint16_t *tr = At<uint16_t*>(s.mesh, 0x58), *gr = At<uint16_t*>(s.mesh, 0x60), *vt = At<uint16_t*>(s.mesh, 0x34);
        uint8_t** mats = At<uint8_t**>(s.skin, 0x94); int ng = At<int>(s.mesh, 0x5c), nt = At<int>(s.mesh, 0x54), nv = At<int>(s.mesh, 0x30);
        float lo = 1e9f, hi = -1e9f;
        for (int g = 0; g < ng; g++) {
            if (_strnicmp((char*)mats[gr[4 * g]], "MAG", 3)) continue;
            for (int i = gr[4 * g + 1], e = i + gr[4 * g + 2]; i < e && i < nt; i++) for (int k = 0; k < 3; k++) {
                int v = tr[4 * i + k], q = v < nv ? vt[4 * v + 1] : npos;
                if (q < npos) { float d = Dot(rest[q], sh.fwd); if (d < lo) lo = d; if (d > hi) hi = d; }
            }
        }
        V3 m;
        if (hi >= lo && MuzzleAt(s, muzzle, &m)) {
            m = Pt(Inv(Bone(s, 0)), m); float ahead = Dot(m, sh.fwd) - (lo + hi) / 2;
            grip = m - sh.fwd * ahead;
            good = !_strnicmp((char*)s.skin + 4, "m4", 2) && ahead > 13 && ahead < 24 && sh.length > 26 && sh.length < 42;
            Log("hands: weapon %.0f long, muzzle %.1f ahead of the magazine%s", sh.length, ahead, good ? "" : " - keeps the usual animation");
        }
    }
    *at = grip;
    return good;
}
static void Identify(const Skin& s, uint8_t* item) {            // test rig: names near these objects
    auto text = [](const char* what, uint8_t* p, int n) {
        for (int i = 0; Readable(p, n) && i < n; i += 4) {
            char* c = *(char**)(p + i);
            if (!Readable(c, 32)) continue;
            int k = 0; while (k < 31 && c[k] >= 32 && c[k] < 127) k++;
            if (k > 1 && !c[k]) Log("id: %s+%x -> \"%s\"", what, i, c);
        }
        for (int i = 0; Readable(p, n) && i < n - 4; i++) { int k = 0; while (i + k < n && p[i + k] >= 32 && p[i + k] < 127) k++; if (k > 3) Log("id: %s+%x = \"%.*s\"", what, i, k, p + i); i += k; }
    };
    text("skin", s.skin, 0xb8); text("mesh", s.mesh, 0x78); text("skel", s.skel, 0x94);
    if (!Readable(item, 0x100)) return;
    text("item", item, 0x100);
    for (int i = 0; i < 0x40; i += 4) { char n[24]; sprintf(n, "item[%x]", i); uint8_t* q = *(uint8_t**)(item + i); if (Readable(q, 0x100)) text(n, q, 0x100); }
    char b[800]; int k = 0; for (int i = 0; i < 0x100; i++) k += sprintf(b + k, "%02x%s", item[i], i % 4 == 3 ? " " : ""); Log("id: item %s", b);
}

static int g_now = -1; static float g_t; static Pose g_last, g_from; static float g_mix, g_mixLen; static bool g_have;
static void Leave() { g_have = false; g_now = -1; }
static void Play(int clip, float mix) { g_now = clip; g_t = 0; if (g_have && mix > 0) { g_from = g_last; g_mix = g_mixLen = mix; } else g_mix = 0; }

// The game hides the magazine for a moment near the end of its own reload; here the hand has it all along
static void WatchMagazine(const Skin& s, int state) {
    static uint8_t* skin;
    if (state == 3 && skin == s.skin) return;
    skin = s.skin;
    uint8_t** mats = At<uint8_t**>(s.skin, 0x94); int n = At<int>(s.skin, 0x98);
    for (int i = 0; i < 100; i++) g_partShown[i] = i < n && Readable(mats + i, 4) && Readable(mats[i], 0x38) && (mats[i][0x34] & 1);
}

static const Pose* Update(const Skin& gun, uint8_t* item, int state, int shots, float dt, int muzzle) {
    static int lastState, lastShots;
    int was = lastState, fired = shots != lastShots; lastState = state; lastShots = shots;
    static bool empty;
    if (state != 3 && Readable(item, 0x18)) empty = item[0x14] == 0;      // rounds in the weapon
    if (g_id) { g_id = false; Identify(gun, item); }
    const Shape* sh = GunShape(gun, muzzle); V3 grip;
    if (!g_on || !Load() || !sh || !Grip(gun, *sh, muzzle, &grip)) { Leave(); return nullptr; }
    WatchMagazine(gun, state);
    static uint8_t* lastSkin; bool other = lastSkin != gun.skin; lastSkin = gun.skin;
    // The game's own magazine change takes 3.3 s, 2.6 s with an empty weapon: by then the hand is back on the rifle
    static const float kReload = 3.3f, kReloadEmpty = 3.04f;
    float rate = 1;
    if (g_now < 0) { Play(state == 1 ? DRAW : state == 2 ? HOLSTER : state == 3 ? empty ? RELOAD_EMPTY : RELOAD : FIRE, 0); if (g_now == FIRE) g_t = 99; }
    else if (state != was) {
        // (taking out: the game shows the old weapon for another 0.3 s, which stays down)
        if (state == 1) { if (was != 2) Play(DRAW, 0); }
        else if (state == 2) Play(HOLSTER, 0.08f);
        else if (state == 3) Play(empty ? RELOAD_EMPTY : RELOAD, 0.08f);
        else if (was == 3 && g_t < g_clip[g_now].Length() * 0.8f) { Play(FIRE, 0.2f); g_t = 99; }      // cut short
        else if (state == 0 && g_now == HOLSTER) Play(DRAW, 0.1f);
    }
    else if (state == 1 && other) Play(DRAW, 0);
    if (state == 0 && fired) Play(FIRE, 0.03f);
    if (g_now == RELOAD || g_now == RELOAD_EMPTY) rate = g_clip[g_now].Length() / (g_now == RELOAD ? kReload : kReloadEmpty);
    g_t += dt * rate;
    int clip = g_now; float t = g_t;
    if (g_clipAsked >= 0 && g_clipAsked < CLIPS) { clip = g_clipAsked; t = g_stop; }
    Sample(g_clip[clip], t, &g_last);
    if (g_mix > 0) {
        float k = g_mix / g_mixLen; k = k * k * (3 - 2 * k); g_mix -= dt;
        Blend(&g_last, g_from, k);
    }
    g_have = true;
    // the model's own space -> side, up, forward from the grip -> camera
    Mat own = {{{sh->side.x, sh->up.x, sh->fwd.x}, {sh->side.y, sh->up.y, sh->fwd.y}, {sh->side.z, sh->up.z, sh->fwd.z}, {-Dot(grip, sh->side), -Dot(grip, sh->up), -Dot(grip, sh->fwd)}}};
    g_last.gunFromWorld = Mul(Inv(Bone(gun, 0)), Mul(own, g_last.gun));
    g_last.magazine = Mul(Mul(Inv(g_last.gun), g_last.mag), g_last.gun);
    return &g_last;
}

}  // namespace hands
