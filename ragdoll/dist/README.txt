SWAT 3 ragdoll - version 0.5.1 (REBUILD TEST)
============================================
(0.5.1: the head can no longer spin around on the neck - it turns at most about as far as a
 person can look over their shoulder.)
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
