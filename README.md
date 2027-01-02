# vitaQuake II (libretro)

A libretro core for **Quake II** and its expansions, based on the vitaQuake II
port by Rinnegatamante and running the original id Tech 2 engine (id Software,
GPLv2). The core runs inside RetroArch and other libretro frontends on a wide
range of desktop, mobile, console and embedded platforms.

One core holds the game logic of the base game, of the three expansions and
of Capture the Flag (no game DLLs required), and picks it by the directory
the content is in:

| Game                                    | Data directory |
|-----------------------------------------|----------------|
| Quake II                                | `baseq2`       |
| Quake II — The Reckoning                | `xatrix`       |
| Quake II — Ground Zero                  | `rogue`        |
| Quake II — Zaero (unofficial expansion) | `zaero`        |
| Quake II — Capture the Flag (multiplayer) | `ctf`        |
| Heretic II (work in progress) | `base` (`Htic2-0.pak`) |
| Soldier of Fortune (work in progress: levels, weapons, people, animals, vehicles, automatic guns, scenes, menus, sound and effects) | `base` (`pak0.pak`) |


## Loading content

Load a `.pak` file (e.g. `pak0.pak`) located inside the game data directory,
for example:

```
quake2/baseq2/pak0.pak    ->  Quake II
quake2/xatrix/pak0.pak    ->  The Reckoning
```

Content in an expansion's directory launches with that `game` directory set
and that expansion's game logic; the base game's `baseq2` directory has to
be beside it. Shareware and registered data are both supported, and the
original `.cin` full-motion cinematics play back with audio.

### From the disc, or out of an archive

The games' CDs can be loaded as they are, and nothing is installed or
unpacked to the disk:

- **CD images**: `.cue` or `.ccd` with its image, a `.chd`, or an `.iso`,
  `.img` or `.bin`. The game may lie on the disc in the open, as Quake II's
  does, or be in its setup program's cabinets, as Soldier of Fortune's is
  (InstallShield 5 to 16), or in a `.tar.gz`, as it is on that game's disc
  for Linux.
  With a `.cue` or a `.chd` the disc's audio tracks are the music.
- **Archives**: a `.zip`, `.7z` or `.rar` of the game's directory or of such
  an image. A RAR may be in volumes: `part1.rar` is loaded, or of those named
  as of old the `.rar`, with its `.r00` and so on beside it. Of a solid one
  only the first file can be read, which will do for a disc image but not for
  a game's directory. What is in a 7z or a RAR has to fit into memory, and
  takes a while to unpack; a disc image or a `.zip` is read where it lies.

A directory of the game's name beside the image (`base`, `baseq2`) goes before
what is on it: patches go there, and Quake II's `baseq2` for a disc that has
only a mission pack. Where there are several games in one, `x.iso#xatrix`
asks for one of them (`baseq2`, `heretic2`, `sof`, `xatrix`, `rogue`, `zaero`,
`ctf`).


## Renderer backends

### OpenGL (hardware)

- Uses the frontend's OpenGL hardware context (desktop GL or OpenGL ES,
  including GLES builds for mobile/embedded targets), with XRGB8888 output.
- Internal resolutions from 320x240 up to 15360x8640 (the highest settings
  are OpenGL-only).
- Texture filtering: Nearest, Linear, plus HQ variants of both with improved
  mipmap handling to reduce shimmer on floors and ceilings.
- Adjustable environment brightness (`gl_modulate`, 1.0-5.0).
- Optional dynamic shadows cast by in-game objects.
- HUD / menu scaling, from pixel-perfect 1:1 up to sizes matching the
  original 320x240 presentation.
- X-flip mode: mirrors each level horizontally for an alternative playthrough
  of familiar maps.

### Vulkan, Direct3D 9, Direct3D 11, Direct3D 12, deko3d, Metal (hardware)

- The same renderer and the same options as OpenGL: the picture is
  OpenGL's, on the frontend's own Vulkan, Direct3D, deko3d or Metal context. The
  **Renderer** option's default, `Auto`, uses whichever of these the
  frontend's video driver is, so the frontend does not have to switch
  drivers to run the core.
- No shader is compiled, at build time or when the core runs: the Vulkan
  renderer's shaders are SPIR-V, Direct3D 11's are DXBC and Direct3D 12's
  are DXIL (DXBC where the device has no shader model 6.0), all written as
  bytecode by `tools/shadergen` and embedded in the core. deko3d's are
  embedded as uam compiled them (`tools/shadergen/deko3d.sh`). Direct3D 9
  draws with the fixed-function pipeline, as the game's own renderer did.
  Every pipeline is made when the context is, never while a frame is drawn.
- **Metal** (macOS, iOS, tvOS): the same renderer on the frontend's Metal
  device and command queue, picked by `Auto` when the frontend's video
  driver is Metal. Its shaders are AIR (Apple Intermediate Representation)
  in `.metallib` libraries, written as bytecode by `tools/shadergen` like
  the others: there is no Metal shading language in the core and nothing
  is compiled when it runs. It needs Metal 1.1 (macOS 10.11, iOS 9,
  tvOS 9). A frame is a single render pass, with depth and stencil in tile
  memory on Apple GPUs, and nothing ever waits for the GPU.
- **Temporal upscalers** (Vulkan and Direct3D 12): where the frontend has
  one for the core's frames (DLSS, FSR, XeSS through RetroArch), the core
  renders at the size it asks for with sub-pixel jitter and hands over
  depth and motion vectors - the camera's motion for the world, and each
  entity's own.

### Software

- The classic 8-bit palettized Quake II rasterizer with RGB565 output.
- Zero-copy presentation: renders directly into the frontend's framebuffer
  when the frontend supports it, skipping an intermediate copy.
- **Colored lighting**: uses the map's 24-bit RGB lightmaps to tint the
  paletted output via an inverse-palette lookup (the original software
  renderer collapsed lighting to monochrome intensity).
- **Truecolor sky**: composites a high-colour RGB565 sky overlay over the
  paletted frame when truecolor `env/*.tga` skybox textures are present.
- Optional dithered texture filtering to reduce pixelation.


## Timing

- Selectable internal framerate from 30 to 600 fps, or **Auto**, which
  matches the refresh rate reported by the connected display/frontend.


## Audio

- Sound is mixed directly at a selectable output rate — 32 / 44.1 / 48 /
  96 kHz — or **Auto**, which queries the frontend's preferred rate and snaps
  to the nearest supported value (bypassing the frontend resampler for lower
  latency and less filtering).
- Float PCM output is negotiated with frontends that support it, with a
  transparent fallback to the standard 16-bit path.
- **CD soundtrack replacement**: OGG Vorbis rips placed in a `music` folder
  next to the pak files (named `XX.ogg` or `trackXX.ogg`) play as the level
  soundtrack. Decoding uses libretro-common's Vorbis decoder through its
  fixed-point 16-bit path. Music playback can be toggled via the
  "Play Music" core option.
- Optional forced 4:3 aspect ratio for cinematics (instead of stretching to
  fill the screen).


## Input

Two selectable input device types:

- **Analog Gamepad**: dual-analog FPS controls (move on left stick, camera on
  right stick) with a full set of mapped actions.
- **Keyboard + Mouse**: mouse look with left-click fire, backquote/tilde
  console toggle, and seventeen fully remappable action keys (movement,
  jump, crouch, run, menu navigation, help computer, inventory management,
  weapon cycling) configurable through core options.

Additional input features:

- Adjustable camera sensitivity (applies to right stick and mouse).
- Configurable analog stick deadzone to eliminate controller drift.
- Invert Y axis option.
- Auto Run toggle.
- Rumble: force feedback on the strong motor when taking damage.
- Weapon position option: Right, Left, Center or Hidden.
- Selectable crosshair: White Cross, Red Dot or Red Angle.
- **Accurate Aiming** option: makes weapons hit the exact centre of the
  crosshair, removing the original game's intentional projectile drift.


## Saves

- The native Quake II save/load system is fully supported; savegames are
  written to the frontend's save directory per game.
- Save states work in every game, and with them rewind and run-ahead. A state is
  exact while its level is up; loaded later, on another level or after a
  restart, it brings the game back as a saved game does. A film goes on
  where it was; a demo is played from its start.


## Multiplayer

Deathmatch, cooperative play and Capture the Flag are played between consoles
that the frontend links (RetroArch's sessions): one picks "host link game" in
the multiplayer menu, the others "join link game". Run-ahead,
rewind and save states work there too, for all consoles together: a state that
is loaded on another level or after a restart has the host bring the level up
and the others join it again, everybody where he was. There is no multiplayer
over the internet or a local network of its own.


## Platforms

Builds for Windows, Linux, macOS, iOS/tvOS, Android, Emscripten (web),
PlayStation Vita, Nintendo Switch, Wii U, 3DS, PS3, GCW-Zero, webOS, QNX,
Rockchip boards and other libretro targets. The hardware renderers are
enabled per-platform (Vulkan on Windows, Linux, macOS and Android; Direct3D
9, 11 and 12 on Windows; OpenGL on Windows, Linux and Switch; deko3d on
Switch and Switch 2; Metal on macOS, iOS and tvOS); software
rendering is available everywhere.


## Building

```
make
```

Cross builds follow the usual libretro conventions, e.g.
`make platform=vita`, `make platform=libnx`. The Switch (`libnx`) and Switch 2
(`libounce`) builds have the deko3d renderer, for a RetroArch built with
`HAVE_DEKO3D=1`; `HAVE_DEKO3D=0` leaves it out. The macOS, iOS (`ios-arm64`)
and tvOS builds have the Metal renderer; `HAVE_METAL=0` leaves it out.

The build needs no shader compiler, no OpenGL headers or library, and no
Vulkan or Direct3D SDK beyond the platform's own headers (the Vulkan
headers are in `deps/`).

`sh tools/rhitest/run.sh` tests the hardware renderers against OpenGL's
picture, off screen: see the top of that file for what it needs.
`sh tools/disctest/run.sh` tests the disc images and archives, and
`sh tools/codectest/run.sh` tests the JPEG texture loader and the music
player.


## Credits and license

- Quake II is Copyright (C) 1997-2001 Id Software, Inc.
- The Reckoning game code by Xatrix Entertainment; Ground Zero game code by
  Rogue Entertainment; Zaero game code by Team Evolve; Capture the Flag
  game code by Zoid (Threewave), as kept by Yamagi Quake II.
- vitaQuake II port by Rinnegatamante.
- libretro core by the libretro team and contributors.

Released under the GNU General Public License, version 2; see `LICENSE`.
