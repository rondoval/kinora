# SPDX-License-Identifier: MPL-2.0
"""
material.py - the suite's films and references: made on the host by tests/material/make.sh into
build/test-material/, uploaded to the suite's RAM: drawer when a test first asks for one.
"""
from __future__ import annotations

import os
import subprocess
from pathlib import Path

# H.264+AAC+SubRip in Matroska, H.265+AC-3 in MP4, H.264+E-AC-3 in a transport stream, Xvid+MP3 in AVI, MPEG-2+AC-3 in a VOB
CONTAINERS = ("a.mkv", "b.mp4", "c.ts", "d.avi", "e.vob")
# twenty seconds of each audio codec, with the host's decode beside each (<clip>.host.raw)
AUDIO = ("aac_st.mkv", "aac_51.mkv", "ac3_51.mkv", "eac3_51.mkv", "dts_51.mkv", "mp3_st.mkv", "opus_51.mkv", "flac_st.mkv",
         "vorbis_st.mkv", "ima_st.avi", "msadpcm_st.avi", "alaw_st.avi", "mulaw_st.avi", "lpcm_st.vob")
# six seconds of each codec ffmpegvideo.codec decodes, with the host's decode beside each (<clip>.host.md5)
VIDEO = ("mpeg1.mkv", "mpeg2.ts", "mpeg4.mkv", "xvid.mkv", "divx3.mkv", "msmpeg4v2.mkv", "h263.mkv", "flv1.mkv", "theora.mkv")
# and in the other containers they come in: AVI's times in decode order, packed B-pictures, programme streams (one
# MPEG-1 without B-pictures, many of its pictures untimed in the file)
IN_CONTAINERS = ("xvid.avi", "divx_packed.avi", "divx3.avi", "mpeg1.mpg", "mpeg1_ip.mpg", "mpeg2.vob")
# The player's films are H.264, or H.265 on a machine without a hardware H.264 decoder (Material.films)
FILM = "film.mkv"           # 720p25, 40 s, two audio tracks, a SubRip track, three chapters
PLAIN = "plain.mkv"         # the same picture, one audio track; plain.srt lies beside it
SHORT = "short.mkv"         # six seconds, for the playlist
SPARSE = "sparse.mkv"       # the plain film's first 16 s, its sound from 3 to 8 s and from 12 s on
MUTE = "mute.mkv"           # its first 8 s, with a sound track that holds nothing
HOUR = "hour.ts"            # its first 20 s in a transport stream whose own times start at an hour
GROUPS = "groups.ts"        # 30 s in a transport stream with a key frame every ten
HLS_TS = "hls_ts/index.m3u8"                # the plain film's first 20 s, two-second TS segments: a recorded playlist
HLS_SINGLE = "hls_single/index.m3u8"        # the same as byte ranges of one file
HLS_FMP4 = "hls_fmp4/master.m3u8"           # its first 12 s, fragmented MP4, the sound a rendition of its own
HLS_VARIANTS = "hls_variants/master.m3u8"   # 360p, 720p, 4K H.264 and 10-bit 4K H.265, four seconds each
HLS_MISLEADING = "hls_variants/misleading.m3u8"  # "360p" without codecs that is the 4K, then 720p
HLS_HEVC = "hls_variants/v2160hdr/index.m3u8"    # the last of them alone: two segments
HLS_VARIANT_DRAWERS = ("v360", "v720", "v2160", "v2160hdr")
HLS_JUMP = "hls_jump/index.m3u8"            # the plain film's first 8 s timed from 20,000 s, its next 8 from 600 s
HLS_JUMP_MS = 8000                          # where the times jump
H264_720 = "h264_720.mkv"   # a second of H.264 at 1280x720, in both sets of films: more than the 68k's H.264 row takes
TOO_LARGE = "toolarge.mkv"  # a second of H.265 at 4160x2336: more than rpivid.codec takes
HEAVY_B = "heavy_b.ts"      # 20 s of 1080p50 MPEG-2 with B-pictures: more than the 68k decodes in real time
HEAVY_IP = "heavy_ip.ts"    # the same without B-pictures
MISTIMED = "mistimed.mkv"   # 6 s of MPEG-4 Part 2 at 25 a second, every fifth picture at the time of the one before
MISTIMED_PICTURES = 30      # those pictures
WORLD = "world.srt"         # one cue from 1 to 39 s, in three alphabets
STYLES = "styles.srt"       # cues of eight seconds from 1, 9, 17 and 25 s: slanted, plain, heavy, at the top
WORLD_TEXT = "Za\u017c\u00f3\u0142\u0107 g\u0119\u015bl\u0105 \u041f\u0440\u0438\u0432\u0435\u0442 \u03a9\u03bc\u03ad\u03b3\u03b1"
FILM_MS = 40000
SHORT_MS = 6000
SPARSE_MS = 16000
MUTE_MS = 8000
HOUR_MS = 20000
FRAME_RATE = 25
GOP_MS = 2000               # the film has a key frame every two seconds
GROUPS_GOP_MS = 10000
FILM_AUDIO, FILM_AUDIO_2, FILM_SUBTITLES = 1, 2, 3     # its streams behind the video


class Material:
    """The material of one run."""

    def __init__(self, root: Path, device=None, films: str = "h264"):
        """@films names the codec of the player's films: "h264", or "h265" for a machine without a hardware H.264
        decoder (make.sh's KINORA_TEST_FILMS), which has a material drawer of its own."""
        self.films = films
        self.dir = root / "build" / ("test-material" if films == "h264" else f"test-material-{films}")
        self.maker = root / "tests" / "material" / "make.sh"
        self.device = device
        self.made = False

    def path(self, name: str) -> Path:
        """The local file @name. The maker runs once first: it makes the material when it is missing or was made from
        another list of clips, and says so at once when it is complete."""
        if not self.made:
            subprocess.run([str(self.maker)], check=True, env={**os.environ, "KINORA_TEST_FILMS": self.films})
            self.made = True
        return self.dir / name

    def ram(self, name: str) -> str:
        """@name in the suite's RAM: drawer, uploaded when it is not there yet."""
        remote = f"{self.device.ram}/{name}"
        self.device.upload_once(self.path(name), remote)
        return remote

    def ram_drawer(self, name: str) -> str:
        """The drawer @name of the material (HLS's segments beside their playlist) in the suite's RAM: drawer, its files
        uploaded when they are not there yet."""
        remote = f"{self.device.ram}/{name}"
        self.device.exec(f"MakeDir >NIL: {remote}", timeout=15)
        for local in sorted(self.path(name).iterdir()):
            if local.is_file() and not local.name.endswith(".ffprobe"):
                self.device.upload_once(local, f"{remote}/{local.name}")
        return remote

    def packet_counts(self, name: str) -> list[int]:
        """ffprobe's packets per stream of a container film, in stream order."""
        counts = [int(line.split(",")[1]) for line in self.path(name + ".ffprobe").read_text().splitlines() if "," in line]
        half = len(counts) // 2
        if len(counts) % 2 == 0 and counts[:half] == counts[half:]:
            counts = counts[:half]      # ffprobe lists a transport stream's streams twice: by programme, then all
        return counts
