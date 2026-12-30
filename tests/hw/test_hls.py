# SPDX-License-Identifier: MPL-2.0
"""HLS (architecture 4.2), from the PC's netserver.py. demuxer.library through FilmInfo: a recorded playlist of transport
stream segments gives every packet the library's own FFmpeg reads from it on the host; fragmented MP4 with its sound a
rendition of its own under a master; a master's variants listed with their pictures, codecs and depths, the highest
bandwidth taken and VARIANT n another; a playlist from RAM: beside its segments, and one naming its segments by address,
whole and as byte ranges of one file; a move to the start of its segment; one under an address without its name, known by its type; a live playlist whose
window moves, read past its first window, also when it fails to load three times in between, and ended by the network's
error when it stays away; a live stream whose server starts its times again, its packets' times running
on. AAC in a transport stream, which says no rate at the open, decodes. Kinora
over ARexx: the variant that fits the screen and that the decoders take is played, one that misleads is passed over
when the decoder refuses it, a live stream plays on with its sound, also when that is switched off and on, and on past the place its
times jump."""
import re
import time

import pytest

from kinoratest import material as films
from kinoratest.tools import (ACC_AAC, DMXERR_END, DMXERR_NETWORK, VCC_H264, VCC_H265, assert_every_packet, assert_moved,
                              assert_read, audio_decode, film_info, pairs, quoted)

VARIANT = re.compile(r"variant (\d+): (.*)")
PLAYED = re.compile(r"variant played: (\d+) of (\d+)")
LIVE_READ = 900             # packets of the live stream read: some 12 s, past its first window of three 2 s segments
LIVE_TIMEOUT_S = 120
LIVE_AWAY = 3               # loads of a live playlist that fail in a row, where five are let pass
LIVE_GONE = 100             # and more than are let pass
VARIANT_PICTURES = 100      # of a variant: four seconds
PLAYER_PLAY_MS = 3000       # how far Kinora plays a live film before its sound is switched, and after
LIVE_PLAY_MS = 9000         # and a live stream: past its first window
SWITCH_DROPS = 5            # pictures a live film may lose while its sound goes off and on: one is usual, two or three happen
JUMP_READ = 4000            # packets FilmInfo lists of the stream whose times jump: more than it has, so all of them
STEP_MOST_MS = 1000         # how far a stream's decode time may move on from one timed packet to the next
JUMP_PLAY_MS = 12000        # how far Kinora plays the stream whose times jump: four seconds past the jump
JUMP_PAST_MS = 2500         # pictures up to this far past the jump came by then: frozen, none past it would
CLOSE_AFTER_S = 4           # how long a live stream whose playlist stays away plays before it is closed
CLOSED_WITHIN_S = 3         # and how soon the player is empty then
SOUND = re.compile(r"^Audio: AAC \d+ Hz, 2 channels", re.MULTILINE)


def master(material) -> list[tuple[int, int, int, int, int]]:
    """What the master names, in its order: (bandwidth, width, height, video codec, depth). The two small variants
    are in the codec of this machine's films (material.films)."""
    small = VCC_H264 if material.films == "h264" else VCC_H265
    return [(800000, 640, 360, small, 8), (2500000, 1280, 720, small, 8), (12000000, 3840, 2160, VCC_H264, 8),
            (16000000, 3840, 2160, VCC_H265, 10)]


def variants_of(info) -> list[dict[str, str]]:
    """The variants FilmInfo listed, in the master's order."""
    return [pairs(found.group(2)) for found in VARIANT.finditer(info.text)]


def played(info) -> tuple[int, int]:
    """The variant FilmInfo says was played, and how many the master named."""
    found = PLAYED.search(info.text)
    assert found, info.text
    return int(found.group(1)), int(found.group(2))


def test_a_recorded_playlist_gives_every_packet(device, material, netserver):
    """A media playlist of ten transport stream segments: every packet, each segment opened beside the playlist; it
    names its end, so it can be moved in and is no live stream."""
    info = film_info(device, f"{netserver.http}/f/{films.HLS_TS} ALL")
    assert_every_packet(info, material, films.HLS_TS)
    assert (info.head["format"], info.head["network"], info.head["seekable"], info.head["live"]) == ("hls", "1", "1", "0")


@pytest.mark.parametrize("name, asked_ms", [(films.HLS_TS, 7000), (films.HLS_TS, 19000), (films.HLS_HEVC, 3000)])
def test_a_move_goes_to_the_start_of_its_segment(device, netserver, name, asked_ms):
    """A move in a recorded playlist goes to the key frame its segment starts with, in the last segment too, whose
    start the playlist's rounded lengths put later than that picture is decoded."""
    info = film_info(device, f"{netserver.http}/f/{name} SEEK {asked_ms} PACKETS 12")
    assert_moved(info, asked_ms)


def test_fragmented_mp4_with_its_sound_a_rendition(device, material, netserver):
    """A master of one variant, its video in fragmented MP4 and its sound a rendition of its own: both come."""
    info = film_info(device, f"{netserver.http}/f/{films.HLS_FMP4} ALL")
    assert_every_packet(info, material, films.HLS_FMP4)
    assert played(info) == (0, 1)


def test_a_masters_variants_are_listed_and_the_highest_taken(device, material, netserver):
    """The four variants as the master names them, codecs as VCC_* and the depth from the profile; without a choice
    the library takes the highest bandwidth, the 10-bit 4K."""
    info = film_info(device, f"{netserver.http}/f/{films.HLS_VARIANTS} READ 50")
    assert_read(info)
    listed = [(int(v["bandwidth"]), int(v["width"]), int(v["height"]), int(v["video"]), int(v["depth"]))
              for v in variants_of(info)]
    assert listed == master(material)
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


def addressed(material, netserver, name: str) -> bytes:
    """The recorded playlist @name with its segments named by their addresses on the PC's server."""
    drawer = name.rsplit("/", 1)[0]
    lines = material.path(name).read_text().splitlines()
    named = [line if line == "" or line.startswith("#") else f"{netserver.http}/f/{drawer}/{line}" for line in lines]
    return ("\n".join(named) + "\n").encode()


def test_a_playlist_from_ram_naming_addresses(device, material, netserver):
    """A playlist from RAM: whose segments are addresses: every packet, the segments whole and as byte ranges of one
    file (a range the library ignored would give the file's first segment again)."""
    for name in (films.HLS_TS, films.HLS_SINGLE):
        playlist = f"{device.ram}/{name.replace('/', '_')}"
        device.upload_bytes(playlist, addressed(material, netserver, name))
        info = film_info(device, f"{playlist} ALL")
        assert_every_packet(info, material, name)


def test_a_playlist_known_by_its_type(device, netserver):
    """An address without .m3u8 in it: FFmpeg's hls takes the playlist by the type the server names."""
    info = film_info(device, f"{netserver.http}/stream/hls_ts/ READ 100")
    assert_read(info)
    assert info.head["format"] == "hls"


def test_a_live_playlist_is_read_past_its_first_window(device, netserver):
    """A live playlist of three segments that moves on a segment every two seconds: FFmpeg loads it again and again,
    and the reading goes on past what its first window held."""
    info = film_info(device, f"{netserver.live(films.HLS_TS)} READ {LIVE_READ}", timeout=LIVE_TIMEOUT_S)
    assert_read(info)
    assert sum(info.counts.values()) == LIVE_READ
    assert (info.head["live"], info.head["seekable"]) == ("1", "0")


def test_a_live_playlist_that_fails_to_load_is_asked_for_again(device, netserver):
    """The server answers the live playlist once and then three times with 503: the reading goes on past it."""
    url = quoted(f"{netserver.live(films.HLS_TS)}?away={LIVE_AWAY}")
    info = film_info(device, f"{url} READ {LIVE_READ}", timeout=LIVE_TIMEOUT_S)
    assert_read(info)
    assert sum(info.counts.values()) == LIVE_READ


def test_a_live_playlist_that_stays_away_is_a_failure(device, netserver):
    """The server answers the live playlist once and then always with 503: the packets of the segments known come, and
    the reading ends with the network's error, no longer taken for the stream's end."""
    url = quoted(f"{netserver.live(films.HLS_TS)}?away={LIVE_GONE}")
    info = film_info(device, f"{url} READ {LIVE_READ}", timeout=LIVE_TIMEOUT_S)
    assert int(info.result["read"]) == DMXERR_NETWORK, info.text
    assert 0 < sum(info.counts.values()) < LIVE_READ
    assert "network detail=503" in info.text


def test_a_live_streams_times_run_on_where_its_server_starts_them_again(device, material, netserver):
    """Live, the stream timed from 20,000 s and then from 600 s, which FFmpeg reads as 26.5 hours later: every packet
    comes, and each stream's decode times run on across the jump, as from one encoder, none stepping back. Most of the
    sound's packets come untimed (-1): the library has no AAC decoder to learn their length from."""
    url = f"{netserver.live(films.HLS_JUMP)} PACKETS {JUMP_READ}"
    info = film_info(device, url, timeout=LIVE_TIMEOUT_S)
    assert info.rc == 0 and int(info.result["read"]) == DMXERR_END, info.text
    assert len(info.packets) == sum(material.packet_counts(films.HLS_JUMP)), info.text
    assert info.head["live"] == "1"
    for stream in sorted({packet["stream"] for packet in info.packets}):
        times = [int(packet["dts_ms"]) for packet in info.packets if packet["stream"] == stream and packet["dts_ms"] != "-1"]
        steps = [later - earlier for earlier, later in zip(times, times[1:])]
        worst = min(range(len(steps)), key=lambda at: steps[at]) if min(steps) < 0 else steps.index(max(steps))
        assert 0 <= min(steps) and max(steps) <= STEP_MOST_MS, (stream, times[max(0, worst - 3):worst + 4])


def test_aac_in_a_transport_stream_decodes(device, material):
    """The recorded playlist's sound, AAC in ADTS, which says no rate or channels at the open: the decoder finds them
    in the first frame."""
    drawer = material.ram_drawer("hls_ts")
    decode = audio_decode(device, f"{drawer}/index.m3u8")
    assert decode.rc == 0, decode.text
    assert (decode.num("open"), decode.num("bad"), decode.num("rate"), decode.num("channels")) == (0, 0, 48000, 2), \
        decode.text


def played_to_its_end(player):
    """The status at the film's end: the variants last four seconds, too short to be caught on the way."""
    return player.wait_for(lambda s: s.state == "ENDED", 60, "the film's end")


def test_kinora_plays_the_variant_that_fits(player, netserver):
    """Of the four, Kinora takes the 720p: the 4K H.264 is past the VideoCore's decoder, and both it and the
    10-bit 4K H.265, which rpivid.codec decodes, are larger than the screen."""
    player.start()
    player.open(f"{netserver.http}/f/{films.HLS_VARIANTS}")
    end = played_to_its_end(player)
    assert (end.width, end.height, end.error) == (1280, 720, 0) and end.shown >= VARIANT_PICTURES - 3, end
    assert "HLS: variant 2 of 4" in player.rexx("STATISTICS")


def test_kinora_passes_over_a_variant_the_decoder_refuses(player, netserver):
    """A master whose first variant says 360p without codecs and is the 4K: the decoder refuses it, and Kinora opens
    the stream again with the 720p."""
    player.start()
    player.open(f"{netserver.http}/f/{films.HLS_MISLEADING}")
    end = played_to_its_end(player)
    assert (end.width, end.height, end.error) == (1280, 720, 0) and end.shown >= VARIANT_PICTURES - 3, end
    assert "HLS: variant 2 of 2" in player.rexx("STATISTICS")


def test_kinora_plays_a_live_stream(player, netserver):
    """A live playlist plays past its first window, live, with its sound, without an error."""
    player.start()
    player.open(netserver.live(films.HLS_TS))
    status = player.playing_at(LIVE_PLAY_MS, timeout=60)
    assert status.error == 0
    statistics = player.rexx("STATISTICS")
    assert "live" in statistics
    assert SOUND.search(statistics), statistics


def test_the_sound_goes_off_and_on_in_a_live_film(player, netserver):
    """The sound switched off in a live film and on again: the film plays on without buffering, as there are seconds of
    it in hand.  The sound's packets come from where the stream is read, ahead of the picture, and wait for the film to
    get there; hardly a picture is dropped for them."""
    player.start()
    player.open(netserver.live(films.HLS_TS))
    playing = player.playing_at(PLAYER_PLAY_MS, timeout=60)
    sound = next(track for track in player.tracks() if track.kind == "AUDIO")
    player.rexx("AUDIO OFF")
    silent = player.playing_at(playing.position_ms + PLAYER_PLAY_MS, timeout=30)
    player.rexx(f"AUDIO {sound.stream}")
    status = player.playing_at(silent.position_ms + PLAYER_PLAY_MS, timeout=30)
    assert status.error == 0 and status.dropped <= playing.dropped + SWITCH_DROPS, (playing, silent, status)
    statistics = player.rexx("STATISTICS")
    assert SOUND.search(statistics) and "buffered 0 times" in statistics, statistics


def test_close_ends_the_wait_for_a_live_playlist(player, netserver):
    """The server answers a live playlist once and then refuses it: the film buffers while FFmpeg waits to ask again,
    and CLOSE empties the player at once, not when that wait is over."""
    player.start()
    player.open(netserver.live(films.HLS_TS) + "?away=1000")
    player.playing_at(0, timeout=60)
    time.sleep(CLOSE_AFTER_S)
    began = time.time()
    player.rexx("CLOSE")
    player.wait_for(lambda s: s.state == "EMPTY", CLOSED_WITHIN_S, "the film closed")
    assert time.time() - began < CLOSED_WITHIN_S
    player.open(f"{netserver.http}/f/{films.SHORT}")        # the reader is free for another film
    assert player.playing_at(500).error == 0


def test_kinora_plays_on_where_a_live_streams_times_jump(player, netserver):
    """The live stream whose times jump 26.5 hours on at 8 s: the pictures go on past it, shown or dropped, where
    they stood still before (the clock running, the picture frozen), none of them retimed, and the sound plays."""
    player.start()
    player.open(netserver.live(films.HLS_JUMP))
    status = player.playing_at(JUMP_PLAY_MS, timeout=60)
    assert status.error == 0
    past_the_jump = (films.HLS_JUMP_MS + JUMP_PAST_MS) * films.FRAME_RATE // 1000
    assert status.shown + status.dropped >= past_the_jump, status
    statistics = player.rexx("STATISTICS")
    assert "retimed" not in statistics, statistics
    assert SOUND.search(statistics), statistics
