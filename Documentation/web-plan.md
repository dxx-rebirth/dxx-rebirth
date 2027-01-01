# DXX-Rebirth: web build with JSPI and WebGL1, touch controls, browser saves, performance

## Context

`master` equals upstream and has no web support. The `emscripten` branch, the stash and `dist1/` hold an experiment that needs ASYNCIFY, a prebuilt gl4es, a hand-typed link command and disabled build checks. It saves nothing and has no touch controls. Goal: a branch `web`, based on `master`, that

- builds both games for the web with one script and renders with WebGL1 through a small in-tree shim,
- is playable on phones and keeps pilots, settings and saved games in `localStorage`,
- is faster where measurements prove it, on native and web,
- stays close to upstream, so that merging stays easy.

**Your decisions**
- **Waiting:** JSPI (Chrome 137+, Firefox 153+, Safari/iOS 27+). Older browsers get a clear message.
- **Games:** Descent 1 shareware and Descent 2 demo on one page; only the chosen one is downloaded.
- **Touch:** left analogue stick for moving, drag on the right for turning.

**On "Emscripten main loop":** about 100 places wait inside a function for a dialog, briefing or movie. So `main()` stays as it is, and `event_process()` suspends until the next `requestAnimationFrame`. That gives the same frame pacing as `emscripten_set_main_loop`, without ASYNCIFY.

### What is reused

| From | Good idea | Left out |
|---|---|---|
| `emscripten` | SDL2, MIDI through `dgguspat`, ports and data list, no memory debugging | gl4es, ASYNCIFY, commented-out checks in `SConstruct` and templates, rewritten `event_poll()` |
| `measureFrameTime` | Wait in **one** place per frame instead of many `timer_delay2()` calls | Its implementation, see below |
| Stash | No UDP, tracker, `-pthread` or screenshots on web; OpenGL ES path | Changed defaults for everyone; the `descent2-freedata` symlink turned into a file |
| `../Aquaria` | JSPI flags, `GLShim` batching, `saves.js`, `test.mjs`, `build.sh` | |
| `../nogravity` | Stick and finger tracking in `touch.js`, page layout | |

**Bugs in the old branches, not to be copied:**
- `frameDelay - frameTime - OglSyncWait` is unsigned and can wrap to a wait of weeks.
- Removing the delay in `credits.cpp` ties the credits' speed to the frame rate.
- The new `event_poll()` no longer stops when the front window changes. The original comment says why it must: a fast Return can start several games.

## Step 0: branch

Create `web` from `master`, commit this plan as `Documentation/web-plan.md`. One commit per step, nothing pushed unless you ask. `build/`, `build2/`, `dist1/`, `dxxsconf.h`, the two untracked folders in `common/include/` and the stash are only read, never changed. Output goes to `build-web/` and `build-native/`, covered by `.gitignore`.

## Step 1: baseline and benchmark

- Native build of both games with SDL2 and system PhysFS (`libphysfs-dev` isn't installed: please install it, or I build the local copy into `build-native/`).
- New option `-bench` in `similar/misc/args.cpp`: fixed seed and time step, flies along the path from start to exit of level 1, using the existing path code in `aipath.cpp`. Prints average and 95th-percentile frame time and draw calls.
- Numbers and reference screenshots from the unchanged renderer, before anything is replaced.

## Step 2: build system

- **`SConstruct`:** a new host platform `emscripten` with its own `EmscriptenPlatformSettings` next to `LinuxPlatformSettings` (line 4366). It sets compiler, ports and link flags, and turns off UDP, tracker and screenshots. The configure checks stay active; those that fail get a fix for this platform only.
- **Flags:** `-sJSPI`, `-fwasm-exceptions`, `-sMAX_WEBGL_VERSION=1`, `-sENVIRONMENT=web`, memory growth, `-O3 -flto`. WebAssembly exceptions are essential: the default kind passes through JavaScript, and JSPI can't suspend across that.
- **`web/build.sh`:** sources `~/git/vendor/emsdk` (6.0.12), builds PhysFS, then `d1x` and `d2x` in parallel in separate folders, packs data, fills in file hashes.

## Step 3: waiting

**First action, a small proof:** a dialog opened from an event handler, with a C++ exception caught around the wait, run in Thorium 159. If that fails, I stop and come back to you.

- **`common/arch/sdl/event.cpp`:** `event_process()` ends with a wait for the next frame on web.
- **`common/arch/sdl/timer.cpp`:** `timer_delay_ms()` suspends too. `timer_delay_bound()` and the loop in `calc_frame_time()` (`game.cpp:649`) wait for the remaining time in one go instead of polling.
- **Clock:** `timer_update()` uses whole milliseconds, so at 144 Hz frames alternate between 6 and 7 ms. Use `SDL_GetPerformanceCounter()` on both platforms.
- **Hidden tab:** open the pause menu, suspend audio, cap the next frame time.
- **Page to game:** exported functions only store input or queue SDL events. They never run game code while `main()` is suspended.
- **Quit:** saves and shows an end screen.

## Step 4: GLES 1.1 on WebGL1

The game already has an OpenGL ES 1.1 path (`DXX_USE_OGLES`) without `glBegin`. It uses about 45 functions, so callers stay unchanged.

- New `common/arch/ogl/gles_shim.{h,cpp}`, included instead of `<GLES/gl.h>` in `ogl.cpp`, `gr.cpp` and the headers that need it.
- **Batching:** every polygon is its own `glDrawArrays` today. The shim transforms vertices on the CPU, turns fans and strips into indexed triangles, and draws only when texture or state changes.

| Today | In the shim |
|---|---|
| Alpha test, `GL_MODULATE` | Two small shaders, with and without texture |
| Lines and points wider than 1 px (reticle, automap) | Thin quads |
| `GL_GENERATE_MIPMAP` | `glGenerateMipmap()`; texture sizes are already powers of two |
| `glReadPixels` for pictures in saved games | Flush first, always RGBA |
| `glClear` after the swap | Kept in order, merged with the depth clear where possible |

- Also buildable on native with a new `opengles` variant, for comparison and debugging. It becomes the native default only if step 8 shows a gain and the pictures match.

## Step 5: page and data

- `web/index.html` and `page.js` in the style of Breeze 2K: choose Descent 1 or 2 (the click also unlocks sound), progress, errors, lost WebGL context, missing JSPI.
- **Data:** HOG, PIG and HAM from `build/data` and `build/d2-data`, plus only those `dgguspat` instruments the songs use (the full set is 5.8 MB). Cached by content hash.
- **Picture:** fills the window at real resolution (pixel ratio capped at 2). Resizing and rotating go through `gr_set_mode_from_window_size()`. Menus that are already open keep their layout and are only scaled until they close.
- Menu entries without effect on web are hidden: multiplayer, resolution, V-sync.

## Step 6: touch controls

| Where | Control |
|---|---|
| Left | Analogue stick, appears under the thumb: forward/back, slide left/right |
| Right, free area | Drag: turn and pitch |
| Right, large | Fire primary, fire secondary. Dragging from a fire button also turns, so you can aim while firing |
| Right, small | Slide up/down, roll left/right, flare, bomb |
| Top | Next primary, next secondary, map, pause. Descent 2 also: afterburner, headlight, Guide-Bot |
| Menus and briefings | Tap an entry directly; Back key |
| Map | Drag rotates, stick moves and zooms |

- **Game side:** new `similar/main/touch.cpp`. Stick and drag are added to the `*_time` values in `kconfig_end_loop()` just before they are clamped, so the ship never turns or flies faster than with other controls. Buttons set `Controls.state` directly, independent of the player's key bindings.
- A tap shorter than one frame still counts.
- **Text fields** (pilot, save name): an HTML input appears, so that the phone's keyboard opens.
- A real key press hides the controls, the next touch brings them back. Landscape: over the edges. Portrait: below the picture.

## Step 7: saving to localStorage

- Before the start, `saves.js` copies the keys `d1x.*` / `d2x.*` into the write folder that PhysFS uses. File formats stay the same.
- **Writing:** the page scans that folder for changed, renamed and deleted files after each save, and on tab hide. That covers all places with one hook instead of changing every caller (`state.cpp`, `playsave.cpp`, `config.cpp`, `scores.cpp`, `menu.cpp`).
- **Kept:** pilots, settings, high scores, saved games including the secret-level ones. **Not kept:** demos and logs, as they are too large.
- If space runs out (about 5 MB), the player is told at once. Existing saves are never dropped.
- "Export/Import saves" on the page, as browsers can delete stored data.

## Step 8: performance

Each change is measured with `-bench`; only what helps stays.

| Candidate, found in the code | Applies to |
|---|---|
| One draw call per polygon; batching from step 4 | both, likely the largest gain |
| Walls with a second texture are drawn in two full passes (`_g3_draw_tmap_2`) | both |
| Client state switched on and off for every polygon | native |
| `ogl_get_free_texture()` and the texture statistics scan up to 20,000 entries | both, loading |
| `ogl_loadbmtexture_f()` clears a 300 KB stack buffer for each compressed texture | both, loading |
| Polling waits with `SDL_Delay(1)`, from `measureFrameTime` | native, CPU load |
| Text drawn with one call per letter; solved by batching | both |
| `-O3`, LTO | both |
| Several textures per draw call, WebAssembly SIMD | only if profiling shows a cost |

## Verification

`web/test.mjs`, adapted from Aquaria, drives `thorium-browser` without extra packages. Scenarios run at the same time, each with its own profile and port and about a minute long. Benchmarks run alone, so that the numbers stay reliable.

1. **Native:** existing unit tests in `common/unittest`, both games as release and address-sanitizer builds, screenshots against step 1.
2. **Web, both games:** load → new pilot → menu → briefing → level 1 → fire → map → pause → save → quit. Fails on console errors, WebGL errors or aborts. Confirms WebGL1, and no ASYNCIFY in the link flags.
3. **Waiting:** dialog inside a dialog, abort game, player death, end of level, credits speed at 60 and 144 Hz, hidden tab.
4. **Phone emulation**, both orientations and rotation: stick, drag while firing, short taps, menus, map, pilot name.
5. **Saves:** pilot, settings and a saved game survive a reload; deleting one too; storage blocked; storage full; export and import.
6. **Comparison with `dist1/`** in `Documentation/web-performance.md`: download size, time to menu, frame time, draw calls, pictures.
7. **By hand (you):** a level on a real phone. Emulation can't judge feel, sound or heat.

Finally, `Documentation/web.md` with build steps.

## Risks

- **Drawing order:** a missed state change in the batching shows up as wrong blending or depth, hence the reference screenshots.
- **Older iPhones:** before iOS 27 there is no JSPI, only the message. iOS 27 support rests on caniuse, so please test on a real device.
- **Touch feel:** drag sensitivity and button positions are first guesses that need your feedback.
- **Data licences:** please check the terms of the shareware, the demo and the GUS patches before publishing.

## Not included

Multiplayer on web, players' own full-version files, the editor, high-resolution texture packs, and deployment to midzer.de.
