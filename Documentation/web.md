# Web version

Both games run in a browser: the shareware of Descent and the demo of
Descent II.  This needs WebGL 1 and JavaScript Promise Integration (JSPI),
which these browsers have: Chrome and Edge 137, Firefox 153, Safari and all
browsers on iPhones and iPads with iOS 27.  Older ones show a message.

## Building

You need the [Emscripten SDK](https://emscripten.org) 6.0.12 or later, SCons,
CMake, Node 22 or later, and these files:

| Variable | Files | Default |
|---|---|---|
| `D1_DATA` | `descent.hog`, `descent.pig` of the shareware | `build/data` |
| `D2_DATA` | `d2demo.hog`, `d2demo.ham`, `d2demo.pig` of the demo | `build/d2-data` |
| `PATCHES` | the DGGUSPAT instruments for the music, with `timidity.cfg` | `build/dgguspat` |
| `EMSDK` | the Emscripten SDK | `~/git/vendor/emsdk` |
| `PHYSFS` | source code of PhysFS 3 | downloaded |

    web/build.sh            # or: web/build.sh debug

Everything a web server needs is in `build-web/dist` then.  To try it:

    python3 -m http.server -d build-web/dist

The server should compress `.js` and `.wasm`.  It should not let browsers keep
`index.html` without asking again.  The other files have a hash in their
address, so browsers may keep them as long as they like.

Please check the licenses of the game data and of the instruments before you
publish them.

## Testing

    web/test.mjs            # or: web/test.mjs <scenario>...

This plays both games in `thorium-browser`, or the Chromium based browser in
`$BROWSER`.  Screenshots go to `build-web/test`.

`?arg=` in the address adds an option for the command line, such as
`?arg=-bench` for the benchmark.

## How it works

* **Waiting** (`common/arch/web/web.cpp`): many functions of the game wait for
  something themselves, such as dialogs, briefings and movies.  So `main()` is
  the same as on other platforms.  Each time a picture is finished,
  `web_wait_frame()` suspends the program with JSPI until the browser wants the
  next one.  The page may only call exported functions that remember something
  or add an SDL event, as the program is in the middle of something then.
* **Drawing** (`common/arch/ogl/gles_shim.cpp`): the game's code for OpenGL ES
  1.1 runs on WebGL 1.  The shim transforms the vertices, and only draws when
  the texture or another state changes.  The `gles_shim=1` option of SCons uses
  it on other platforms as well, with OpenGL ES 2.
* **Touch controls**: two D-pads, the left one for W, A, S and D, the right one
  for the arrow keys.  `web/touch.js` follows the fingers,
  `similar/main/touch.cpp` adds them to the other controls and tells the page
  what is on the screen.  Menus are tapped; some only accept Return, hence the
  OK key.
* **Pilots**: the game starts with the last one, or creates "player".  "Change
  pilots" in the main menu has the list (`load_last_pilot()` in
  `similar/main/menu.cpp`).
* **Saved games** (`web/saves.js`): the game writes files into memory as usual.
  The page looks for changes every second and when it is hidden, and copies them
  to the browser's `localStorage`.  Recorded demos are not kept, as they are too
  large.

Multiplayer is not available, as browsers can't use UDP.
