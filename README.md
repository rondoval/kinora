# Kinora

A film player for AmigaOS 3.2 on a PiStorm with a Raspberry Pi 4, CM4 or Pi 5 under Emu68, in
the style of Media Player Classic: one window, the picture above simple playback controls,
everything else in the menus. The Pi's video hardware decodes H.264 and H.265, the 68k the
older codecs; the sound plays through AHI, and text subtitles are drawn into the picture.
Films play in the window or full screen, from a disk or over the network. What a Pi 5 plays
differs from the others: see [What it plays](#what-it-plays).

## Installing

Download `Kinora-<version>.lha` and unpack it anywhere, for example with
`lha x Kinora-<version>.lha RAM:`. It unpacks into a drawer `Kinora-<version>`: open it and
double-click `Install`. The Installer asks what to install and where the drawer `Kinora` goes
(`SYS:Utilities` unless you choose another), and says which of the parts Kinora needs (below)
it did not find. Kinora can be installed first and those parts later; until then films do not
open.

| What | Where |
|---|---|
| `Kinora`, its icon, the drawer `Fonts` | the drawer chosen |
| `demuxer.library`, `audiocodec.library` | `LIBS:` |
| `ffmpegaudio.codec` | `LIBS:audiocodec/` |
| the video libraries: `videocodec.library` | `LIBS:` |
| their codec drivers: `videocore.codec`, `rpivid.codec`, `pisp.codec`, `hvs.codec`, `ffmpegvideo.codec` | `LIBS:videocodec/` |
| `VCInfo`, which checks the video libraries | `C:` |
| `vcjpeg.datatype`, faster JPEG pictures in every program (not on a Pi 5) | `SYS:Classes/DataTypes/` and `SYS:Storage/DataTypes/`, if wanted |
| `VCGrab`, a screen recorder (not on a Pi 5) | `SYS:Tools/Commodities/`, if wanted |
| `FilmInfo`, which says what a film holds | `C:`, if wanted |

The video libraries can also be installed alone, for other programs that use them. Files
already there are updated; the Installer asks before it replaces a newer one with an older
one. To remove Kinora, delete its drawer, the files above and the `AddDataTypes` line
`vcjpeg.datatype` put in `S:User-Startup`. Its settings are in `ENVARC:Kinora.prefs`.

## What it needs

| | Pi 4, CM4 | Pi 5 |
|---|---|---|
| **Emu68** | 26.0 or newer | 26.0 or newer |
| **`vchiq.device`** | needed | not needed |
| **`dtoverlay=cma`** in `config.txt` | needed | not needed |
| **`dtoverlay=videocore,mem=32`** in `config.txt` | for full screen | for full screen |

A Pi 3 needs what a Pi 4 does. It is untested. On every Pi:

- AmigaOS 3.2.
- Picasso96 with Emu68's graphics card driver.
- AHI.
- For films over the network, a TCP/IP stack and AmiSSL 6.1 or later
  ([AmiSSL](https://github.com/jens-maus/amissl), also on Aminet), for plain HTTP too.

`vchiq.device` is the link to the Pi's VideoCore. The Install script of the
[Emu68 driver stack](https://github.com/rondoval/emu68-driver-stack) installs it. `config.txt`
is on the Pi's boot partition: restart the Pi after a change (Ctrl-Amiga-Amiga, or off and on).

Full screen keeps four pictures in the graphics card's memory, for which it needs the 32 MB.
Emu68's default of 16 MB has room for one at 1080p, and full screen then plays less smoothly
than the window.

## What it plays

| | Supported |
|---|---|
| Containers | Matroska and WebM (`.mkv`, `.webm`); MP4 and QuickTime (`.mp4`, `.m4v`, `.mov`); MPEG transport streams (`.ts`, `.m2ts`); MPEG programme streams, as VCDs and DVDs hold them (`.mpg`, `.mpeg`, `.vob`); AVI (`.avi`, `.divx`); MPEG-1 and MPEG-2 video alone (`.m1v`, `.m2v`); sound files: MP3 (`.mp3`), AAC (`.aac`), Ogg Vorbis and Opus (`.ogg`, `.oga`, `.opus`), FLAC (`.flac`) |
| Video | H.264 and H.265, by the Pi (next table); MPEG-1, MPEG-2, MPEG-4 part 2 (Xvid, DivX), DivX 3, H.263 and Theora on the 68k |
| Audio | AAC (LC, HE, HE v2, also as LATM in transport streams); AC-3; E-AC-3; DTS; Dolby TrueHD; MP3; MP2; Opus; Vorbis; FLAC; PCM (8, 16, 24 and 32 bit, 32-bit float); a DVD's LPCM; IMA and Microsoft ADPCM; A-law and µ-law |
| Subtitles | SubRip, ASS/SSA and MP4 timed text inside the film; a SubRip file (`.srt`) beside it or opened by hand |
| Playlists | `.pls`, `.m3u` and `.m3u8` files and addresses: their films and addresses go into the playlist, under the names the list gives them |

What depends on the Pi:

| | Pi 4, CM4 | Pi 5 | Pi 3 (untested) |
|---|---|---|---|
| H.264, 8-bit | up to 1080p | up to 720×576, on the 68k | up to 1080p |
| H.265, 8-bit and 10-bit | up to 4K (4096×2304) | up to 4K (4096×2304) | no |
| Full screen | 16, 24 and 32 bits | 24 and 32 bits | 16, 24 and 32 bits |

10-bit films are shown at 8 bits, and HDR ones look pale, as their wide colours are not
converted. On a Pi 4 or CM4 a 10-bit 4K film may not reach its full rate.

Films also play over the network, from an `http://` or `https://` address (a film file on a
server or a NAS): Project > Open URL... (U with the right Amiga key). A user and password in
the address (`http://user:password@host/film.mkv`) are sent to that server; such a film is
never kept among the recent ones.

Internet radio plays the same way: open a station's address. The window's title shows the
station's name and the title playing, which changes as the songs do. A station that drops the
connection is connected to again.

An address that is a playlist (the `.pls` or `.m3u` link many stations give, or a TV channel
list) puts its entries in the playlist under the names the list gives them, and the first
plays; pick another in the playlist window. The playlist holds 256 films.

HLS streams (an `.m3u8` address: broadcasters, IPTV, cameras) play too, recorded or live. Of
the picture sizes a stream offers, Kinora plays the best one your machine decodes that is no
larger than the full screen's mode; View > Statistics says which.

On a Pi 5 the Amiga can freeze while an H.265 film plays with sound through a Zorro II sound
card. The fault is in Emu68, not in Kinora. Until it is fixed, choose another AHI unit there,
such as Paula or USB sound.

Not played:

- other video codecs (VP8, VP9, AV1, VC-1), 10-bit H.264, and H.264 above the sizes in the
  table;
- picture subtitles (Blu-ray PGS, DVD VobSub, DVB);
- a DVD's menus: its `.vob` files play one at a time;
- over the network, encrypted HLS streams, DASH and RTSP.

H.264 with B-pictures in AVI, which is rare, comes out of order.

What the 68k decodes takes much of the processor: films of DVD size keep up, larger ones
may not. Then Kinora skips pictures and the sound goes on. Interlaced video (from television
and DVDs) is shown combed.

Sound with more than two channels is mixed down to stereo unless the AHI unit's mode is a 7.1
one. Files over 2 GiB play from file systems that can seek that far; PFS3 cannot.

Transport and programme streams (`.ts`, `.m2ts`, `.mpg`, `.mpeg`, `.vob`) have no index of
their key frames, the pictures a film can start from, so a jump in them looks for one up to
16 s back. TV recordings and DVDs have one every second or two; in a film whose key frames are
further apart, the sound starts at the time asked for and the picture only at the next key
frame.

In a live stream, another audio track, or the sound turned off and on again, starts where
Kinora has read the stream to, a few seconds ahead of the picture: until the picture gets
there, the film plays on in silence.

## Using it

Start Kinora from its icon, or from a shell with films to play: `Kinora film.mkv other.mp4`.
Drop films on the window or on the icon, or open them from the Project menu; Project > Open
recent plays one of the last five films, a TV channel from a channel list under its name.
Project > Close empties the player and keeps the playlist. Project > About... (? with the
right Amiga key) says Kinora's version and its libraries'.

A recent film closed on its way keeps its place: opened again, Kinora asks whether to go on
from there or start it from the beginning. A film that played to its end, or was closed in its
first or last ten seconds, starts from the beginning without asking.

The playlist window (Playlist > Show the playlist..., or L) lists the films, by the names
their playlist gives them where it does, the one playing marked. A double click or Return
plays a film, Del takes it out, Up and Down move it, and icons dropped on the window join the
list. Taken out, the film playing plays on.

| Key | Does |
|---|---|
| Space, or a click on the picture in the window | play, pause |
| A double click on the picture | full screen and back |
| Cursor left, right | about ten seconds back, on |
| F | full screen and back; Esc leaves it |
| A, S | the next audio track, the next subtitle track |
| PgUp, PgDn | the playlist's film before, the next one |
| L | the playlist window |
| J (with the right Amiga key) | jump to a time |
| I | statistics in the picture's corner, and away again |

In full screen the controls come up along the screen's foot when the pointer moves; the
pointer itself shows only while the film is paused (Space), since the picture flips under it
while it plays. The full screen takes the Workbench's screen mode, or one chosen in the
settings: a 50 Hz mode shows films of 25 pictures a second smoothly, and a smaller mode leaves
fewer pixels to fill.

The slider, Jump to time and the chapters go to the time you ask for. Kinora first decodes the
pictures from the key frame before it, so the picture can take a moment to come back. The
cursor keys go to a key frame, which can be some seconds off, and their picture is there at
once.

A film over the network is read ahead by ten seconds (the settings change it). The status line
says "Opening" while it opens, and "Buffering" with how far, when the network falls behind:
the picture then stands and the sound waits until three seconds are read ahead. A film whose
server names no end shows "live" for its length and cannot be moved in. A server that cannot
move in a film (it answers no range requests) plays it from the start only.

Subtitles come from the film or from a `.srt` file of the same name beside it. They are drawn
with DejaVu Sans, which has Latin, Greek and Cyrillic letters; for other scripts choose a
TrueType or OpenType font that has them in the settings. Scripts that join their letters or
run from the right do not come out right.

Project > Settings... opens the settings:

| Group | Sets |
|---|---|
| Sound | the AHI unit, and whether to share it with other programs; the languages of the audio track preferred, best first (`pol, eng`) |
| Subtitles | the font file (the Kinora's button goes back to Kinora's own), the size (50 to 200 %), the distance from the picture's foot (0 to 30 % of its height); the languages preferred, which shows the film's subtitles in the first it has (with none, subtitles stay off unless a `.srt` file lies beside the film) |
| Full screen | the Workbench's screen mode, or one of the modes Kinora can show in; experimental: whether the picture is shown on the display's overlay, in the window too |
| Network | how far a film over the network is read ahead (2 to 60 seconds, from the next open or move); whether a server's certificate that does not verify is accepted (an HTTPS server with a certificate of its own, as on a NAS) |

What you change shows at once; pause the film to judge the subtitles. Save keeps the settings
for later runs, Cancel puts back the ones the window opened with.

The overlay is experimental. It needs a special `VideoCore.card`, which is not part of Emu68
and may never be; without it the setting is greyed out. With it the Pi's display scales the picture and
converts its colours, which lets a 10-bit 4K film play at its full rate on a Pi 4 or CM4.

Kinora plays 7.1 where the unit's mode in AHI's prefs is a 7.1 one, and stereo otherwise.
While a film is loaded Kinora holds the unit's sound hardware, so other programs may not be
heard through it. Sharing the unit they can, and Kinora plays 6 dB quieter; it shares the unit
that way too when another program already holds it.

The volume, the last drawer, the recent films and the playlist window's place are remembered
from one run to the next.

## When pictures are dropped, or a film does not play

A film that does not open, or whose video stops, brings up a requester that says why: the
file could not be read, it is no kind of film Kinora reads, or its video is more than the
decoder can do (with the video's codec and size). A film whose video stopped plays its sound
on.

The key I shows what is playing, which codec drivers decode it, and whether it keeps up; for a
film over the network also the server and, over HTTPS, the TLS version. When the machine
cannot decode a film fast enough, its Pictures line says how many pictures came too late from
the decoder, what Kinora leaves out, and how often it jumped to the next key frame to catch
up. The ARexx command `STATISTICS` answers the same and more (the server's address, the
protocol, the TLS cipher), for a report of a film that does not play as it should.

On a Pi 5 an H.264 film larger than 720×576 does not open. Convert it to H.265 on a PC:

```sh
ffmpeg -i film.mp4 -c:v libx265 -pix_fmt yuv420p -c:a copy film-h265.mp4
```

If you use Executive, it moves programs' priorities by how much they use the processor, and in
full screen that costs Kinora pictures. To keep Kinora's own priorities, add this line to
`S:Executive.prefs`, with tabs between its fields, and reboot:

```
TASK		Kinora*		NOSCHEDULE
```

ExecutivePrefs makes the same entry: on its Tasks page a new one of type TASK, named
`Kinora*`, its action NOSCHEDULE and its priority left empty.

`VCInfo` checks the video libraries and says what to fix; `VCInfo CODECS` lists what they
decode. A codec driver without codecs is one this Pi has no hardware for, as `videocore.codec`
on a Pi 5. When the VideoCore does not answer, `VCInfo` sends you to the driver stack's
`VCHIQInfo`.

`FilmInfo` tells what the libraries make of a film:

| Command | Says |
|---|---|
| `FilmInfo` | the sound and video codecs that can be decoded |
| `FilmInfo film.mkv` | the film's container, streams and chapters |
| `FilmInfo film.mkv AUDIO` | decodes the sound and says what came out |
| `FilmInfo film.mkv VIDEO` | decodes the video as fast as it can and says what came out and how long it took |

A decode goes through the whole film, which on the 68k takes as long as the film or longer:
add `PACKETS 500` for the first 500 packets. Ctrl-C stops it and prints what came out.

## Driving it from other programs

Kinora's ARexx port is `KINORA`. Its commands: `PLAY`, `PAUSE`, `STOP`, `SEEK <ms>`,
`CLOSE`, `ADD <file>`, `NEXT`, `PREVIOUS`, `SIZE <width> <height>`,
`FONT <file>`, `SUBTITLES <file>`, `STATUS`, `STATISTICS`, `TRACKS`, `AUDIO`, `SUBTITLE`,
`UNIT`, `VOLUME`, `ASPECT`, `DELAY`, `CHAPTERS`, `QUIT`, and:

| Command | Does |
|---|---|
| `OPEN <film>` | plays a film, a file or an `http://` or `https://` address, in place of the playlist, from its start (it never asks whether to go on where the film was left); a playlist's films, a file's or an address's, in its place, the first of them playing; answers once the film is open: 0, or a negative number and why the film did not open, as the requester says it; return code 5 when another film was opened meanwhile |
| `FULLSCREEN` | goes full screen, or back to the window; answers 1 on the full screen, 0 in the window, and after 0 why the full screen was refused, as the requester says it |
| `PLAYLIST [SHOW\|HIDE\|CLEAR\|REMOVE n\|UP n\|DOWN n]` | lists the films, the one playing marked `*`, a tab and its name after a film its playlist names; shows or hides the playlist window, or changes the list first (n counts from 1) |
| `RECENT [n]` | lists the recent films, newest first, a tab and its name after a film its playlist named; with a number, plays that one |
| `TITLE` | a radio's station and the title playing, as the window's title shows them: three lines, how often the title changed, the station, the title |
| `ABOUT` | shows the About requester and answers its text: Kinora's version and date, the libraries' versions |
| `RESUME` | where the recent films were left, in milliseconds, a line each in `RECENT`'s order (0 for the start) |
| `AUDIOLANGUAGES [list\|NONE]`, `SUBTITLELANGUAGES [list\|NONE]` | the languages preferred, best first (`pol, eng`): the setting, set first with a list; from the next film on |
| `SUBTITLESIZE [percent]`, `SUBTITLEDISTANCE [percent]` | the subtitles' size and distance from the edge, set with a number |
| `SCREENMODE [WORKBENCH\|id]` | the full screen's mode: the setting and the mode it opens in |
| `OVERLAY [ON\|OFF]` | experimental (needs a special `VideoCore.card`): whether the picture is shown on the display's overlay: three numbers, each 1 or 0: the setting, whether this machine has an overlay, whether the picture is on it now |
| `SETTINGS [SAVE\|CANCEL]` | opens the settings window; with a word, does what its button does |

Answers come in `RESULT`.

## Building from source

Docker is the only requirement; the cross compiler comes in a container.

```sh
git submodule update --init --recursive
./build.sh               # the build
./build.sh --package     # the release archive, with its Installer script
```

How Kinora is built and tested, and why, is in [docs/architecture.md](docs/architecture.md).

## Licences

Kinora, `audiocodec.library` and `FilmInfo` are under the Mozilla Public
License 2.0 ([LICENSE](LICENSE)). `audiocodec/ffmpegaudio.codec` and
`videocodec/ffmpegvideo.codec` contain FFmpeg and are under the GNU Lesser General Public
License, version 2.1 or later ([LICENSE.LGPL-2.1](LICENSE.LGPL-2.1)). `demuxer.library`
contains FFmpeg too and is under the GNU Lesser General Public License, version 3 or later
([LICENSE.LGPL-3](LICENSE.LGPL-3), additions to the GNU General Public License, version 3,
[LICENSE.GPL-3](LICENSE.GPL-3)): it also holds code under the Apache License 2.0, which
version 3 admits and version 2.1 does not. Its FFmpeg and our code in it are version 2.1 or
later, as in the other two. FFmpeg is built without its GPL and non-free parts, from the
unmodified `external/ffmpeg` submodule and the changes in `patches/`, with the profiles in
`profiles/`.

`demuxer.library` contains libcurl ([external/curl](https://curl.se)), under the curl licence,
an MIT-style one ([external/curl/COPYING](external/curl/COPYING)), and calls AmiSSL, which it
opens at run time. The stubs through which it calls AmiSSL, and what AmiSSL's and OpenSSL's
headers put into it, come from the AmiSSL developer kit, under the Apache License 2.0
([dist/licenses/AmiSSL.txt](dist/licenses/AmiSSL.txt), with their notices).

`Kinora` contains FreeType, used under the FreeType License: portions of this software are
copyright (c) 2026 The FreeType Project (www.freetype.org). All rights reserved. The font
DejaVu Sans comes with its own licence
([dist/fonts/DejaVuSans.license.txt](dist/fonts/DejaVuSans.license.txt)).

The video libraries are repositories of their own, built from the submodules
`external/videocodec-library` and `external/rpivid-codec`:

- `videocodec.library`, `videocore.codec`, `pisp.codec`, `hvs.codec`, `vcjpeg.datatype`, `VCInfo` and
  `VCGrab` are under the BSD 3-Clause License
  ([videocodec-library](https://github.com/rondoval/videocodec-library)). They hold code from
  Broadcom's userland and libvpx, under the same licence, and from Raspberry Pi's libpisp,
  under the BSD 2-Clause License.
- `rpivid.codec` is under the GNU General Public License, version 2, with code from Linux's
  HEVC driver ([rpivid-codec](https://github.com/rondoval/rpivid-codec)).

The archive holds all of these in its drawer `Licenses`, and the headers for programs that use
the libraries in `Developer/include`.
