# Kinora: notes for agents

A video player for AmigaOS 3.2 on a PiStorm with a Raspberry Pi 4 or CM4 under Emu68, the two
libraries it needs beside `videocodec.library`, and the video libraries it builds and ships
from two submodules. What must not break is here; how it works and why is in
`docs/architecture.md`.

## Docs

`docs/architecture.md` is for whoever changes the design, `README.md` for end users; this file
holds the rules only: no history, no how-it-works.

## Build and validate

- `./build.sh` (or `scripts/docker-build.sh [--target <t>]`): everything in the build
  container, in this order: `external/emu68-common`, `external/videocodec-library`,
  `external/rpivid-codec` (both into `build/video-prefix`), then Kinora. Zero warnings; our
  own code is built with `-Werror`.
- **Releases:** every PR to `main` bumps `project(kinora VERSION ...)` and adds its section to
  `RELEASE-NOTES.md`, written for users (`release-checks.yml` refuses it otherwise). The tag
  `v<version>` on `main` is the user's; `release.yml` then builds the archive without a stamp
  and publishes it with that section. `build.yml` builds, packages and runs the code gates of
  Kinora and both video libraries on every PR and push to `main`.
- **The video libraries' pins:** Kinora's `main` pins each at a tagged release of its `main`
  (their CI tags `v<version>` on merge); a pin on a `dev` commit lives on Kinora's `dev` only.
- `external/videocodec-library` and `external/rpivid-codec` are repositories of their own:
  each its own version, release notes and `AGENTS.md`, its suite (`tests/run.sh`, on this
  build), and CI through `.github/workflows/component-versioning.yml`. Work in them on their
  `dev` branch. Kinora takes `videocodec.h` from their package (`VideoCodec 0.8`), never the
  toolchain image's copy, and ships what they install.
- `./build.sh --package`: `build/package/Kinora-<version>-<stamp>.lha` with the Installer
  script (`installer/Install.in`). The script names its sources from its own drawer
  (`#archive`), ends with its own message and `(exit (quiet))`, and keeps every page within
  ten lines of fifty columns. A file added to the archive needs its line in the script, in
  `installer/ReadMe.in` and in the `package` target. Icons are committed; `dist/icons/`
  regenerates them.
- **Profiles** (docs/architecture.md section 3): the FFmpeg in the three LGPL binaries is laid
  out by the profiles in `profiles/<configuration>/`, made on the hardware by
  `scripts/pgo-train.py round --server <machine>` (the user's to allow: a hardware round).
  Moving FFmpeg, changing a patch, a configuration, a flag of `scripts/build-ffmpeg.sh` or the
  compiler makes them stale, and the build stops (their `STAMP`); train again in the same
  change, or build with `KINORA_CONFIGURE_ARGS=-DKINORA_PGO=OFF` meanwhile, every build, and
  say so. The video libraries' PR gates (`component-versioning.yml`) always build with `OFF`,
  so a new build image does not fail them. A mode set so lasts one build: `scripts/docker-build.sh` puts `KINORA_PGO=USE` and
  `KINORA_TRACE=OFF` back at every configure, before the caller's arguments. A
  codec or container added to a configuration goes into `tests/material/training.sh` and
  `tests/train/test_train.py` too: untrained code is laid out as cold. The host builds in
  `tests/material/make.sh` keep `scripts/build-ffmpeg.sh`'s configurations, or the
  references are another FFmpeg's. `profiles/audio/libavcodec/dca_xll.gcda` stays out on
  purpose: with it, the build image's gcc stops with an internal error in its code hoisting
  for the 68040 (AmigaPorts/m68k-amigaos-gcc#518, fixed upstream after the image's pin).
  `scripts/pgo-train.py merge` writes it again: delete it after every merge until the image has
  the fix.
- `KINORA_CONFIGURE_ARGS="-DKINORA_TRACE=ON -DEMU68_DEBUG_BACKEND=pistorm" ./build.sh`: the
  engine's and the flipper's timings as emu68-common perf slots (`player/engine/trace.h`) on
  Emu68's debug port every 2 s, for emu68-common's `scripts/perf-report.py`, and notes where a
  film's times jump and what the engine's task did before each dropped picture. The backend
  brings emu68-common's perf printer, which the forced `off` leaves out (the link fails
  without it), and makes the video libraries debug builds too: install only the player from
  it. Never for a release; the next build without them is a plain one again. Only `trace.c`
  includes emu68-common's headers: their `struct clock` is another than the film's.
- `tests/run.sh host` after any change to C: the code gates (a kernel-doc comment on every
  function, cyclomatic complexity 10 at most, 15 with an entry and a reason in
  `tests/complexity-allow.txt`), and the units of plain C, built with the host's compiler and
  run: `parsers/`, the engine's skip ladder, demuxer.library's timeline and others, as
  `tests/host/test_units.py` lists them. They stay without an Amiga call or header, and
  without FFmpeg's. It also runs the logic tier (`tests/logic/`, `-m logic`): code that reads the
  device tree, built for the 68k and run under vamos; build first, and have `vamos` and `dtc`.
- No machine address or limit of the Pi's RAM in the code: they come from the device tree,
  through emu68-common, with the node found by its `compatible`. A gate looks for numbers that
  could be a peripheral's address; `address-literals.txt` lists the ones that are none.
- `tests/run.sh hw --server amiga-cm4` after a change to a library, a tool or the player: it
  installs the build in its real places, then runs the libraries' tools and drives Kinora
  through its ARexx port (`-m smoke` for the quick part, `--no-install` to check instead
  of install). A new feature gets an ARexx command if it has none, and a test.
- Hardware runs are the user's to allow. The machines are shared with other sessions: ask
  before any call to an Amiga. Test files go to `RAM:kinora`; run anything that can crash
  detached (`Run >NIL:`), since a crash inside an agent command blocks the agent.
- Outside the suite's fixture, a film played joins Kinora's recent films and keeps its place:
  save `ENVARC:Kinora.prefs` and `ENV:Kinora.prefs` first and put them back after. A film named
  on the command line that has a kept place asks first and waits; ARexx `OPEN` never asks. The
  sound unit in a machine's prefs is its user's: a test that needs another sets it and puts it
  back.
- A decode as fast as it goes (`FilmInfo <film> VIDEO`, more so with `PRI 6`) holds the agent
  off until it ends and starves the SMB file system's handler: bound it with `PACKETS`, and
  never run one at priority 6 on a film read over SMB.
- A film that drops pictures: ARexx `STATISTICS` first; then `FilmInfo <film> PACKETS <n>` for
  the demuxer's times, and `FilmInfo <film> VIDEO FORMAT I420 MD5` for each picture's time as
  the decoder gives it; the trace build (above) for what the engine's task did before each
  drop.

## Rules

1. **Licences by binary.** `Kinora`, `audiocodec.library` and the tools are MPL-2.0.
   `demuxer.library`, `audiocodec/ffmpegaudio.codec` and `videocodec/ffmpegvideo.codec` contain
   FFmpeg; their sources are LGPL-2.1-or-later, our code in them included, and so is patch 0003.
   `demuxer.library` as a whole is LGPL-3.0-or-later: it links AmiSSL's call stubs and compiles
   its and OpenSSL's headers, which are Apache-2.0, and only the LGPL's version 3 admits that
   (`dist/licenses/AmiSSL.txt` carries their notices). A binary that comes to link AmiSSL, or
   any other Apache-2.0 code, goes to version 3 the same way. FFmpeg itself is configured without
   its GPL, version 3 and non-free parts; `scripts/build-ffmpeg.sh` stops if FFmpeg's configure
   says anything else. `Kinora` links FreeType (`external/freetype`) under the FreeType License,
   not its GPL choice: the credit line in `README.md` is what that licence asks for.
2. **The demuxer, the audio decoders and the video decoders never share a binary.** Each
   has its own FFmpeg configuration. None includes another's headers beyond the codec
   numbers.
3. **No FFmpeg type, constant or structure in a public header** (`include/`). A caller
   never sees FFmpeg.
4. **`external/ffmpeg` stays as upstream tagged it.** Changes are patches in `patches/`,
   applied to the build tree's copy.
5. **Public structures start with `Size` and grow only at the end**; new functions go at
   the end of the SFD. Times are `VCTime` (microseconds).
6. **One version for the repository**, in the root `CMakeLists.txt`.
7. **FFmpeg has one caller at a time.** Every call into it sits between `FFMPEG_ENTER()`
   and `ffmpeg_leave()` (`ffmpeg/amiga_library.h`); a variable set after `FFMPEG_ENTER()`
   and read after `ffmpeg_leave()` is `volatile`.
8. **Nothing is printed from a library.** FFmpeg's log level is `AV_LOG_QUIET`.
9. **A caller of the libraries is a Process**: they read through dos.library in the
   caller's context.
10. **Functions carry kernel-doc comments**; register arguments are written `asm("a0")`.
    Code style as in the driver stack (tabs, braces on their own lines, full names,
    declarations at first use, every structure field commented).

## Invariants

### The libraries that carry FFmpeg

- libnix's library start-up (`-ramiga-lib`) gives the resident tag and the standard
  vectors only. `ffmpeg/amiga_library.c` defines `SysBase` and the heads of libnix's
  lists, opens the libraries on libnix's list, runs its init functions by priority at
  init and its exit functions at expunge. Its object goes first in the link.
- That start-up's resident tag says version 0 whatever `LibVersion` says, and the loader
  refuses an `OpenLibrary()` for a higher version before the library's init runs.
  `kinora_libnix_library()` (`ffmpeg/CMakeLists.txt`) links such a library and runs
  `scripts/romtag-version.py` after the link, which writes `KINORA_VERSION` into the tag;
  `tests/gates/test_romtag.py` checks the built libraries. A new libnix library uses that
  function, not `-ramiga-lib` by hand.
- The heads of libnix's lists are made in assembly and declared without a size. As C arrays
  of one zero word the compiler took the lists for empty, no init function ran, and the
  first `malloc()` hung. The exit list has its own end word (`.list___EXIT_LIST__end`): the
  linker sorts the function table between the exit and the init list.
- An entry of libnix's library list is the base variable itself (-1 until opened) and the
  name. Writing through it as a pointer crashed the machine once.
- `exit()` and `abort()` land in the `setjmp()` of `FFMPEG_ENTER()` and fail the call.
- The function table is one array in the `.list___FuncTable__` section, in the SFD's
  order, ended by -1.

### audiocodec.library and ffmpegaudio.codec

- The frontend is freestanding: no C library, no globals, no writable section; the bases it
  calls come from its library base. It parses tags and forwards; decoding, converting and
  mixing down are the backend's.
- A backend never sees a tag and fills no `ACCodecInfo.Backend`.
- `ffmpegaudio.codec` copies every packet into FFmpeg's own padded memory before decoding.
- Samples leave the backend interleaved, signed, in the WAVE channel order.
- A mix down is never scaled down: libswresample writes floats with `rematrix_maxval` at
  its largest, and the AC-3 decoders get `normalize_downmix` 0 (patch 0002). The backend
  bends mixed samples that pass full scale (`sample_limit()`) and only cuts the others.
  libswresample mixes only what the decoder leaves (user).

### Kinora (player/)

- Three tasks: the front (window), the engine, the audio output. The front only sends the
  engine commands (`engine.h`); nothing of the engine's is touched from outside its task.
- A process's own port (`pr_MsgPort`) is dos.library's. The engine and the audio task take
  only their start message there, the rest on a port of their own: a command arriving while
  the engine read the file, and an end message while AHI read its prefs in the audio task,
  ended in "Unexpected packet received".
- The reader task (`engine_reader_process.c`) makes every `demuxer.library` call that can wait: the
  open, the reads, the moves, the releases, the close. The engine's task makes only
  `DMX_GetInfo()`, `DMX_GetStream()`, `DMX_GetChapter()` and `DMX_SelectStreams()`, which the
  library answers at once, and gives packets back with `reader_take()`: the library serves one
  caller at a time, so a release of the engine's own would wait as long as a read does.
- The engine writes a job for the reader and signals it inside the same `queue_lock`; the
  reader clears the signals where it looks at the jobs. Otherwise a late signal would break
  the reader's next read for nothing.
- The engine never waits inside a pass: it sleeps on its commands, the video decoder's
  signal, the audio output's "room again", the reader's "packets read" and its timer.
- The engine draws into the front's window: the front takes the box away
  (`engine_place(engine, NULL)`) before the window closes.
- A requester the front puts up of its own accord (a film that failed, About: `gui_requester.c`) is
  served from the event loop, never waited in: ARexx scripts and the suite drive Kinora
  while it is up.
- Going from a screen's imported parts back to the decoder's own frames needs
  `VCA_OutputCount` with the geometry change (videocodec.library 0.6): without it the
  decoder waits for imports for good.
- Another track, another sound unit, or another place for a film that stands still: the
  engine starts again from where the film is (`film_reseek()`), since the decoders cannot take
  such a change in passing.
- FreeType's memory comes from exec.library (`subtitles_font.c`), not from libnix's
  `malloc()`: the engine's task and the front's cannot share that one, nor its stdio. The font
  file and a subtitle file are read in the engine's task (`player/file_read.c`: dos.library and
  exec.library alone), and the front names the font by its whole path: the engine's process has
  no `PROGDIR:`.
- A change of the picture's place or shape for a film that stands still: flush first
  (`film_reseek()`), then tell the decoder its new frames. The other order ended in a decoder
  error.
- The window's `VC_SetAttrsTags()` always names its destination rectangle: the session
  keeps a screen's rectangle otherwise, and refuses the smaller frame.
- The statistics panel's lines (`stats_write()` without `inside`) stay under about 90
  characters: a panel wider than the picture is not drawn at all (`subtitles_panel.c`), and a
  window of 640 pixels draws it at its smallest size. What is for looking into the engine
  goes behind them, into ARexx `STATISTICS` only. The codecs' names come from the libraries
  (`VCA_BackendName`, `VCA_ConverterName`, `ACA_BackendName`), never from Kinora's own guess.
- The audio task runs at priority 10, above what AmiKit's Executive re-prioritises. The
  engine runs at 1, below `ahi.device`'s unit process (2): held up by the engine's work,
  AHI stops playing linked writes for good. Do not raise it. The reader task runs one below
  the engine, the flipper one above it: below it, VideoCore.card's poll for the blank's first line misses and flips
  take refreshes more. Under Executive the engine and the flipper keep their priorities
  only with `TASK Kinora* NOSCHEDULE` in `S:Executive.prefs` (README); without it full
  screen drops twice the pictures.

### ffmpegvideo.codec (videocodec-ffmpeg/, docs/architecture.md section 14)

- A library's name is how Exec finds one loaded: the two backends are `ffmpegaudio.codec` and
  `ffmpegvideo.codec`, never one name in two drawers.
- One process a session, one priority below the client's task, named after it with
  " decoder" behind (Executive's `Kinora*` covers it). The client's calls never wait for a
  picture and never take FFmpeg's lock; only the process, the open and the close do. The
  process may take a session's lock while it holds FFmpeg's, never the other way round. The
  close stops the process before it takes FFmpeg's lock.
- A frame is free when FFmpeg's buffer reference is gone and the client released it; the
  process waits for one in `get_buffer2`, and a flush or a close ends that wait. A frame set
  replaced by a new size goes when its last frame is free.
- A packet goes back to the client when the process takes it, before the decode: that is
  what holds the client to the decoder's pace.
- A flush moves the generation on; a picture of an older one is dropped when it comes out.
- In a profile-generating build the function table ends with `KINORA_PGO_DUMP_ENTRY`
  within its last line, as in `demuxer.library` and `ffmpegaudio.codec`; `PgoDump` finds the call
  after the SFD's functions.

### demuxer.library

- FFmpeg reads only through `demuxer_io.c`: a file by `demuxer_file.c`, which alone decides
  how a position is reached (the 64-bit packets, `Seek()`, steps forward, reading through), and
  a source opened by URL through its ring (`demuxer_net.h`).
- The network side (architecture 4.1): `net_context.h` comes first (gcc `-include`) in
  `demuxer_net_process.c` and in every libcurl file, so `bsdsocket.library`'s calls and
  `errno` are the network process's own. Nothing there names `SocketBase` or libnix's
  `errno`, and libnix's `-lsocket` is never linked: its constructor puts a base of its own in
  `SocketBase` and its calls take libnix's descriptors (given curl's, it crashed the CM4).
- curl never runs without AmiSSL: built for it, curl calls OpenSSL from its global start, for
  random numbers and from every handle's cleanup. A process that cannot join AmiSSL fails
  with `DMXNE_AMISSL` before `curl_global_init()`.
- Both sides of a channel's ring take the channel's lock; the reader waits only in `net_wait()`,
  without it. The process calls into curl (`curl_easy_pause()` above all, which brings held bytes
  back into the write callback) with the lock let go. The session's lock and a channel's are
  never held together.
- `parsers/` (the ICY layer, playlists, UTF-8) is plain C with no Amiga call and no Amiga header:
  the library and the player link it, and the host tests build it with the host's compiler. A
  parser takes its input in pieces of any size (the tests cut it at every one).
- Titles and subtitles are UTF-8 everywhere but on the screen and in ARexx's answers, which get
  ISO-8859-1 (`utf8_to_latin1()`). Only `parsers/utf8.c` takes UTF-8 apart, and a text of unknown
  origin goes through its `utf8_from_text()`, which also cuts between characters.
- An ICY title is the source's only when a packet from its place on is read (`net_title_at()`
  with the packet's `pos`): taken when it comes into the ring, it would show a megabyte early.
- `hls_file_open()` (`demuxer_hls.c`), FFmpeg's `io_open` callback, answers `hls` alone, never
  writes, and opens a path only for a playlist from a disk: one that came over the network names
  no file of this machine's.
- A source opens every address in its one session (`net_session_open()`, `net_open()`): the
  address itself, the playlists on the way to it, HLS's segments; a playlist from a disk starts
  the session at the first address it names. Channels are closed before their session: the
  process ends with it and frees them all.
- libcurl is built by its own CMake as an external project of `demuxer/CMakeLists.txt`, its
  options there. Its checks link against clib2's `net` on AmigaOS: an empty one in the build
  tree stands in, for the checks only.
- H.264 and H.265 packets and their configuration leave the library as Annex-B byte
  streams, whatever the container holds.
- A packet's memory is FFmpeg's until `DMX_ReleasePacket()`.
- MPEG-4 Part 2 goes through `mpeg4_unpack_bframes`, H.264 and H.265 held as NAL units
  through the Annex-B filters (`filter_name()` in `demuxer_packets.c`);
  `tests/material/pkdump.c` applies the same, or the video references stop matching.
- Every video packet leaves with the time its picture is shown. MPEG-1, MPEG-2 and MPEG-4
  Part 2 packets pass through `demuxer_order.c` after their filter: times given in decode
  order are put in display order a run at a time, and the packets before a stream's first
  I-picture after the open or a move, and the B-pictures right after it, are dropped.
  `pkdump.c` does not drop them: test material starts with an I-picture and a reference
  after it, or the host's references count pictures the Amiga never gets.
- Every container but AVI reads with `AVFMT_FLAG_GENPTS`: AVI's times are frame numbers,
  which `demuxer_order.c` reads as they are.
- A live source's packets pass `demuxer_timeline.c` before their filter: a time that jumps
  more than 10 s, from its own stream and from the others, shifts every later packet to run
  on. A source's per-stream arrays cover the streams the open found (`streams_made`): FFmpeg
  adds streams while it reads a transport stream or HLS, and loops over `nb_streams` would run
  past those arrays.
- A container added to `--enable-demuxer` in `scripts/build-ffmpeg.sh` also needs its
  extensions in `FILM_PATTERN` (`player/gui/gui_ask.c`) and in the README's table: FFmpeg's own
  extension lists cannot stand in (MPEG-TS has none, MP4's names still pictures). The
  pattern holds the playlist files' too (`.pls`, `.m3u`, `.m3u8`), which the front opens
  itself (`gui_playlist.c`).
