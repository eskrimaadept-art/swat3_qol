SWAT 3 ragdoll - version 0.6.4 (TEST)
=====================================
0.6.4: after Marvin's clip - the stumble is much shorter (about half a second of struggle, then
the body gives way), feet only step onto floor at the same height (no more climbing onto
furniture), the legs never lift the body higher than it stood, arms fall instead of floating,
and a head can no longer slowly wind round on its neck.
0.6.3: less stiff - the spine now bends (the chest can slump and twist against the hips, within
normal limits), arms hang loose and heavy instead of holding their pose, and steps are short,
uneven shuffles that barely leave the floor instead of identical clean steps.
0.6.2: a real stumble - the shot that killed them now shoves the body (before, only later shots
did), the legs keep their strength for about half a second before giving way, and the knees sag
from the start instead of the body standing stiffly and then dropping.
0.6.1: feet no longer glide - a foot on the floor stays planted while the body is still on its
feet; the only way it moves is a step.

New in 0.6: the dying stumble. Someone killed while standing no longer just goes limp: for about
a second they try to stay on their feet - their knees sag, a hit makes them stagger away from the
shot and take a step or two to catch themselves - and then they give way and fall. Set
Stumble=0 in swat3ragdoll.ini to switch it off, 0.5 for a short one, 2.0 for a long struggle.
Physics now takes over sooner (Delay=0.15), since the game's own death animations are bland.

Also: the head can no longer flip round when it hits a wall or the floor.

The ragdoll rewritten from scratch after its source code was lost. A moment after a character
dies, the death animation is replaced by physics: the body collapses under gravity and is stopped
by floors, walls and furniture. Living characters are not touched.

What is new compared to 0.4:
  - the torso and the head are now solid pieces, so the body can no longer fold or twist into
    impossible shapes
  - knees and elbows only bend the right way, hips, shoulders, neck, ankles and wrists only as
    far as a person's can
  - arms and legs cannot pass through the body or each other
  - bodies come to rest sooner and do not slide around

This is a test build. It was checked in an offline simulation (not the real game), so expect
rough edges in the game itself.

Install
  Copy dsound.dll and swat3ragdoll.ini into the SWAT 3 folder (next to the game exe and
  ddraw.dll), replacing the 0.4 files. Keep the 0.4 files somewhere to go back.

Test
  Shoot suspects in different spots: open floor, next to a wall, on stairs, near furniture.
  Then send back swat3ragdoll.log from the game folder and say what looked wrong.

Settings are in swat3ragdoll.ini (delay before physics starts, gravity, friction, bullet push).

Remove
  Delete dsound.dll and swat3ragdoll.ini from the game folder.
