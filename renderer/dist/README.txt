SWAT 3 Direct3D 11 renderer 0.16.2 - TEST
=========================================
0.16.2: shading strength between 0.16.0 (too faint) and 0.16.1 (too strong); no more grey
"untextured" look during a flashbang (the shading is left out while the flash covers the screen).
0.16.1: the shading is about twice as strong and reaches a little further (AORadius 32), and
AOViewOnly=1 shows only the shading as a grey picture so you can see exactly what it does.

New: ambient occlusion - soft shadows where surfaces meet (room corners, under furniture, along
the bottom of walls, around bodies). Settings in swat3d11.ini under [Display]:
  AmbientOcclusion=1   (0 = off, to compare)
  AOStrength=100       (percent: 50 = subtle, 150 = strong)
  AORadius=32          (how far it reaches, in game units - about inches)
  AOViewOnly=0         (1 = show only the shading, grey, to see what it does)
It only shades the 3D world: menus, HUD, command menu and text are left alone.
Not available with MSAA (it switches itself off and says so in swat3d11.log).

What to test
  - Play a mission with it on and off and compare corners, furniture, doorways, bodies.
  - Look for dark smudges or halos where there should be none (e.g. around your weapon, on
    distant walls, along the edge of the screen).
  - Check the frame rate in the log ("perf:" lines) against 0.15.1.
  - Send swat3d11.log: it has lines starting with "ambient occlusion:" that tell me how the
    game's distances look.

Everything else is the same as 0.15.1:

SWAT 3 Direct3D 11 renderer 0.15.1 - REBUILD (stage 2)
(0.15.1: smaller nametags - 12 pixels high at 1080p instead of 16.)
============================================================
The rebuilt renderer (stage 1, tested in 0.14.9) plus the quality-of-life features, rewritten
from scratch after their source code was lost:
  - SWAT 4-style command menu (right mouse button) with team selection (mouse button 4 cycles
    Element / Red / Blue), "All commands", context reports in green, Stack Up in dynamic mode
  - team name shown briefly in the middle of the screen when you switch team
  - nametags above officers (red / blue team colours)
  - quick restrain: look at someone with their hands up, get close, "[key]  Restrain" appears,
    press your interact key. They are restrained on the spot.
Wall blood is gone for good. Quick restrain only does the on-the-spot version now (the old
"Direct=0" mode that took the cuffs out is gone).

All settings are in swat3d11.ini ([Controls], [Nametags], [QuickRestrain]).

Install
  1. Back up your current ddraw.dll and swat3d11.ini.
  2. Copy this ddraw.dll and swat3d11.ini into the SWAT 3 folder.
  3. To go back, restore your backed-up files.

What to test
  In a mission:
  - right-click: the menu opens at the selected team's orders. Move the mouse up/down or use the
    wheel to pick, left-click to give the order. "All commands" goes to the full menu.
  - mouse button 4: team switch (the team name appears). Right-click again: that team's orders.
  - aim at a suspect who shows a report (e.g. down, secured): it should be listed in green.
  - dynamic mode: Stack Up should be on 9 in the team menu.
  - nametags over your officers.
  - quick restrain on someone with their hands up.
  Then send swat3d11.log from the game folder - whatever happened. If something looks wrong,
  press F11 at that moment and also send swat3d11_trace.txt.
