SWAT 3 Direct3D 11 renderer 0.35.2
==================================
EDGE SMOOTHING and SHARPNESS rewritten to a design of our own. The settings stay where they were.

SWAT 3 Direct3D 11 renderer 0.35.1
==================================
New look: the command menu, the team notice, the restrain prompt and the names over officers now match the
game's own order list: amber titles, blue lines and small blue key plates.

SWAT 3 Direct3D 11 renderer 0.34.0
==================================
New: MUZZLE FLASH (Options, GRAPHICS; ORIGINAL at first). SUBTLE, NORMAL or STRONG lets every shot light up
the walls, floor and people around it for a moment, and your own hands with SHOW WEAPON on.
  - Whoever fires: you, your team or suspects. Silenced weapons give no light.
  - Walls and closed doors stop the light, so a shot next door does not light up your room. People do not
    cast shadows.
  - Works with the flashlight's REAL BEAM, anti-aliasing and contact shadows.
  - Automatic fire flickers. Leave it at ORIGINAL if flashing lights bother you.

SWAT 3 Direct3D 11 renderer 0.33.0
==================================

"On my go" orders (single-player, off until you pick a key):
  - Set GoKey=G under [Controls], or pick the key in the launcher (Gameplay, Command menu).
  - In the command menu, right-click an order instead of choosing it. The team lines up at that door and
    waits; the order is listed on screen. Do the same for the other team at another door.
  - The go key sends every order kept. Any new order to a team, such as Fall In, cancels the one it had.
  - Controller: X keeps the highlighted order; with the menu open, Y sends them.
  - A team that has to come through the other team's door will open it on the way.

New buttons for the command menu:
  - Z opens it, and the scroll wheel switches team (Element / Red / Blue). In the open menu the wheel
    moves through the orders, as before. The right mouse button is free for the game's own zoom.
  - An existing swat3d11.ini keeps its own buttons: set ContextMenuKey=Z and TeamCycleKey=WHEEL under
    [Controls], or pick them in the launcher (Gameplay, Command menu).
  - The mod's keys do nothing while you type a chat line in multiplayer.

SWAT 3 Direct3D 11 renderer 0.31.1
==================================
Fixed, with the new M4 animations on:
  - The magazine vanished from the rifle for a moment near the end of a reload.
  - The end of the reload with an empty magazine was cut short.
  - The M4 came up again briefly when changing to another weapon.

SWAT 3 Direct3D 11 renderer 0.31.0
==================================
Trial, with SHOW WEAPON on: newer first person animations for the M4 (off at first).
  - Your officer's own arms and the installed M4, moved by animations made for first person: holding,
    firing, two magazine changes (after an empty magazine the bolt is released), drawing, putting away.
    The magazine leaves the rifle with the hand. Timing, aim and ammunition stay the game's.
  - NewAnimations=1 under [Viewmodel] in swat3d11.ini, or in the launcher (Gameplay, First person).
  - Needs swat3d11_m4.anim next to swat.exe. It is not included: tools/convert_arms.py in the source makes
    it from "M4 - FPS Weapon Animations Pack (v.1)" by BarcodeGames, CC BY 4.0,
    https://sketchfab.com/3d-models/m4-fps-weapon-animations-pack-v1-662fc74dda2646cfb48fc610705768ef
    (changed: only its movements are used, fitted to SWAT 3's officer). Without the file nothing changes.

SWAT 3 Direct3D 11 renderer 0.30.0
==================================
Ragdolls (trial): the moment before the fall is made anew.
  - People really try to keep their balance: shoved by the shot, they step after their own weight until no
    step can catch them. They trip over things, bump into walls and stumble off ledges.
  - Different for each wound: doubled over a shot in the belly, knocked back by one in the chest, hobbling
    on a shot leg, holding a shot arm. The free arm flails, then reaches out to break the fall.
  - On the floor they curl up and writhe, weaker and weaker, before they go limp.
  - Shots at somebody who stumbles or lies there hit the body you see, not where the game thinks it is.
  - Stagger under [Ragdoll] still sets how long it all lasts (100 = as made, 0 = straight down).

SWAT 3 Direct3D 11 renderer 0.29.0
==================================
Ragdolls (trial): people react for a moment before they fall.
  - Most stagger a step or two the way the shot pushed them, bend over and reach for the wound, then collapse.
    Another hit brings them down at once. Head shots, and now and then somebody else, drop straight away.
  - Only what you see: they already count as dead, so nothing about how the mission plays changes.
  - Stagger=100 under [Ragdoll] sets how long (0 = straight down). In the launcher: Gameplay, Ragdolls.
  - Fixed: a body lying at somebody's feet could take the push of the bullets meant for them.

SWAT 3 Direct3D 11 renderer 0.28.0
==================================
New option (trial): ragdolls. People who are killed fall as a real body instead of a fixed animation.
  - Their knees give way, they tip over the way they lean or were shot, and they come to rest against
    walls, stairs, furniture, doors and each other. Shots after that still move them.
  - For the first second their muscles follow the game's own death animation, then they go limp.
  - Only people who are killed. Somebody who is only wounded still uses the game's own animations.
  - Only what you see changes: nothing about how the mission plays. In multiplayer everybody sees their own version.
  - Off to begin with. On: Deaths=1 under [Ragdoll] in swat3d11.ini, or in the launcher (Gameplay, Ragdolls).
  - Do not use it together with the old ragdoll plug-in (dsound.dll + swat3ragdoll.ini).
  - Uses Jolt Physics by Jorrit Rouwe (MIT licence, see JoltPhysics-LICENSE.txt).

SWAT 3 Direct3D 11 renderer 0.27.0
==================================
New: the debriefing is redrawn at the screen's own resolution, over a picture that fills the whole screen.
  - All of its pages: mission, both elements, career, and the deathmatch score tables.
  - Put a wide picture named swat3d11_debrief.jpg next to swat.exe. Without it, the settings picture
    (swat3d11_settings.jpg) is used, then the main menu's. No pictures are included.
  - Long texts that scroll (objectives, mission and weapon descriptions) are sharp too.
  - Not redrawn yet: career and standard mission planning, multiplayer planning, pop-up windows and the
    two career ending screens.

SWAT 3 Direct3D 11 renderer 0.26.0
==================================
New option: bullet wounds and blood on people who are shot.
  - A bullet hole where the round goes in and a torn one where it comes out, both slowly soaking through
    the clothes, and a spray of blood that fits the light around it. Vests and helmets still just dent.
  - No game or mod files are changed; the pictures are made by the renderer itself.
  - Follows the game's own Blood setting. Mods with their own wounds or sprays (BlueLight) keep theirs.
  - Off to begin with. On: Wounds=1 under [Blood] in swat3d11.ini, or in the launcher (Gameplay, Blood).
Fixed: with SHOW WEAPON on, your weapon was lit too brightly by lamps far away.

SWAT 3 Direct3D 11 renderer 0.25.0
==================================
New: walking and running fit the ground covered, for everyone in the mission.
  - Steps are quicker and longer where the game moved people faster than their legs, so feet stay
    planted instead of sliding. In the first moment of setting off they can still slide a little.
  - A new direction starts from the pose the legs are in, and the short halt after the first steps is gone.
  - Only what you see changes: nobody moves faster or slower. Movement animation mods are treated the same way.
  - Off: MatchSteps=0 under [Animation] in swat3d11.ini, or in the launcher (Gameplay, Animation).

SWAT 3 Direct3D 11 renderer 0.24.0
==================================
New, with SHOW WEAPON on: the weapon moves as you walk and run.
  - It swings and dips in step with your officer's own feet, so it fits any walking animation, mods included.
  - Running forwards (dynamic), it is carried low with the muzzle towards the ground. Shooting brings it up at once.
  - In swat3d11.ini, [Viewmodel]: WalkMotion (how much, in percent) and LowerWhenRunning (0 = keep it up).

SWAT 3 Direct3D 11 renderer 0.23.1
==================================
Fixed: with FLASHLIGHT on REAL BEAM, walls flickered (the game's own patch of light kept coming back
for single pictures).

SWAT 3 Direct3D 11 renderer 0.23.0
==================================
New:
  - SHOW WEAPON works out by itself how long a weapon is and which way its model points, so rifles,
    shotguns, submachine guns and pistols are all held properly, including those from weapon mods. The
    animations are whatever the game (or a mod) plays. A weapon model without a surface named "muzzle"
    is not shown.
  - The weapon has weight: it trails behind when you look around, leans into the turn and settles.
    How much: Inertia in swat3d11.ini. (Before, most of this was lost at high frame rates.)
  - FLASHLIGHT (Options, GRAPHICS; ORIGINAL at first): REAL BEAM turns your flashlight into a beam with a
    bright middle and a soft edge that lights walls, floors, people and props. It casts no shadows, and
    other officers keep the original light.

SWAT 3 Direct3D 11 renderer 0.22.0
==================================
New: SHOW WEAPON (Options, GRAPHICS; off at first) shows your own arms and weapon in front of you, as in
newer shooters.
  - Uses the officer and weapon models installed in the game, so model mods show up too.
  - The game's own reload and weapon change movements, plus recoil, muzzle flash and a little sway.
  - First version, set up for the M4. Pistols work too; other weapons show, but their position is untested.
  - Hidden while zoomed in, while the pause menu is open, and while holding grenades or tools.

SWAT 3 Direct3D 11 renderer 0.21.0
==================================
New: mission planning for custom missions (Ops, Mission, Gear and Weapons, in every game type) is redrawn
at the screen's own resolution, over a picture that fills the whole screen.
  - Put a wide picture named swat3d11_planning.jpg next to swat.exe. Without it, the settings picture
    (swat3d11_settings.jpg) is used, then the main menu's. No pictures are included.
  - Not redrawn yet: career and standard missions (city map, Element, Pre-Assault), multiplayer planning
    and the debriefings.

SWAT 3 Direct3D 11 renderer 0.20.0
==================================
New: Options, Graphics, Controller, Keyboard Mapping, Custom Chat, the mission list and New / Restore
Career are redrawn at the screen's own resolution, over a picture that fills the whole screen. Text and
buttons on the other menu screens are sharper too.
  - Put a wide picture named swat3d11_settings.jpg next to swat.exe. Without it, the main menu's
    picture (swat3d11_menu.jpg) is used, darker. With neither, or with ModernMenu=0 in swat3d11.ini,
    you get the original screens. No pictures are included.

SWAT 3 Direct3D 11 renderer 0.19.1
==================================
Fixed: after Options from the pause menu, the pointer was in the wrong place in the pause menu and
its buttons could not be clicked.

SWAT 3 Direct3D 11 renderer 0.19.0
==================================
New:
  - Controller in the menus: the highlight jumps from option to option, there is no pointer to steer.
    Move the mouse (or the right stick) and the pointer is back.
  - Custom missions: MISSION LIST on the Call Up screen shows every mission on one page, with a picture.
  - New main menu: put a wide picture named swat3d11_menu.jpg next to swat.exe (1920 pixels wide or
    more; the menu is drawn along the bottom). Without it, or with ModernMenu=0 in swat3d11.ini, you
    get the original main menu. No picture is included.

SWAT 3 Direct3D 11 renderer 0.18.0
==================================
New: controller support and more graphics options, both with their own page in the game's menu.
Options now has two extra buttons at the top: GRAPHICS and CONTROLLER. Changes are saved at once.

Controller (Xbox-style; PlayStation pads need Steam Input or DS4Windows)
  Left stick move (all the way = run)     Right stick look
  A interact          B crouch / stand    X reload            Y switch weapon
  LB / RB lean        LT command menu     RT fire
  D-pad: up shout, down flashlight, left switch team, right flashbang
  Left stick click run, right stick click zoom (scoped weapons)
  Back mission status, Start pause menu
  Command menu: D-pad or right stick picks, A or RT gives the order, B closes.
  Menus: D-pad or left stick jumps from option to option, left / right changes a setting,
  A chooses, B goes back. The right stick still moves the pointer.
  Every button can be changed under CONTROLLER > CHANGE BUTTONS.

Graphics: display mode, vertical sync, frame rate limit, field of view, draw distance, anti-aliasing,
edge smoothing, texture detail, smooth distance, contact shadows, sharpening, contrast, color, gamma,
smooth menus. Contact shadows and anti-aliasing cannot be on together (edge smoothing can).

Fixed: the field of view setting had no effect inside missions.

SWAT 3 Direct3D 11 renderer 0.17.0
==================================
Same as 0.15.1 (command menu, team selection, nametags, quick restrain), with the ambient
occlusion experiment switched off and taken out of the settings file.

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
