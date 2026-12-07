# Second Reality Remastered

<p align="center">
  <a href="https://vimeo.com/1253400309"><img src="docs/images/remaster_video.jpg" width="720" alt="Watch the full demo on Vimeo: the burning 3D sword rising out of the water among chrome orbs, captured from a real Xbox"></a>
  <br><sub><a href="https://vimeo.com/1253400309">Watch the whole demo on Vimeo</a>: 16 minutes at 720p60 with the music, captured from a real Xbox.</sub>
</p>

Future Crew's 1993 demo *Second Reality*, remastered for the original Xbox: every scene redrawn in native OpenGL on the
NV2A at 1280 x 720, on the 1993 script. Every part starts and ends at the same second as the original, in sync with
the music, so the two can be played side by side. Remastered from the ground up on
**[XODK](https://github.com/kooscode/xodk)**, the Xbox Open Development Kit.

It is the remaster of [kooscode/SecondReality](https://github.com/kooscode/SecondReality), the port of the 1993 demo
to the Xbox. The port is a submodule here for the 1993 data and the original music; none of its drawing code is used.

## Try it now

Download the latest build from [Releases](https://github.com/kooscode/SecondReality_remastered/releases/latest):

- **xemu:** `Second_Reality_Remastered.iso`. Load it with Machine > Load Disc. For 720p, set the AV pack to HDTV and turn
  the HD modes on in the dashboard; turn on xemu's "Use DSP" audio setting to hear the reverb.
- **Xbox:** the same ISO, with an ISO launcher next to it (e.g. OXOS's, in `F:\Games\SecondReality\`), or the
  `default.xbe` and `data` folder from a build in a folder of their own. 720p needs the HDTV AV pack and the dashboard's
  HD settings.

**A** plays (and replays at the end), **B** exits to the dashboard, also during the demo.

## Remastered on XODK

<a href="https://github.com/kooscode/xodk"><img src="docs/images/made_with_xodk.svg" width="240" align="right" alt="Made with XODK"></a>

The original demo drew into a 320 x 200 VGA screen. The remaster draws every scene again with the NV2A's own hardware,
through [XODK](https://github.com/kooscode/xodk):

- **720p:** in 16-bit colour with the GPU's dithering, 60 frames a second through most of the demo.
- **Full NV2A graphics:** XODK's OpenGL 1.5 with ARB vertex programs, all eight register combiner stages and texture
  shaders: bump-mapped city and ship hulls, a sword built in 3D from its picture, real reflections in water, glass and
  chrome orbs, cube maps, shadow maps, point-sprite particles, bloom, fog and smoke.
- **The NV2A's fill-rate hardware:** early depth rejection (Z-cull) and tiled colour and depth buffers, which XODK
  gained for this remaster.
- **The APU:** the 1993 music plays through the APU's hardware voices and DSP: an I3DL2 reverb, equalisers and a
  compressor.
- **Modern C++:** C++23 on LLVM 21, with each part's loading done ahead on a worker thread, so no scene waits to load.

### The original and the remaster

<table>
<tr>
<th width="50%">1993 (VGA, 320 x 200)</th>
<th width="50%">Remastered (XODK, 720p)</th>
</tr>
<tr>
<td width="50%"><img src="docs/images/original_alku_credits.jpg" alt="The 1993 opening credits over the night landscape" width="450"></td>
<td width="50%"><img src="docs/images/remaster_alku_credits.jpg" alt="The remaster's opening credits over a painted night landscape with an aurora" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The opening credits over the night landscape</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_u2a_ship.jpg" alt="The 1993 mothership over the landscape" width="450"></td>
<td width="50%"><img src="docs/images/remaster_u2a_ship.jpg" alt="The remaster's plated, bump-mapped mothership under the aurora" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The mothership</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_title.jpg" alt="The 1993 title picture" width="450"></td>
<td width="50%"><img src="docs/images/remaster_title.jpg" alt="The redrawn title picture in a blizzard" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The title, in a blizzard</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_glenz.jpg" alt="The 1993 glass object over the chessboard" width="450"></td>
<td width="50%"><img src="docs/images/remaster_glenz.jpg" alt="The remaster's glass object over a wet marble board in a purple nebula" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The glass objects over the chessboard</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_tunnel.jpg" alt="The 1993 dot tunnel" width="450"></td>
<td width="50%"><img src="docs/images/remaster_tunnel.jpg" alt="The remaster's glowing dot tunnel with contrails" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The dot tunnel</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_techno_circles.jpg" alt="The 1993 interference circles" width="450"></td>
<td width="50%"><img src="docs/images/remaster_techno_circles.jpg" alt="The remaster's interference circles" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The interference circles</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_techno_bars.jpg" alt="The 1993 rotating bars" width="450"></td>
<td width="50%"><img src="docs/images/remaster_techno_bars.jpg" alt="The remaster's glowing rotating bars" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The rotating bars</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_troll.jpg" alt="The 1993 troll picture" width="450"></td>
<td width="50%"><img src="docs/images/remaster_troll.jpg" alt="The redrawn troll on his mountain in a snowstorm" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The troll</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_forest.jpg" alt="The 1993 tree over the scrolling text" width="450"></td>
<td width="50%"><img src="docs/images/remaster_forest.jpg" alt="The remaster's swaying tree over text on rolling hills" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The tree and the text on the hills</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_lens.jpg" alt="The 1993 lens over the face" width="450"></td>
<td width="50%"><img src="docs/images/remaster_lens.jpg" alt="The remaster's glass ball bouncing over the redrawn face" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The lens over the face</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_rotozoom.jpg" alt="The 1993 rotozoomer" width="450"></td>
<td width="50%"><img src="docs/images/remaster_rotozoom.jpg" alt="The remaster's rotozoomer of faces" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The rotozoomer</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_plasma.jpg" alt="The 1993 plasma" width="450"></td>
<td width="50%"><img src="docs/images/remaster_plasma.jpg" alt="The remaster's plasma" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The plasma</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_plasma_cube.jpg" alt="The 1993 plasma cube" width="450"></td>
<td width="50%"><img src="docs/images/remaster_plasma_cube.jpg" alt="The remaster's plasma cube flying through a nebula" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The plasma cube, now in a nebula</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_vector_balls.jpg" alt="The 1993 dot figures" width="450"></td>
<td width="50%"><img src="docs/images/remaster_vector_balls.jpg" alt="The remaster's glowing balls over a wet floor in coloured smoke" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The bouncing balls</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_sword.jpg" alt="The 1993 sword over the water" width="450"></td>
<td width="50%"><img src="docs/images/remaster_sword.jpg" alt="The remaster's burning 3D sword rising out of the water" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The sword out of the water</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_sine_field.jpg" alt="The 1993 flight over the sine landscape" width="450"></td>
<td width="50%"><img src="docs/images/remaster_sine_field.jpg" alt="The remaster's flight over purple dunes under a planet" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The flight over the land</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_rider.jpg" alt="The 1993 rider picture" width="450"></td>
<td width="50%"><img src="docs/images/remaster_rider.jpg" alt="The redrawn rider in a storm" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The rider, in a storm</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_city.jpg" alt="The 1993 ship flight through the city" width="450"></td>
<td width="50%"><img src="docs/images/remaster_city.jpg" alt="The remaster's ship flying past glass towers" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The flight through the city</sub></td></tr>
<tr>
<td width="50%"><img src="docs/images/original_rings.jpg" alt="The 1993 Future Crew rings" width="450"></td>
<td width="50%"><img src="docs/images/remaster_rings.jpg" alt="The remaster's steel Future Crew rings" width="450"></td>
</tr>
<tr><td colspan="2" align="center"><sub>The Future Crew rings</sub></td></tr>
</table>

### New in the remaster

<table>
<tr>
<td width="50%"><img src="docs/images/remaster_credit_neon.jpg" alt="The remaster credit in neon lettering" width="450"><br><sub>The remaster's own credit, in the opening's black</sub></td>
<td width="50%"><img src="docs/images/remaster_glass_shatter.jpg" alt="Glass columns shattering into shards" width="450"><br><sub>The circles breaking away as glass shards</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/images/remaster_glenz_nested.jpg" alt="The coloured glass nested inside the red one" width="450"><br><sub>The glass objects nested, the inner one tinted by the outer</sub></td>
<td width="50%"></td>
</tr>
</table>

<sub>The remaster's screenshots were captured from a real Xbox through its HDMI output; the 1993 ones are from the original demo at the same moments.</sub>

## Building

```sh
git clone --recursive https://github.com/kooscode/SecondReality_remastered
make iso
```

Plain GNU make against the [XODK](https://github.com/kooscode/xodk) SDK release pinned in the Makefile (the first build
downloads it and checks its SHA-256). Needs LLVM 21 (XODK's toolchain), a C++23 compiler for the PC (`CXX`, for the
pictures' compressor) and python3 with Pillow. The ISO is `build/SecondReality/Second_Reality_Remastered.iso`.

| Command | What it does |
|---|---|
| `make` | builds the demo into `build/SecondReality/xbox` (`default.xbe` and `data`) |
| `make iso` | `build/SecondReality/Second_Reality_Remastered.iso` |
| `make AUTOSTART=1 START_SECONDS=N` | starts without the start card, N seconds into the demo, for testing |
| `make art` | copies redrawn pictures in from `ART_DIR` (set in `local.mk`) |

To build against another XODK SDK, set `XODK_SDK` to its folder in a `local.mk` next to the Makefile (not in git).

### Pictures

- The parts draw the 1993 pictures redrawn, by number: 01 the night landscape, 03 the title, 04 the troll, 05 the
  tree, 06 the face, 08 the sword, 09 the rider, 10 the rings.
- A redrawn picture goes into `assets/art/` as `NN_name.png`, `.jpg` or `.jpeg`; without one, the 1993 picture in
  `assets/art/1993/` is drawn.
- The build resizes each to power-of-two sides and compresses it to DXT with its mipmaps (`tools/prepare_pictures.py`,
  `tools/compress_texture.cpp`).
- The credits show a shot of each remastered part: `assets/credits/NN.jpg`, taken from the demo on a console.

## Source layout

| Folder | What |
|---|---|
| `src/parts/` | the 19 parts, named after the 1993 ones (`alku.cpp`, `glenz.cpp`, `techno.cpp`...) |
| `src/demo/` | the script (each part's start and end second), loading ahead, data files |
| `src/scene/` | shared scenery: nebula sky, wet floor, smoke, snow, bump-mapped surfaces, the 1993 3D scenes |
| `src/render/` | pictures, fonts, render targets, glows, sprites, noise |
| `src/audio/` | the music on the APU's voices and DSP |
| `tools/` | the build's picture, layer and sword-model tools |
| `third_party/second_reality_port/` | [the port](https://github.com/kooscode/SecondReality) (submodule): the 1993 data and music |

## How it was made

Second Reality Remastered was written 100 % by [Claude Code](https://claude.com/claude-code): about **36,000 lines of
C++23** across 19 parts. The redrawn pictures were made with AI image tools; everything else on screen is generated
by code.

**A studio of agents.** A lead session set up the script, the part interface and the build, then ran specialist
agents in parallel, each in its own git worktree and owning a group of parts: the opening and the lens, the glass and
plasma, the vectors and the city, TECHNO and the troll, the sword and the ending, the loading and the music. The lead
merged their branches and relayed every note from the person watching the demo on a TV.

**Hardware in the loop.** Every change that mattered ran on a real Xbox. A Modxo modchip lets the PC power the console
on and off; a runner uploads a build, starts it, reads its serial log (frames a second and free memory for every part)
and records the console's HDMI output through a capture card. The console found what xemu never would: frame rates
far below xemu's, a float bug that corrupted pictures, a GPU hang and visual differences in 16-bit colour. The demo went
from 13-30 frames a second in its heavy scenes on the first console run to 60 through most of it.

**It made XODK better.** The remaster pushed XODK into fixes and features that every title now gets: the APU's float
state saved around audio callbacks, draws clipped to the viewport, Z-cull for render targets, tiled colour and depth
buffers, and a performance guide full of measured console costs. The NV2A behaviour came from public documentation,
open-source hardware databases and measurements on the console.

<a href="https://github.com/kooscode/oxos"><img src="docs/images/oxos_boot.jpg" width="240" align="right"
    alt="The OXOS boot screen"></a>

$\color{#39FF14}\textbf{Made possible by OXOS.}$ None of this test loop would exist without
[OXOS](https://github.com/kooscode/oxos), the open-source Xbox kernel. Its serial kernel sends the demo's debug output
(frame rates, memory, any GPU error) out of COM1 to the PC, on the console and in xemu alike; its dashboard's FTP
server puts each build on the console with no one there; and its ISO launcher plays the demo from an ISO on the hard
disk. Every console problem above was tracked down from those serial logs. Thank you, OXOS!

## Credits and license

The remaster is released under the Unlicense ([`LICENSE`](LICENSE)). Built with [XODK](https://github.com/kooscode/xodk)
(its OpenGL, SDL3, APU and runtime) and tested on the [OXOS](https://github.com/kooscode/oxos) kernel.

- *Second Reality* (1993), its music and its data: Future Crew ([github.com/mtuomi/SecondReality](https://github.com/mtuomi/SecondReality), Unlicense).
- The port this builds on for the 1993 data and music: [github.com/kooscode/SecondReality](https://github.com/kooscode/SecondReality) (Unlicense).
- stb_dxt (`third_party/stb/stb_dxt.h`): Sean Barrett and Fabian Giesen, public domain or MIT.
- Remastered by Team Assembly.
