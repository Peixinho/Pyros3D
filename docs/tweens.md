# Tweens

A tween takes a value from where it is to somewhere else over a time, eased:
a door that swings open, a menu that slides in, a coin that hops into the
score. The engine runs them once a frame. There are three ways to make one:
in the editor (the Tween component), from a script (`tween`), and from C++
(`p3d::Tweens`). All three use [pTween](https://github.com/Peixinho/pTween),
vendored in `include/Pyros3D/Ext/ptween`, so the curves are the same
everywhere.

## Game time and real time

There are two clocks:

- **Game time** stops while the game is paused (`pauseGame(true)`) and
  follows `tween.setTimeScale` (`0.25` for slow motion). Use it for things
  in the world.
- **Real time** always runs. Use it for menus, fades and anything that must
  still move on the pause screen.

A script's tweens are on real time unless they say `game = true`, as they
always were. Tween components are on game time unless *Real time* is
ticked. A step is never more than 0.1 s, so a load or a breakpoint does not
jump every tween to its end.

## In the editor: the Tween component

*Add Component > Tween* eases one property of the object when the game
starts:

| Property | `to` | Notes |
|---|---|---|
| Position, Rotation, Scale | x, y, z | rotation is shown in degrees, saved in radians |
| UI offset, UI size | x, y | a UI rect's offsetMin / offsetMax (position and size when its anchors are pinned) |
| UI tint | r, g, b, a | a UI image's tint; alpha fades it |
| Text colour | r, g, b, a | a UI text; each change rebuilds its mesh, so keep text fades short |

- **Relative** (on by default): `to` is added to the value it has when it
  starts, so `[0, 0.5, 0]` bobs it up half a unit from wherever it was put.
- **Ease** shows each curve as you hover it.
- **Loop** repeats forever; otherwise *repeats* is how many times it plays
  again. **There and back** plays every other repeat backwards.
- **Play on start** off: it waits for a script to call `play()`.

An object may have several, such as one that bobs it and one that spins it.
In Play, the section shows Play and Stop buttons, and edits change the
running tween. Stopping Play stops every tween, and transforms go back to
where they were before Play.

From a script:

```lua
local door = obj:getComponent("Tween")      -- the first one
door.onComplete = function() sound:play() end
door:play()                                  -- again, from where it is now
door:stop()
```

From an agent (the MCP server's `editor_command`, or `add_tween`, which also
works with no editor running): `get_tweens`, `add_tween`, `set_tween`,
`remove_tween` and `play_tween`, with `index` choosing among an object's
tweens. In a scene file one is
`{"type": "Tween", "property": "position", "to": [0, 0.5, 0], "relative": true, "duration": 1, "ease": "inOutSine", "repeat": -1, "yoyo": true}`.

## From Lua: `tween`

```lua
tween.move(go, x, y, seconds, ease)          -- x and y; z kept
tween.move3(go, Vec3.new(x, y, z), seconds)  -- all three
tween.by(go, Vec3.new(0, 2, 0), seconds)     -- that far from wherever it is when it starts
tween.scale(go, s, seconds)                  -- x and y;  tween.scale3(go, Vec3, seconds)
tween.rotate(go, radians, seconds)           -- about z
tween.alpha(sprite, a, seconds)              -- anything with setAlpha / getColor
tween.tint(uiElement, r, g, b, a, seconds)   -- a UI element's image
tween.value(from, to, seconds, ease, function(v) ... end)
tween.to(table, seconds, { x = 4, alpha = 0 })
tween.after(seconds, function() ... end)
tween.path(go, { p1, p2, ... }, seconds, { curve = true, orient = false })
tween.track(go, target, seconds, { lost = function() ... end })
```

The last argument of each is an ease's name, or a table of options, then
optionally a function called when it ends:

```lua
tween.move(go, 0, 4, 0.5, {
	ease = "outBack",       -- a name, function(t) return ... end, or {x1, y1, x2, y2} (CSS cubic-bezier)
	delay = 0.2,
	["repeat"] = -1,        -- times it plays again; -1 forever
	yoyo = true,            -- every other play backwards
	game = true,            -- game time (see above)
	done = function() end,  -- the same as the function after the options
})
```

- **path** goes through every point on a smooth curve, starting where the
  object is now. Points are `Vec3` or `{x, y, z}`. Use `curve = false` for
  straight lines, and `orient = true` to turn a 2D sprite (about z) to face
  the way it goes.
- **track** homes in on another object and lands on it at the end, however
  it moves meanwhile. Both positions are local, so keep them under the same
  parent. If the target is destroyed first, `lost()` is called once and the
  tween flies on to where the target last was; call `h:stop()` in it to
  explode mid-air.

Each returns a handle: `h:stop()`, `h:pause()`, `h:resume()`, `h:finish()`
(jump to the end), `h:seek(seconds)`, `h:isActive()`, `h:setTimeScale(s)`.
`tween.cancel(h)` also stops it, `tween.clear()` stops every tween the
scripts started (the engine does this when a scene goes), and
`tween.count()` says how many are running. `tween.ease.outBack(t)` gives the
curves themselves, and `tween.easeNames()` lists them.

A tween of an object stops when the object is destroyed, so it never writes
to an object that is gone. A step that raises an error stops its tween and
reports the error once.

Before pTween, `tween.move`, `scale` and `rotate` took their start values
when they were called. They now take them when the tween starts, which only
differs after a delay. Every call still takes the same arguments.

## From JavaScript (web builds)

The same calls are on `Module`: `tweenValue(from, to, seconds, opts, fn)`,
`tweenMove(go, Vec3, seconds, opts)`, `tweenBy`, `tweenScale`,
`tweenRotation`, `tweenTint(go, Vec4, ...)`, `tweenPath(go, [Vec3...], ...)`
and `tweenTrack(go, target, ...)`. `opts` is an ease's name or
`{ ease, delay, repeat, yoyo, game, done, lost, curve, orient }`. Each
returns a `Tween` handle with the methods above. A page that runs its own
frame loop calls `Module.tweenUpdate(seconds, paused)` once a frame, after
it updates the scene.

## From C++: `p3d::Tweens`

```cpp
#include <Pyros3D/Utils/Tween/Tweens.h>

Tweens::Position(enemy.get()).by(Vec3(0, 2, 0)).duration(0.5f).ease(ptween::ease::outBack).start();
Tweens::Orientation(door.get()).to(open).duration(0.8f).start();    // slerped
Tweens::Tint(image.get()).to(Vec4(1, 1, 1, 0)).duration(0.2f).start(); // UI time by default
Tweens::UI().tween(panelAlpha).to(1.f).owner(panelLifetime).start();
```

- `Tweens::Game()` and `Tweens::UI()` are the two `ptween::Engine`s.
- The helpers (`Position`, `Scale`, `Rotation`, `Orientation`, `Offset`,
  `Size`, `Tint`, `Color`) read the value when the tween starts and stop
  when the object is destroyed. A UI helper is bound to the GameObject, so
  stop its tween before removing just the component.
- For tweens of your own variables, use `owner()` with a `ptween::Lifetime`
  or a `shared_ptr` for the same safety, or `Tweens::LifetimeOf(go)` to
  bind to an object.
- The host (the player, the editor's Play, the demo launcher) calls
  `Tweens::Update(time, gamePaused)` once a frame, after the scripts, and
  `Tweens::Clear()` when a scene goes.

See pTween's README for the rest: chains (`then`), groups and stagger,
paths, `track`, `finish` and `seek`.

## In keyframes and particles

The animation editor's interpolation menu offers the same curves after the
original six, grouped by family (Quad, Cubic, ... Bounce: In, Out, In/Out),
for keys and for particle size and colour ramps. Files keep the numbers they
had. An engine older than this plays the new curves as Linear.
