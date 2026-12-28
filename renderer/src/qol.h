// Quality-of-life features built into the renderer: SWAT 4-style command menu with team
// selection, nametags above officers, quick restrain. Shared pieces live in qol.cpp.
#pragma once
#include "common.h"
#include "backend.h"

void QolInstall();                       // once, when the game hands us its window

// ---- settings ([Controls], [Nametags], [QuickRestrain]) -------------------------------------
struct QolConfig {
    int menuKey = 'Z', cycleKey = 0x100 /* KEY_WHEEL */, elementKey = 0, redKey = 0, blueKey = 0, goKey = 'G';
    int openAtTeam = 1, contextReports = 1, dynamicStack = 1, menuSize = 70;
    int tagsOn = 1, tagsMaxDist = 1500, tagsTextSize = 0;
    int qcOn = 1, qcReach = 80;
};
extern QolConfig g_qol;

// ---- shared helpers ------------------------------------------------------------------------
const int KEY_WHEEL = 0x100;                        // the scroll wheel: only for TeamCycleKey ("WHEEL")
int ParseKey(const char* s);                        // "RMOUSE", "F", "F5", "TAB", "70" ... ; 0 = none
const char* KeyName(int code, char* buf, int n);    // for prompts and the log
// Which key a window message is about: >0 key went down, <0 key came up (negated code), 0 = none.
// repeat is set for a held keyboard key's auto-repeat.
int KeyOfMessage(UINT m, WPARAM wp, LPARAM lp, bool* repeat);
void SpeechMute(int ms);                            // silence the game's speech for a moment (0 = stop)
bool HudSeenRecently();                             // in a mission, HUD drawn in the last half second
bool WriteCode(uintptr_t at, const void* bytes, size_t n);
uint8_t* QolEngine();                               // the game's engine object (or nullptr)
uint8_t* QolRenderer();                             // the game's 3D view (camera, projection)

// Text drawn over the picture, at output resolution. Sprites are cached by text/colour/size.
// align: 0 = centre the text on x, bottom at y; 1 = centre on x and y
// Text in the look of the game's order list (hudtext.cpp). A line may start with plates: kKey "F" kEnd "Restrain"
namespace hud {
enum : char { kKey = 1, kRed, kBlue, kAmber, kOff, kEnd, kBothMark };   // blue key, red team, blue team, amber, unavailable
const uint32_t kText = 0x6ab0f8, kTitle = 0xf0aa40, kBright = 0xffffff, kGone = 0x7c7c80, kBothTeams = 1, kBold = 2;   // 0xrrggbb
struct Canvas {                                  // premultiplied picture
    Vec<uint32_t> px; int w, h;
    void Init(int w, int h);
    void Put(int x, int y, uint32_t rgb, int alpha);
    void Fill(int x0, int y0, int x1, int y1, uint32_t rgb, int alpha, int alphaRight = -1);
    void Text(int x, int y, const char* s, int n, int fh, uint32_t rgb, bool plate, bool rimmed);
};
int Line(Canvas* c, int x, int y, const char* s, int fh, uint32_t rgb, uint32_t how = 0);
inline COLORREF Ref(uint32_t rgb) { return RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255); }
}
void OverlayText(const char* text, COLORREF color, int heightPx, int x, int y, int align);
void OverlayImage(const uint32_t* premulArgb, int w, int h, int x, int y);   // drawn this frame only
// Map game (virtual) pixels to output pixels
void VirtToOut(double vx, double vy, int* ox, int* oy);

// ---- command menu (ctxmenu.cpp) -----------------------------------------------------------
namespace ctx {
void Init();
void OnHudElement(void* elem);           // every HUD element the game draws
bool IsMenuElement(void* elem);
bool Typing();                            // a multiplayer chat line is being typed
void FrameEnd(bool hudDrawn);            // at present
bool OnMessage(HWND h, UINT m, WPARAM wp, LPARAM lp);   // true = swallow
void OnMouseDelta(int dx, int dy);       // real mouse movement while the menu has the mouse
bool Active();                           // menu open (owns the mouse)
void MenuKey();                          // open / close, as the menu key does
void CycleTeam();
void Nav(int d);                         // the highlighted line up (-1) / down (1)
void Accept();                           // choose the highlighted line
void Keep();                             // keep it for "go"
bool Go();                               // send what was kept; false = nothing was
void Tune(const char* s);                // test rig
void Cancel();
bool InGame();
}

// ---- nametags (nametags.cpp) --------------------------------------------------------------
namespace tags {
struct CharView {                        // one character in the mission
    uint8_t* c;                          // the game's character object
    char name[33];
    uint8_t kind, role, state; bool active;
    float eye;                           // eye height above the feet
    float head[3], chest[3];             // camera space (x right, y up, z forward)
    float dist;                          // camera to chest
};
struct Projection { float kx, cx, ky, cy; };
const Vec<CharView>* Chars(Projection* proj);   // this frame's characters (scanned once per frame)
void NewFrame();
uint8_t* Me(float eye[3]);               // the character whose eyes the camera is in, or nullptr; its eyes in the world
void Draw();                             // names of officers in view
}

// ---- quick restrain (quickcuff.cpp) -------------------------------------------------------
namespace qc {
extern bool g_preview;
void Init();
void Update();                           // per frame: find who can be restrained, draw the prompt
bool Interact(bool down);                // the interact key; true = used for restraining
bool OnMessage(HWND h, UINT m, WPARAM wp, LPARAM lp);
}

// ---- arms and weapon before the camera (viewmodel.cpp) --------------------------------------
namespace vm {
float LightAt(uint8_t* wraps, const float* at);
struct Config { int on = 0; };
extern Config g_vm;
void Init();
void NewFrame();
void Tune(const char* numbers);          // test rig
}

// ---- walking and running (loco.cpp) ---------------------------------------------------------
namespace loco {
extern int g_on;                         // 1 = steps fit the speed
void Init();
void Tune(const char* s);                // test rig
}

// ---- bullet wounds and blood (gore.cpp) ----------------------------------------------------------
namespace gore {
void Init();
void Spurt(const float* pos, const float* out);     // blood in the air, if the options want it
void Frame(); void Tune(const char* s);  // test rig
}

// ---- the dead fall as solid bodies (ragdoll.cpp) ----------------------------------------------------
namespace doll {
extern int g_on;
void Init();                             // after loco::Init: works on top of it
void Frame(); void Tune(const char* s);
}

// ---- flashlight (flashlight.cpp) -----------------------------------------------------------
namespace torch {
extern int g_on;                         // 1 = a real beam instead of the game's patch of light
void Init();
void FrameStart();
void WorldDone();
}

// ---- muzzle flashes light the room (muzzle.cpp) ----------------------------------------------
namespace flare {
extern int g_strength;                   // per cent, 0 = the game's own small one
void Init();
void FrameStart();
void WorldDone();
float Mine();                            // brightness of the player's own flash right now
void Tune(const char* s);                // test rig
}

// ---- controller (pad.cpp) ------------------------------------------------------------------
struct PadConfig {
    int on = 1, speed = 100, speedV = 70, invert = 0, deadzone = 20, swapSticks = 0, run = 1, bind[16] = {};
};
extern PadConfig g_pad;
namespace pad {
void Init();
void Save();                             // g_pad to swat3d11.ini
void Defaults();
bool Connected();
bool HidePointer();                      // the controller moves from option to option: no pointer
void FocusAt(int x, int y);              // choose the option here, once the page is there
bool InUse();                            // the last input came from the controller
void OtherInput();                       // a key was pressed on the keyboard
const char* ButtonName(int b);           // 0..15
int ActionCount();
const char* ActionLabel(int a);
const char* LabelFor(const char* action);   // which button does this ("X"), or nullptr
}

// ---- the game's menu screens (shell.cpp) ---------------------------------------------------
namespace shell {
struct Art { uint32_t* px; int w, h; };
struct Target {                          // something that can be clicked, in game pixels
    RECT r, show;                        // where it reacts; what to frame
    int cx, cy; void* obj; bool prompt, arrow;
    bool drop;                           // (while collecting)
    int pair, lx, rx;                    // left + right arrow in one: where to click each
};
void Init();
const Vec<Target>& Targets();
const Target* At(int x, int y);
const Target* Nearest(int x, int y);
void* MissionPage();                     // the menu in a mission / "Are you sure?", or nullptr
const Target* Submenu();                 // main menu: first entry of the open submenu
const Target* First(int x, int y);       // where to start
const Target* Next(const Target& from, int dx, int dy);
const Target* BackTarget();
bool PromptOpen();
bool OnMainMenu();
void CursorPolled(int x, int y);         // where the game thinks the pointer is
bool OnBlit(void* src, int srcW, int srcH, const RECT& srcRect, const RECT& dst);
bool LoadPicture(const char* path, Art* out);
bool HaveArt();                          // redrawn menus are on
void DrawArt(be::Tex* t, int w, int h, int sides);
int ButtonCommand(const char* start);    // the number after this command, for the control under the pointer; -1 = none
void ShowOnlySprite(const char* prefix, const char* name);   // of the top page's pictures with this prefix
void DrawFocus();                        // per frame
}

// ---- menu pages redrawn at full resolution (pages.cpp) ------------------------------------
namespace pages {
bool Background();
bool OnBlit(void* src, int srcW, int srcH, const RECT& s, const RECT& d);
bool OnFill(const RECT& d);
void Flush();                            // text still waiting to be drawn
void FrameEnd();
// pictures in memory that text is written on before they are shown
void SheetClear(void* s);
void SheetFill(void* s, const RECT& d, int w, int h);
void SheetBlit(void* dst, int dw, int dh, void* src, int sw, int sh, const RECT& s, const RECT& d);
}

// ---- pages in the game's options menu (options.cpp) ----------------------------------------
namespace menu {
void Early();                            // at DLL load: writes the pages' background pictures
void Init();
void Frame();                            // per frame
void* Detour(uintptr_t at, const char* expect, int n, void* hook);   // see options.cpp
void Con(const char* line);              // run one of the game's console commands
void Typed(const char* line);            // the same, our own "swopt ..." included
}

// ---- test rig (testrig.cpp): only when started with SWAT3D11_TEST=1 --------------------------
namespace rig {
struct Pad { bool on; uint16_t buttons; float lx, ly, rx, ry, lt, rt; };
extern Pad g_padState;
void Early();
void Frame();
}
