# Performance

All numbers come from one desktop computer with Linux, where the browser is
Thorium 159.  Phones are much slower, so only compare the numbers with each
other.

## How to measure

`-bench` flies through the first level and prints the time per frame.  Each run
shows exactly the same pictures, and `-bench-screenshots` stores some of them.
It works on all platforms, in a browser as `?arg=-bench`.  Use `vblank_mode=0`
with Mesa, or the frames wait for the monitor.

*Game and drawing* is the time until everything was sent to OpenGL.  This is
what a slow processor has to do for each frame.

## Web version compared to the old one

The old one was built from the `emscripten` branch, with gl4es and Asyncify.  Start of the first level, standing still,
1024x768, two runs:

| | Old | New |
|---|---|---|
| Busy time of the page per frame | 4.0 - 4.7 ms | 1.2 - 1.5 ms |
| Draw calls per frame | 170 | 91 |
| Download with gzip, Descent | 8.6 MB | 5.2 MB |
| Time from the click to the first picture, local server | 0.7 - 0.8 s | 0.6 - 0.7 s |

The old one stretched the picture horizontally and showed a bit more of the
level, so a small part of the difference comes from that.

## New renderer (`opengles=1 gles_shim=1`)

Native, 1024x768, average of three runs, *game and drawing*:

| | Descent | Descent II |
|---|---|---|
| Before this branch | 1.11 ms | 1.16 ms |
| Normal renderer, now | 1.06 ms | 1.12 ms |
| OpenGL ES 2 renderer | 0.74 ms | 0.75 ms |

The game draws every polygon on its own.  The renderer collects them, so that
242 polygons need 91 draw calls in Descent, and 377 polygons need 87 in
Descent II.

The 18 pictures of `-bench-screenshots` are identical to the original ones with
the normal renderer.  With the OpenGL ES 2 renderer, at most two pixels per
picture differ by more than 4%.

It is not the default for native builds, as it has only been tested on one
computer.

## What helped

| Change | Where | Effect |
|---|---|---|
| Collecting polygons until the texture or state changes | web, native as an option | a third less time for game and drawing |
| No new hash table per frame for the visible segments | everywhere | 4% less time natively, and about a tenth of the profile in the browser |
| The game's own filter for the sample rate of sounds | web | slowest frame: 13.6 to 4.1 ms (Descent), 17.6 to 4.7 ms (Descent II), together with the next line |
| The browser converts the sample rate of all sound | web | no work for the page any more |
| One sleep per frame instead of one per millisecond | native | 18% to 15% of a processor core in the first menu |
| Clock with microseconds | everywhere | the frame time does not alternate between 6 and 7 ms at 144 Hz |

## What was left out

* Search for free textures: it continues where it stopped before, and did not
  show up in the profile.
* Walls with two textures in one pass instead of two: `_g3_draw_tmap_2` did not
  show up in the profile either.
* Several textures per draw call, and SIMD for WebAssembly: most of the 16.7 ms
  of a frame are free already.
