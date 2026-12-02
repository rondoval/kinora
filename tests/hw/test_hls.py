# SPDX-License-Identifier: MPL-2.0
"""HLS (architecture 4.2), from the PC's netserver.py. demuxer.library through FilmInfo: a recorded playlist of transport
stream segments gives every packet the library's own FFmpeg reads from it on the host; fragmented MP4 with its sound a
rendition of its own under a master; a master's variants listed with their pictures, codecs and depths, the highest
bandwidth taken and VARIANT n another; a playlist from RAM: beside its segments; one under an address without its name,
known by its type; a live playlist whose window moves, read past its first window. Kinora over ARexx: the variant that
fits the screen and that the decoders take is played, one that misleads is passed over when the decoder refuses it, and
a live stream plays on."""
import re
import uuid

from kinoratest import material as films
from kinoratest.tools import film_info

DMXERR_END = -5
VCC_H264, VCC_H265 = 1, 4
ACC_AAC = 1
VARIANT = re.compile(r"variant (\d+): (.*)")
PLAYED = re.compile(r"variant played: (\d+) of (\d+)")
LIVE_READ = 900             # packets of the live stream read: some 12 s, past its first window of three 2 s segments
LIVE_TIMEOUT_S = 120
PLAYER_PLAY_MS = 3000       # how far Kinora plays a variant before it is looked at
LIVE_PLAY_MS = 9000         # and a live stream: past its first window
# what the master names, in its order: (bandwidth, width, height, video codec, depth)
MASTER = [(800000, 640, 360, VCC_H264, 8), (2500000, 1280, 720, VCC_H264, 8), (12000000, 3840, 2160, VCC_H264, 8),
          (16000000, 3840, 2160, VCC_H265, 10)]


def pairs_of(text: str) -> dict[str, str]:
    """A line's name=value words."""
    return dict(word.split("=", 1) for word in text.split() if "=" in word)


def variants_of(info) -> list[dict[str, str]]:
    """The variants FilmInfo listed, in the master's order."""
    return [pairs_of(found.group(2)) for found in VARIANT.finditer(info.text)]


def played(info) -> tuple[int, int]:
    """The variant FilmInfo says was played, and how many the master named."""
    found = PLAYED.search(info.text)
    assert found, info.text
    return int(found.group(1)), int(found.group(2))


def assert_every_packet(info, material, name) -> None:
    """Each stream gave as many packets as the host's build of the same FFmpeg reads, and the reading ended at the end."""
    assert info.rc == 0, info.text
    assert [info.counts[stream] for stream in sorted(info.counts)] == material.packet_counts(name), info.text
    assert int(info.result["read"]) == DMXERR_END


def test_a_recorded_playlist_gives_every_packet(device, material, netserver):
    """A media playlist of ten transport stream segments: every packet, each segment opened beside the playlist; it
    names its end, so it can be moved in and is no live stream."""
    info = film_info(device, f"{netserver.http}/f/{films.HLS_TS} ALL")
    assert_every_packet(info, material, films.HLS_TS)
    assert (info.head["format"], info.head["network"], info.head["seekable"], info.head["live"]) == ("hls", "1", "1", "0")


def test_fragmented_mp4_with_its_sound_a_rendition(device, material, netserver):
    """A master of one variant, its video in fragmented MP4 and its sound a rendition of its own: both come."""
    info = film_info(device, f"{netserver.http}/f/{films.HLS_FMP4} ALL")
    assert_every_packet(info, material, films.HLS_FMP4)
    assert played(info) == (0, 1)


def test_a_masters_variants_are_listed_and_the_highest_taken(device, material, netserver):
    """The four variants as the master names them, codecs as VCC_* and the depth from the profile; without a choice
    the library takes the highest bandwidth, the 10-bit 4K."""
    info = film_info(device, f"{netserver.http}/f/{films.HLS_VARIANTS} READ 50")
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    listed = [(int(v["bandwidth"]), int(v["width"]), int(v["height"]), int(v["video"]), int(v["depth"]))
              for v in variants_of(info)]
    assert listed == MASTER
    assert all(int(v["audio"]) == ACC_AAC and int(v["frame_rate"]) == 25000 for v in variants_of(info))
    assert played(info) == (3, 4)


def test_variant_n_is_taken(device, material, netserver):
    """VARIANT 1: the 720p, every packet of it."""
    info = film_info(device, f"{netserver.http}/f/{films.HLS_VARIANTS} VARIANT 1 ALL")
    assert_every_packet(info, material, "hls_variants/v720/index.m3u8")
    assert played(info) == (1, 4)
    assert " 1280x720 " in info.text, info.text


def test_a_playlist_from_ram_beside_its_segments(device, material):
    """The recorded playlist read from RAM:, its segments files beside it."""
    drawer = material.ram_drawer("hls_ts")
    info = film_info(device, f"{drawer}/index.m3u8 ALL")
    assert_every_packet(info, material, films.HLS_TS)
    assert info.head["network"] == "0"


def test_a_playlist_known_by_its_type(device, netserver):
    """An address without .m3u8 in it: FFmpeg's hls takes the playlist by the type the server names."""
    info = film_info(device, f"{netserver.http}/stream/hls_ts/ READ 100")
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    assert info.head["format"] == "hls"


def test_a_live_playlist_is_read_past_its_first_window(device, netserver):
    """A live playlist of three segments that moves on a segment every two seconds: FFmpeg loads it again and again,
    and the reading goes on past what its first window held."""
    info = film_info(device, f"{netserver.http}/live/{uuid.uuid4().hex}/hls_ts/index.m3u8 READ {LIVE_READ}",
                     timeout=LIVE_TIMEOUT_S)
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    assert sum(info.counts.values()) == LIVE_READ
    assert (info.head["live"], info.head["seekable"]) == ("1", "0")


def test_kinora_plays_the_variant_that_fits(player, netserver):
    """Of the four, Kinora takes the 720p: the 4K H.264 is past the VideoCore's decoder, the 10-bit 4K past
    rpivid.codec's 10-bit pictures, and both larger than the screen."""
    player.start()
    assert player.rexx(f"OPEN {netserver.http}/f/{films.HLS_VARIANTS}") == "0"
    status = player.playing_at(PLAYER_PLAY_MS, timeout=60)
    assert (status.width, status.height, status.error) == (1280, 720, 0)
    assert "HLS: variant 2 of 4" in player.rexx("STATISTICS")


def test_kinora_passes_over_a_variant_the_decoder_refuses(player, netserver):
    """A master whose first variant says 360p without codecs and is the 4K: the decoder refuses it, and Kinora opens
    the stream again with the 720p."""
    player.start()
    assert player.rexx(f"OPEN {netserver.http}/f/{films.HLS_MISLEADING}") == "0"
    status = player.playing_at(PLAYER_PLAY_MS, timeout=60)
    assert (status.width, status.height, status.error) == (1280, 720, 0)
    assert "HLS: variant 2 of 2" in player.rexx("STATISTICS")


def test_kinora_plays_a_live_stream(player, netserver):
    """A live playlist plays past its first window, live, without an error."""
    player.start()
    assert player.rexx(f"OPEN {netserver.http}/live/{uuid.uuid4().hex}/hls_ts/index.m3u8") == "0"
    status = player.playing_at(LIVE_PLAY_MS, timeout=60)
    assert status.error == 0
    assert "live" in player.rexx("STATISTICS")
