# Release notes - Kinora 0.4

- **Films show their picture on a Raspberry Pi 5.** H.265 plays up to 4K on the Pi's hardware.
  H.264 plays up to 720×576, decoded by the 68k, as the Pi 5 has no decoder for it; larger
  H.264 films do not open. The older codecs play as on the other Pis.
- **What a Pi 5 needs:** an Emu68 newer than 26.0 (README, "What it needs"), and a mode of 24 or
  32 bits for full screen. It needs no `vchiq.device`, and the Installer now says so.
  `vcjpeg.datatype` and `VCGrab` do nothing there.
- **10-bit H.265 films larger than 1080p play on a Pi 4 or CM4,** up to 4096×2304. A 10-bit 4K
  film may not reach its full rate.
- **Experimental: the picture on the display's overlay,** in the window and on the full screen.
  The Pi's display then scales the picture and converts its colours, and a 10-bit 4K film plays
  at its full rate on a Pi 4 or CM4. It needs a special `VideoCore.card`, which is not part of
  Emu68 and may never be; without it the setting is greyed out and everything works as before.
- **Films in BT.2020 colours** (most 4K and HDR films) are converted with the right matrix.
  They still look pale, as their wide colours and HDR curve are not converted.
- **An Emu68 that is too old no longer crashes the Amiga** when a film opens: Kinora says that
  the film does not play. Emu68 1.1.0-beta.1 is one of those.
- **An H.265 film no longer risks a frozen Amiga** when the Pi's firmware does not answer: it
  fails to open.
- **Kinora takes the Raspberry Pi's addresses from the device tree,** so it goes on working with
  an Emu68 that lays the machine out in another way.
- **The README and the ReadMe** say what plays on which Pi and what each one needs.
- The video libraries are `videocodec-library` 0.9 and `rpivid-codec` 0.8. Programs of your own
  that use them: see their release notes.


# Release notes - Kinora 0.3

- **Films play over the network:** open an `http://` or `https://` address with Project > Open
  URL... (U with the right Amiga key), or ARexx `OPEN`. Moving in a film works where the
  server allows it. On a server that does not, an MP4 film with its index at the end does not
  open, and Kinora says so. A user and password in the address are sent to that server, and such a
  film is never kept among the recent ones. The status line says when a film is opening or
  buffering, or that a stream is live. This needs AmiSSL 6.1 or later and a TCP/IP stack;
  the Installer says when either is missing.
- **Internet radio:** Icecast and SHOUTcast stations play. The window's title shows the
  station and the song playing, and changes with the songs. A station that drops the
  connection is connected to again.
- **Playlists by address:** an address that is a playlist (the `.pls` and `.m3u` links
  stations give, a TV channel list) puts all its entries in the playlist, under the names the
  list gives them, and plays the first. Project > Open recent shows a channel under its name
  too.
- **HLS streams** (`.m3u8`: broadcasters, IPTV, cameras) play, recorded and live. Kinora
  takes the best picture size the Pi decodes that is no larger than the full screen; the
  statistics (key I) say which. A live channel plays on when its server fails to answer for
  a few seconds.
- **The statistics say why a film plays without sound:** no decoder takes it, its decoder
  failed, or the AHI unit did not open.
- **Track and chapter names with accented letters** show right in the menus and in ARexx
  `TRACKS` and `CHAPTERS`.
- **A disk that cannot be read while a film plays is told,** with the reason. The film used to
  stop as if it had ended.
- **Recordings of TV channels (`.ts`) count their time from 0,** and a move in them goes where
  you ask, with the picture at once. Many start their own count at hours: Kinora showed those,
  went to the film's beginning at every move, and let the old picture stand for a second or
  more after it.
- **A move goes to the time you ask for,** in every film, not to the key frame before it: the
  slider, Jump to time, the chapters, ARexx `SEEK` and going on where a film was left. Kinora
  decodes the pictures between without showing them, leaving out the B-pictures where the 68k
  decodes, so in a film whose key frames are far apart the picture takes a moment longer to come
  back. The cursor keys still step to a key frame, and their picture comes back at once. A move
  in a `.ts`, `.vob` or `.mpg` file used to land a little late and lost the film's first
  moments; one to the beginning now shows the first picture.
- **A move in a film the 68k decodes** (MPEG-1, MPEG-2, Xvid, DivX and the like) no longer
  stops its picture for good while the sound plays on. It came when the decoder was waiting for
  room for its next picture, as it does while the film stands still.
- **A paused film stays where it stands** when a setting changes that shows it again (the sound
  unit or track, the subtitles' size or place, the settings window). It went back to the key
  frame before, and a stopped `.vob` or `.mpg` film moved on to the next.
- **When the full screen cannot open, Kinora says why,** and the film plays on in the window:
  Picasso96 had no screen of that mode (its screen memory, `videocore,mem` in `config.txt`, may
  be too small), the decoder does not write that mode's size, rows or depth, or the VideoCore's
  own memory (`gpu_mem`) is full. It used to fall back to the window without a word, and when the decoder
  refused the screen the picture stopped. ARexx `FULLSCREEN` answers 0 and the reason.
- **A film whose sound starts late, or stops for a while,** plays every picture; Kinora skipped
  ahead to where the sound went on. One whose sound track is empty no longer stands at its
  first picture.
- **Quitting in full screen** no longer leaves the film's picture over the Workbench.
- **MPEG-1 films without B-pictures play every picture.** Kinora gave some of their pictures
  the time of the one before and dropped them, and then showed only key frames for seconds.
- **A film the machine cannot decode fast enough plays on more smoothly.** Kinora leaves out
  B-pictures only where that helps, and otherwise jumps to the next key frame to catch up;
  key frames alone are the last resort. A short hold-up of the machine no longer makes it
  skip, and pictures a film gives the same time are each shown instead of dropped.
- **Sound files play:** MP3, AAC, Ogg Vorbis and Opus, FLAC.
- **Playlist files:** a `.pls`, `.m3u` or `.m3u8` file opened, added or dropped puts its films
  in the playlist; the playlist window shows them by the names the file gives them.
- **Settings > Network:** how far a film over the network is read ahead (2 to 60 seconds,
  ten by default), and whether a server's certificate that does not verify is accepted (a
  NAS with a certificate of its own).
- **A film goes on where it was left:** a recent film closed on its way keeps its place, and
  opened again Kinora asks whether to go on from there or start from the beginning.
- **Preferred languages:** Settings > Sound and Subtitles take the languages you prefer, best
  first (`pol, eng`). Each film then plays the audio track, and shows the subtitles, of the
  first of them it has.
- **Project > About...** (? with the right Amiga key) says Kinora's version and the versions
  of its libraries.
- **The statistics name a film's server** over the network, and the TLS version over HTTPS;
  ARexx `STATISTICS` adds the server's address, the protocol and the TLS cipher.
- **ARexx:** `OPEN` answers once the film is open, or says why it did not open; `TITLE`
  says a radio's station and song; `ABOUT` shows the About requester and answers its text;
  `RESUME` says where the recent films were left; `AUDIOLANGUAGES` and `SUBTITLELANGUAGES`
  set the languages preferred; `PLAYLIST` and `RECENT` give a film's name from its playlist
  after its path and a tab. `PLAYLIST` lists a long playlist whole: it stopped after about
  2,000 characters, some 20 films.
- **Times of an hour and more** read as hours, minutes and seconds (1:02:03) in the status line
  and the chapters menu, as in the rest of Kinora.
- **The volume slider follows** when ARexx `VOLUME` sets the volume.
- **A SubRip file without a subtitle in it** no longer takes away the subtitles shown.
- **Films added before any film was opened** are no longer shown with the first one marked
  as playing, in the playlist window and in `PLAYLIST`.
- **`FilmInfo`** takes addresses too, lists an HLS stream's picture sizes and a playlist's
  entries (`PLAYLIST`), and reads a stream without end for a number of packets (`READ`).
- **The video libraries come in their new versions:** `videocodec.library` 0.8 and
  `rpivid.codec` 0.7, which now say what they decode at 8 and at 10 bits, so Kinora picks an
  HLS picture size the Pi can decode.
- **`demuxer.library` is under the GNU LGPL version 3 or later,** no longer 2.1 or later: for
  films over the network it holds a little code from AmiSSL, under the Apache License 2.0,
  which version 3 admits. The other libraries keep their licences. The archive's `Licenses`
  drawer has the new texts and AmiSSL's notices.


# Release notes - Kinora 0.2

- **Films in the older video codecs play now:** MPEG-1, MPEG-2, MPEG-4 part 2 (Xvid, DivX),
  DivX 3, H.263 and Theora. The new `ffmpegvideo.codec` decodes them on the 68k; when it
  cannot keep up, Kinora skips pictures instead of falling behind.
- **AVI and MPEG programme streams play:** Xvid, DivX and DivX 3 in `.avi` and `.divx`,
  VCD and DVD files (`.mpg`, `.vob`), with their sound in ADPCM, A-law, µ-law or a DVD's
  LPCM too. A DVD's menus do not: play its `.vob` files one by one.
- **B-pictures come in their order** where a file times them as they are decoded (AVI, Xvid
  in Matroska), and a move in a DVD file starts at a whole picture.
- **The video libraries come with Kinora now:** `videocodec.library`, `videocore.codec`
  (H.264, MJPEG, pictures) and `rpivid.codec` (H.265), with `VCInfo` to check them. From
  the Emu68 driver stack Kinora needs only `vchiq.device`.
- **Two optional extras:** `vcjpeg.datatype` decodes large JPEGs on the VideoCore for every
  program that uses datatypes, and `VCGrab` records the screen to a film file.
- **The FFmpeg codecs are optimized for the 68k under Emu68:** sound and reading take less
  of the processor.
- **The sound decoder is renamed `ffmpegaudio.codec`;** the Installer removes the old
  `ffmpeg.codec`.
- **The statistics (key I)** name the codec drivers in use and fit smaller windows.
- **Project > Close** empties the player and keeps the playlist (ARexx: `CLOSE`).
- **A settings window (Project > Settings...)** holds the AHI unit and sharing it, the
  subtitles' font, their size and distance from the picture's foot, and the full screen's
  screen mode (the Workbench's, or one you choose). Save keeps them, Cancel puts them back;
  the Audio and Subtitles menus now list only the film's tracks.
- **A playlist window (L):** play, remove, move and add films there; the Playlist menu no
  longer lists them.
- **Project > Open recent** plays one of the last five films.
- **`FilmInfo` replaces `DMXInfo` and `ACInfo`,** and can also test-decode a film's video:
  `PACKETS n` decodes only the first n packets, and Ctrl-C stops a decode and prints what
  came out. The Installer removes the old tools.
- **If you use Executive,** the ReadMe's `TASK Kinora* NOSCHEDULE` line covers the new
  decoder too.


# Release notes - Kinora 0.1

The first release: a film player for AmigaOS 3.2 on a PiStorm with a Raspberry Pi 4 or CM4
under Emu68. Matroska, WebM, MP4, QuickTime and MPEG transport streams; H.264, and H.265 on
a Pi 4 or CM4, decoded on the Pi; the common audio codecs through AHI, mixed down to stereo
unless the AHI unit is a 7.1 one; text subtitles drawn into the picture; the window or full
screen; playlists, chapters, tracks and delays; an ARexx port. It needed `videocodec.library`
0.6 from the Emu68 driver stack.
