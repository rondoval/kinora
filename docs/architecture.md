# Kinora: architecture

Kinora is a video player for AmigaOS 3.2 on a PiStorm with a Raspberry Pi 4 or CM4 under Emu68.
It looks and works like Media Player Classic: one window with the picture above a row of simple
playback controls, and everything else in the menus. The Pi decodes the video, through
`videocodec.library`. Kinora adds what that library does not have: reading container files,
decoding sound, keeping sound and picture together, subtitles, and the user interface.

This document says how Kinora is built and why, at the level of its parts, tasks and data
paths; the source files say the rest. What a user sees is in the [README](../README.md).

## 1. What it plays

- **Machines:** the Pi 4 and the CM4, where everything is tested; the Pi 3 with H.264 only,
  untested for want of one. Machines without `videocodec.library` are out of scope for good.
- **Files:** local ones, and those on the network through smb2fs. Matroska and WebM, MP4 and
  QuickTime, MPEG transport and programme streams (VCD and DVD files), AVI; MP3, AAC (ADTS), Ogg
  (Vorbis, Opus) and FLAC sound files. Playlist files (`.pls`, `.m3u`, `.m3u8`) put their
  entries in the playlist (11).
- **Over the network:** films over HTTP and HTTPS, and internet radio (Icecast, SHOUTcast) with
  its station's name and the title playing; a playlist an address answers with (a radio's
  link, a TV channel list) puts its entries in the playlist, by their titles (4.1, 6.6).
  HLS, recorded and live, in transport stream or fragmented MP4 segments, an audio rendition of
  its own too; of a master playlist's variants the one that fits the screen and the decoders
  (4.2).
- **Video:** H.264 and H.265, decoded by the Pi's hardware. What the hardware does not decode
  is refused with a plain message, not shown wrongly: 10-bit H.264 and H.264 above 1080p.
  10-bit H.265 plays, up to 4K, without tone mapping, so HDR
  material looks washed out; on a Pi 4 the 68k narrows each of its pictures to 8 bits, which a 4K
  film's rate may not survive. MPEG-1, MPEG-2, MPEG-4 Part 2 (Xvid, DivX), MS-MPEG4 (DivX 3),
  H.263 and Theora are decoded by FFmpeg on the 68k (section 14), up to 1920×1088; standard
  definition keeps up, larger pictures as far as the CPU allows. Interlaced pictures are
  shown as they are, combed.
- **Sound:** AAC (LC, HE, HE v2, also LATM), AC-3, E-AC-3, DTS, MP3, MP2, Opus, Vorbis, FLAC,
  TrueHD, PCM, a DVD's LPCM, IMA and Microsoft ADPCM, A-law and µ-law, decoded by FFmpeg on the
  68k and played through AHI in stereo or 7.1.
- **Subtitles:** text, from the film's streams (SubRip, ASS events, MP4 timed text) or from a
  SubRip file.
- **YouTube** is out of scope for good: its pages and signatures change too often to follow.

## 2. Parts

```mermaid
flowchart TD
    subgraph player["Kinora (MPL-2.0)"]
        gui["GUI task"] <--> engine["engine task"]
        engine --> audio["audio task"]
        engine --> display["display"]
    end
    engine -- "file" --> demuxer["demuxer.library<br/>FFmpeg libavformat<br/>(LGPL)"]
    demuxer -- "packets" --> engine
    engine -- "audio packets" --> audiocodec["audiocodec.library<br/>(MPL-2.0)"]
    audiocodec --> ffcodec["LIBS:audiocodec/ffmpegaudio.codec<br/>FFmpeg audio decoders<br/>(LGPL)"]
    audiocodec -- "PCM" --> engine
    engine -- "video packets" --> videocodec["videocodec.library"]
    videocodec --> videocore["videocore.codec<br/>H.264"]
    videocodec --> rpivid["rpivid.codec<br/>H.265"]
    videocodec --> ffvideo["LIBS:videocodec/ffmpegvideo.codec<br/>FFmpeg video decoders<br/>(LGPL)"]
    videocodec -- "pictures" --> display
    audio --> ahi["AHI"]
```

| Binary | Job | Licence |
|---|---|---|
| `Kinora` | Engine, GUI, subtitle parsing and drawing | MPL-2.0 |
| `LIBS:demuxer.library` | Reads container files; our API over FFmpeg's libavformat | LGPL-2.1-or-later |
| `LIBS:audiocodec.library` | Audio decode sessions; finds backends in a drawer | MPL-2.0 |
| `LIBS:audiocodec/ffmpegaudio.codec` | The audio decoders of FFmpeg's libavcodec | LGPL-2.1-or-later |
| `LIBS:videocodec/ffmpegvideo.codec` | The video decoders of FFmpeg's libavcodec, a backend of `videocodec.library` | LGPL-2.1-or-later |

**One `ffmpegaudio.codec`, not one per codec.** A backend lists a row per codec, so a program
already picks codecs one by one. Splitting the binary would buy nothing in licence (all rows
are LGPL) and would cost size: the decoders share most of what they are made of (bit readers,
the transforms, the float routines, libavutil, the C library), 360 KB or more that every
per-codec binary would carry again, eleven times over. A second, different decoder for one
codec would come as its own backend beside this one; nothing in the API changes.

Rules that hold the parts apart:

- The demuxer, the audio decoders and the video decoders never share a binary. Each of the
  three FFmpeg binaries is built from the same pinned source with its own configuration.
- No FFmpeg type, constant or structure appears in a public header. An FFmpeg update changes
  nothing for a caller.
- The demuxer hands out packets; it decodes nothing. The player passes video packets to
  `videocodec.library` and audio packets to `audiocodec.library`.
- Subtitle packets are parsed and drawn by the player.
- FFmpeg is configured without its GPL and non-free parts. Its source, our patches and the
  build script are published with each release, which together with the separate, replaceable
  binaries meets the LGPL.

What the switches we leave off would add, from FFmpeg 9.0.2's `configure`. Kinora uses none of
it, so nothing is given up.

`--enable-gpl` (the result becomes GPL):

| Part | What it is |
|---|---|
| x264, x265, Xvid | H.264, H.265 and MPEG-4 encoders |
| xavs, xavs2, davs2 | Encoders and a decoder for the Chinese AVS video standards |
| libcdio | Reads audio CDs |
| libdvdnav, libdvdread | Read and navigate DVDs |
| vid.stab | Video stabilisation filter |
| Rubber Band | Audio time-stretch and pitch filter |
| frei0r | Video effect plug-ins |
| AviSynth | Reads AviSynth scripts as input |
| 32 video filters | Denoisers, deinterlacers, logo removal, `eq`, `stereo3d` and the like |

`--enable-nonfree` (the result may not be redistributed):

| Part | What it is |
|---|---|
| FDK AAC | Fraunhofer's AAC encoder and decoder |
| libmpeghdec | MPEG-H 3D audio decoder |
| DeckLink | Blackmagic capture and playback cards |
| CUDA | Filters on Nvidia graphics cards |

`--enable-version3` (the licence becomes LGPL 3):

| Part | What it is |
|---|---|
| OpenCORE AMR, VisualOn AMR-WB | AMR speech codecs |
| GMP | Big-number maths, for RTMP encryption |
| mbedTLS | TLS for network streams |
| libaribb24 | Japanese broadcast captions |
| lensfun | Lens-correction filter |
| Rockchip MPP | Hardware codecs of Rockchip boards |

We build no filters and link no external library. FFmpeg's own AAC decoder, the one we use, is
LGPL; FDK AAC is only an alternative to it.

## 3. FFmpeg on the Amiga

FFmpeg 9.0.2 is a pinned submodule, never modified. The build copies it, applies our patches to
the copy, and builds each configuration with FFmpeg's own configure and make inside the shared
build container.

What the build needs:

- `--host-cc=m68k-amigaos-gcc`: FFmpeg's configure insists on a host compiler, but with these
  options the build never runs one, so naming the cross compiler satisfies it;
- `--disable-everything`, no threads, no assembly (`--disable-asm --disable-inline-asm`), no
  network, `--target-os=none`;
- five patches: static alignment capped at 4 bytes, which is all Amiga hunk objects give; an
  option of the AC-3 and E-AC-3 decoders, `normalize_downmix` (on by default, as upstream), that
  leaves a mix down at its sources' levels (section 5); IDCTs laid out for Emu68
  (`libavcodec/m68k/`, section 14); and two in `hls.c` (4.2): the protocol of an address it opens
  taken from the address's text under a caller's `io_open`, and its streams parsed for their
  headers, which gives their sizes without decoders;
- gcc's incompatible-pointer error turned back into a warning (`int32_t` is `long` here);
- prototypes for `mkstemp` and `usleep`;
- gcc's `libatomic`, for the 4-byte atomics the compiler does not make inline;
- `HAVE_USLEEP` set in `config.h` after configure, whose test the `usleep` prototype fails:
  without it `av_usleep()` returns at once, and HLS's wait for a live playlist's next version
  spins at full speed. libnix's `usleep()` waits on the caller's process port, as `Delay()` does.

What shapes the libraries:

- **One task at a time.** A thread-less FFmpeg must not be entered by two tasks at once. Each
  FFmpeg binary takes one semaphore around every call into FFmpeg, and libatomic's calls run
  under `Forbid()`.
- **FFmpeg inside a shared library.** libnix's library start-up gives the resident tag and the
  standard vectors, nothing else. What a program's start-up code would do, the library does
  itself: it defines `SysBase` and the heads of libnix's init, exit and library lists, opens
  the libraries on that list (dos, locale, utility, mathieeedoubtrans), runs the init functions
  by priority when it is loaded and the exit functions when it is expunged, and supplies
  `exit()` and `abort()`, which return to the library's entry and fail the call. The start-up's
  resident tag has a fixed version of 0, and the loader compares the version a caller asks for
  with the tag's before the library's init runs; the build writes the library's version into
  the tag after the link (`scripts/romtag-version.py`).
- **libnix stays.** FFmpeg calls about a hundred C library functions: some thirty of maths, the
  string and memory ones, `snprintf`/`vsnprintf`/`sscanf`, the `strto*` family, `qsort`, time
  conversion, `malloc`, and a little stdio and POSIX file I/O through its logging and file
  helpers. Replacing only the four parts of libnix that need start-up code (`malloc`, stdio,
  the file calls, `clock()`) would be a day or two of work, a whole C library of our own one
  to two weeks and again in part at every FFmpeg update, for no saving in size: libnix and its
  maths are 50 KB of each binary.
- **But not libnix's memory copies.** Its `memcpy()` calls Exec's `CopyMem()` through the
  library vector for every copy. Every library that carries FFmpeg links emu68-common's
  `memcpy`, `memmove` and `memset` instead, as objects ahead of every library: made for the
  Emu68 JIT (longword loops for short copies, 64-byte `movem.l` blocks for long ones, branches
  that keep a translated block whole) and measured there.
- **Emu68's multiply.** Emu68 before upstream commit `7384501` computes a 32-bit multiply
  followed by a register-count shift wrongly, which stops five of the audio decoders from
  opening. The README names the build needed; the libraries do not test for the fault.
- **The demuxers know less without decoders.** FFmpeg warns "unspecified frame size" for MP3
  in Matroska, for one. What the player needs was there in every file tried, and the audio
  decoder's first frame is the authority on the format in any case.

How it is compiled, for Emu68. Emu68 translates the 68k code into ARM code in units, and a
unit is translated along the path it predicts at each conditional branch: a short backward
branch taken, every other branch not taken. The other path leaves the unit, and leaving costs
far more than the instructions do. So what costs is the number of 68k instructions and of
taken forward branches, not cycles, and the hot path must be the one that falls through.

- **-O3**, not `--enable-small`: 15 to 25 % faster on video, a little on sound.
- **Misaligned reads** (`-mno-strict-align`, and `HAVE_FAST_UNALIGNED` and `HAVE_FAST_CLZ` set
  in FFmpeg's `config.h` after configure, which sets neither for m68k): gcc's m68k backend
  assumes strict alignment, and every bitstream refill and motion-compensation read was put
  together a byte at a time. 6 to 17 % on video.
- **Branchless clamps** (`ffmpeg/branchless_clip.h`, forced in ahead of every FFmpeg file;
  `libavutil/common.h` defines its own only where these are absent, so FFmpeg's source is
  untouched): FFmpeg's `av_clip_uint8()` and its kind compile to "compare, branch forward when
  in range", which left the unit once a pixel. 12 % on MPEG-4, 21 % on MPEG-2.
- **Profile-guided layout.** gcc lays each branch out by counts measured on the Amiga, so the
  common path falls through: another 15 to 28 % on video, 8 to 15 % on sound, 17 to 25 % on
  the demuxer, and a smaller binary. How the profiles are made follows.

Profile-guided builds. A build knob, `KINORA_PGO`, takes `OFF`, `GENERATE` or `USE` (the
default):

- `GENERATE` builds FFmpeg in each of the three binaries with `-fprofile-arcs`. libgcov's own
  writer finds no file under libnix and says nothing, so each library keeps the records itself
  (`ffmpeg/pgo_dump.c`: its own `__gcov_init()`, `__gcov_info_to_gcda()` for the writing, and a
  stub `__gcov_read_counter()` that keeps libgcov's file code out of the link) and writes them
  as one stream through a private call after its public ones, which the `PgoDump` tool makes
  from the training rig's process: never in an expunge, under `Forbid()`. The profiling code
  registers itself through constructors, which a library runs only with libnix's constructor
  lists in it and libnix's runner linked (`-u ___initcpp`); only a program's start-up brings
  them otherwise.
- **The training round** runs on the hardware: the instrumented binaries in their places, the
  rigs (`FilmInfo` reading every packet, decoding the sound, decoding the video) over training
  material made from parts of Tears of Steel (CC-BY) that the tests never use, and `PgoDump`
  for each binary. The host merges the streams (`gcov-tool merge-stream`) into `.gcda` files,
  kept in the repository under `profiles/<configuration>/`, with a stamp of what they were made
  from: the FFmpeg commit, the patches, the flags, the compiler's commit (the build image
  records it in its toolchain's `etc/SOURCES`).
- `USE` copies them beside the objects and compiles with `-fbranch-probabilities`. A profile
  belongs to one FFmpeg source, set of flags and compiler: gcc checks each function's file,
  line and shape against it and stops the build at a mismatch, and the build stops before that
  when the stamp differs. Moving FFmpeg, changing a patch, a flag or the compiler means
  training again, a hardware round, or building with `OFF` meanwhile. Code no training reached
  is laid out as cold (Theora untrained: 10 % slower than without a profile), so every codec
  and container offered is in the training.
- The instrumented and the profile-guided builds compile the same files at the same paths,
  line for line, so the generate build's extras (the private call, the writer) are in files of
  their own and in a macro within a line, never an extra line of a file both compile.

Sizes and costs, measured on the CM4:

| What | Measured |
|---|---|
| `demuxer.library` | 1.36 MB with AVI and programme streams (868 KB as `--enable-small` built it, before them; 1.76 MB at -O3 without a profile) |
| `ffmpegaudio.codec` | 1.53 MB with ADPCM, A-law, µ-law and LPCM (1074 KB as `--enable-small` built it, before them), 1.6 MB of zeroed memory |
| `ffmpegvideo.codec` | 2.1 MB with H.264 (0.92 MB before it; 1.04 MB at -O3 without a profile) |
| In each | some 300 KB of FFmpeg (libavutil, the core of libavcodec) and 49 KB of C library, the price of keeping the three apart |
| Sound decoding | Stereo AAC 2 %, 5.1 AC-3 or E-AC-3 6 to 7 %, 5.1 DTS 14 % of the CPU; DTS-HD MA with its lossless part 24 % on the PI4 |
| Accuracy | Decoded sound equals the host's decode of the same source to within one step |

The audio decoders' zeroed memory is mostly cosine tables (about 1 MB) for the transforms that
AAC, AC-3, E-AC-3, DTS, Opus and Vorbis are built on: one table per transform size up to 131072
points, in float, double and 32-bit fixed point. They take no room in the file and are filled
in when a decoder first uses a size. The other 0.6 MB are the decoders' own tables, filled the
same way.

## 4. `demuxer.library`

Opens a file, or one over HTTP or HTTPS (4.1), describes its streams, and returns its packets in
file order, each stream's in the order it is decoded.

```c
struct DMXSource *DMX_OpenTagList(struct TagItem *tags);   /* DMXA_FileName or DMXA_URL */
VOID  DMX_Close(struct DMXSource *source);
LONG  DMX_GetInfo(struct DMXSource *source, struct DMXInfo *info);
LONG  DMX_GetStream(struct DMXSource *source, ULONG index, struct DMXStream *stream);
LONG  DMX_SelectStreams(struct DMXSource *source, ULONG mask);
LONG  DMX_ReadPacket(struct DMXSource *source, struct DMXPacket *packet);
VOID  DMX_ReleasePacket(struct DMXSource *source, struct DMXPacket *packet);
LONG  DMX_Seek(struct DMXSource *source, const VCTime *time, ULONG flags);
LONG  DMX_GetChapter(struct DMXSource *source, ULONG index, struct DMXChapter *chapter);
```

- **Containers:** Matroska and WebM, MP4 and QuickTime, MPEG transport streams, MPEG programme
  streams (FFmpeg's `mpeg`: VCD and DVD files, `.mpg`, `.vob`) and AVI (OpenDML's large files
  too). A programme stream names its video by a stream number only, so FFmpeg finds the codec by
  probing the first bytes with the raw demuxers `mpegvideo` and `m4v`; they are in the
  configuration for that, and open lone MPEG-1, MPEG-2 and MPEG-4 video files as well. AVI keeps
  its index at the file's end, read at the open; a file whose streams are not interleaved is read
  by the index, the reader seeking back and forth between them.
- **Sound files,** the ways a radio's stream comes, which open from a disk too: MP3 (`mp3`), AAC
  in ADTS (`aac`), Ogg with Vorbis, Opus or FLAC (`ogg`, chained links too), FLAC (`flac`). AAC
  in ADTS says no channels at the open, and for HE-AAC half the sample rate (its header does not
  tell HE-AAC from plain AAC, and the library holds no decoder to ask): the decoder finds them
  in the first frame. A frame's length is right either way, half the rate with half the samples,
  and patch 0008 has the parser give it, as it does AC-3's: the packets of an AAC file or radio
  have their times from it, and so have those a transport stream leaves untimed.
- **Titles:** `DMXInfo` names the station (`Name`) and what plays (`Title`, "artist - title"
  from the tags, UTF-8), and counts the title's changes (`TitleCount`); the first packet read
  after a change is marked `DMXPF_InfoChanged`, and `DMX_GetInfo()` then says the new one. A
  file's title is its tags'; an Ogg stream's changes with each chained link's comments, which
  FFmpeg flags as metadata updated; a radio's comes from ICY (4.1) and wins over the tags.
- **Structures** begin with a `Size` field and grow only at the end, as in
  `videocodec.library`.
- **Times** are `VCTime` (microseconds, 64-bit), so a packet's time passes to the decoder
  unchanged. They count from the film's start: a transport stream cut from a broadcast, a DVD's
  later `.vob` or an HLS film starts anywhere, at hours even, and its length alone would not say
  where in it a time is. Chapters and `DMX_Seek()` count the same way. The start is FFmpeg's
  `start_time`, taken for the formats whose times may start anywhere (`AVFMT_TS_DISCONT`). Other
  containers count from 0 themselves, and without a decoder FFmpeg may miss the start of a
  Matroska video and name its sound's.
- **A stream** carries its kind (video, audio, subtitle), a codec number, the FourCC, the
  language and title, the codec configuration bytes, and per kind: picture size, pixel aspect
  and frame rate, or sample rate, channels, bits and the coded block's size (`BlockAlign`,
  which ADPCM needs).
- **Codec numbers.** Video uses `videocodec.library`'s `VCC_*`; audio uses `ACC_*` from
  `audiocodec.library`; subtitles use `DMXS_*` of our own. The demuxer includes those two
  headers and links neither library.
- **Video packets come out ready for the decoder:** H.264 and H.265 as Annex B, with the
  configuration either in the stream or as the stream's configuration bytes, whichever
  `videocodec.library` documents for that codec. MPEG-4 Part 2 comes a picture a packet, its
  packed B-pictures (DivX's and Xvid's way in AVI, kept by Matroska's VfW mode) unpacked, and
  MPEG-1 and MPEG-2 in transport and programme streams are cut into pictures by FFmpeg's
  parser. FFmpeg's bitstream filters do the conversion inside the library, so the player has
  no codec-specific code.
- **A video packet's time is when its picture is shown,** and the decoders hand it on with the
  picture, so the engine shows each at its time whatever the container. Three things make it
  so:
  - A packet the file gives no presentation time has the decode time of the stream's next
    reference picture, MPEG's own rule (FFmpeg's `AVFMT_FLAG_GENPTS`): transport and programme
    streams time their pictures only now and then. Not in AVI, whose times are frame numbers.
    FFmpeg follows the rule only for a stream it knows to be decoded a picture late, which it
    learns by decoding, and the library has no video decoders: patch 0006 has the parser say so
    at an MPEG-1 sequence header, as MPEG-2's sequence extension did already. Without it, an
    untimed picture of an MPEG-1 stream without B-pictures took its own decode time, the time of
    the picture before it.
  - MPEG-1, MPEG-2 and MPEG-4 Part 2 send a B-picture after both its references and show it
    before the later one. Where the times come in decode order (AVI's frame numbers, Matroska
    made from AVI or by libxvid, the B-picture DivX packs beside a P-picture), they are put in
    the order the pictures are shown (`demuxer_order.c`): a stream's reference picture is held
    with what follows it until the next reference comes, a run, and when a B-picture of the run
    is later than its reference, the run's times are rotated by one, the B-pictures taking the
    earlier ones. A run whose B-pictures come earlier is as the file says, so no other file is
    changed. The picture's type is read from its header (MPEG-4's VOP, MPEG-1's and MPEG-2's
    picture header). Such a stream's packets come a run at a time, a few behind the others.
  - A programme stream marks no key frame: I-pictures are marked here. With the packets before
    the first one (below), the B-pictures between it and the next reference are dropped, which
    in an open group of pictures are decoded from a picture before the move.

  H.264 in AVI keeps AVI's times: its reordering goes deeper than one step, and with B-pictures
  its pictures would come out of order (rare in AVI). Encoders that write their delay into the
  file as empty frames (libxvid through ffmpeg) leave a gap of that many frames after the first
  picture.
- **A packet** has data, length, stream index, presentation and decode time, duration, and flags
  (key frame, corrupt). Its memory belongs to the library until released.
- **`DMX_Seek`** goes to the key frame at or before the time; the answer names the time it
  reached. Transport and programme streams have no index: FFmpeg's move goes by their times and
  lands between key frames. So the library looks for the key frame itself (`demuxer_move.c`): it
  lands a second before the time, reads up to the time, and goes to the last key frame it
  passed; if it passed none, it tries from 4 s and then from 16 s before. TV channels and DVDs
  have one every second or two, so a move reads a second or two of the film more. The film's
  start is found by its position: FFmpeg goes by decode times, the first picture is decoded
  before the time it is shown, and a move to the start landed behind it. A stream without a key
  frame in those 16 s goes on from the next one after the time.
- **The video starts at a key frame,** after the open and every move: the packets before it are
  dropped, as its decoder would draw them over nothing or wait for the key frame itself, the old
  picture standing still meanwhile. MPEG-1, MPEG-2 and MPEG-4 Part 2 have this from their
  pictures' types (above), the other codecs from FFmpeg's key flags (`key_frame_awaited()`). A
  stream that marks none goes on after 300 packets.
- **Calls that never wait:** `DMX_GetInfo()`, `DMX_GetStream()` and `DMX_GetChapter()` answer
  from descriptions the open made, and `DMX_SelectStreams()` takes effect at the next read or
  move. None of them waits for FFmpeg's lock, which a read holds while it waits on the network,
  so a player can ask about a film while its reader waits. Only a film's title changes after the
  open: that and the selection are under a lock of the source's own, held for moments.
- **File access** is ours: FFmpeg's I/O callbacks (`demuxer_io.c`) read a file through
  dos.library (`demuxer_file.c`, section 9).
- **One library, one implementation**, not a frontend with backends. The API is the part meant
  to last if a second implementation ever appears.

### 4.1 Opened by URL

A film can come over HTTP or HTTPS (`DMXA_URL` in place of `DMXA_FileName`). FFmpeg stays
`--disable-network`: the library fetches the bytes itself, with libcurl in a process of its own,
and hands them to FFmpeg's I/O callbacks as a file's (`demuxer_net.h`).

```c
source = DMX_OpenTags(DMXA_URL, "https://host/film.mkv", DMXA_ErrorPtr, &error,
                      DMXA_DetailPtr, &detail,               /* DMXNE_* or the HTTP status */
                      DMXA_BreakSignals, SIGBREAKF_CTRL_C,   /* end a wait: DMXERR_BREAK */
                      DMXA_TrustAll, FALSE,                  /* TRUE: a certificate that does not verify */
                      DMXA_UserAgent, NULL, TAG_DONE);       /* NULL: "demuxer.library/<version>" */
```

- **What it needs:** a TCP/IP stack (`bsdsocket.library` 4; `DMXNE_STACK` without it) and
  AmiSSL 6.1 or later, a mandatory part of the install (`DMXNE_AMISSL`; user, 2026-12-01), for
  plain HTTP too: curl built for AmiSSL calls OpenSSL from `curl_global_init()`
  (`OPENSSL_init_ssl()`, and `RAND_bytes()` for its hash tables' seed), for random numbers and
  from every `curl_easy_cleanup()` (`OSSL_LIB_CTX_free()`), and its MD5 and SHA-256 (Digest) are
  OpenSSL's, so without AmiSSL each would be a call through a NULL base. AmiSSL is opened for the
  OpenSSL 4 interface (`AMISSL_V4xx`), which 6.1 and every later 6.x give.
- **A process per source** (`demuxer_net_process.c`; its requests: `demuxer_net_transfer.c`, what a
  server answers: `demuxer_net_answer.c`; the side that calls it: `demuxer_net.c`), started by the
  open and named after the caller's task with " network" behind, at its priority (6.1). A
  `bsdsocket.library` base belongs to the process that opened it (Roadshow serves no
  other), AmiSSL keeps its state per task, and a name lookup blocks: so the process owns every
  socket, its part of AmiSSL and its curl handles, and the caller only reads a ring.
- **Whose bases:** a shared library has one copy of its globals. libcurl and the process's file
  are compiled with `net_context.h` included first (gcc `-include`): `bsdsocket.library`'s
  inline calls and `errno` go through `SysBase->ThisTask->tc_UserData` to the process's own
  context, its socket base and its errno, which the stack (`SBTC_ERRNOLONGPTR`) and AmiSSL
  (`AmiSSL_ErrNoPtr`) write. AmiSSL's bases are the library's, one set shared, as AmiSSL's SDK
  asks: the first process opens AmiSSL and calls `curl_global_init()`, each later one calls
  `InitAmiSSL()` with its own socket base and errno; leaving, each calls `CleanupAmiSSL()`, and
  the last `curl_global_cleanup()` and `CloseAmiSSL()`, all under a semaphore of the library's.
  libnix's `malloc()`, which curl uses, has a semaphore of its own.
- **The process's loop:** the reader's requests (a move, room again, the close), then
  `curl_multi_perform()`, the finished transfers, then `WaitSelect()` on curl's sockets and
  time-out (`curl_multi_fdset()`, `curl_multi_timeout()`) with the command signal in its mask;
  never `curl_multi_wait()`, which waits without Exec's signals. The socket base's break mask is
  a signal of its own, sent with the close to end a name lookup (curl's blocking resolver).
- **The ring** (`demuxer_net_channel.c`): 1 MiB between the process and the reader, one for each
  channel (an address being read, 4.2), under the channel's lock. curl's
  write callback copies the body in; while the ring is full it pauses the transfer
  (`CURL_WRITEFUNC_PAUSE`), and the reader has the process go on (`curl_easy_pause()`) once
  256 KiB are free. curl leaves a paused transfer out of its stall time-out. The reader, inside
  FFmpeg's lock, copies out and waits only while the ring is empty: for a signal of its own the
  process sends, and for the caller's break signals (`DMXA_BreakSignals`), which end the wait
  with `DMXERR_BREAK` and are cleared, as FFmpeg's interrupt callback ends FFmpeg's own waits.
  A break a wait took is kept until `DMX_Seek()`: FFmpeg goes on after some failed reads
  (a demuxer seeks to find its place again, hls passes over a segment), so every read, move
  and open after it, and the interrupt callback, answer it at once, and the call fails with
  `DMXERR_BREAK` however FFmpeg came out. Without that, a close during an open went on at the
  server's pace.
- **Why a read failed:** FFmpeg only knows that it did, and first gives out the packets it still
  has. So the library keeps the reason (`DMXSource.failure`) until bytes arrive again, and the
  call that FFmpeg ends answers with it: a server that breaks off is `DMXERR_NETWORK` and a disk
  that cannot be read `DMXERR_FILE`, with DOS's reason in `IoErr()`, not the film's end. Bytes that
  came but make no sense are `DMXERR_FORMAT`. A refused move is not kept, as FFmpeg tries some only
  to see whether they work.
- **Every transfer asks for a range** from where the reader stands (`Range: bytes=N-`, the first
  from 0): a server that answers 206 can be moved in, its size from `Content-Range`; one that
  answers 200 sends the whole resource, which is read from its start (and dropped up to the
  place asked for), and the source cannot be moved in. A body with no length is live
  (`DMXIF_Live`).
- **Moves** (FFmpeg's seek callback): within the ring, its bytes up to there are dropped; up to
  512 KiB past it, read through; anywhere else, a new transfer from there. A generation number
  counted up by each new transfer tells the old one's bytes, which are dropped, from the new
  one's. A move to the end makes no request.
- **An MP4 film with its index at the end,** as most programs write it, cannot play from a
  server without ranges: there is no way back from the index to the first picture. FFmpeg read
  through the whole film to the index, and the film then ended with nothing shown. Patch 0010
  refuses it where its samples begin before the index has come, and the open fails at once with
  `DMXERR_SEEK`. No other container goes back while it opens or plays.
- **Requests:** `GET` with the User-Agent; redirects followed, eight at most
  (`DMXNE_REDIRECTS`); `http` and `https` only, redirects too; a user and password in the
  address as Basic or Digest authentication, to that host only; an error status ends the
  transfer (`CURLOPT_FAILONERROR`) and is the detail. 10 s to connect, 20 s with nothing
  received (`DMXNE_TIMEOUT`).
- **A connection that breaks** in a body is taken up where it broke, by a range request, up to
  three times a second apart (the count starts again once bytes come); a try that cannot
  connect counts as one, so a server that restarts or a WLAN that drops out has that long to
  come back. A live body is asked for as the first time and goes on from the stream's present,
  and so does a radio's that ends (a radio is an answer with ICY in it: servers end their
  listeners' connections when they restart). Any other body without ranges fails
  (`DMXNE_CLOSED`). The open's request, or a move's, that gets no answer fails at once.
- **ICY** (Icecast, SHOUTcast): every request asks for it (`Icy-MetaData: 1`). `icy-metaint` and
  `icy-name` come from curl's header callback; the ICY layer (`parsers/icy.c`, plain C, tested
  on the host) takes the blocks out of the body in the write callback, so the demuxer reads
  only the sound: after every n bytes a length byte L, then L×16 bytes, L = 0 for unchanged;
  `StreamTitle='...';` ends at `';`. Neither says its character set: UTF-8's characters are
  kept, and any other byte is taken as one of ISO-8859-1 and made UTF-8 (`parsers/utf8.c`, as
  for every text of unknown origin: playlists, tags, SubRip). SHOUTcast 1's `ICY 200 OK` is no HTTP
  to curl: under `CURLOPT_HTTP09_ALLOWED` its headers come as the body's start and the layer
  reads them there; a body that starts with neither fails (`DMXNE_PROTOCOL`).
- **A title names the sound from where its block stood:** the process notes it with that
  place in the resource, and it becomes the source's title when a packet from there on is read
  (`AVPacket.pos`), not when it came into the ring, up to a megabyte ahead. Sixteen wait at
  most; past that the oldest is taken early.
- **A playlist in a stream's place** (`demuxer_url.c`): the body's first 4 KiB tell, by content
  (`parsers/playlist.c`; neither the name nor the type can be trusted): a `.pls`
  (`[playlist]`), an M3U (`#EXTM3U`, or a first line, comments aside, that is an address) without
  HLS's tags.
  It is read whole, 128 KiB at most (a longer one cut to its whole lines, a few hundred
  entries). A caller that has a list of its own to put the entries in asks for the playlist's
  text with `DMXA_PlaylistText`: it gets the one its address answers with, and the open fails
  with `DMXERR_PLAYLIST`. The library does not read the entries for it: the player reads a
  playlist from a disk too, and so has one way for both (11). Otherwise the `http://` and
  `https://` entries are opened in order; the first that opens is the source, and when none
  does the open fails as the last did. An entry may be a playlist again, followed, two deep at
  most (`DMXNE_PLAYLIST`). All are opened in the source's one session, so
  an entry on the playlist's own server comes over the same connection. An M3U with HLS's tags
  (`#EXT-X-TARGETDURATION`, `#EXT-X-STREAM-INF`, `#EXT-X-MEDIA`) is a film, for FFmpeg's `hls`
  demuxer.
- **TLS through AmiSSL:** certificates from `AmiSSL:Certs`, checked with the server's name
  (`DMXNE_CERTIFICATE`; `DMXA_TrustAll` turns both checks off); ChaCha20-Poly1305 offered first,
  half again as fast as AES-GCM on the 68k, which AmiSSL has no assembly for.
- **Closing** returns at once: the close tells the process to go and sends its break signal. The
  process frees the session and its channels when its call comes back. It holds the library open
  from its start until its last instruction (`CloseLibrary()` with `Forbid()` on), so the
  library is never expunged under a process.
- **libcurl** (`external/curl`, curl's licence, MIT-style) is built by its own CMake as an
  external project of `demuxer/CMakeLists.txt`: static, HTTP and HTTPS only, cookies, proxies,
  `.netrc` and the rest switched off, `poll()` off so that curl waits in `select()`, which it
  makes `WaitSelect()`. On AmigaOS curl's CMake links its checks with clib2's `net` library; an
  empty one stands in for libnix, for the checks only. AmiSSL's SDK comes from the
  build image's toolchain (`KINORA_AMISSL_INCLUDE_DIR` and `KINORA_AMISSL_LIBRARY_DIR` name
  another); its stub library gives the OpenSSL calls curl passes by
  address, and `demuxer_net_shims.c` the one AmiSSL 6.1 dropped (`X509_get_pubkey()`). curl adds
  some 290 KB to the library (1.65 MB). libnix's socket library is never linked: its constructor
  puts a base of its own in `SocketBase`, and its calls take libnix's descriptors (given curl's,
  it crashed the CM4).
- **What the network costs** (probes, 2026-12-01; Executive's `Stat` around each run, so the
  whole machine's CPU):
  - **The PI4, wired, our lwIP:** plain HTTP 115 MB/s, the line's rate, at 60 to 70 % of the
    CPU: 5 to 6 ms of CPU a MB, half a percent at 8 Mbit/s. TLS 1.3 is bound by the CPU:
    AES-128-GCM 9.9 MB/s, ChaCha20-Poly1305 15.2 MB/s (AmiSSL has no 68k AES code), so HTTPS at
    8 Mbit/s takes 6.5 % of the CPU with ChaCha20 and 10 % with AES-128-GCM, 4K at 25 Mbit/s
    20 % and 32 %. A TLS 1.3 handshake with X25519 takes 80 to 100 ms with an RSA-2048
    certificate, 100 to 125 ms with P-256, a process's first 160 ms.
  - **The CM4's WiFi (WiFiPi):** 4.6 to 4.9 MiB/s flat out at 54 % of the CPU, some twenty
    times the wired link's cost a byte (the driver's). A stream's pace holds: at 1 MiB/s every
    second came within 94 % of the rate, the longest gap between two reads 164 ms, at 19 % of
    the CPU; at 3 MiB/s 44 %. TLS flat out: AES-128-GCM 3.9 MiB/s, ChaCha20 4.7, the CPU full;
    handshakes 95 to 170 ms. So the link stalls for a fifth of a second at most (the read-ahead's
    ten seconds are for servers far away), and its CPU is the cost: a 1080p HTTPS stream takes
    25 to 30 % of the CPU over WiFi, a 4K one 65 to 75 %, which the variant that fits a 1080p
    screen (4.2) stays clear of.
  - **libcurl over the bare sockets:** the same rates (plain 4.9 MiB/s, ChaCha20 4.3, AES-128-GCM
    3.8 on the CM4's WiFi), a little more CPU (13.4 % for each MiB/s against 12.8). TLS sessions
    are resumed: a new connection's handshake 100 ms, then 60.
  - **AmiSSL:** `OpenLibrary()` of an amisslmaster by its path gives the one already in memory,
    so a 6.1 beside an installed 5.x is not taken: Kinora needs 6.1 installed.
- **How the server was reached:** when the answer comes, the process takes the server's name (and a
  port the address names; curl's URL API, no user or password), its IP address, the protocol
  (`HTTP/1.1`, `HTTP/1.0`, `ICY` for SHOUTcast 1) and, over HTTPS, TLS's version and cipher
  (`CURLINFO_TLS_SSL_PTR`, AmiSSL's `SSL_get_version()` and `SSL_CIPHER_get_name()`); `DMXInfo`
  says them (`Server`, `Address`, `Protocol`, `Encryption`).
- **FilmInfo** takes an `http://` or `https://` address (`TRUSTALL` for a certificate that does
  not verify) and says `network=` and `live=`, the station and the title (`name:`, `title:`),
  how the server was reached (`server:`, `address:`, `protocol:`, `encryption:`);
  a network that fails while it reads is told by `network detail=`;
  `READ n` reads n packets of a stream without end, each new title printed with the packet
  that brought it; `PLAYLIST` asks for a playlist's text (`DMXA_PlaylistText`) and lists
  its entries (`entry n: address= title=`). The suite's network tests (`test_network.py`, `test_radio.py`) run it
  against `tests/kinoratest/netserver.py` on the PC, which serves the test material with and
  without ranges, in chunks, behind redirects, cut every megabyte
  (also with the next request left unanswered), behind Basic authentication, over HTTPS with a
  certificate of its own, as an Icecast or SHOUTcast radio without end (the file over and over,
  its titles changing), and behind playlists.

### 4.2 HLS

An HLS stream opens by its playlist's address, or a local `.m3u8`: FFmpeg's `hls` demuxer reads
it (with `mpegts`, `mov`, `aac`, `ac3` and `eac3` for its segments), and the library opens what
it names.

- **What `hls` opens goes through the library** (`demuxer_hls.c`): the format's `io_open` opens
  `http://` and `https://` addresses on channels of the source's session, which a playlist from
  a disk starts with the first address it names; and paths as files, only
  for a playlist from a disk (one that came over the network names no file of this machine's).
  A playlist from a disk takes the caller's break signals and detail pointer as an address
  does. It answers `hls` alone and never writes. A byte range comes as the options `offset` and
  `end_offset` (a `Range` from one to the other), and the channel's positions count from the
  resource's start, as `hls`'s seeks do. Patch 0004: `hls.c` looks an
  address's protocol up among FFmpeg's own, of which this FFmpeg has none (`--disable-network`);
  under a caller's I/O it takes it from the address's text.
- **One process, its connections kept** (`demuxer_net.h`): the channels of a source are served
  by its one network process, each with a curl handle on its multi handle, whose connection
  cache and TLS sessions they share. A channel joins through the session's list and is freed
  when closed. The source closes the session last, and the process ends; until then it keeps
  running, also between one segment's close and the next's open.
- **What FFmpeg asks the I/O context:** `location`, the address that answered, against which
  `hls` resolves a playlist's relative addresses, and `mime_type`, the answer's type. The
  context's class leads `av_opt_get()` to its input, whose class holds the two; the source's own
  input answers them too, and the film's address or path is the format's URL.
- **A playlist is known by its content** (`parsers/playlist.c`), and FFmpeg is told the format:
  its own probe wants an address that ends in `.m3u8` or the right type, and many servers give
  neither.
- **A move** goes to the key frame that starts the segment holding the time asked for. `hls.c`
  works out where a segment starts from the playlist's lengths, which servers round, and dropped a
  key frame decoded earlier than that: the film went on a segment later, and from its last
  segment nothing came. Patch 0009 takes the segment's first key frame whatever its time.
- **The streams' sizes:** `hls.c` copies its nested demuxer's stream parameters before a packet
  was parsed and leaves the rest to `avformat_find_stream_info()`, which without decoders learns
  nothing. Patch 0005 has its streams parsed for their headers, so a picture's size comes from
  the parser, as in a transport stream read alone.
- **A master's variants** (`demuxer_hls.c`, `parsers/hls.c`): FFmpeg's `hls` opens the first
  segment of every variant and rendition before its first packet, 4K ones among them. So the
  library reads a master itself (up to 256 KiB): each variant's bandwidth, picture, frame rate,
  codecs (`parsers/hls_codecs.c` reads `CODECS`, RFC 6381: H.264's profile_idc and H.265's
  general_profile_idc give the bit depth), described as `struct DMXVariant` to the caller's
  `DMXA_VariantHook`, which answers the one to play (the highest bandwidth without a hook). FFmpeg then reads a master with that variant
  alone, the renditions of its audio and video groups with it, subtitles (WebVTT, not read) and
  closed captions left out, from memory under the master's address. Dolby Vision's profile 5 counts
  as a codec of its own (`DMXV_Other`): it is H.265, but in colours a plain decoder shows green and
  purple. `DMXInfo` says the variants and the one playing. A media playlist, and a
  master too large, go to FFmpeg as they are.
- **Live:** `hls` loads a live playlist again after its target duration and starts three
  segments from its end; its waits check the interrupt callback, so the caller's break signals
  end them. A live stream is `DMXIF_Live`. Patch 0007: a load that fails is let pass, up to five
  in a row, so that a lost request does not end a channel; `hls` goes on with the segments it
  knows and asks again after half the target duration. The sixth ends the stream with the
  network's error.
- **A live stream's times run on where the server's times jump** (`demuxer_timeline.c`): an encoder
  restarted, an advertisement or a "no signal" picture spliced in from a file of its own. A
  transport stream's clock has 33 bits, and FFmpeg takes a time far below the stream's first for
  it gone round and adds 2^33 ticks (26.5 hours): a channel that switched to such a picture
  froze, the engine waiting a day for the next picture's time while its clock ran. As FFmpeg's
  `ffmpeg` tool does for the formats whose times may jump (`AVFMT_TS_DISCONT`: transport and
  programme streams, `hls`, Ogg, FLV), a jump shifts every packet from then on, of every stream,
  by the difference. An audio or video packet jumped when its decode time lands more than 10 s
  from where its stream's last packet ended and as far from the last packet of any stream, or
  over 0.1 s before its stream's last. The second distance is this library's: a stream that
  paused while the others ran on comes back far from its own last packet, but beside theirs. A
  stream's first packet (after the open, or chosen again) is held against the last of any stream.
  After a jump, each
  stream's first packet that lands behind where that stream was expected, by its decode time or
  by when it is shown, lifts the shift to put it there. Without it a stream could step back: the
  stream that shows the jump first lands where it was expected, and the others where the new
  times put them, which may be a little behind (a sound stream whose packets mostly come untimed
  is expected at its last timed one); and after a cut behind a reference picture whose
  B-pictures never came, the next picture would be shown no later than that reference, so the
  engine would retime it and every picture after it. Only a live source: in one that can be
  moved in, a place's time must be the same whether the film played up to it or moved there. Streams FFmpeg adds
  while reading (a transport stream's new programme, the next segment's) are passed over: the
  library describes, filters and orders the streams the open found.
- **FilmInfo** lists a master's variants and the one played, and plays another with `VARIANT n`.
  The suite's `test_hls.py` reads, from the PC's server, a recorded playlist of transport stream
  segments, fragmented MP4 with its sound a rendition, a master of four variants (360p, 720p, 4K
  H.264, 10-bit 4K H.265), one whose first variant misleads, a playlist known by its type alone,
  a live window that moves (`/live/`), also when its playlist fails to load three times or for
  good (`?away=`), and one whose times jump from 20,000 s to 600 s, which
  FFmpeg reads as 26.5 hours on (its packets' times must run on, and Kinora play past it with
  its sound, retiming no picture); and the recorded playlist from `RAM:`, its AAC decoded.

## 5. `audiocodec.library` and `ffmpegaudio.codec`

Shaped like `videocodec.library` on purpose: someone who knows one knows the other. A
freestanding frontend (MPL) with `ffmpegaudio.codec` as its backend (LGPL) keeps the licences apart.

```c
struct ACSession *AC_OpenSessionTagList(struct TagItem *tags);   /* ACA_Codec, ACA_Extradata, ... */
VOID  AC_CloseSession(struct ACSession *session);
LONG  AC_SendPacket(struct ACSession *session, struct ACPacket *packet);
LONG  AC_ReceiveFrame(struct ACSession *session, struct ACFrame *frame);
LONG  AC_Flush(struct ACSession *session);
LONG  AC_QueryCodec(ULONG index, struct ACCodecInfo *info);
```

- **A packet is a structure** (data, length, time), as a 64-bit time does not pass cleanly in
  registers and a structure with `Size` can grow. Its bytes are copied: the decoder reads past
  a packet's end, into padding the caller's memory need not have.
- **The loop** is FFmpeg's: send a packet, receive frames until `ACERR_AGAIN`. A packet of
  length 0 is the stream's end; frames then come until `ACERR_END`.
- **Synchronous.** Decoding is software in the caller's task, so there are no events, signals
  or imported buffers.
- **Output** is interleaved signed 16-bit or 32-bit samples, asked for at open
  (`ACA_OutputFormat`), in the WAVE channel order (`ACCH_*` bits, lowest first), with the
  frame's rate, channel count, layout and time. The player reorders for AHI's 7.1 mode.
- **Mixing down is the backend's,** on request (`ACA_OutputChannels`), nothing in the frontend.
  The decoder folds 5.1 to stereo itself where it can: AC-3, E-AC-3, DTS and TrueHD carry the
  mix levels their makers intended. libswresample mixes only what a decoder leaves, never where
  the decoder can, and turns every decoder's sample format into float; the backend then scales
  the floats to the 16 or 32 bits asked for. A DTS stream mixed down is decoded from its core
  alone: the lossless part costs a quarter of the PI4's CPU and a stereo mix keeps next to
  nothing of it.
- **A mix down keeps its sources' levels.** FFmpeg scales a mix so that its loudest moment
  cannot pass full scale: each side of a 5.1 fold is L + 0.707 C + 0.707 S, divided by their
  sum, 2.414, which puts dialogue 10.7 dB down. libswresample does it when it writes integers,
  the AC-3 decoders always. So libswresample writes floats with `rematrix_maxval` at its
  largest, and the AC-3 decoders get `normalize_downmix` 0. What then passes full scale is bent
  back below it, in mixed samples only: up to 0.75 of full scale a sample passes as it is;
  beyond, its excess is squeezed by excess / (1 + excess) into the rest of the way, which meets
  the straight line with the same slope and never reaches full scale. Samples that were not
  mixed are only cut at full scale. DTS's and TrueHD's own mixes are as their streams carry
  them. On a DTS-HD MA 5.1 film whose core carries no stereo levels: -22.7 LUFS with FFmpeg's
  scaling, -15.1 LUFS without, the 5.1 itself -15.7 LUFS; 0.038 % of the samples bent, the
  loudest (+4.1 dBFS unmixed) out at 0.944 of full scale.
- **Why not AHI.** AHI mixes separate sounds into a mode's outputs; it has no notion of a 5.1
  layout. Folding one there would take six mono streams panned by hand, which are not locked
  to one another sample for sample, get AHI's plain pan law in place of the proper centre and
  surround levels, and cost six mixer channels.
- **AC-3 is decoded in fixed point** (FFmpeg's `ac3_fixed`, asked for by name): float code
  translates worst under Emu68 (3.5 to 4.4 ARM instructions a 68k one, against 1.7 to 2.5 for
  integer code), and the fixed-point decoder takes 19 % less of the CPU than the float one for
  samples within the codec's precision. FFmpeg's other fixed-point decoders gain nothing
  against the profile-guided float ones (AAC) or are slower (DTS's bit-exact core).
- **No resampling.** AHI plays any rate; a caller that needs one converts for itself.
- **Backends** are `LIBS:audiocodec/*.codec`, found and ranked per codec row as
  `videocodec.library` does it (`libraries/audiocodec_backend.h`). The frontend is 3.8 KB,
  `ffmpegaudio.codec` 1.1 MB.
- **PCM layout flags** (`ACPCM_*`) live in `audiocodec.h`, and a demuxer stream carries them,
  so a stream's fields go to `AC_OpenSessionTags()` as they are.
- **ADPCM** (IMA as WAVE and AVI hold it, and Microsoft's) is decoded a block at a time, and
  an AVI packet holds several: the stream's block size goes with the session (`ACA_BlockAlign`,
  backend interface 1.1), and its bits a sample (`ACA_Bits`), without which FFmpeg's IMA
  decoder refuses to open. A-law, µ-law and a DVD's LPCM are FFmpeg's decoders too; LPCM says
  its rate and channels in every packet, not in the container, so a stream of it has neither
  until its first samples are decoded.

## 6. The engine

### 6.1 Tasks

| Task | Does | Priority |
|---|---|---|
| GUI | Window, menus, ARexx, commands to the engine | 0 |
| Engine | Feeds both decoders, schedules pictures, draws subtitles | 1, below `ahi.device`'s unit process (2) |
| Reader | Opens the film, moves in it, reads its packets ahead into the queues, releases those the engine is done with, closes it | the engine's, less one |
| Audio | Hands PCM to AHI and keeps the clock to it | 10, above Executive's range |
| Flipper | Scrolls the full screen to the next picture (7.1) | the engine's, plus one |
| Network | `demuxer.library`'s, for a film over the network: its transfers, AmiSSL's decryption (4.1) | the reader's |

- Commands go from the GUI to the engine as messages; state comes back as messages. Neither
  touches the other's data.
- Each of the engine's `engine_*.c` files runs in one task, but for the hooks `demuxer.library`
  calls in the reader's open; `player/engine/engine_private.h` lists the files by task.
- The audio task is small and must not be demoted: AmiKit's Executive moves tasks between
  -120 and +5, and a starved audio worker is what stalls a player at its start.
- The engine does the heavy work (audio decoding, the copy into the window, drawing
  subtitles) and stays below AHI's own process: at priority 8 it held that process up for
  longer than a sound block lasts, and `ahi.device` stopped playing the linked writes for
  good (section 8). At 1 Executive moves it down while it works, as it does the flipper: a
  1080p H.264 film with DTS sound dropped 280 pictures of 1450 a minute in full screen so,
  140 with `TASK Kinora* NOSCHEDULE` in `S:Executive.prefs` (README), which leaves Kinora's
  priorities as they are, 45 with the flipper above the engine as well (7.1), and 32 with
  the reader task.
- **The network process** runs at the reader's priority, below the engine. A server's
  bytes come as fast as the network brings them, so while a segment comes the process is
  busy decrypting it. One above the reader it stood level with the engine, and each time a
  task above both took the CPU (the WiFi driver's receiver, the USB driver), exec gave the
  CPU back to it first: on the CM4 over WiFi a 1080p HLS channel dropped 173 pictures in two
  minutes, the engine preempted for most of each dropped picture's time; at the reader's
  priority, 19, and the read ahead stayed where it was (video 4.7 s on average against 5.1,
  never buffering).
- **The reader task** makes every `demuxer.library` call that can wait: the open, the reads,
  the moves, the releases, the close. A slow read holds up neither the pictures nor the sound,
  and a slow network neither them nor the front: while the flipper polls for the blank, the
  SMB file system's handler cannot run, and reads from a share took up to 130 ms in full
  screen; when the engine made them itself, the drops went with them. The engine gives the
  reader jobs and never waits for it, but at the close:
  - **opening** is a job: `engine_open()` answers at once, the engine is `ENGINE_OPENING`
    until the reader has opened the film, then makes the decoders and signals the front,
    which learns the outcome from `engine_status()` as it learns a failure; an ARexx `OPEN`
    is answered then, the front serving everything else meanwhile. Close, or Stop, while a film
    opens ends the open (the reader's open breaks off): the engine keeps `ENGINE_ERR_ENDED`,
    which an `OPEN` waiting is answered ("Its opening was ended") and which is no failure to
    tell;
  - **moving** is a job: the queues count as empty until the reader has moved (a move asked
    for meanwhile replaces it), and the decoders are flushed; when the film cannot go there, it
    plays on from where it was read to;
  - a queue the engine **drops** (another track) counts as empty until the reader has
    released what it held; the packets the engine is done with go back to the reader, which
    releases them before its next read: `demuxer.library` has one caller at a time, and the
    reader holds it while a read waits;
  - a move or the close breaks a wait on the network: their signals are the source's break
    signals (`DMXA_BreakSignals`), and the close ends an open under way.
  The engine asks about the film with the library's calls that never wait (`DMX_GetInfo()`,
  `DMX_GetStream()`, `DMX_GetChapter()`, `DMX_SelectStreams()`, section 4).
- The engine never spins. It waits on signals: the decoder's, the audio task's "room again",
  the reader's "packets read", the display's "flip done", its message port, and a timer for
  the next picture.

### 6.2 Queues

Compressed packets are queued, decoded pictures are not.

- The video decoder works a few pictures ahead of the clock (a session holds 16 frames at
  most). A picture stays the decoder's frame until its time comes and goes straight to the
  display: nothing is copied between decoder and display.
- Audio is decoded ahead into a ring of about half a second, which the audio task feeds AHI
  from.
- The packet queues between the demuxer and the decoders hold a second of each stream (a
  film by URL: the setting's seconds, ten by default, 6.6), at least sixteen packets and at
  most 2048, so a slow read does not starve either; a queue of 32 MB stops the reading
  whatever the other lacks. The reader task fills them and the engine empties them, under a
  semaphore held for moments; a third queue carries the subtitle packets, which the engine
  makes cues of in its pass.
- How much a queue holds is counted by its packets' times; one the demuxer gives no time counts
  from the packet before it.

### 6.3 Clock and sync

- **The clock is the E-clock, steered by the sound.** Each time AHI starts on a block the audio
  task tells the clock that block's film time, and the clock moves by part of the difference:
  a single block's start strays by 10 to 20 ms (videocore.audio 9 to 31 ms on every one,
  usbaudio2 3 to 38 ms on a few in a hundred, Paula on a few in a hundred), while the average
  is exact. Without sound the E-clock alone drives it.
- **With sound the clock waits** until the audio task says where the sound is, at the start
  and after every move in the film.
- **Where the film has no sound the clock runs without it** (`engine_audio.c`): a track that
  starts later than the pictures, stops for a while, or holds nothing. What AHI gets it plays at
  once, and the clock would follow: sound given to it early took the film along and dropped the
  pictures up to there. So samples more than 0.2 s ahead of the film wait until 60 ms before
  their time. And when 3 s of pictures are read without any sound, the film starts in silence;
  it stood at its first picture before.
- **A picture is shown when the clock reaches its time.** One whose successor is due as well,
  or more than 120 ms behind the clock, is dropped: showing costs time, and only pictures not
  shown let the video catch the clock up after a hold-up.
- **A picture's time comes after the one before's.** The decoder hands its pictures out in
  the order they are shown, so one whose time is not after its predecessor's was mistimed by
  the file or the demuxer. It gets the time before and the stream's shortest step (its frame
  rate's, or the least seen between two of its pictures), so it comes no later than its
  successor would at that step; one more than a second before is the film's times starting
  anew, and keeps its time. Two pictures at one time would drop the first, as the MPEG-1
  streams before patch 0006 did. The statistics count them (`retimed`).
- **A decoder that cannot keep up skips, and jumps** (`player/engine/skip.c`, plain C with
  host tests in `tests/host/skip_test.c`). Dropping a picture saves its showing, not its
  decoding; a software decoder behind the clock stays behind. So drops make the engine ask
  the decoder to leave pictures out (`VCA_Skip`, section 14) or jump, and only these:
  - Drops of pictures that were **decoded late**: they came out of the decoder after their time
    on a running clock, though packets were waiting for it. A drop for any other reason (two pictures at one
    time, the display busy, a reader that left the queue empty) says nothing of the
    decoder's speed. The statistics count them apart (`decoded late`).
  - Not those in the three seconds after the engine upset the pictures' flow itself: a new
    place (a window's new size, the full screen, its strip), which makes the display and the
    converter anew, a move, the start after a pause, the film's start (user, 2026-11-28:
    skipping kicked in on a resize and took several key frames to go). They are still
    counted as dropped.
  - Four within two seconds, in two such windows running. After the machine was held up a
    decoder that keeps up hands out a burst of late pictures and is through them within a
    window, which takes no step; one that needs longer to catch up is helped by one.
  - The steps, each two seconds after the last at least: leaving out the B-pictures
    (`VCSK_NonReference`), then jumps, then the key frames alone (`VCSK_NonKey`).
  - **A jump** drops what the decoder holds (`VC_Flush()`), the pictures waiting and the
    queue's packets before the first key frame whose time is still to come (from one whose time
    has passed the decoder would be late again at once), and decodes on from there: the last picture
    stands until the key frame's time, then the film plays at its full rate. At the jumps'
    step every run of drops jumps again. Three jumps without a step back take the key frames
    alone, only in a film whose key frames come at least every two seconds (measured from the
    packets' key flags): where they are sparser (a DivX film's every ten seconds) it would
    show a still picture for seconds at a time. There a run of drops still jumps.
  - **A step is proved** when it has the decoder leave pictures out: of the next 72 pictures
    sent to it, at least 24 must not come back (what the decoder holds varies by as much).
    One that leaves nothing out (B-pictures in a film without them; any step for a hardware
    decoder, which ignores the tag) is taken back at once and passed over for the rest of
    the film, so the next run jumps.
  - Five seconds without a late drop take a step back. The three seconds after a disturbance
    and the time in which the clock stands (a pause, buffering) do not count towards them.
    When late drops return before five quiet seconds have passed after a step back, the wait
    for the next one doubles, up to 40 s, so a film the machine cannot play whole settles at the
    step it can; a step back that holds five seconds halves it again.
- **The constant delay** between a block's start and the sound heard differs per driver and
  display, which nothing measures; the Play menu moves the sound and the subtitles against the
  picture.

### 6.4 Moving in the film

A move flushes both decoders and the sound. The reader starts at the key frame at or before the
time asked for, as the decoder needs one, and the clock is set to the time and stands. A move
goes one of two ways (`engine_seek()`'s `exact`):

- **To the time:** the slider, Jump to time, the chapters, `SEEK`, going on where a film was
  left, and the restarts that settings make (a sound unit or track, a look, the subtitles'
  size). The pictures from the key frame up to the time are decoded and passed over unshown,
  and the first one whose time reaches past it (its time and one picture's length) is shown
  when it comes, the clock still at the time asked for. A film paused between two key frames
  stays where it stands when a setting starts it again; landing on the key frame took it back
  to the one before.
- **To the key frame:** the cursor keys' ten-second steps (user, 2026-12-15). Its picture is
  shown at once and moves the clock to its time: a step is for looking around, and does not
  wait for the pictures between.

The price of a move to the time is the decoding from the key frame: up to a whole group of
pictures before the picture comes back. While the move passes them over, the decoder leaves the
B-pictures out (`VCA_Skip`, as the skip ladder does, 6.3), which no other picture is decoded
from, and decodes every picture again from half a second before the time (`MOVE_WHOLE_BEFORE`):
enough for the B-pictures of a film whose packets carry their times in decoding order (AVI) up
to the picture of the time. A hardware decoder ignores the request. Measured on the CM4, from
`SEEK` to the picture with the film standing still, a time just past a key frame against one
just before the next: 720p H.264 on the VideoCore 0.33 against 0.46 s with two-second groups,
360p 0.30 against 1.0 s with ten-second ones; 720x400 Xvid on the 68k 0.20 against 0.44 s with
two-second groups, 0.55 s while the B-pictures were still decoded.
Passed-over pictures do not count as dropped, and the skip ladder's counts start again with the
first picture shown. A move past the last picture of the stream ends the decoder with nothing
shown; the engine then moves again to the last picture it passed over. The sound AHI still
holds at a move no longer tells the clock its time.

After the open and every move the sound starts with the picture: its packets wait until the
first video packet is read, and those that end before the picture's time are passed over: the
time asked for, or the first video packet's when that is later (12 s of sound read without a
picture lets it go on, for a film whose video does not come; a group of pictures is seldom
longer). After a move the decoded sound then waits until the first picture is shown, by the same
limit: played meanwhile it would run the clock ahead of a picture that stands still. In AVI, MP4
and Matroska the two streams lie side by side in the file; the video of a transport or programme
stream has its sound up to a second behind the pictures, so the first sound read after a move is
from before the key frame. A file is read only a second ahead of each stream (`AHEAD_FILE`), so
the sound held back during a move stays small.

The other way to the time, the clock set to it while the sound restarts at the key frame, runs
the video ahead through the pictures between, dropping them, and then shows nothing for seconds
until the clock catches up.

### 6.5 Pause, end, errors

Pause plays silence and freezes the clock; the last picture stays. At the end of the file the
engine reports it and the playlist decides.

A file that does not open, and a video decoder that refuses the stream or fails while it
plays, are kept by the engine as two codes: what failed, and the library's own word on it
(the file system's error, the video decoder's). Asked, the engine turns the pair into one
plain sentence, with the video's codec and size where the decoder refused them. The front
shows it in a requester under the film's name, leaving the full screen first so that it is
seen, and ARexx `OPEN` answers it. A film whose video stopped plays its sound on, the status
line marked "(error)". Its video packets leave the queue undecoded as their time passes: a full
queue would stop the reader, and the sound with it. The requester is served from the front's event loop, not waited in:
ARexx, the engine and the other windows go on while it is up, and a newer failure replaces
it. The player itself stays up.

### 6.6 A film by URL

- **Read ahead** by the setting's seconds (Settings > Network, 2 to 60, ten by default: the
  CM4's WiFi stalls for 0.2 s at most, so the depth is for servers far away), from the next
  open or move on. The statistics say it, and how often the film buffered.
- **Buffering:** a film by URL runs dry when what plays comes within half a second of the last
  packet read of a decoded stream, before the film's end. Then the clock and the sound stop and
  the picture stands while the reader reads on. It goes on once every decoded stream is read
  three seconds ahead (or the read-ahead, when less), or one of them twice that (the film then
  has nothing for the other here: its sound starts later, or pauses), or no more is read for
  now: the queues hold the read-ahead, the film was read to its end, a read failed, or a queue
  is full. An open and a move begin by buffering and end it the same way. Buffering ends in a
  paused film too, which then waits for the user. The status line says "Buffering" and how
  full; a file never buffers.
- **How far a stream is read ahead** is the time from the film's clock to its last packet read,
  wherever the packets wait. The queues alone would not tell it: the VideoCore takes in seconds
  of video and keeps them itself, so a live film's video queue is empty most of the time, with
  seconds of it in hand.
- **Another audio track in a live film,** or its sound off and on again: the film cannot be
  moved in, so the new track's packets begin where the film is read, up to a live window ahead
  of the picture. The film plays on, in silence until it gets there (`sound_early()`). A stream
  no packet was read of since it was chosen is no reason to buffer.
- **Live** (`DMXIF_Live`): no length ("live" in its place), no moves.
- **A read that fails** becomes the engine's error (`ENGINE_ERR_NETWORK` with `DMXERR_NETWORK`'s
  detail its cause; a file's is `ENGINE_ERR_FILE` with `IoErr()`): what was read plays out, and the
  failure requester says why ("The server has no such film", "No host of that name was found:
  host", "The file could not be read: read error"). The next move clears the error and tries
  again. A damaged film (`DMXERR_FORMAT`) just ends there: many files are cut off, or have
  rubbish behind their last packet, and nothing can be done about them.
- **A playlist by address:** for a film the user named (not one that came from a playlist), the
  reader asks for the playlist's text (`DMXA_PlaylistText`, 4.1); the open fails with
  `ENGINE_ERR_PLAYLIST`, and the front takes the text (`engine_playlist()`) and puts its
  entries in the address's place (11). For a film that came from a playlist the text is not
  asked for, so a playlist at its address is followed by the library, and a playlist naming
  itself cannot put itself in the playlist over and over.
- **Recent films** keep addresses as they were opened, except those with a password, which
  are never kept; the playlist window, the failure requester and ARexx `PLAYLIST` show an
  address without its password.
- **Titles:** the reader fetches `DMXInfo` when a packet is marked `DMXPF_InfoChanged` and
  keeps the title with the packet's time; the engine takes it as the one playing when the
  clock gets there (eight wait at most, the oldest dropped; a move drops them), so a title
  read ten seconds ahead shows with its sound. `engine_status()` gives the station's name, the
  title and how often it changed.
- **Radio:** the window's title names the station and the title playing ("Kinora: station -
  title"), made ISO-8859-1 for the screen (a character outside it as "?"), and so does ARexx
  `TITLE`; the picture box stays black.
- **An HLS film's variant** (`engine_variant.c`, the engine's `DMXA_VariantHook`, run in the
  reader's open): a master playlist offers the same film in several variants, each with a size,
  a bandwidth and codecs. The engine takes the highest bandwidth among those the codec libraries
  decode and the full screen's mode holds (the front says its size before each open,
  `engine_screen()`); when the screen holds none of them, the smallest; and one with sound alone
  only when nothing with a picture is decoded. What is decoded the libraries' tables say: a row of
  `videocodec.library` holds for one codec and one bit depth (`VCCodecInfo.BitDepth`), so a 10-bit
  variant is held against the 10-bit limits. Codecs the master does not name count as decoded.
  When the video decoder refuses the variant all the same, at its open or before its first
  picture (the VideoCore opens a session for 4K H.264 and fails at the first picture), the engine
  opens the address again without it, eight times at most, still opening (`variant_refuse()`).
  The statistics say which variant plays.

## 7. Display

The front names a place for the pictures, a box of its window or a whole screen of its own,
and the display shows them there in one of three ways: a full screen the decoder writes into
(7.1), a window the pictures are copied into (7.2), or the display's overlay over either (7.5),
where the machine has one and the settings ask for it.

Each way is a table of the same seven calls (`struct display_way`: open, close, attach,
detach, show, poll, clear) in a file of its own, `display_screen.c`, `display_window.c` and
`display_plane.c`, with its own part of the display's state. `display.c` picks the table by
the place when it opens it and calls through it, and holds what the ways share: the shape the
picture is shown in and the black bars beside it.

### 7.1 Full screen

Kinora's own RTG screen, in the Workbench's mode or one chosen in the settings: a Picasso96
mode whose pixel format the converter writes (16, 24 or 32 bits). A chosen mode that is gone
gives the Workbench's again. The decoder's converter writes the screen's bitmap itself, so
the 68k touches no pixel.

- **A tall bitmap of parts.** The screen's bitmap is several picture heights tall, as many as
  the card's memory takes and four at most (1080p at depth 24 takes four in the PI4's 32 MB).
  Each picture height, a part, is one of the decoder's output frames. A picture is shown by
  scrolling the viewport to its part, which Picasso96 does at the vertical blank.
- **Parts go round.** One part is on display, one is leaving it while its flip is under way,
  one cools for a refresh after the flip is done (the display may still be reading it), and
  the rest are the decoder's to write. With three parts the decoder could never write a
  picture ahead: blank, cooling and conversion took longer than a picture lasts at 24 a
  second, so pictures came 61 ms behind the clock on average and were dropped at the limit.
  With four it keeps two ahead, and pictures come 6 to 20 ms behind. A flip that is done is
  settled before the next picture is shown: without that a part was lost and the rate fell to
  17 a second.
- **The flipper.** Picasso96's scroll waits for the vertical blank, which VideoCore.card
  finds by polling for the one line where the blank begins; on the card `ScrollVPort()`
  waits for one blank, sets the new place and returns at the next, 25 ms on average at
  60 Hz. A poller that is not running while that line passes, some 15 us a refresh, waits a
  whole refresh more. So a process of its own does the scroll, one priority above the engine:
  the engine never waits in it and does not hold it up. One priority below, the flips took
  38 ms on average and up to 150 ms while the engine worked, the decoder ran out of parts and
  a heavy film lost three times the pictures. With VideoCore.card 1.5 the flipper spent 51 to
  57 % of the CPU, more with the pointer visible; with 2.0, which writes the pointer's
  position at the blank, about 30 %: the card's wait still polls although the card has the
  blank's interrupt. While it polls, nothing below it runs, the SMB file system's handler
  among them, so a film read from a share reads slower in full screen (130 ms for a read at
  worst, 25 in the window). Picasso96 gives no time of the blank to sleep until:
  `WaitBOVP()` does not follow the card's refresh, and the gap between two flips is two of
  them. A flipper that does not start refuses the full screen: the engine scrolling for itself
  would wait in the scroll.
- **A refused full screen** leaves the picture in the window and says why in a requester
  (`display_refusal.h` names each reason, `display_refusal.c` words it): Picasso96 opened no
  screen of the mode, the Amiga ran out of memory, the bitmap is outside Picasso96's screen
  memory, is not long-aligned or has rows that are not whole groups of 32 pixels (the converter
  writes such groups), the flipper did not start, no decoder of the film writes the screen's
  pixel format, the decoder does not write pictures of the screen's size, rows and format, it
  did not take the parts, or the VideoCore's own memory had no room for them; any other error of
  the decoder's is told by its number. The two memories are named by what sets them: Picasso96's
  screen memory by `videocore,mem` in `config.txt`, the VideoCore's own by `gpu_mem`. The screen
  is opened by the front and checked by the display in two steps: what the front's own step
  finds it tells at once; what the engine finds while it attaches the decoder on its own task
  comes back in the engine's status, and the front, which polls it every tick, leaves the screen
  and tells it then. A refusal does not stop the film's video: the decoder carries on into the
  window. ARexx `FULLSCREEN` answers 0 and the same sentence on one line.
- **The controls over the picture.** A moving pointer brings a strip of controls up along the
  screen's foot: an Intuition window at the foot of the first part, since Intuition knows
  nothing of the parts below. The picture stands in the rows above the strip, in every part.
  The decoder leaves the strip's rows alone, and nothing tells the display when the strip is
  redrawn, so it reads those rows from the first part five times a second and writes them to
  the other parts when they changed: the controls are there in every part shown.
- **The pointer shows only while the film stands still** (user, 2026-11-25), the strip up or
  not (user, 2026-11-28): while it plays the parts flip, and VideoCore.card moves the view at
  once but the pointer only at the next blank, so a pointer over a flipping picture jumped
  between two places. The strip still shows where the film is while it plays; its controls
  are used paused. Both of the screen's windows take the same pointer, since the strip's
  shows once it is the active one, and a new strip takes it as it opens. Once
  the card sets the pan at the blank as it does the pointer, the pointer can show while the
  film plays again. On the display's overlay nothing flips, so there the pointer always
  shows (user, 2026-12-30).
- **Ways that do not work.** Writing the picture into the part on display while the strip
  shows (one part, no flips) tears, and the next picture overwrote a subtitle as soon as it was
  drawn, so the cue flickered. Picasso96's own double buffering (`ChangeScreenBuffer()`)
  cannot carry the decoder's frames at all: it keeps the hidden buffers in Fast RAM and moves
  eight megabytes into the card's memory at every swap, 50 ms on average.

### 7.2 Window

The picture fills a ReAction `space.gadget` in the player's window. The decoder's converter
scales each picture into a frame of its own in Fast RAM, the size of the box, which Picasso96
copies into the window (`p96WritePixelArray()`), clipped by the layers. A resize only changes
the size asked for. Cost: one copy per picture, up to 8 MB at 1080p.

A frame is the whole place, as far as the converter's rows of 32 pixels reach: the picture
stands in its middle, in the shape it is to be shown in (`VCA_DestRect`), and what the frame
has beside it is black, which is where subtitles go when they fit there (section 10). The
decoder writes the picture only and leaves beside it what the memory held, so the display
makes a frame's bars black the first time it comes after the decoder's frames were made.

### 7.3 Format, size and shape

The player asks `VC_QueryCodec()` what the decoder and its converter chain can write and picks
the screen's own pixel format. The picture's shape is a ratio, not a size: the film's own (its
visible picture with its pixels' aspect counted, the container's word before the stream's,
which often has none), or one picked in the View menu (4:3, 16:9, 2.35:1), or none, stretched
over the place. The largest picture of that shape that fits the place is centred in it, its
sizes and its top even and its left edge on a multiple of 16 bytes of the frame's row (4 pixels
of 32 bits, 16 of 24), where both converters can start a row: the VideoCore's needs a long
word, the Pi 5's 16 bytes.

### 7.4 Colour

The converter in the VideoCore's firmware turns every YCbCr picture into RGB as full-range
BT.601, whatever the stream says; nearly every film is limited-range BT.709. The decoders
behind `videocodec.library` correct for it with the converter's custom matrix, which acts on
the YCbCr samples before that fixed conversion: it turns the stream's YCbCr into the
full-range BT.601 YCbCr of the same colour. A stream that names nothing is taken as BT.709
from 720 rows up and BT.601 below. Kinora passes the container's colour space only when the
container names one.

### 7.5 Overlay

The VideoCore's display lays planes over a screen as it draws it. Where `VideoCore.card` offers
them (`videoplane.resource`, through `hvs.codec`'s presenter sessions), the pictures go onto
such a plane and never enter a bitmap (`display_plane.c`). On the full screen, which is then
one picture tall:

- **The decoder's own frames are shown.** The decoder session is the same one as for a window,
  asked for unconverted pictures (`VCA_Unconverted`). Each frame goes to a presenter at its
  time; the display scales it and converts its colours while it draws. No converter runs and
  the 68k touches no pixel, which is what lets a 10-bit 4K film reach its rate on a Pi 4.
- **Every decoder with frames the planes show is served** (`format_overlay_serves()`): the
  H.265 decoder's columns, and the I420 pictures of the VideoCore's H.264 decoder and of the
  software decoders. The VideoCore's decoder would scale and convert by itself; asked for its
  own frames at the open, videocodec.library puts the converter behind it as a separate session
  instead, so the same frames exist. A software decoder's pictures were written by the 68k and
  may still be in its data cache, which the display does not read: the presenter is told
  (`VCA_InputCached`) and writes each back first.
- **A picture changes at a vertical blank,** so nothing tears, and there is no flipper.
- **A frame shown is the display's** until the presenter returns it, a refresh after the next
  picture took its place. Only then does the decoder get it back. The decoder keeps five frames
  beyond what the stream needs for this (`DISPLAY_OVERLAY_FRAMES`), when the setting is on at
  the open.
- **The strip covers the picture's foot.** The picture's place is worked out for the whole
  screen. While the strip shows, picture and layer are cut where it begins and stay where they
  are (`display_move()`): the decoder is not told, and a film standing still keeps its picture.
- **Subtitles and the statistics go into a layer,** a second plane over the first, 32 bits a
  pixel with alpha, as large as the screen (`display_layer.c`, section 10). It has two frames:
  the engine draws into the one the display does not have and sends it only when something
  changed. The engine asks the display which frame to draw into (`display_draw_frame()`), and
  gets the picture's own frame on the other ways.
- **Which films:** those whose decoder has frames of its own that the display reads, with a
  converter behind it for the screen's format (`format_overlay_serves()`). For any other film
  the display refuses the overlay (`REFUSAL_OVERLAY`), and the front opens the tall screen of
  7.1 instead, without a requester. The same happens when the display cannot read the first
  frame.
- **Where there is no overlay** (an older `VideoCore.card`, no `hvs.codec`, an older
  `videocodec.library`) `display_overlay_usable()` is FALSE: the setting is greyed out in the
  settings window, kept as it is, and the full screen works as in 7.1.
- **ARexx:** `OVERLAY [ON|OFF]` answers the setting, whether the display has an overlay, and
  whether the picture is shown on it now.

The window's picture box is shown the same way, with the planes put where the box is on its
screen and a layer as large as the box:

- **Only while nothing covers the box.** A plane hides whatever the screen has under it:
  another window, a menu. `display_box_clear()` (`display_box.c`) says whether the box is clear: it lies on its
  screen whole, the screen is not dragged, the visible pieces of the window's layer cover the
  box, and the screen's layers are not locked. Intuition holds the lock of the screen's
  `Layer_Info` while a menu is open and while a window is dragged or sized, so
  `AttemptSemaphore()` failing on it tells both. The window's own layer is locked for a moment
  whenever something draws into the window, so that lock says nothing.
- **The engine looks when a decoder is attached and at every poll** (`box_follow()`), so the
  planes leave within a picture's time: both presenters are flushed and the overlay refuses with `REFUSAL_COVERED`. A window
  that only moved takes its planes along.
- **The front picks the way** (`gui_place.c`): the box's place says `overlay` when the
  setting is on, the display has an overlay, this film's decoder has not refused it and the box
  is clear. On `REFUSAL_COVERED` it names the place again without it, and the picture is copied
  into the window as in 7.2. A film whose decoder refused the overlay, in the window or on the
  full screen, is not tried on it again in either (`overlay_wanted()`). Its tick, four times a second, also notices a cover while the
  film stands still, and puts the box back on the overlay once it has been clear for two
  ticks. Each change is a new place for the engine: the pictures decoded ahead are dropped and
  decoded again.
- **Under the planes the box is black,** which is what shows for a moment when they leave. It
  is made black only once the planes show a picture (`box_blacken()`), so nothing flashes when
  they come. When they leave, the engine signals the front at once, which keeps the black
  short: it lasts until the first picture is copied into the window.

## 8. Audio output

- **One AHI unit**, chosen in the settings (by default the one AHI's prefs name as default).
  The low-level calls know no units, only modes, and no AHI call says which mode a unit
  plays in, so Kinora reads the unit's mode from AHI's prefs file as `ahi.device` does. The
  unit is played one of two ways, by a setting:
  - **Through AHI's low-level calls**, unless the setting shares the unit: the hardware of
    the unit's mode, two channels playing the same sample frames, one panned all the way
    left and the other all the way right, four buffers of about 20 ms played round and round
    on both. One `AHI_Play()` starts both channels together and the shared buffers keep them
    in step. AHI calls the sound hook as a channel starts a buffer, the first too, and the
    hook queues the next one with `AHISF_NONE`, which AHI joins on with no gap. The left
    channel's call signals the audio task, which tells the clock that buffer's time and
    fills the one just ended, which plays three buffers later: the task may be 60 ms late
    before a buffer plays twice. A late buffer would play its old sound again, or half old
    and half new, where a late write leaves a gap; hence the slack.
  - **Through `ahi.device`'s writes**, which share the unit with other programs: where the
    setting asks for it, and where the driver refuses the hardware, which a driver may do
    while `ahi.device` has a unit of it open for another program (it keeps a unit's hardware
    while anyone has the unit open). Two `CMD_WRITE` requests of about 40 ms in flight, each
    linked behind the other. `ahi.device` chains no further: a write linked behind one that
    is itself still waiting is moved to the playing list when that one is done, but never
    started.
- **Channels.** A stereo mode gets stereo, which the decoder mixes down (section 5). A 7.1
  mode (`AHIDB_MultiChannel`; only from `ahi.device` 6 on, with the 32-bit samples) gets the
  stream's channels placed in AHI's order (FL FR RL RR SL SR C LFE). The unit's mode decides,
  asked before the decoder opens.
- **Level.** AHI's pan law is linear: a channel gives volume × (1 - pan) to the left and
  volume × pan to the right, a stereo sample the same two to its two halves, and a 7.1 sample
  the left factor to its left sides, the right one to its right sides and their mean to its
  centre and LFE. So `ahi.device` plays a centred stream 6 dB low, stereo and 7.1 alike. The
  samples cannot make up for it: doubled, they clip before AHI halves them, in 16 bits and in
  32 alike. Only a request volume of 2.0 could, which is outside AHI's documented range and
  plays silence on a mode without a volume control, where AHI keeps of a volume only whether
  it is 1.0. The low-level calls get the level back within the documented ranges: the channel
  panned all the way left plays the left sides at full volume and the right ones not at all,
  the other the other way round, and the centre and LFE get half from each. A mode that
  cannot pan puts even channels left and odd ones right, which comes to the same. The mixer
  does twice the work for it, each channel mixing whole frames. AHI's mixer then divides by
  its channels where the mode pans (by half as many where it cannot, one here), and the
  master volume (`AHIET_MASTERVOLUME`, applied to the mixed sound, with clipping) multiplies
  that back: 2.0 on a stereo mode that pans, 1.0 on one that cannot and on a mono one, whose
  divide makes the two sides' mean. `ahi.device`'s "0 dB" scaling does the same. Kinora's volume is that master volume too, the channels
  staying at 1.0. It is set from the audio task only: AHI forbids `AHI_SetEffect()` in its
  hooks.
- **Pause** plays silence through the same requests or buffers, so the chain never breaks;
  what AHI already holds, 80 ms at most, is still heard. The unit or the hardware stays
  Kinora's while a file is loaded.
- **Rate.** The stream's rate is passed to AHI unchanged.
- **Times.** The ring keeps a write's film time only where it breaks off from the one before
  by more than 2 ms (a gap in the stream; Matroska's 1 ms rounding stays inside), and a block
  is timed from the last such mark at or before its first sample frame. So a gap moves the
  clock when its sound plays, not when it is decoded, half a second earlier.
- **Linked writes can stop for good** (`ahi.device`'s writes only). AHI's mixer marks a write
  finished at once, but only AHI's unit process (priority 2) takes it off its lists and
  replies it. A write linked to one in between, finished and not yet replied, is started on a
  free channel at once, but the old write keeps its link to it: when the unit process then
  retires the old write, it moves the new one again and gives it the old one's channel number,
  which need not be the channel it plays on. A write linked behind that one is attached to a
  silent channel and never plays, and the chain stops. A write linked to one already replied
  is not affected: it starts at once, as if it had no link. So the blocks are long for the
  unit process (40 ms: any hold-up of it longer than a block could hit the gap) and the engine
  runs below it (6.1). Taking the blocks back and sending them anew does not repair the
  channels the fault leaves wrong (seen on the PI4's Prelude: 170 such restarts, no block
  back), but closing the unit does, since `ahi.device` then ends its state when Kinora is its
  only user. So the engine watches the blocks come back and, after two seconds without one,
  has the unit closed, opened again and the blocks sent anew. The low-level way is watched the
  same: two seconds without a buffer starting, and the hardware is given back and taken again.

## 9. Files, and files over 2 GiB

- A film's file is read in one place, `demuxer_file.c` in `demuxer.library`: 256 KiB at a time,
  FFmpeg's buffer, and without stdio (libnix's `fseek()` drops its whole buffer).
- **Positions past 2 GiB**, measured with a file of numbered blocks:

  | Handler | 64-bit packets | `Seek()` from the start | `Seek()` from the end or relative |
  |---|---|---|---|
  | PFS3 19.2 (as installed) | not known | below 2 GiB only | below 2 GiB only |
  | smb2fs 53.10 | work | below 2 GiB only | work past 2 GiB |
  | FAT95 3.18 | not known | not tried with a large file | not tried |

  Sequential reading past 2 GiB works everywhere it was tried.
- A move therefore tries, in order: the 64-bit packets (the large-file PFS3 build and
  filesysbox, so smb2fs, implement them); plain `Seek()`; and, for a forward move it cannot
  make otherwise, reading through. A backward move past 2 GiB on a handler without the packets
  is refused, and the player says why.
- PFS3's normal build has the same limit. Only `pfs3aio-largefile` lifts it, on a volume
  switched with `setlargefile`, which no normal PFS3 handler mounts afterwards. Films over
  2 GiB are played from the smb share; Kinora does not ask for that PFS3.

## 10. Subtitles

- **Sources:** the film's text streams (SubRip, ASS events, MP4 timed text), and a SubRip file
  beside the film or opened by hand (a file without a cue changes nothing). Each becomes cues of
  one form: start, end, and plain UTF-8 text, with marks for the few things honoured.
- **Honoured:** italic and bold of SubRip (`<i>`, `<b>`) and ASS (`\i`, `\b`), drawn by
  slanting the glyphs' contours and by making them fat, since a font file has one cut; ASS's
  `\an7` to `\an9` and the older `\a5` to `\a7`, which put a cue at the top; line breaks.
  Other markup is dropped, and an ASS event's named style, its place (`\pos`, the margins)
  and its layer are not looked at, so events typeset to stand apart stack at the edge.
- **Rendering:** FreeType 2.14.3, linked statically: TrueType and OpenType fonts, the
  anti-aliased renderer and the stroker; no hinting, no variable or colour fonts. The font is
  DejaVu Sans, in the drawer `Fonts` beside the program, or a font file the user chooses.
  Text is UTF-8 from the file to the glyphs; the OS's 8-bit character sets are not involved.
  libass is not used.
- **Drawing:** a cue's characters are measured with the font's kerning, cut into lines and
  drawn once into two planes of coverage, the glyphs and the glyphs stroked to the outline's
  width. They become a mask of greys a byte a pixel, white text over a black outline, and the
  mask is written into every picture before it is shown, in the window and in full screen
  alike, nothing read back: the text's edge against its outline is smooth, the outline's edge
  against the picture is hard. The text's size follows the frame's rows, not the picture's:
  a frame's rows divided by 18 at the normal size, which the settings scale from 50 to 200 %.
  In video memory, writing a box of 1280 by 160 pixels takes 0.4 ms whole and 0.5 ms as runs;
  reading it back 1.7 ms, blending in place 38 ms (the same blend in Fast RAM: 2.8 ms). Hence
  nothing is blended.
- **The bars.** Where the picture leaves a bar under it (over it, for a cue at the top) and
  the cues fit there, they are written into the bar as plain coverage on black, smooth all
  round, once into each frame and not once a picture. Cues that do not fit stand at the
  frame's edge over bar and picture. What cues left in a bar is blacked out when its frame
  comes round without them: the subtitles keep a record for each of the decoder's frames.
- **On the overlay** (7.5) nothing can be written into the pictures, which are the decoder's
  own frames. The same masks go into the layer over them instead: a pixel of the text or its
  outline hides the film, any other lets it through. The layer keeps what is written, so a cue
  is written once into each of its two frames and taken away, by pixels that hide nothing, when
  the frame comes round without it. The statistics panel is kept the same way; the box behind
  its text lets about a fifth of the picture through (`PIXEL_PANEL32`). The panel lies over the
  stacks: it is drawn after them and writes every pixel of its place, and a stack that changes
  under it marks it to be written again in the same pass (`panel_damaged`).
- **Overlapping cues.** Every cue the time lies in is shown, eight at most (of more, those that
  started last). They stand in two stacks, one at the picture's foot and one at its top for
  the cues marked for the top; a stream's cues are kept across seeks and not added twice (same
  times, same text), since the cue on screen at a seek's target began before it and its packet
  does not come again. A stack knows its cues by serial number, never by pointer: a cue that
  comes early moves the ones behind it. A stack is drawn once each time its cues change. A cue keeps
  its place in its stack while it is shown, so it does not move when others come or go; a new
  one takes the place nearest the edge where it fits, and one that would make the stack
  taller than half the frame is left out. A stack stands a fixed gap from the frame's edge,
  in the bar or not: a gap that followed the stack's height would move the cues that stay.
  The gap is the settings' distance, 4 % of the frame's rows unless chosen otherwise (up to
  30 %), halved in a bar; cues raised out of the bar stand over the picture.
- **Kept across moves.** A stream's cues are kept, and one is not added twice when its times
  and its text are those of one there already (its packet read again after a move back): the
  cue on screen at a move's target began before it, and its packet does not come again. Two
  lines of the same times are both shown. The cues are kept by their start, each with the
  latest end among it and the cues before it, so finding a time's cues looks back only as far
  as one may still be shown.
- **The statistics' panel** is drawn the same way, in the picture's top left corner.

## 11. User interface

- **The code** is in `player/gui/`; `gui_private.h` lists its files by what each does.
- **The player's window:** the picture, a seek slider, previous, play/pause, stop and next,
  volume, and a status line with position, length and state. ReAction (`window.class`,
  `layout.gadget`), which ships with 3.2, as are the settings and playlist windows.
  The picture follows the window's size; a click on it plays or pauses, a double click there
  or on the full screen moves the picture between the two.
- **Menus:** Project (open, open URL, open recent, add to the playlist, open subtitles, close,
  settings, about, quit), View (full screen, statistics, the picture's shape), Play (play or pause, stop, jump
  to time, chapters, the sound and the subtitles moved in time, 50 ms and 250 ms a pick),
  Audio (the film's tracks), Subtitles (off, the film's tracks) and Playlist (next, previous,
  the playlist window). The menus hold what changes with the film; what is set once and left
  is in the settings window (user, 2026-11-27). They are made again from a table after a film
  opens and after every item picked; of several items picked in one go only the first counts.
- **The settings window:** the AHI unit and sharing it, and the audio track's languages
  preferred; the subtitles' font file, size and distance from the edge, and their languages
  preferred; the full screen's mode, the Workbench's or one chosen through ASL's
  screen mode requester, which lists only the modes the full screen can be in; how far a film
  by URL is read ahead, and whether a certificate that does not verify is accepted. A change
  takes effect at once, a film that stands still drawn again with it. Save writes the
  settings; Cancel, the close gadget and Esc put back what the window opened with, as does
  quitting with it open. There is no Use: the volume, the drawer and the recent films are
  written whenever the player quits, so a setting used for one run only would need a second
  copy of the settings.
- **The playlist window:** a list browser of the films by the titles their playlist gave them,
  else by their names, the open one marked, with Add,
  Remove, Up, Down and Clear; a double click or Return plays a film, Del takes it out, icons
  dropped on it join the list. It follows the playlist by a count of its changes, so
  whatever changed it (the window, a menu, ARexx, a drop, a film's end) it is shown anew on
  the event loop's next pass. The open film taken out of the list plays on; the playlist then
  keeps its place, so the film there is the next and the one before it the previous.
- **Keys** follow Media Player Classic where the Amiga keyboard allows: space, cursor left and
  right (ten seconds, to the key frame at or before), PgUp and PgDn (previous and next film), A and S (next audio and
  subtitle track), F (full screen), J (jump to time), I (statistics), Esc.
- **Full screen** is a borderless window on the player's own screen. A moving pointer brings
  the strip of controls up along the screen's foot for three seconds (7.1); the pointer shows
  only while the film is paused (7.1).
- **The playlist** is the films named on the command line, chosen in the file requester
  (several at once, films by their names' endings) or dropped on the window or the icon,
  listed in the playlist window and played one after the other; Project > Open URL takes an
  `http://` or `https://` address (6.6). A playlist file (`.pls`, `.m3u`, `.m3u8`), opened,
  added or dropped, puts its entries in its place, a name without a volume joined to the file's
  drawer, and opening it plays the first; an `.m3u8` with HLS's tags is a film. An address
  is a film too until it answers: one that answers with a playlist has its entries put in its
  place, only `http://` and `https://` addresses, as a server's playlist names no file of this
  machine, and the first plays (6.6). Both go through one function (`entries_put()` in
  `gui_playlist.c`), which tells a `.pls` from an M3U by its text. Each entry keeps its title
  from the playlist, if it gives one: an M3U's `#EXTINF:duration attributes,title` before the
  entry (the title after the first comma outside quotes), a `.pls`'s `TitleN`. It is made
  ISO-8859-1 for the screen. The entry is marked as listed: a playlist at its address is followed by
  the library, not put in the playlist again. At most 128 KB of a playlist file are read, and
  the playlist holds 256 films; a file that gives none is told in a requester, and ARexx `OPEN`
  answers -2 and the same sentence. The last five films that started playing are the
  recent ones, newest first, in Project > Open recent, under their titles where a playlist
  named them (a TV channel's), else their names. A recent film keeps its title when opened
  again, and takes it into the playlist.
- **Where a film was left:** when a film stops being the one open (another opens, Close, Quit)
  a recent film keeps its place, if it played ten seconds in and was left more than ten
  seconds before its end; one played to its end, a live stream and one that cannot be moved in
  keep none, and one whose server broke off keeps the place it got to. Opened again from anywhere but ARexx `OPEN` (the menus, the file requester, a drop,
  the command line, the playlist moving on), it asks first in an easy requester served from the
  loop, as the failure requester is: Continue opens it at the key frame at or before the place
  (`engine_open()`'s `from`), From the start at its start. The film asked about is found
  again by its name when answered, as the playlist may have changed meanwhile.
- **Languages preferred** (the settings, ARexx `AUDIOLANGUAGES` and `SUBTITLELANGUAGES`), lists
  of codes best first, take effect from the next film on (`engine_languages()`): the audio
  track in the first that the film has, else its default; the subtitles likewise, else none,
  a SubRip file beside the film coming first. A code matches whichever of a language's codes a
  container writes (`parsers/languages.c`: ISO 639-1, 639-2/T and 639-2/B for the 183 languages
  with a two-letter code, a BCP 47 tag's region set aside).
- **Settings** (unit, sharing it, volume, the last drawer, the font, the subtitles' size and
  distance, the full screen's mode, the read-ahead and the certificates of films by URL, the
  languages preferred, the recent films and where each was left (a `recentfilm=` line each:
  the place, a space, the path, which may hold any character; then a `recenttitle=` line with
  its title where a playlist named it, which an older Kinora passes over; an older Kinora's
  `recent=` line, the path alone, is still read), the playlist window's place) are kept in
  `ENVARC:Kinora.prefs`, lines of name=value read by tables; a name not known or a value out
  of range is passed over.
- **ARexx port `KINORA`:** PLAY, PAUSE, STOP, SEEK, OPEN, CLOSE, ADD, SUBTITLES, NEXT, PREVIOUS,
  FULLSCREEN, QUIT, STATUS, TITLE, TRACKS, AUDIO, SUBTITLE, UNIT, VOLUME, ASPECT, DELAY, CHAPTERS,
  PLAYLIST (with the playlist window's words; a film's title after its path and a tab), RECENT
  (likewise), RESUME, FONT, SUBTITLESIZE, SUBTITLEDISTANCE,
  AUDIOLANGUAGES, SUBTITLELANGUAGES, SCREENMODE, OVERLAY, SETTINGS (with Save and Cancel), STATISTICS, SIZE
  and ABOUT, answering in RESULT (OPEN: 0, or the engine's error and the sentence the requester
  shows, 6.5; it never asks whether to go on where a film was left, so a script is not held up).
  An answer holds up to 65535 characters, the most an ARexx string holds: all of a 256-film
  playlist unless its lines average over 255 characters. It is
  also how the features are checked on the machine: the agent's tree of the user interface
  sees a ReAction window's root layout, not the gadgets in it.
- **Statistics,** a panel written into each picture like a subtitle and summed up once a
  second, for the viewer: the file, the video and audio streams and where they go (the size
  shown, the AHI unit, shared or held), the backends that decode them as the libraries chose
  them (`VCA_BackendName`, `VCA_ConverterName`, `ACA_BackendName`), pictures a second with the
  drops, how late they are shown, what the decoder skips (6.3), the bit rates read, how far the
  reading and the decoding are ahead of the clock, and a film by URL's server, its name cut to
  60 characters, with TLS's version over HTTPS. A sound
  given up names why: no decoder took it, its decoder failed or gave no rate, or the AHI unit
  did not open, with the library's error. Its lines stay short, since a panel
  wider than the picture is not drawn. ARexx `STATISTICS` answers those lines and the engine's
  inner workings behind them: which of the drops were decoded late, the pictures retimed and the
  jumps to a key frame (6.3), the server's address, the protocol and TLS's cipher,
  the frame and the picture's place in it, the full screen's parts,
  the queues' packets, the chunks AHI played and its restarts, the clock and its state, where
  the last move landed, and where the engine's parts stand. That is how a film that does not
  move is looked into.
- **About** (Project > About..., Amiga-?, ARexx `ABOUT`): Kinora's version and date and the
  versions of the libraries it opened, in an easy requester served from the loop as the
  failure requester is (`gui_requester.c`): one of the two is up at a time.
- **No screen blanker inhibit:** an empty mouse event every ten seconds while playing did not
  keep the blanker away.

## 12. Repository and build

```
kinora/
  demuxer/          the library: FFmpeg's demuxer, what it reads from (files, the network, HLS) and
                    what is done to its packets
  parsers/          plain C without Amiga calls, tested on the host: the ICY layer, playlists,
                    SubRip files, languages, UTF-8
  audiocodec/       the frontend; ffmpeg/ the backend
  videocodec-ffmpeg/ ffmpegvideo.codec, videocodec.library's backend with FFmpeg's video decoders
  player/           engine/, display/, audio/, subtitles/, gui/, and what several of them use:
                    a film's times as text, a file read whole, the timer that wakes a task
  tools/            FilmInfo; PgoDump (profile-generating builds only)
  ffmpeg/           how FFmpeg is built: CMake glue, the Amiga shim, the branchless clamps,
                    the profile writer; what the libraries that carry it share
  profiles/         the profile-guided builds' profiles, one drawer per FFmpeg configuration
  freetype/         how FreeType is built for the player
  external/         FFmpeg n9.0.2, FreeType, emu68-common: submodules, never modified;
                    videocodec-library and rpivid-codec: the video libraries, repositories
                    of their own that Kinora builds and ships
  patches/          our FFmpeg patches, applied to a copy in the build tree
  scripts/          docker-build.sh, build-ffmpeg.sh, pgo-train.py (the training round)
  include/          public headers (libraries/), sfd files, the units of time
  installer/, dist/ the Installer script, the icons and the font
  tests/            the code gates, the hardware suite, the material and the training material
  docs/
```

- CMake with the Amiga build container, as the driver stack. FFmpeg is built by its own
  configure and make inside the same container, once per configuration, and the two results
  are linked into the two binaries.
- `emu68-common` is a submodule, used for what it has: the library skeleton, debug output,
  the test harness.
- **The video libraries are built here, not taken from elsewhere.** `videocodec-library`
  (`videocodec.library`, `videocore.codec`, `vcjpeg.datatype`, `VCInfo`, `VCGrab`) and
  `rpivid-codec` (`rpivid.codec`) are submodules, each a repository with its own version.
  `scripts/docker-build.sh` builds them after `emu68-common` into `build/video-prefix`;
  Kinora finds `VideoCodec` there, takes `videocodec.h` from it, and its install tree and
  archive carry their files. Each part lives with its main backend: what is built from FFmpeg
  is in this tree, the VideoCore's in `videocodec-library`. `vchiq.device`, the link under
  `videocore.codec`, stays in the Emu68 driver stack.
- **One version for the repository,** which every binary reports.
- **No example programs:** Kinora is the example of the libraries' use, and `FilmInfo`
  shows what each library makes of a file: one shell tool for the container, the sound, the
  video and the codec tables, in `name=value` lines the tests read. The video libraries'
  setup check is their own `VCInfo`, which knows no film.
- The package target makes the release archive with its Installer script.

## 13. Testing

- **`tests/run.sh host`:** no Amiga: the code gates (a kernel-doc comment on every function,
  the complexity limit, no peripheral's address), and the units of plain C built with the host's
  compiler, warnings as errors, and run, a test program each (`tests/host/test_units.py`):
  - `parsers/` (`parsers_test.c`) against ICY bodies and playlists cut at every size, and a TV
    channel list's titles;
  - the skip ladder (6.3, `skip_test.c`): its steps, proofs, jumps and steps back, and a
    hold-up's burst of late pictures taking no step;
  - a live source's timeline (4.2, `timeline_test.c`): times that run on left alone, a gap under
    10 s kept, a stream that pauses for longer while the other runs on left alone, FFmpeg's wrap
    guessed and a restart taken into the shift, a step back past 0.1 s a jump, a stream chosen
    again brought to the others, and after a jump each stream's first packet lifted to where that
    stream was expected, by its decode time (sound whose packets mostly come untimed) and by when
    it is shown (a picture shown later than the reordering before the jump);
  - a SubRip file's cues (section 10, `subrip_test.c`): its counts, times, line ends and byte-order
    mark, and files that are not quite SubRip;
  - the sound's ring (section 8, `audio_ring_test.c`): samples in and out round its end, a gap's time
    told where its sound plays, silence behind what there is;
  - a film's times as people read and type them (`film_time_test.c`);
  - a film's name as people see it (`film_name_test.c`): its label and its drawer, from a path or an
    address, and a password in an address never shown.

  And the logic tier (`tests/logic/`): code that reads the device tree, built for the 68k and run
  under vamos over the boards' trees (CM4, Pi 3, Pi 5, each as Emu68 hands it out today and as it
  will) and made-up ones (`tests/trees/`): where ffmpegvideo.codec's pictures live (section 14). It
  needs `vamos` and `dtc`, and fails without them; CI, which has neither, leaves it out
  (`-m "not logic"`).
- **`tests/run.sh hw --server <machine>`:** a pytest suite on the common harness
  (`emu68test`) that installs the build in its real places first (the machine's own files are
  kept on the host) and runs on the Amiga:
  - the demuxer, through `FilmInfo`: every packet of five containers against ffprobe, and of
    the sound files against the host's build of the same demuxers, the streams, tracks and
    chapters described, moves to the key frame before and to the film's start, times from the
    film's start where the file's own start at an hour, files that are no films refused;
  - the network, through `FilmInfo` and the player, against `tests/kinoratest/netserver.py`,
    which the suite starts in Windows Python on the PC (WSL's own address is out of the
    Amiga's reach): films over HTTP and HTTPS (4.1, 6.6), radio with its titles each at its
    packet and one of every kind played, playlists followed or handed over, HLS recorded (moved
    in, too) and live (its sound off and on without a stop, too), a master's variants (4.2);
  - the sound, through `FilmInfo AUDIO`: the codec table, fourteen codecs decoded to within one
    step of the host's decode of the same FFmpeg source, the mix down, 32-bit output;
  - the video decoders, through `FilmInfo VIDEO`: their rows, each codec's pictures bit for bit
    as the host's decode of the same FFmpeg source gives them (an MD5 a picture), also in AVI
    and programme streams, each picture at its time, one picture's time after the one before
    (AVI's decode-order times, DivX 5's packed B-pictures, which `tests/material/avi_pack.py`
    makes since ffmpeg cannot), the choice of backend (H.264 goes to the VideoCore where it
    has that decoder, else to the 68k, which refuses 720p), skipping,
    a move, the chain to RGB, and each codec's share of the CPU;
  - the player, through its ARexx port: a film to its end without drops (also from AVI and a
    VOB, with their sound, and with sound that starts late, stops for a while or never comes),
    pictures at one time each given its own, a film too heavy for the
    68k leaving out its B-pictures and one without them jumping to its key frames, time kept against
    the host's clock, pause, moves, tracks, subtitles seen on the screen (a line of Polish,
    Russian and Greek against the host's drawing of it with the same font, another font,
    slanted and heavy words, a cue at the top and one in the bar under a wide picture, a cue
    at 150 % and raised from the foot), the statistics, forty moves in a paused film, the
    film going on after a job of higher priority held the machine, full screen and back, the
    Workbench whole after quitting there, its screen mode chosen or gone, the shapes while paused, the playlist and its window's words,
    playlist files and playlists by address put in the playlist with their titles,
    the recent films, chapters, delays, settings and the settings window's Save and Cancel,
    and films that do not open said why (a missing file, one that is no film, a video the
    decoder refuses), the requester up meanwhile without holding the port.
- **The player's films are in the codec the machine's hardware decodes:** H.264, or H.265 on
  a machine without a hardware H.264 decoder (a Pi 5), where the 68k decodes H.264 only at
  standard definition. `tests/material/make.sh` makes the second set with
  `KINORA_TEST_FILMS=h265` into `build/test-material-h265/`, and the suite picks the set by
  the machine's codec table. Everything else is the same in both sets.
- **The material** is made with the host's ffmpeg; the references come from host builds of the
  patched FFmpeg source the libraries are built from (`pkcount` counts each stream's packets
  through them, HLS's segments read by FFmpeg's own `hls`).

## 14. `ffmpegvideo.codec`: video decoded on the 68k

The VideoCore decodes H.264 and MJPEG and the HEVC block H.265. The other codecs films come
in are decoded by FFmpeg on the 68k, in `LIBS:videocodec/ffmpegvideo.codec`, a backend of
`videocodec.library` like the VideoCore's: a player opens a decoder session and gets pictures,
whoever decodes them, and the converter behind the decoder scales them and makes RGB, so the
68k touches no pixel beyond decoding it.

- **Names of their own.** Exec finds a library already in memory by its name without the
  drawer, so with one name in both drawers, an `OpenLibrary()` of the video backend could be
  answered with the audio one in memory: the two are `ffmpegvideo.codec` and
  `ffmpegaudio.codec`.
- **Codecs:** MPEG-1, MPEG-2, MPEG-4 Part 2 (Xvid, DivX 4 and later), MS-MPEG4 versions 1 to 3
  (DivX 3; the version from the container's FourCC), H.263 (with H.263+, Sorenson Spark and
  Intel's), Theora. Not VP8, which needs 1.6 CPUs at standard definition, nor VP9, AV1, VC-1
  or a second H.265.
- **H.264 up to 720×576,** for a machine whose hardware does not decode it (a Pi 5): where the
  VideoCore has its row, that row's priority takes every H.264 film, as before. The limit is
  what keeps up. On the PI5 (BCM2712 at 2.4 GHz), 20 s of Tears of Steel at 25 pictures a
  second, High profile, as a share of one CPU: 0.49 at 720×400 and 1.5 Mbit/s, 0.72 at
  720×576 and 2.5 Mbit/s, 1.44 at 1280×720 and 4 Mbit/s (1.05 in Baseline), 2.98 at 1080p. A
  third of that is the deblocking filter: without it the same films take 0.33, 0.49 and 0.93,
  so 720p stays out of reach by switches alone (`AV_CODEC_FLAG2_FAST` gains nothing).
  A 720p film decoded so, in full screen, left the rest of the system no time at all. Larger
  films are refused with the plain message, 10-bit ones by the frames' format. The decoder
  doubles the binary. Its SEI code calls FFmpeg's byte swappers, which configure selects only
  for other decoders: `codec_bswap.c` has them.
- **Rows of priority 0,** sessions only, I420 out: the VideoCore keeps what it decodes, and a
  client asking for RGB gets the VideoCore's converter behind this decoder (architecture.md of
  videocodec-library, 4.1). The rows' sizes are what the formats allow, not what keeps up: up to
  1920×1088 (H.263 its own 1408×1152), a picture of larger area refused. A machine at
  2.5 GHz plays what one at 1.8 cannot, and a film that chokes skips (below); the hardware
  rows' limits were hard ones, past which the firmware breaks.

What it costs, on the CM4 at 1.8 GHz, the profile-guided build, as a share of one CPU in real
time: 40 s of Tears of Steel (live action and battle, parts the training never sees) read from
`RAM:` by `FilmInfo VIDEO` at priority 6 as fast as it goes, so the reading, the hand-offs between the
client, the session's process and FFmpeg, and the converter's calls are counted too:

| Film | Decoding | To a window | To 1920×1080 |
|---|---|---|---|
| Xvid 720×400, 1.2 Mbit/s | 21.5 % | 25.5 % | 27.3 % |
| DivX 3 720×400 | 18.5 % | | |
| Xvid with quarter-pixel vectors and GMC | 44.3 % | | |
| Theora 720×400 | 34.6 % | | |
| MPEG-2 576i, 6 Mbit/s | 42.9 % | 47.5 % | 49.0 % |
| Xvid 1280×534, 3.5 Mbit/s | 49.9 % | | 56.2 % |
| MPEG-2 1080i, 15 Mbit/s | 166 % in the probe, before the IDCTs of 14.2; not measured since | | |

Kinora's FFmpeg as it was built before (`--enable-small`) took 49 % for the Xvid film and 89 %
for the MPEG-2 one, FFmpeg's decoder alone. The decoder alone, from memory in one task, was 2
to 4 points less than the table: the probe's 19 % and 38.5 %; the rest is the reading (half a
point to one), the session's hand-offs, and a training of twelve codecs where the probe's had
four. The converter costs the 68k 1.0 ms a picture to a window and 1.6 ms to a whole 1080p
frame (the round trips to the VPU), and decoding beside it runs 1 to 3 points slower (the
ISP's memory traffic). The worst second of each is about half again its average: MPEG-2 576i
peaked at 51 % in the probe.

### 14.1 A session

```mermaid
flowchart LR
    client["client's task<br/>(Kinora's engine)"] -- "VC_SendPacket()" --> input["input packets<br/>in order"]
    input --> process["the session's process<br/>FFmpeg's decoder"]
    process -- "packet back" --> client
    process -- "get_buffer2" --> pool["frames: I420<br/>FFmpeg writes them"]
    pool -- "VCIT_Frame" --> chain["the converter<br/>(the VideoCore's ISP)"]
    chain -- "frame back" --> pool
    chain -- "RGB" --> client
```

- **A process a session,** named after the client's task with " decoder" behind (Kinora's is
  "Kinora engine decoder", so Executive's `TASK Kinora* NOSCHEDULE` covers it), one priority
  below the client: the engine's sound decoding, its copies and its subtitles go first, and
  the video takes what is left. The client's calls never wait for a picture: `VC_SendPacket()`
  queues, `VC_Poll()` hands over what the process has finished, and the process signals the
  client as the session's rules say. FFmpeg has one caller at a time (rule 7), so two
  sessions decode by turns.
- **Input.** The library's own packets (8 of 256 KB unless asked otherwise, each with
  FFmpeg's padding behind it). A framed session (`VCA_Framed`: a picture cut over packets
  marked at its start and end, the pieces between marked neither) has its pieces joined again
  in FFmpeg's packet, the one copy a picture gets; an unframed one goes through FFmpeg's
  parser for the codec (MPEG-1, MPEG-2 and MPEG-4 come as any cut of their start codes), which
  reads the packet in place. A packet comes back once its bytes are used: the client is held
  to the decoder's pace, and the packets it holds back stay in its queue. Times go through as
  microseconds; FFmpeg's best-effort time is each picture's.
- **Frames.** FFmpeg decodes into the session's frames (`get_buffer2`), made when the
  picture's size is first known: I420, each row of whole 64 bytes, the luma rows a multiple of
  16 and at least as many as FFmpeg writes (an MPEG-4 picture of 400 rows writes 416), the two
  chroma planes after them, every frame on a 64-byte line: what the VideoCore's converter
  imports. The VPU reaches only a part of the Pi's RAM (the lowest GiB of a Pi 4's), which the
  device tree tells at the node of its message interface (`brcm,bcm2711-vchiq`, on a Pi 3
  `brcm,bcm2836-vchiq`). So the frames come from emu68-common's DMA pool over the Fast RAM regions
  wholly within it, as rpivid.codec's do, and never from beyond it: a picture without room there
  fails the session. A machine without that node (a Pi 5) has no converter that imports, and there
  every region will do. Plain Fast RAM fills
  the low GiB first (Exec's list has it first, all at one priority), so a large file in `RAM:`
  can take all of it, and then no 68k-decoded film shows a picture until the memory comes
  back. `VCStreamInfo` gives the frame (width in the row's pixels, the rows) and
  the picture as its crop, which the chain passes on as the converter's source rectangle. 8
  frames unless asked (4 to 32): FFmpeg holds two or three as references, the converter one
  or two, the rest let the decoder run ahead. A frame is free again when FFmpeg and the client
  have both let go of it; with none free, the process waits for one. A flush or a close ends
  the wait, and the picture asked for fails with `AVERROR_EXIT`: the decoders pass
  `get_buffer2`'s error on as their own, and FFmpeg aborts on a decoder that answers
  `AVERROR(EAGAIN)`, which took the film's picture with it when a move came while the decoder
  waited (a film standing still, its frames all held). A new size makes a new set
  (`VCEV_StreamInfo` again, `VCB_OutputFrame()` lists the new one), and the old set goes when
  its last frame is free.
- **Colour.** From the stream (its matrix and range as FFmpeg read them, and for a stream that
  names none the usual guess: BT.709 from 720 rows up, BT.601 below, limited range), or
  `VCA_ColorSpace` when the client knows better.
- **Moves and the end.** `VC_Flush()` gives the queued packets back unused and drops the
  pictures not yet handed out; the process flushes FFmpeg before it decodes anything sent
  after, and a picture it was decoding at the flush is dropped when it comes out. An empty
  packet marked `VCPF_EndOfStream` drains FFmpeg, and `VCEV_EndOfStream` follows the last
  picture; the session then takes a stream again.
- **Errors.** A damaged picture is FFmpeg's to conceal and no error; out of memory, a picture
  larger than the row allows, or FFmpeg calling `exit()` (which lands in the call, as in the
  other two binaries) fails the session with `VCEV_Error`.
- **Skipping** (`VCA_Skip`, new in videocodec.library 0.7, at the open and with
  `VC_SetAttrsTags()`): `VCSK_None`, `VCSK_NonReference` (the pictures no other picture is
  decoded from: B-pictures), `VCSK_NonKey` (all but the key frames). FFmpeg's `skip_frame`:
  a skipped picture is not decoded and not handed out, so the client sees fewer pictures, each
  shown longer. Without B-pictures MPEG-2 576i costs about a third of its decode, key frames
  alone a few points. The engine's use of it is in 6.3; backends that cannot skip ignore it.
- **Counters** (`VCInfo COUNTERS`): pictures handed out, packets FFmpeg could not decode, and how
  often the process waited for a free frame.

### 14.2 The IDCTs

FFmpeg's 8-bit simple IDCT (MPEG-1, MPEG-2, DivX 3, H.263 and MPEG-4 from other encoders) and
Xvid's, bit for bit, laid out for Emu68 (patch 0003, `libavcodec/m68k/`, chosen where FFmpeg
chose exactly these two; lowres, other depths and other IDCTs keep FFmpeg's):

- a mask of the rows that hold coefficients picks one of nine column passes made for it (rows
  0, 0-1, 0-2, 0-3, the same with row 7, which MPEG-2's mismatch control fills in half its
  blocks, and all), so no column tests its rows;
- a block whose coefficients are all in column 0 (more than half of DivX 3's, four in ten of
  Xvid's) needs one column transform: whole rows are stored, or added four pixels at a time
  with saturation done in a word;
- every product is one `muls.w`, where gcc makes shift-and-add chains of 10 to 20 instructions;
  clamping is a load from a table; Xvid's column pass writes the clamped pixels itself instead
  of a second pass over the block;
- the simple IDCT's column passes are in 68k assembly, made by one macro from the row mask: 5
  instructions a pixel to put, 7 to add, against gcc's 8 to 10.

Per block on the CM4: MPEG-2 add 1955 → 1109 ns, put 1872 → 1031; Xvid add 1643 → 1044, put
1488 → 744; DivX 3 put 1975 → 516. In the decoder: MPEG-2 576i 46 → 39 %, DivX 3 22 → 16 %,
Xvid 21 → 19 %. What is left of MPEG-2's time: the IDCT 14 points, motion compensation 10,
the bitstream 10.
