# AGENTS.md

Instructions for anyone, human or agent, changing this core. Read the
section that covers the code you touch before touching it.

## The hardware renderers (ref_gl, ref_gl/rhi)

`ref_gl` is the one hardware renderer. It draws through the `qgl` function
table: OpenGL's own functions, or `ref_gl/rhi/rhi_qgl.c`'s, which keep the
fixed-function state `ref_gl` sets and hand indexed triangle batches to a
backend (`rhi_vulkan.c`, `rhi_d3d9.c`, `rhi_d3d11.c`, `rhi_d3d12.c`,
`rhi_deko3d.c`, `rhi_metal.c`). A change to what is drawn goes in `ref_gl`
and reaches all seven; a backend only draws batches (`rhi.h`).

### What stays is on the GPU

A level's faces and every pose of its models go into one buffer when it
loads (`GL_GpuBuild`, `ref_gl/gl_gpu.c`; `fixed_begin` of a backend), and a
frame names what it draws of them: a face by its indices, a model by two
poses and a matrix, water by the time, a particle by an instance of 16
bytes. The vertex shaders are one list of operations
(`tools/shadergen/vertex_ir.c`) written out in each language, Direct3D 9's
and OpenGL's by hand beside it. What cannot be drawn so - a shell, a face
under a moving light, a model that came after the level, an API without
the means - is drawn from the arrays the CPU fills (`gl_gpu 0`, before a
level loads, draws everything so), and the two are the same picture:
`tools/rhitest/run.sh` compares them on every renderer, in a room with as
much in view as a level has, and holds the CPU's share to a bound. Nothing
that changes a model's poses or a face's corners after the load can be
drawn from there. The motion vectors take a model's vertices from the poses
of the frame before. The light a point of the level has is found once
(`R_LightPoint`) and lit each frame.

Particles over one another are drawn in the order they are in, which
instances keep. A compute shader in their place would have to see to that
itself.

### Nothing compiles on the draw path

A game never waits for a shader. After the context is made, no shader
module, pipeline, pipeline state or state object is created inside
`retro_run`: every one a frame can ask for is made at context reset
(`RHI_KEY_COUNT` keys, with and without motion vectors). A draw that needs
state the key does not hold gets it as a constant of the batch or as
dynamic state, not as another pipeline made on first use.

### Shaders are bytecode, and generated

There is no GLSL, no HLSL and no Metal shading language, and no shader
compiler at build time or at run time (no glslang, SPIRV-Cross,
`D3DCompile`, `newLibraryWithSource:`): `tools/shadergen` writes
the SPIR-V, DXBC, DXIL, AIR and Direct3D 9's own bytecode into `ref_gl/rhi/shaders/*.inc`. The
includes are never edited: change the generator, run `shadergen update
ref_gl/rhi/shaders`, and commit both. The languages compute the same
thing (the top of `tools/shadergen/shadergen.c` says what); a change to
one is a change to all. OpenGL, which takes text alone, has ARB vertex
programs (`ref_gl/gl_gpu.c`), made when the context is. The deko3d
renderer's are the exception, and are GLSL (`ref_gl/rhi/shaders/deko3d`)
that uam and uam2, the Switch's and the Switch 2's own compilers, have made
DKSH of ahead: change it with the others, run
`tools/shadergen/deko3d.sh update`, and commit both.

### No allocations during play

What a frame needs is made at context reset or at a level's load and
reused: each frame's vertex, index and constant buffers at their bound
(`RHI_MAX_*`), a staging chunk for the lightmaps a frame's lights change.
A full buffer drops nothing silently into a reallocation: the bound is the
engine's own.
The engine keeps to it too: a command line's words go into storage of
their own, and an image that was looked for and not found is remembered
until the next map instead of being looked for again every frame.
`tools/rhitest` counts the allocations of the last quarter of a run, in
software and on Vulkan, and fails on one.

### Nothing blocks, nothing locks

`retro_run` returns promptly. The renderers take no locks of their own.
The frontend's sync index says when the frontend is done with what it was
handed, not when the GPU is done with the core's own frame: it stays where
it is over every frame the frontend skips (fast-forward). So what a frame
is recorded with - command pool, geometry and constant buffers, staging -
is taken by its own fence, asked without waiting (`sync_take` in
`rhi_vulkan.c`, `slot_take` in `rhi_d3d12.c`), and only with every set
still on the GPU is the oldest waited for. A frame of play the frontend says
it will not show (`RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE`: fast-forward's
frame skip, run-ahead) is run and not drawn. The Direct3D 11 renderer records its frame on a
deferred context and holds the frontend's only to play it.

### Metal

The Metal renderer (`HAVE_METAL=1`, on for `platform=osx`, `ios-arm64` and
`tvos-arm64`; `ref_gl/rhi/rhi_metal.c`) is C: Metal's objects are sent
their messages through the Objective-C runtime, `objc_msgSend` called as
each method's own prototype - never as it is declared, and never for a
method that returns a structure. No `.m` file, and the core links
`libobjc` and no framework: the device and the queue are the frontend's.

- Its shaders are AIR, the Apple Intermediate Representation: LLVM bitcode
  of the age of Metal 1.1 (macOS 10.11, iOS 9, tvOS 9; LLVM 3.5) in the
  `.metallib` container, a library a function, twice - for iOS and tvOS
  and for macOS (`q2_air.inc`). `tools/shadergen/air_gen.c` writes the
  bitcode itself, record by record, as `dxil_gen.c` writes DXIL. It keeps
  to the instructions and to the two functions of Metal's
  (`air.sample_texture_2d.v4f32`, `air.discard_fragment`) that Apple's
  compiler writes for that target: a dot is written out, a whole part is a
  conversion there and back. A form new to it is unproven until a Mac has
  drawn with it (`.github/workflows/metal.yml`), and is said so where it
  goes in. `OPT35=<the opt of LLVM 3.5> sh tools/rhitest/run.sh shaders`
  has that LLVM verify what was written, where one was built.
- Nothing waits for the GPU: no `waitUntilCompleted`, anywhere. What the
  CPU writes for a frame is a slot's, taken again when its command
  buffer's `-status` says completed; staging memory and the textures a
  frame left go the same way. With no slot or no picture free the frame
  is run and not drawn - its textures go up all the same, and what it
  draws is written to memory nothing reads.
- A frame is one render pass: a tile GPU loads and stores the colour once,
  and depth and stencil live in tile memory (`MTLStorageModeMemoryless`)
  where the GPU has that, which a pass ended in the middle would take
  away. So nothing ends it: a clear in the middle is a triangle
  (`metal_clear`); textures go up in a command buffer of their own,
  committed before the frame's; and a texture changed after the frame has
  drawn with it - a lightmap under a moving light - is left as it was
  drawn with, the frame going on with a copy (`texture_fresh`). Spares
  for that are made the first time part of a texture is changed
  (`spares_warm`: a level's first frame, where a light flickers), and what
  a frame left is a spare the next time: a light in the middle of play
  finds one made. (A frame that changes more textures than there are
  spares makes the rest, and they are kept.)
- A call that makes an object has an autorelease pool of its own, drained
  before it returns; none stands from one call into another, where the
  frontend drains its own around it. What a frame keeps from call to call
  it retains.
- The context is kept when the frontend restarts its video
  (`cache_context`): the device and the queue stay, the interface is
  another, and the core is not told. So the interface is asked for again
  before every frame (`frontend_look`); nothing keeps its pointer or its
  handle from one frame to the next.
- Metal takes no scissor rectangle that leaves the target: it is cut to
  it. Constants go at multiples of 256, which a GPU that is not Apple's
  asks, and their rows are loaded aligned to 16.
- There is no Mac in CI's Linux jobs: `tools/rhitest/metal/mtlsim.c` stands
  in for Metal and the runtime, holds the renderer to Metal's rules, runs
  the committed AIR as this machine's code (`air_native.py`) and is always
  behind, so memory written again too soon shows in the picture. A message
  new to the renderer goes in there with its rules. What that cannot show
  - whether Apple's Metal takes the AIR, and draws the same - is the Mac
  job's (`.github/workflows/metal.yml`), on the runner's GPU under Metal's
  own validation.

### deko3d ends the process

The deko3d renderer (`HAVE_DEKO3D=1`, on where `platform=libnx` or
`platform=libounce` has the library's header) calls a library whose release build
aborts on any error. The library is the frontend's: every function of it is
in `DK_LIBRARY` and weak, and a frontend without it is not asked for its
context. So nothing is left for it to find: memory is the
core's own allocation, handed over, and a step's room in the command memory
is made sure of before it is recorded (`commands_room`). There is no
console in CI: `tools/rhitest/deko3d/model.c` stands in for the library,
draws, and fails a run for what the real one would abort on or the GPU
would trip over. A call new to the renderer goes in there with its rules,
read from deko3d's source. `deko3d.h` beside it is deko3d's own, for the
test alone.

### What ref_gl means by its GL calls

`ref_gl` draws what has no texture (beams, the view's flashes, shells,
shadows, fills) with the texture coordinate array turned off and the
texture left bound. Every path takes that as untextured: the state tracker
in `rhi_qgl.c`, and the OpenGL table in `libretro.c`, which turns
`GL_TEXTURE_2D` off and on with the array. A context made again gets
`GL_ContextRestored()`: the renderer's remembered state is not the new
context's.

### A frame with nothing drawn is not a picture

Textures go up in frames that draw nothing (a level loading behind its
plaque). Such a frame is submitted and not handed over
(`frame_end(..., false)`), and no backend clears a target before the first
thing drawn into it: the frontend may still be showing it.

### Sound

`client/snd_*.c`. Effects are resampled once, when a level registers them,
to 16-bit mono at the output's rate (`snd_sample.c`; one already at that
rate is played from the file's own memory). A frame is mixed from them,
and from the streams music and cinematics are decoded into
(`snd_resample.c`), into one accumulator and written from it into the
buffer `libretro.c` lends, as 16-bit or float: no buffer is copied to
another, and nothing is allocated in play - a player model's sounds are
resolved at registration, not at the first cry.

Nothing steps. A voice's gain moves to where the listener now hears it
over the frame; a voice that is cut off, replaced or runs out leaves what
it was putting out to fall away (`S_DeclickAdd`); looping entity sounds
keep their voice and fade in and out; the loading plaque fades the output.
Every frame hands over its exact share of the sample rate and advances the
clock by its exact share of a second, the remainders carried. The 16-bit
output is rounded with dither, never cut off. `tools/rhitest`'s hosts
measure the largest step in ten seconds of the test room's tones
(`audio_check.h`), and `tools/codectest` the resampler, streams and output.

A frame of sound is mixed with nothing of it in the cache, so its cost is
what it touches and how many steps it takes. The loops that take the time
are `client/snd_kernel.h`'s, written for SSE2, for NEON and plainly, the
plain one being the reference (`tools/codectest` holds the others to it,
bit for bit): a voice goes into the accumulator as a multiply and an add,
sixteen samples a step, its gain one part in 1024 (`S_ACC_SHIFT`) so the
product needs no shift; a gain on its way moves every sixteen samples; and
the accumulator goes out eight values a step by a loop that also says
whether any of them was over the clipper's knee - only a run in which one
was is done again by the clipper. A voice's samples are asked for
(`SK_FETCH`) before the loop that reads them. A change to any of it is
measured against the build before it on `tools/rhitest`'s room - in
instructions (`valgrind --tool=callgrind`, `S_Render`), and in time, which
instructions alone do not tell - and is not delivered slower. No AVX: a
burst this short is no faster for it.

The frame's sound goes to the frontend before its picture, and what the
frontend does not take of it is kept (`audio_kept` in `libretro.c`) and
offered first the next frame: none is given up
(`RHITEST_LUMPY=1`, a frontend that takes none now and then).

A stream is resampled at the lower of its rate and the output's: one that
comes in faster is filtered at the output's half rate (a kernel stretched
by the ratio), and its position is kept to 2^-32 of a pair. A stream that
stops - a film over or run dry, music stopped - is let down like a voice.

Cinematics (`client/cl_cin.c`) decode into two frame buffers held for the
film's length. What a film says of itself sizes nothing unchecked: the
header is validated, the decoder stops at the end of its input and of its
frame, and a film cut short ends - it is never an error.

Heretic II's are Smacker films (`client/smacker.c`, which knows nothing of
the engine; `tools/codectest/smktest.c` makes films, holds what comes out
to what was put in, and damages them). A frame is made from the one
before, so it is given that one and decodes into the other of the two
buffers. A second of sound comes with the first frame: it is kept beside
the picture and fed to the mixer a frame at a time, or a pause would leave
the two apart. `map intro.smk+level` goes on to a level and
`map outro.smk@menu_credits` to a menu - only a menu - and a film that is
not there is passed over. Films and `.cfg` files beside Heretic II's paks
are found whatever their capitals (`FS_AnyCase`).

### Zero-copy

Geometry is written once, into the memory the GPU reads: every backend
lends its mapped buffers to the state tracker (Direct3D 9 and 11 take them
back for a draw and lend them again, `geometry_map`). That memory is
written and never read. Shader bytecode is handed to the driver in place.
The software renderer draws into the frontend's own framebuffer when it
lends one, and the mixer paints each frame of sound straight into the
buffer the frontend is handed.

What is mixed goes through a limiter before it goes out (`S_Limit`): a
mix over the clipper's knee is turned down as a whole, over a
millisecond, and let up again over 400 ms. Loud is quieter, never cut
flat - a firefight with the game's own sounds mixes to more than twice
full scale. The soft clipper after it only has the limiter's first
frames to bend. `tools/codectest` checks it.

## No clock

The core's time is its frames: `retro_run` advances `curtime` by the
frame's exact share of a second, and everything that waits, blinks, times
out or plays counts in it. Nothing reads the machine's clock or the date
(`time`, `localtime`, timers, performance counters) and nothing sleeps;
two runs fed the same input are the same to the sample and the pixel.
`tools/rhitest/run.sh` checks both.

Nor does anything call the C library's `rand`: its sequence is another
on every platform. The engine's random numbers are `Com_Rand` (what the
client draws, what the server stirs) and the game modules' are `randk`,
two sequences so that what is drawn never moves the game's on - the same
game is the same picture on Linux and on Windows, which `run.sh` compares
spark for spark.

## A level loads within the frame

Nothing about loading waits for time to pass. The client's connection to
the server in the same process - challenge, configstrings, baselines,
precache, `begin` - is run to its end in one `retro_run`
(`CL_LocalConnect`, `SV_LocalConnect`), a packet each way a turn, and the
level's first frame goes out with the next. Nothing is drawn or polled in
the middle of a load: it could not be shown or acted on before the load
is over, and no "loading" plaque is put up for it: the picture stays the
one before until the level is in play (the plaque is drawn only for a
load still going on a quarter of a second later, `SCR_UpdateScreen`).
Files in a pak are read through the handle the pak is held open
by (`FS_LoadFile`), and an asset no search path has is not looked for on
disk twice (`FS_Locate`'s miss list). `tools/rhitest/run.sh` fails when
the test level takes more than a twentieth of a second to be heard.

A reliable message is acknowledged with the next packet out, and an end
that has nothing else to send sends for that (`ack_due`): the other end
holds its next reliable message until then, and a change of level -
"changing", then "reconnect" - stood still for the second of the
keep-alive. The hub test fails on a silence of a tenth of a second.

What a load does to each asset is one pass. An 8-bit texture goes from the
file to the memory it is uploaded from by a lookup a texel - palette and
light scale in one table (`GL_Upload8`) - and that memory is the state
tracker's own, lent to `ref_gl` (`rhi_texture_lend`): nothing is copied
between the renderer and it. Sounds are resampled with no division a
sample. Profile a load with the generator's `heavy` level
(`make_pak.py OUT heavy`: 300 textures, 120 sounds, 6000 lit faces) under callgrind before
and after touching any of it. A level's textures go up once: nothing may
make them anew behind the load (the first frame did, for gamma cvars that
read as changed from the moment they are made).

Textures do not each get memory of their own from the driver: Vulkan
places them in blocks of device memory and Direct3D 12 in heaps
(`pool_take`, `pool_give`, 16 MB each), where a level made hundreds of
allocations. What a texture leaves joins the free places beside it and
goes to whatever fits (`ref_gl/rhi/rhi_pool.h`, `tools/rhitest/pool.c`).
Render targets keep their own.

The level's file is read, and one of Soldier of Fortune's converted, once:
the collision model lends it to the renderer (`FS_LendFile`).

A change of level writes the level left and the server's and game's
state, and brings the autosave slot up to date with those four files
alone while the slot is known to hold the rest (`SV_UpdateAutosave`);
anything else that empties or fills `save/current` or `save0` makes the
next one a whole copy (`SV_AutosaveStale`).

## Keyboard and mouse

With the "Keyboard + Mouse" device the whole keyboard goes to the engine,
key for key (`kb_send_keys`, libretro.c): the console and the menus'
fields are typed in, the number keys are the weapons, and the game's own
key menu binds what is pressed. The game's default keys are bound, with
the mouse's buttons and wheel, and the "Keyboard Mapping" options - the
key of each action - on top. In a menu the mapped keys are the cursor,
select and back; the wheel is the cursor there and pages the console.
What the mouse moved in a frame is that much of a turn at any frame
rate, and turns nothing behind a menu. `tools/rhitest/run.sh` types,
picks a weapon, turns the wheel, walks and opens the menu.

## A move is no shorter than it works at

The core runs at any of the frame rates its option offers, to 600 a
second (`supported_framerates` is the option's list). The game's moves
do not work at a few milliseconds each: positions and velocities are
kept in eighths of a unit, and friction and acceleration that small
round away. So the client sends a move when it holds at least
`CL_CMD_MSEC`; a shorter frame adds its time and input to the one held
(`CL_SendCmd`), and the view is predicted through what is held
(`CL_PredictMovement`), so it still moves every frame.
`tools/rhitest/run.sh` walks at 60, 240 and 600 frames a second and
compares where it ends.

## Keys are held or not, every frame

The frontend's pad and keys are read each frame as held or not
(`Sys_SendKeyEvents`), and a press is the frame one goes down. Clearing
the key state (`Key_ClearStates`: a menu closing) lets go of what the
game held but does not make a button still down a new press. One that is up
and was up is no event at all (`Key_Event`): no "-command" is written,
queued and run for it. A load is
over within a frame or two, well inside one press of the button that
asked for it, so what the client knew of the server before - a film
playing, a demo's "any key is the menu" - ends when the server says it
is another (`svc_reconnect`), not when the new one is first read.
`tools/rhitest/run.sh` loads a game from the menu over the opening film
with the pad and fails when the player then cannot walk.

## A loaded game is the game that was saved

`Load_FreeStuckMovers` (game/g_main.c) moves a door clear of a player
caught in it when a level is loaded. It goes by the mover's brushes - a
box trace of no length that starts solid in that mover - never by its
bounds: a lift is a cage, and its rider is inside its bounds on every
axis and in none of its solid. Taking the lift for a door sent it to the
top of its shaft and left the rider at the bottom.
`tools/rhitest/run.sh` saves and loads in a lift's cage and in a door's
slab.

A level's file with no client in it was written as the level was left
(`SV_GameMap_f` takes the clients out first), and the autosave of the way
back in holds that file as it was left. Coming back runs the level ten
seconds before anyone is put in it; loading that autosave runs the same
ten seconds (`SV_CheckForSavegame`), or the lift the player left on is
still on its way where the player is put, and kills. A file with a client
in it was saved in the level and is run for nothing.

The checksum a level is known by is MD4 on 32-bit words on every system
(`qcommon/md4.c`; `tools/codectest` holds it to a known value), so a game
saved or hosted on one system is the game on another. A level's file
loaded keeps the checksum of the map as it was loaded just now, not the
one written into the file.

A game file is the game's own structures as they are in memory, so a
32-bit build's is not a 64-bit build's. `ReadGame` reads it aside and takes
it only if it is the game that was started (its client and entity counts);
it is otherwise refused by name, with nothing of it used.

The game's two files (`game.ssv`, a level's `.sav`) are closed by the
server with a seal, eight bytes after the game's own: `Q2SL` and a
checksum of all before them (`SV_SealSaveFile`, server/sv_ccmds.c). A file
whose seal is not its own is damaged and is not given to the game
(`SV_CheckSaveFile`); one with no seal is of a build before the seal. The
game's readers take nothing on trust either way: every read is whole or
the load ends (`SaveRead`), and a string's length and an entity's, a
client's and an item's index are held to what there is. A new field read
from a save is read with `SaveRead`. `tools/rhitest/run.sh` loads damaged
copies of both files.

## Link play

Two or more consoles of this core that a frontend runs in one session
play each other over its link bus (`RETRO_ENVIRONMENT_GET_LINK_INTERFACE`):
one hosts a game from the Multiplayer menu, the others find it in the
join menu and connect. `libretro/libretro_link.c` is the transport, a
second one beside the loopback in `libretro.c`'s `NET_*`: a console on
the bus is the address `link:<its index>`, and a Quake II datagram is a
message.

- The port's protocol id is `quake2-net2`, and this core defines it:
  eight bytes - `'Q'`, `'2'`, the socket the datagram is for (0 a
  client's, 1 a server's), 0, the connection's tag - then one datagram of
  protocol 34, at most 1400 bytes. A change to that takes a new id. The
  port is on a shared medium: every console of the session with the id is
  on one bus, with no cabling.
- A console's index on the bus is its place among the consoles there and
  changes when another comes or goes, so an index is never who a console
  is. Only what is asked and answered within a frame or two (a challenge,
  a status) goes to an index. A connection's packets go to every console,
  with the connection's tag - the challenge its server gave, which no
  other server on the bus gives (`NET_LinkChallenge`) - and each end
  takes the packets with its tag and follows the other to where it now
  sits (`SV_ReadPackets`, `CL_ReadPackets`). Never match a link peer by
  its address.
- A frame is 1024 ticks of the port's clock, whose rate is 1024 times the
  frame rate. `retro_run` advances the port before it runs anything, to
  the frame's end with a promise of the same tick, takes what landed
  before it, runs the game and stamps what that sends with it; then the
  frame-end publish. What one console sends in a frame the other has in
  its next.
- While a connection is being made (a client connecting, a server with a
  client on its way in, a connectionless packet lately) the frame is given
  64 points 16 ticks apart, and at each the connection gets a turn
  (`SV_LocalConnect`, `CL_LinkTurn`): a whole connection - challenge,
  configstrings, baselines, precache, `begin` - is made in a frame or
  two, where a turn a frame would be a second of them.
- The port is attached by `NET_Config(true)` - a game hosted for more
  than one, the Multiplayer menu opened, a `connect` - and detached by
  `NET_Config(false)`: a game of one is not on the bus and pays nothing
  for it. Without the interface every call is a test of one flag.
- A packet goes out when there is something in it that can go: a
  reliable message to send or send again (`Netchan_NeedReliable`), an
  acknowledgement owed, or the second's keep-alive. A message waiting
  behind one not yet acknowledged is no reason for a packet a turn - at
  64 turns a frame those fill the other end's queue and push out the one
  packet that mattered.
- Every byte from the bus is another program's. A message is checked for
  length and header before a byte of it is used and dropped otherwise;
  what the game's own parsers then make of a datagram is theirs to
  bound, as for any packet. When consoles leave the bus, which ones is
  not told: an end whose other end is not heard from for half a second
  after is dropped (`SV_LinkLost`, `CL_LinkLost`), at once when no other
  console is left, and not when it times out.
- Nothing here reads a clock, takes a lock or allocates. An advance the
  bus cannot grant yet returns when the other consoles have run: that is
  the frontend's scheduling, and the core never waits on its own.
- `tools/rhitest/host_link.c` is a frontend with up to three consoles
  and the part of the bus consoles of one frame rate need;
  `tools/rhitest/run.sh` plays a game on it, plays one of three, takes a
  cooperative game to another level and through a save and a load with
  the joiner in it, takes a
  console away, takes
  away a third that was not in the game so the two that are move on the
  bus, and puts garbage on the bus. The frontend saves
  and loads every console of a session together, and what is on the bus with
  them, so the port only has to be in the state as this end sees it
  (`Link_StateSave`: its tick, its place, the packets not yet read). `run.sh`
  runs sessions ahead and back (`RHITEST_AHEAD`, `RHITEST_AGAIN`). One console
  that has no state would turn run-ahead off for all.

## A file is checked before it is believed

- The loaders read and write by the offsets and counts a file gives.
  Hold each against the file's length, and each index against the table
  it indexes, before it is used: `qcommon/qcheck.h` has the checks for
  a level's lumps, a model, a sprite and a wall texture; the collision
  model checks its tables against each other in `CMod_CheckMap`.
- A file that fails is dropped (`ERR_DROP`, which does not come back),
  or its picture left out. Never fatal: a bad file is not a reason to
  shut the core down.
- A decoder stops at the end of its input and of its output (see
  `LoadPCX`, `LoadTGA`).
- A loop in the game that goes on until a trace hits nothing has a
  bound (`KillBox`, `target_laser_think`): damaged state can make it
  hit the same thing for ever.
- A lump is read where it lies, as an array of ints and floats: one
  at an address that is not a multiple of four is copied first
  (`QCheck_Realign`), never read in place and never refused.
- `tools/rhitest/run.sh` runs damaged copies of each kind
  (`damaged_files.py`), in software and on OpenGL: the hardware
  loaders are their own copies. Add the kind when adding a loader.
- A game that ended on a fatal error has a renderer half made: what
  the frontend calls afterwards (a frame, a context reset) does nothing.

## C89

New files are C89 that MSVC compiles: declarations at the top of a block,
`/* */` comments, no designated initializers, compound literals or VLAs.
`ref_gl/rhi` and `tools/` build with `-std=c89 -pedantic`.

## Only functions every platform has

No `strcasecmp`, `strncasecmp`, `stricmp` or `_stricmp`: they are not in
C, their header differs, and compilers for the web and for consoles take
a function they do not know for an error. The core compares with
libretro-common's `string_is_equal_case_insensitive` and
`string_starts_with_case_insensitive` (`string/stdstring.h`, true when
they are equal), the engine and the games with `Q_stricmp`. The same goes
for anything else that is not in C89: take it from libretro-common.

## No warnings

Every build is free of warnings under `-Wall`: gcc, clang, emscripten and
mingw, and with `HAVE_OPENGL=0` and `HAVE_VULKAN=0`. CI builds with
`-Werror`. A warning is mended where it comes from - a `const` that was
missing, a variable nothing reads taken out - not with a cast or a
`-Wno-`: some have been faults. Older code is held to this as well.

## No abort, exit or stdio

Core code reports through the frontend's log callback (`Com_Printf`) and
carries on: no `printf`, `fprintf`, `abort` or `exit` anywhere in it.
`tools/rhitest/run.sh` checks.

An error the game cannot go on after (`Com_Error (ERR_FATAL)`) asks the
frontend to shut the core down and leaves what was running by the frame's
`setjmp`, as a dropped frame does: nothing returns into code that called
it because it could not go on, and `retro_run` runs nothing of the game
after. Engine code run from outside `Qcommon_Frame` has its own landing
place (`Qcommon_LinkTurn`). Text that does not fit the command buffer is
left out and said so, never an error.

## Nothing waits in a frame of play

`retro_run` returns promptly. Before a frame of play is drawn the renderer
is asked whether the GPU has room for it (`rhi_frame_ready`, a backend's
`frame_ready`: fences read, never waited on); when it has none the frame
is run and heard and not drawn, as one the frontend skips is. The waits
left are for a context going away or resized, and for uploads while a
level loads with every recording set still out. The Metal renderer has
none of them: it never waits.

## libretro-common

`libretro-common/` holds only what the core builds and includes, as plain
copies of RetroArch's `libretro-common/` (not the standalone repository).
Nothing in it is edited here.

## Game modules

The base game (`game/`), the mission packs (`rogue/`, `xatrix/`,
`zaero/`) and Capture the Flag (`ctf/`, from yquake2/ctf; the player
makes no saved game of it, a save state does; it uses the base game's `randk`) are all linked into the one core.
A module's `header/shared.h` and `header/game.h` lay out what the engine
shares with it - `qboolean` is the engine's `bool`, not an `int` - and the
tests hold every module's layout to the base game's
(`tools/gamesyms/layout.c`). `Sys_GetGameAPI` in
`libretro/libretro.c` picks one by the `game` directory. The packs define
the same names as the base game, so each pack's `header/rename.h` gives
every name the pack defines the pack's prefix (`rogue_ai_stand`), and the
pack's `header/shared.h` includes it. Those headers are written by
`sh tools/gamesyms/gen.sh update`, never by hand: run it after adding or
removing a function or global in a pack, then `make clean`.
`gen.sh check` (part of the tests) fails when one is out of date. Save
files keep the unprefixed names, so they stay loadable.


`sh tools/rhitest/run.sh` must pass before a change to `ref_gl`, `ref_gl/rhi`,
`tools/shadergen` or the renderer code in `libretro/libretro.c` is
delivered; CI runs it (`.github/workflows/renderers.yml`). It draws one
scene with OpenGL itself and with every other renderer and compares the
pictures, checks the upscaler's motion vectors, and runs the whole core on
a generated stand-in for the game's data on every renderer, including
each game module starting, saving and loading, and the software fallback.
A fix for a
regression adds the case that failed to it.
CI also runs its Linux part against a core built with ASan and UBSan, where
any report is a failure.

`sh tools/codectest/run.sh` must pass before a change to the JPEG loader
(`ref_common/r_image_common.c`), the music player
(`libretro/libretro_cdaudio.c`) or the libretro-common decoders under them.
Images and music are decoded by libretro-common (`rjpeg`, `rvorbis`); no
codec library is vendored beside it.

Build every shape a change can reach, not only the one at hand: Linux,
Windows 64- and 32-bit (mingw-w64), a build without OpenGL
(`make HAVE_OPENGL=0`), one without the new renderers
(`make HAVE_VULKAN=0`) and one with neither.

## One core, every game

Quake II, its mission packs and Heretic II are in the one core, always:
which it is is known from the directory of the file it is given
(`game_modules` in `libretro/libretro.c`), and there is no define for any
of them. The frontend may have the core loaded for good and give it one
after the other, so nothing of a game may outlive `retro_deinit`: what
starts at something other than nothing, or points into the zone, is put
back in the subsystem's `_Shutdown` or `_Forget`
(`Qcommon_Shutdown`), and a table made from a palette is made again for
another. `RHITEST_BEFORE` has the test hosts play a game before the one
they look at. The second is the same as if it were the first in every
frame and in its sound, whenever the first was put away: `run.sh` holds
each game to that.

## Discs and archives

`libretro/disc.c` puts itself between the core and the frontend's files when an
image or an archive is loaded, and only then: everything opens `disc:/base/x`
as it opens any file. Nothing is unpacked to the disk, and all that takes long
is done in `retro_load_game`. A cabinet's files are blocks deflated each by
itself, so a read unpacks the blocks it is of; a ZIP's are gone on with from
the nearest of the places noted as it was loaded. What is written to `disc:`
goes to the save directory. The RAR, 7z and CHD readers are libretro-common's
and stay as they are: volumes are joined in `disc.c`, with
their headers made anew and their data read where it lies, and a CHD is one more
source there, whose frames are 2448 bytes apart and whose music has its high
bytes first. The test's images are made up: whoever changes the reading of
cabinets also loads a real disc, as no image made here is all a real one is. `sh tools/disctest/run.sh`
must pass.

## Save states

`qcommon/savestate.c`. A state is an image: what a frame changes, as it is in
memory, pointers and all. It is good while the level it is of is up, for the
run of the core that saved it (`SS_World`), and it is exact: run-ahead and
rewind live by it. One the player keeps (`SS_KEEP`) has the game's own saved
game behind the image (`server/sv_state.c`), which is loaded where the image is
good for nothing. It goes through `save/current`, as any saved game does, and
never touches the player's own.

A variable that a frame changes is handed over by the subsystem it is of
(`..._VisitState`, for the game module `G_VisitState` in `game/g_state.c`).
Forget one and what is run again is not what it was: `run.sh` compares all of
the core's memory after a second go with what it was after the first, and names
what differs. What need not be put back goes into
`tools/rhitest/state_ignore.txt` with the reason. A game module's memory
(`gi.TagMalloc`) is in the image by itself. A counter that marks things as seen
stays out, so that it only goes up.

What moves something that a state points to - a level that loads, the
renderer that starts anew - calls `SS_NewWorld`, or an old state would be put
over it.

A frame that is run ahead is taken back (`Com_Ahead`): it loads, opens, writes
and ends nothing. The command buffer keeps such a command for the next frame
that stays (`Cmd_FitsAhead`), and a film, a menu and a level that starts are
only shown again, not run (`Com_AheadShows`). Music and a film's sound move on
in the frame that is heard alone.

A film is in no image: it goes on as frames are run ahead or gone back through.
A state that is kept has its name, its frame and what comes after it
(`film.lnk`), and is always loaded by playing it again from there, even while it
is on (`SV_StateGameFilm`, `SCR_FilmFrom`). A film's time is counted from the
frame it began with, `cin.from`.

In a game that others are in, every console has a state of its own and the
frontend loads them all, so none may refuse what the others take. The host's has
the saved game behind the image - a deathmatch's and Capture the Flag's too,
which the player cannot save - and with it who was in the game and the rules the
menu set (`host.lnk`). A joiner's has where the host is on the bus (`join.lnk`).
Loaded where the image is good for nothing, the host's console brings the level
up and keeps everybody's place (`seats`), the joiners' connect to it anew, and
the game stands still until all are in it again, or for five seconds. Who comes
back goes on in the body he had (`SV_StateBegin`): the game module's
`ClientBegin` would put him somewhere else. A console that still has the image
of its own is told by the host to join again (`again`).

A function that an entity is given has to be in its module's
`savegame/tables/gamefunc_list.h`, or there is no saved game while the entity
is there; `run.sh` names one that is missing.

Every module has its own `g_state.c`. What it asks memory for in play has to
be there from the start (Capture the Flag's menus, `PMenu_Init`): a block that
comes or goes ends every state there is. Heretic II's and Soldier of Fortune's part is in
the game's: the scripts' state (`h2_play`, `sf_play`) and what `SF_Visit...` and
`H2_Visit...` hand over. Soldier of Fortune's music goes on where a state is
loaded, and so it picks its pieces by numbers of its own (`S_PickPiece`): a
draw from `Com_Rand` would make another game of what is played again.

## Heretic II's files

The renderers read Heretic II's own formats where a Quake II file is
asked for: a wall `textures/x.wal` that is not there is looked for as
`x.m8` (and `x.m32` on the hardware renderers), a skin or picture named
`.m8`/`.m32` is loaded as one, and a model whose file is an `.fm` (its
first chunk is `header`) is read as the Quake II model its chunks make
(`R_FlexToAlias`, ref_common/r_image_common.c) - one loader, one set of
checks, for both. The software renderer maps an `.m8`'s palette to the
game's. The game's own layout is taken too: its packs are `Htic2-0.pak`,
`Htic2-1.pak` in a directory named `base`; it has no
`pics/colormap.pcx`, so a palette and the software renderer's colour map
are made (`R_SynthPalette`, `R_SynthColormap`); its pictures are an
`.m32` or `.m8` in `pics`, `pics/misc`, `pics/menu` or `pics/icons`, the
console's letters among them; its skies are `pics/skies/<name><side>.m8`.
Its levels and models are larger than Quake II's in places, and the
limits are theirs: 32768 files in a pack, 2 MB of visibility, 2048 frames
and 64 skins in a model. A face with `SURF_TALL_WALL` (0x400) has no
light samples and may be any size: it is drawn unlit, and the software
renderer bounds a face by the light samples it comes to (2048), not by
256 texels. A model or picture asked for by Quake II's name is found by
Heretic II's (`tris.md2` as `tris.fm`, a `.pcx` as `.m8` or `.m32`), so
the client's own names for a player's model and skin find Corvus. A
player's model holds every part a player can carry or wear, each a mesh
node: `R_FlexNodes` says which are drawn (the body, the staff stowed)
until the game sets them for each player. An alias model is given the
memory its header says it needs, not a fixed 2 MB.

Heretic II is seen from behind its player: `cl_thirdperson` (set at
start for `base`) draws the player's own entity at the origin the view
was worked out from, and takes the view back along its own line from
above the player's shoulders as far as the level lets it
(`CL_CalcViewValues`). What is Heretic II's own in the game is in
`game/heretic2/`, used when `h2_active`: Corvus's frames are his model's
(`H2_SetClientFrame`; the ranges are the model's frame names), and he
has none of the marine's weapons. A level's furnishings - its `obj_` and
`light_` classes - are models standing where the level put them
(`H2_SpawnProp`, a table of class, model and the model's own size; a
class with no spawn function is looked for there). Its doors, triggers,
levers and breakables are in `game/heretic2/h2_func.c`: `H2_Spawn` is
asked before the base game's own spawn functions, the pad's A and the
keyboard's E are `+use`, a `message` is a line number of `levelmsg.txt`,
and any new think, touch or use function goes in
`game/savegame/tables/gamefunc_*.h` or a saved game cannot name it. `base` is run by the base game's module
for now: the levels load, furnished, can be walked as Corvus, and their
doors, levers, triggers, pickups, locks and shrines work, and so do his
weapons and offensive spells (`h2_weapon.c`) and seventeen kinds of
monster (`h2_monster.c`: the base game's AI, and a table of what makes
each its own; a new kind goes at the table's end, with its acts in
`game/savegame/tables/gamemmove_list.h`); and so do its leaders
(`h2_leaders`, in the same file: up to three ways each to strike, and
what each is got the better of by) and his defensive spells
(`h2_defense.c`: what outlasts its casting is an entity that belongs to
him). What burns, drips, smokes and hums is entities too
(`h2_effects.c`, and the lights of `h2_props.c`): which effect one has is
a number in the top of its `renderfx` (`h2_fx.h`), never a model of its
own - the largest levels have two of the 255 models left - and
`client/cl_h2fx.c` draws it from the time and the entity's number alone,
with nothing kept from frame to frame. A rope (`h2_rope.c`) moves whoever
hangs on it itself, in place of `Pmove`, with the client's prediction off.
What a shrine gives for a while is
three times in the player's entity (`H2_LIGHT_TIME` and the others). The
levels' scripts (`ds/*.os`, bytecode) and cameras are `h2_script.c`, with
the actors of the scenes in `h2_actors.h`: a script comes from a file, so
every read, jump and index in it is checked, and it runs so many
instructions a frame at most. What they are at is written after a level's
entities, as it is: no pointer goes into `h2_play`. What the player holds and wears is parts of his own model: names of
files there are not (`w_h2staff.md2`, `a_h2armor.md2`), which
`R_FlexFileName` and `R_FlexNodes` make of `players/<model>/tris.fm`. Its items are in `h2_items.c`, put after
the base game's in the item list when Heretic II is played and only then:
a saved game of Quake II counts the items it knows.
A function called with no declaration in sight returns an `int`: the
colour map's pointer came back cut in half that way. CI builds with
`-Werror=implicit-function-declaration`.
Its font has letters with accents where Quake II's has the bright ones:
what makes a letter bright is `Con_Bright`, never 128. A model's skin that
has holes (an `.m32`'s alpha) is mixed with what is there and then drawn
with a depth where it is solid (`alias_holes`, `ref_gl/gl_mesh.c`); a tree is a trunk and, apart, the
moss on it. `dmireswamp` has a fog: who touches a `trigger_fogdensity` has
it in a stat (`STAT_H2_FOG`), the client has it come little by little, and
the hardware renderers draw it over all there is, sky and models too, with
the pieces that Soldier of Fortune's is drawn with (`R_FogLoadAll`), as
`GL_EXP2` in grey. The software renderer has none, nor had the original's.
`tools/rhitest/run.sh` draws the room from a pack of these (`make_pak.py
h2`, and `h2base` in the game's own layout) and holds it to the room's own picture on OpenGL, Vulkan and in
software.

## Soldier of Fortune's files

Its levels are brought to Quake II's version as they are loaded
(`qcommon/bsp46.c`); what they have more, lamps and fogs, goes into
`LUMP_POP` (`bspmore_t`). Its models (`.ghb`) are read by `qcommon/ghoul.c`, one
copy for the game, the client and the renderers; what is put together of
several is a kit (`ghoulkit.c`), and somebody of the people is one as well
(`ghoulpeople.c`: his parts, skins, clothes and weapon, by the names in his
level's model). `ref_common/r_ghoul.c` has a kit's pictures and poses it.

A fog is a part of a level that has a number: its faces are cut to pieces,
and those are drawn once more over what is there, in the
fog's color, each corner as thick as it is from the eye to there
(`ref_common/r_fog.c`, `ref_gl/gl_fog.c`). They lie a little nearer than the
face does, since their corners are not its own. What stands in a fog has one
thickness, by its origin. A face with `SURF_FOG_EDGE` is where one ends and
never drawn. The levels count on it: behind a fog there may be nothing.
`gl_fogmode 2` is without. The software renderer mixes the same pieces over
the picture in 16 bits (`SWR_DrawFogs`). Its figures are not drawn a second
time, which would not cover the same pixels: what was there is kept, and the
fog goes over what they changed (`SWR_FogKeep`, `SWR_FogKept`). Water and
glass are mixed in 16 bits too, and walls lose less of what is dark, as the
palette has little near it; Quake II's picture has to stay as it is.

What is its own in the game is in `game/soldier/`, used when `sof_active`.
A weapon or a person does what a sequence of his model's says, when it says
it (`GhoulKit_Event`), and a step is as long as the model's
(`GhoulKit_Step`). A shot at somebody is tried against his body as it stands
(`GhoulKit_Hit`): it can go past him. Everything somebody may need - sounds,
his weapon as an item and in the hand - is loaded with the level
(`SF_PrecachePerson`), and nothing in play.

Its levels are Quake II's to look at and not to play: a trigger with flag 8
waits for the use key (`SF_USE_KEY`, `SF_PressUse`) and is not touched, a
button and a door are pressed, not walked into (a func_door with flag 128 is
walked into), a door with flag 16 is locked, and a team of doors is worked by
any one of them, whose first may have a name that nothing says. The player is
taller (`pm_sof` in `qcommon/pmove.c`: 40, and 14 crouching, with the eye at
35), which is above what a byte of the player's state has: `SF_EYE_BIAS`.

The panels at the bottom are the client's (`client/cl_sofhud.c`), drawn when the
status bar says `sofhud`, from the player's stats; which weapon and item it is
are numbers there, not pictures. They are quads (`re.DrawQuads`), which every
renderer draws at any size, tinted, and in their own colors. Through a scope
(`STAT_SF_SCOPE`: the player's, or a `func_remote_camera`'s with volume 16)
there is that instead of the outer two, 640 by 480 of the game's own in the
middle of the screen; how near it is comes from the view's width, which
`+weaponextra1` and `+weaponextra2` change (the pad's up and down, that
choose an item otherwise: `+extra1oritem`).

He leans around a corner (`sf_lean.c`: `+leanleft`, `+leanright`, or `+use` and
to a side) while he stands still. His head is an entity of its own then, which
is seen and shot in his place: what hits something asks `SF_Whose` who it was,
and where he sees and shoots from is `SF_Eye`, not his origin and view height.

What its people notice is in `SF_Look` (`sf_people.c`): nobody anything before
the player has been within 800 units of him (`SF_Awake`), a noise only as far as
it is loud (`SF_Heard`: a shot, an impact, a death, a call for help), and the
head of who leans later the darker it is there. `PlayerNoise` is not theirs.
Whom he is after he knows about only while he sees or hears him (`SF_Remembers`):
then he goes to where that was (`SF_Hunt`, by the places in `maps/*.nvb`:
`SF_NextPlace`), waits, looks about after 45 seconds and forgets after 90.
How near he wants him to be, whether he kneels to shoot and how readily he rolls
aside depend on what he fights with (`arm_fights`),
and how often he hits the player on where he is from as well (`place_aims`).
Whom he does not see any more he shoots at where he last did (`SF_Guess`). A limb
that was hit hurts for a while (`moves_limb`), and an arm may lose its weapon.
How somebody dies is `SF_Dying`: by what it was, then by where he was hit; what
he does as he lies there is `SF_DiesOn`.
What voices somebody has is what files his level has (`SF_Voices`); there are none
in the game for calling others or throwing something.
His face is in his skin number (`PERSON_FACE`), next to what he lost: set it with
`SF_Face`. That he blinks, or how open his mouth is, the client adds by its time.
None of them reloads or shoots while he runs: only the player's models have that.

Its levels are run by scripts (`ds/*.os`, `sf_script.c`), which are looked
at once a frame after everything has moved. All that a script is in the
middle of is in `sf_play`, which has no pointer in it and is saved as it is;
what is read from files is found again by its name. What a script has
somebody do is an order (`sf_script.h`) by its number in `sf_acts.c`, and
he goes on with what he was at when he has none left. A script says a line
by its number in `strip/*.sp`, and ends a level by naming the next one and
putting up a menu. One that makes no sense stops, and says where. Who is not
alive to do his has done it (`SF_OrdersEnd`): a script waits for all it told
somebody. An order with 0x100 is to kill its target, which one shot does then;
other shots in a scene are for show and spare who has something to do yet
(`SF_Spared`).

A mission is lost with too many who were not to die: `maxDeadHostages` of
the level, 3 without, and any of the police the player kills
(`SF_FriendLost`, `SF_AllLost`). What a level says of somebody
(`spawnflags`) is in `P_FLAGS`; `spawnflags` itself is cleared.

What is heard of a level is in sets by name (`sound/sound.ams`,
`qcommon/soundsets.c`): of a part of it, of a thing in it, and of a door.
The game says which there are and where (`sf_sound.c`), and the client plays
them on the voices everything else has (`client/snd_sets.c`). Its music
(`sound/music/*.dms`) is there too, decoded as it is played.

What burns, smokes, drips and sparks is an effect (`effects/*.eft`,
`client/cl_eft.c`): emitters, sounds, lights and marks. The game names those
of a level as it starts (`SF_EffectIndex`: they and what they make in turn
are read then, and none later), puts one about an entity
(`modelindex4 == SF_EFFECT_ENTITY`) or has one seen once (`SF_Effect`). They
go a sixtieth of a second at a time, whatever the picture's rate, in room set
aside with the level. A particle is a quad of the scene (`scenequad_t` in
`client/ref.h`, `V_AddQuad`): `R_DrawQuads` in `gl_rmain.c`, `r_quad.c` in
software, where it is mixed in 16 bits and not through the palette.
A shot is one message (`SF_Impact`): what the surface is made of, which is in
its flags from bit 24 on, and the client has the hole, the sound and the dust
of each (`fx_materials`). What the weapon in the hand shows is in its model
(`effect NAME WHERE`), and is told as which event of which sequence
(`TE_SF_HELD`); where a part of a model is `GhoulKit_Bolt` knows, and that is
where a person's shot is seen too.

What a weapon does besides (`BUTTON_ALTATTACK`, the pad's X and the mouse's
right) is a second sequence of its model, `sf_weapons` having what it costs
and what it is. What is thrown, laid down or burns is in `sf_equip.c`, and
what of it a player has is used as Quake II's inventory is. New items go at
the end of `sf_items`: a saved game knows them by their place.

What somebody has lost and where he is hurt is in his skin number
(`PERSON_LOST`, `PERSON_WOUND` in `ghoulkit.h`): his model has a stump for
every end of a limb and wounds over all of it, and `ghoulgore.c` tells by
their names which go with what he wears. Clothes without a stump keep the
limb (armor the arms, a mask the head, a coat or a dress the legs). A limb
that flies is an entity with his model and the limb as its root; so is his
upper half (`HALF_UPPER`), and he is `HALF_LOWER` from then on. It is a
trigger, or it would not be told that it lands. `lock_gorezones`, `lock_sever` and
`lock_blood` leave it all out. What breaks - a pane, a crate, the things in
`sf_breaks` - is one message too (`SF_Chunks`): the client has the pieces
(`client/cl_chunks.c`), in room set aside, and nothing knows of them.

An animal is one of the people (`sf_people`) with jaws or horns for a
weapon: its body says which, and only what differs is asked for by that.
How large a model is is told in 32nds in `modelindex2` (`SF_Resize`), which
has no other use here. Of a mission (`sf_triggers.c`) the world entity has
the state: what is to be read of it, since when, and when a countdown ends.
The screen of what there is to do is put together from
`strip/menu_<level>.sp` as the level is loaded.

Helicopters, tanks and snowcats (`sf_vehicles.c`) do what a script tells
them, one thing after another (`sf_told_t`); what each is at is a
`sf_ride_t` in `sf_play`, saved with it, and new fields of `sf_play` go at
its end, so that older saved games are read. A turret is an entity of its
own, put in its place once a frame after all that may have moved what it is
on (`SF_FollowVehicles`), and the two barrels on it are two more
(`sf_barrel_t`: where each turns, and where it ends); a shot goes where its
barrel looks, which only goes so far up and down. A helicopter's gun and its
crew's heads are such parts too (`SF_LookAt`). Where helicopters may fly is
for all of a level's (`sf_flight_t`), and they need room for their blades
(`SF_Way`). Their models are kits with a size to a piece and a picture for a
material (`kits` in `ghoulkit.c`).

How anybody is heard as he walks, and the player as he jumps, lands, swims and
is hit, is in `sf_steps.c`, not in Quake II's events and voices: a step is
`TE_SF_STEP`, what it was on and how hard, and the client has the sounds of each
material, the dust and the prints (`CL_ParseStep`). Somebody else steps when a
heel that was up is down again (`SF_PersonSteps`). `TE_SF_NOISE` is what is
heard of a shot besides itself. Those sounds are the client's own, so that they
take none of a level's 256, and which of them it is, is `SF_OneOf`'s: a number
drawn for it (`randk`) would change what happens after it. In a scene, what happens near its camera is sent as
well as what happens near the player (`SV_Multicast`).

What the things in a level do is in `sf_things.c` (`sf_things` has what each
is, and whether it can be pushed), what they are in pieces of in `sf_props.c`.
They think only while something is going on (`DOES_...`), and move by
themselves (`SF_ThingMoves`), not as one of the engine's kinds of movement. A
lamp is another model when it is off, or the same without some of its parts:
`kits` in `ghoulkit.c`, whose last column is what is not there. Furniture loses
its pieces one at a time (`sf_furniture.c`): they are its kit's, in that order,
and a bit of the thing's picture number each, from bit 16, says which are gone.
A thing takes
the room its model does, but for those with a beam or a glow (`sf_rooms`) and
those that are in nobody's way (`sf_airy`), in `sf_props.c`. The trains are in `sf_train.c`. The trucks are in `sf_truck.c`: a kit
whose `turns` is set has its frame number say how far its pieces have turned (a
wheel, a globe, a lamp), not which frame it is in. A piece may hang on another
piece (`1:BOLT`), and has that one's frames then.

The skill (`skill`, 0 to 5) is a row of `sf_skills` in `sf_outfit.c`: how
tough they are, how many come, how many saves a level has. 5 is what the
player chose (`sk_toughness`, `sk_spawning`, `sk_saving`, latched, so that
they are saved). Ask `SF_Tough`, 0 to 4, not `skill`. The server asks the
game before it saves (`MaySave`, NULL where there is no limit), and what is
counted of a level (`SF_Count`, a new one last) goes into its saved state;
of the levels before, into `stat_..._base`.

Noise raises an alarm (`sf_alarm.c`; `SF_Alarm` beside `SF_Noise`), and while
it is up more of them come: whom a level's `spawn1` to `spawn3` name, from
the places in its `maps/<name>.nvb` that the player does not see, as often as
the skill and the scripts' `ai_spawnfrequency` have it. They are loaded with
the level, and none come where a level is near the number of entities there
may be. The status bar has it (`STAT_SF_ALARM`); `part`, `meter` and `blink`
draw a part of a picture. What a weapon weighs, and how loud it is, is in
`sf_weapons`.

Guns that nobody holds (`sf_guns.c`) are a base that is hit and parts that
turn on it, each an entity placed by what it is on. Who is not a player hurts
him by `SF_ToPlayer`. A prop's `skin` is the line of its picture's `.ifl`.
Dekker's fight goes by `P_PHASE`: below three quarters of his health he goes to
`func_Dekker_console`, uses `dekkergun1` to `3`, and stands at
`func_Dekker_diehere`.

Each game has its own light (`r_look`, `R_InitLook` in `r_image_common.c`).
Quake II's textures are made twice as bright and its lightmaps are not
touched. Heretic II's and Soldier of Fortune's are not made brighter, nor does
light make them so; their pictures go through the curve the game shipped with
as they are read, and Soldier of Fortune's lightmaps do too. The player's
gamma, brightness and contrast come on top. Soldier of Fortune's figures are
lit, in its colors, by the light where they stand and the three nearest lamps of the level
(`R_GhoulLight`, `R_GhoulShade`); the software renderer draws them in their
own colors into the overlay, as it does walls (`R_PolysetDrawSpansRGB`), with
perspective where a triangle would be off by half a texel without, and
from the palette under water or with the option off. What
of a material shines in those lamps is added over it (`R_GhoulShine`), in
software in 16 bits (`SWR_AddTriangle`), as any surface that is added is. Who
is under `ghoul/enemy/` has a shadow, a small mask that is filled as he is
drawn (`R_ShadowBegin`) and laid on the level's floors under him, each step
its part (`r_floors.h`, `r_floors.c`); the game's own is one flat square. The
player has a body of the level's people too (`SF_Body`), of which he sees no
more than its shadow (`RF_VIEWERMODEL`); it is all worked out from how he
moves, and never saved. The game's own settings turn these off:
`ghl_specular`, `ghl_shadows`, `ghl_player_shadow`. A material with holes
or glass is mixed with what is behind it, in software in 16 bits as well; 255
in an 8-bit picture is a hole, never a color to draw. A model leans as
`AngleVectors` has it, unlike Quake II's on OpenGL. Its
water has no light samples and is as light as what is under it, which is
looked for as the level is loaded (`R_FindWaterLight`).
Both renderers have to agree on all of this: tools/rhitest has the numbers.

Its menus (`client/sofmenu.c`) are its own pages, `menus/x.rmf`: tags that
are laid out once, as a page is opened, on 640x480, and drawn as a scene with
no world over what there is (`RDF_OVER`): quads of which a part of a picture
is seen (`QUAD_PART`; a letter, and a plain area is a point of what is white
in a font), and models before an eye so far away that they keep their size.
What the core has a menu for itself is that one (`Core`), and without the
pages all of it is. Pages and scripts tell each other by console variables
and commands; what the player takes on a mission is `SF_Outfit`'s. A picture
of a menu is neither made brighter nor given mipmaps (`GL_IsLit`).
