# SPDX-License-Identifier: MPL-2.0
"""Radio (architecture 4.1), from the PC's netserver.py. demuxer.library through FilmInfo: the demuxers a radio's stream
comes through read their files; an Icecast and a SHOUTcast stream name their station and their titles, each title at
the packet whose sound it names; a radio whose connection ends is taken up again; an Ogg radio's titles come from its
chained comments; a playlist in a stream's place is followed, a playlist in it too, not deeper. Kinora over ARexx: a
radio plays with its station and title in the window's title; a playlist file's entries go into the playlist."""
import re
import time

import pytest

from kinoratest import material as films
from kinoratest import netserver as server
from kinoratest.player import windows
from kinoratest.tools import film_info

DMXERR_END, DMXERR_NETWORK = -5, -9
DMXNE_PLAYLIST = -10
RADIO_FILES = {"radio.mp3": "mp3", "radio.aac": "aac", "radio.ogg": "ogg", "radio.opus": "ogg", "radio.flac": "flac",
               "chained.ogg": "ogg"}            # the material's radio files, by the demuxer that reads each
MP3_FRAME = 384             # radio.mp3's frames: 128 kbit/s at 48 kHz, no padding
MP3_RATE = 16000            # and its bytes a second
PACKET_SLACK = 4            # a title comes within this many packets of its place: the MP3 demuxer reads by the kilobyte
RADIO_READ = 1500           # packets FilmInfo reads of an endless radio: some 576 KB, five of its titles
CUT_BYTES = 200 * 1024      # a radio whose connection ends after this much
CUT_READ = 2000             # packets read across its connections: four of them
PLAYER_EVERY = 4            # the player's radio names a new title every 4 blocks: 2.048 s of sound
PLAYER_PLAY_MS = 8000       # how far it plays before its title is looked at
PLAYER_LATER_S = 4.5        # and how long after that it is looked at again: two titles on
TITLE_LINE = re.compile(r"title (\d+) at packet (\d+): (.*)")
FAILED = re.compile(r"open failed: (-?\d+) detail=(-?\d+)")


def head_line(info, name: str) -> str:
    """The text of FilmInfo's line "@name: ...", made UTF-8 again."""
    found = re.search(rf"^{name}: (.*)$", info.text, re.MULTILINE)
    assert found, info.text
    return found.group(1).encode("latin-1").decode("utf-8")


def titles(info) -> list[tuple[int, int, str]]:
    """The titles FilmInfo printed as packets brought them: (their count, the packet, the title made UTF-8 again)."""
    return [(int(count), int(packet), text.encode("latin-1").decode("utf-8"))
            for count, packet, text in TITLE_LINE.findall(info.text)]


def quoted(url: str) -> str:
    """@url as an argument of a shell command: in quotes, or ReadArgs takes the "=" of its query for a keyword's."""
    return f'"{url}"'


def failure(info) -> tuple[int, int]:
    """The error and detail of an open that failed, as FilmInfo prints them."""
    found = FAILED.search(info.text)
    assert found, info.text
    return int(found.group(1)), int(found.group(2))


def radio_title(number: int) -> str:
    """The test radio's title @number, as the library hands it on: UTF-8, whichever way it was sent."""
    return f"Track {number} - Don't stop café"


def title_offset(number: int, every: int) -> int:
    """The sound's offset title @number names from: the radio sends it in the block after that much sound."""
    return (every * (number - 1) + 1) * server.METAINT


def title_packet(number: int, every: int) -> int:
    """The first of radio.mp3's packets whose sound title @number names."""
    return -(-title_offset(number, every) // MP3_FRAME)


def title_at(position_ms: int, every: int) -> int:
    """The test radio's title playing at @position_ms of radio.mp3 on a fresh connection; 0 before the first."""
    offset = position_ms * MP3_RATE // 1000
    return 0 if offset < server.METAINT else (offset // server.METAINT - 1) // every + 1


def assert_every_packet(info, material, name) -> None:
    """Each stream gave as many packets as the library's own FFmpeg, on the host, counts in the file, to its end."""
    assert info.rc == 0, info.text
    assert [info.counts[stream] for stream in sorted(info.counts)] == material.packet_counts(name)
    assert int(info.result["read"]) == DMXERR_END


@pytest.mark.parametrize("name", RADIO_FILES)
def test_the_radio_demuxers_read_their_files(device, material, name):
    """MP3, AAC in ADTS, Ogg with Vorbis, with Opus and chained, FLAC: each file gives every packet, through its own
    demuxer."""
    info = film_info(device, f"{material.ram(name)} ALL")
    assert_every_packet(info, material, name)
    assert info.head["format"] == RADIO_FILES[name]


@pytest.mark.smoke
def test_an_icecast_radio_names_its_titles_where_they_play(device, netserver):
    """An Icecast stream without end: its station's name from icy-name, and each title from its ICY block, made UTF-8
    whether it came in ISO-8859-1 or UTF-8, with the packet whose sound it names, though the ring holds a megabyte of
    what follows."""
    info = film_info(device, f"{netserver.http}/radio/radio.mp3 READ {RADIO_READ}")
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    assert (info.head["format"], info.head["network"], info.head["seekable"], info.head["live"]) == ("mp3", "1", "0", "1")
    assert head_line(info, "name") == server.STATION
    assert head_line(info, "protocol") == "HTTP/1.0"     # Icecast's answer
    found = titles(info)
    expected = [number for number in range(1, RADIO_READ) if title_packet(number, server.TITLE_EVERY) < RADIO_READ]
    assert [count for count, _, _ in found] == expected, info.text
    for count, packet, text in found:
        assert text == radio_title(count)
        assert abs(packet - title_packet(count, server.TITLE_EVERY)) <= PACKET_SLACK, info.text
    assert int(info.result["titles"]) == len(expected)


def test_a_shoutcast_radio(device, netserver):
    """SHOUTcast 1's "ICY 200 OK", its headers in the body: the same station, the same first title, the protocol ICY."""
    url = quoted(f"{netserver.http}/radio/radio.mp3?style=shoutcast")
    info = film_info(device, f"{url} READ {title_packet(2, server.TITLE_EVERY)}")
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    assert (info.head["format"], info.head["live"]) == ("mp3", "1")
    assert head_line(info, "name") == server.STATION
    assert head_line(info, "protocol") == "ICY"
    found = titles(info)
    assert [(count, text) for count, _, text in found] == [(1, radio_title(1))], info.text
    assert abs(found[0][1] - title_packet(1, server.TITLE_EVERY)) <= PACKET_SLACK


def test_a_radio_whose_connection_ends_is_taken_up_again(device, netserver):
    """The server ends every connection after 200 KB, as a radio's does when it restarts: the library connects again
    each time, and the packets go on."""
    url = quoted(f"{netserver.http}/radio/radio.mp3?cut={CUT_BYTES}")
    info = film_info(device, f"{url} READ {CUT_READ}", timeout=180)
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    assert info.counts == {0: CUT_READ}
    assert titles(info), "the titles go on across the connections"


def test_an_ogg_radio_names_its_titles_by_its_comments(device, material, netserver):
    """An Ogg radio, without ICY blocks: its titles come from each chained link's comments, at the link's first
    packet."""
    link = material.packet_counts("first.ogg")[0]
    url = quoted(f"{netserver.http}/radio/chained.ogg?metaint=0")
    info = film_info(device, f"{url} READ {2 * link + link // 2}")
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    assert head_line(info, "name") == server.STATION
    assert head_line(info, "title") == "Kinora - First song"
    found = titles(info)
    assert [(count, text) for count, _, text in found] == [(1, "Kinora - Second song"), (2, "Kinora - First song")]
    assert [packet for _, packet, _ in found] == [link, 2 * link], info.text


@pytest.mark.parametrize("kind", ["pls", "m3u", "bare"])
def test_a_playlist_in_a_stream_s_place_is_followed(device, netserver, kind):
    """A .pls, an M3U and a bare address in a stream's place: the entry opens, the radio plays."""
    info = film_info(device, f"{netserver.http}/list/{kind}/radio/radio.mp3 READ 100")
    assert info.rc == 0 and int(info.result["read"]) == 0, info.text
    assert (info.head["format"], info.head["live"]) == ("mp3", "1")
    assert head_line(info, "name") == server.STATION


def test_a_playlist_s_entry_that_does_not_open_is_passed_over(device, material, netserver):
    """A .pls whose first entry the server has not: the second opens, a file over HTTP, every packet of it."""
    info = film_info(device, f"{netserver.http}/list/pls/missing/f/radio.flac ALL")
    assert_every_packet(info, material, "radio.flac")
    assert info.head["live"] == "0"


def test_a_playlist_without_an_entry_that_opens_fails_as_its_last_entry(device, netserver):
    """An M3U whose one entry the server has not: the open fails as that entry did, a 404."""
    assert failure(film_info(device, f"{netserver.http}/list/m3u/f/no-such-film.mp3")) == (DMXERR_NETWORK, 404)


def test_a_playlist_in_a_playlist_is_followed_two_deep_not_three(device, material, netserver):
    """A .pls naming an M3U naming a file opens the file; three playlists deep is DMXNE_PLAYLIST."""
    assert_every_packet(film_info(device, f"{netserver.http}/list/pls/list/m3u/f/radio.ogg ALL"), material, "radio.ogg")
    deep = f"{netserver.http}/list/pls/list/m3u/list/pls/f/radio.ogg"
    assert failure(film_info(device, deep)) == (DMXERR_NETWORK, DMXNE_PLAYLIST)


def title_number(player) -> int:
    """The number of the test radio's title TITLE names, checked whole: the station on its line, the title in
    ISO-8859-1 on its own."""
    changes, name, title = player.rexx("TITLE").split("\n")
    assert name == server.STATION and int(changes) >= 1
    found = re.fullmatch(r"Track (\d+) - Don't stop caf\u00e9", title)
    assert found, title
    return int(found.group(1))


def window_title(device) -> str:
    """The player's window's title, when it names the test radio. The agent shows a character past ASCII as a blank."""
    shown = [title for title in windows(device) if title.startswith(f"Kinora: {server.STATION}")]
    assert len(shown) == 1, windows(device)
    return shown[0]


def test_kinora_plays_a_radio_and_names_it_in_its_window_title(player, device, netserver):
    """A radio paced at its bitrate plays; TITLE and the window's title name the station and the title playing,
    ISO-8859-1 whichever way it came, and follow the titles as their sound plays, not as they arrive."""
    player.start()
    assert player.rexx(f"OPEN {netserver.http}/radio/radio.mp3?rate={MP3_RATE}&every={PLAYER_EVERY}") == "0"
    numbers = []
    for _ in range(2):
        before = player.playing_at(PLAYER_PLAY_MS, timeout=60).position_ms
        number = title_number(player)
        shown = window_title(device)
        after = player.status().position_ms
        assert title_at(before, PLAYER_EVERY) - 1 <= number <= title_at(after, PLAYER_EVERY) + 1, (before, number, after)
        assert re.fullmatch(rf"Kinora: {server.STATION} - Track \d+ - Don't stop caf.", shown), shown
        numbers.append(number)
        time.sleep(PLAYER_LATER_S)
    assert numbers[1] > numbers[0]
    status = player.status()
    assert (status.state, status.error) == ("PLAYING", 0)


def test_kinora_opens_a_playlist_file(player, device, material, netserver):
    """OPEN of an M3U puts its entries in the playlist, a name beside the file joined to its drawer, and plays the
    first; ADD of a .pls puts its entries behind them, an address among them."""
    short, clip = material.ram(films.SHORT), material.ram("a.mkv")
    device.upload_bytes(f"{device.ram}/list.m3u", f"#EXTM3U\r\n#EXTINF:6,Short\r\n{films.SHORT}\r\n\r\n{clip}\r\n".encode())
    url = f"{netserver.http}/f/a.mkv"
    device.upload_bytes(f"{device.ram}/list.pls", f"[playlist]\nNumberOfEntries=1\nFile1={url}\nTitle1=A\n".encode())
    player.start()
    assert player.rexx(f"OPEN {device.ram}/list.m3u") == "0"
    assert player.rexx("PLAYLIST").splitlines() == [f"* {short}", f"- {clip}"]
    assert player.playing_at(1000).error == 0
    player.rexx(f"ADD {device.ram}/list.pls")
    assert player.rexx("PLAYLIST").splitlines() == [f"* {short}", f"- {clip}", f"- {url}"]
