# SPDX-License-Identifier: MPL-2.0
"""Films by URL (architecture 4.1), from the PC's netserver.py. demuxer.library through FilmInfo: every packet over HTTP
as from the file, moves by range requests, servers without ranges or without a length, redirects, connections that
break and are taken up again, HTTPS with its certificate checked, Basic authentication, and the details of the
failures. Kinora over ARexx: a film by URL plays and moves, is read ahead by the setting, says why it does not open,
stays out of the recent films with a password in it, and buffers behind a slow server and plays on."""
import re
import time
from urllib.parse import urlsplit

import pytest

from kinoratest import material as films
from kinoratest import netserver as server
from kinoratest.player import ERR_ENDED, ERR_NETWORK, ERR_SEEK
from kinoratest.tools import (DMXERR_END, DMXERR_NETWORK, DMXERR_SEEK, DMXNE_CERTIFICATE, DMXNE_HOST, DMXNE_REDIRECTS,
                              assert_every_packet, assert_moved, failure, film_info)
from kinoratest.windows import windows

CUT_BYTES = 1024 * 1024             # /break/ cuts every answer after this much of its body
READ_AHEAD_LEAST_S = 5              # read ahead of a film by URL after a few seconds, of the setting's ten
PACED_RATE = 150 * 1024             # bytes a second from the slow server: the film needs some 290 KB a second
PACED_OPEN_S = 60                   # the slow server's film starts within this
PACED_PLAY_S = 12                   # and after this long has buffered
TLS = re.compile(r"TLSv1\.[23] \S+")  # the version and cipher AmiSSL names
CRAWL_RATE = 2048                   # bytes a second: a film that takes minutes to open
QUIT_WITHIN_S = 8                   # and how soon the player is gone when it quits meanwhile
OPEN_SCRIPT = """/* OPEN from a script of its own, its answer kept in a file: the test talks to the port meanwhile */
options results
address KINORA
'OPEN {url}'
if open(out, '{answer}', 'W') then do
    call writeln(out, result)
    call close(out)
end
"""


def with_password(base: str) -> str:
    """The server's address with the test user and password in it."""
    return base.replace("://", f"://{server.USER}:{server.PASSWORD}@")


def assert_as_from_the_file(info, device, material, name) -> None:
    """Each stream gave as many packets as the library reads from the file itself in RAM:, to the end."""
    local = film_info(device, f"{material.ram(name)} ALL", timeout=300)
    assert local.rc == 0 and info.rc == 0, info.text
    assert info.counts == local.counts
    assert int(info.result["read"]) == DMXERR_END


@pytest.mark.smoke
@pytest.mark.parametrize("name", ["a.mkv", "b.mp4", "c.ts"])
def test_every_packet_comes_over_http(device, material, netserver, name):
    """A film from a server that answers range requests gives every packet the file gives, and says it came over the
    network and can be moved in. b.mp4 keeps its index at its end: the open moves there and back."""
    info = film_info(device, f"{netserver.http}/f/{name} ALL")
    assert_every_packet(info, material, name)
    assert (info.head["network"], info.head["seekable"], info.head["live"]) == ("1", "1", "0")


@pytest.mark.parametrize("seconds", [20, 37, 3])
def test_a_move_is_a_range_request(device, netserver, seconds):
    """A move goes to the key frame at or before the time, as in a file: the library fetches from there."""
    info = film_info(device, f"{netserver.http}/f/{films.FILM} SEEK {seconds * 1000} PACKETS 12")
    assert_moved(info, seconds * 1000)


def test_the_whole_film_over_http(device, material, netserver):
    """The 11 MB film, larger than the ring, read to its end: the transfer stops while the ring is full and goes on."""
    info = film_info(device, f"{netserver.http}/f/{films.FILM} ALL", timeout=300)
    assert_as_from_the_file(info, device, material, films.FILM)


def test_a_server_without_ranges_plays_from_the_start(device, material, netserver):
    """A server that answers every request whole: the film plays from its start, and cannot be moved in."""
    info = film_info(device, f"{netserver.http}/whole/a.mkv ALL")
    assert_every_packet(info, material, "a.mkv")
    assert (info.head["seekable"], info.head["live"]) == ("0", "0")


def test_an_index_at_the_end_needs_ranges(device, material, netserver):
    """An MP4 film with its index behind its pictures: it comes whole from a server that answers range requests, and is
    refused with DMXERR_SEEK from one that sends every file from its start."""
    assert_every_packet(film_info(device, f"{netserver.http}/f/b.mp4 ALL"), material, "b.mp4")
    assert failure(film_info(device, f"{netserver.http}/whole/b.mp4")) == (DMXERR_SEEK, 0)


def test_a_body_without_a_length_is_live(device, material, netserver):
    """A body in chunks, with no length and no ranges, is a stream without an end the server names."""
    info = film_info(device, f"{netserver.http}/chunked/c.ts ALL")
    assert_every_packet(info, material, "c.ts")
    assert (info.head["seekable"], info.head["live"]) == ("0", "1")


def test_redirects_are_followed(device, material, netserver):
    """Three redirects by addresses without the host, then the film."""
    info = film_info(device, f"{netserver.http}/redirect/3/f/a.mkv ALL")
    assert_every_packet(info, material, "a.mkv")


def test_more_than_eight_redirects_fail(device, netserver):
    """Nine redirects: DMXERR_NETWORK, DMXNE_REDIRECTS."""
    assert failure(film_info(device, f"{netserver.http}/redirect/9/f/a.mkv")) == (DMXERR_NETWORK, DMXNE_REDIRECTS)


def test_a_broken_connection_is_taken_up_again(device, material, netserver):
    """Every answer's connection is cut after a megabyte: the library asks again from where it broke, each time, and
    every packet comes."""
    info = film_info(device, f"{netserver.http}/break/{CUT_BYTES}/{films.FILM} ALL", timeout=300)
    assert_as_from_the_file(info, device, material, films.FILM)


def test_a_server_away_after_a_break_is_asked_again(device, material, netserver):
    """As above, and the first request after each cut gets no answer, as from a server still starting: the library
    tries once more, and every packet comes."""
    info = film_info(device, f"{netserver.http}/drop/{CUT_BYTES}/{films.FILM} ALL", timeout=300)
    assert_as_from_the_file(info, device, material, films.FILM)


@pytest.mark.parametrize("status", [404, 500])
def test_the_server_status_is_the_detail(device, netserver, status):
    """An error the server answers is DMXERR_NETWORK with the status as its detail."""
    assert failure(film_info(device, f"{netserver.http}/status/{status}")) == (DMXERR_NETWORK, status)


def test_no_such_host(device):
    """A name no lookup finds: DMXNE_HOST."""
    assert failure(film_info(device, "http://no-such-host.invalid/a.mkv")) == (DMXERR_NETWORK, DMXNE_HOST)


def server_lines(info) -> dict[str, str]:
    """FilmInfo's lines on how the server was reached: server, address, protocol, encryption."""
    found = dict(re.findall(r"^(server|address|protocol|encryption): ?(.*)$", info.text, re.MULTILINE))
    assert len(found) == 4, info.text
    return found


def test_https_checks_the_certificate(device, material, netserver):
    """The test server's own certificate, which no authority signed, is refused; TRUSTALL lets it through, and the
    film comes over TLS, its version and cipher said."""
    url = f"{netserver.https}/f/a.mkv"
    assert failure(film_info(device, url)) == (DMXERR_NETWORK, DMXNE_CERTIFICATE)
    info = film_info(device, f"{url} TRUSTALL ALL")
    assert_every_packet(info, material, "a.mkv")
    lines = server_lines(info)
    assert lines["server"] == urlsplit(netserver.https).netloc and TLS.fullmatch(lines["encryption"]), lines


def test_the_server_is_said(device, netserver):
    """Over plain HTTP: the server's name and port as the address names them, its address, HTTP/1.1, no TLS."""
    lines = server_lines(film_info(device, f"{netserver.http}/f/a.mkv"))
    host = urlsplit(netserver.http)
    assert (lines["server"], lines["address"], lines["protocol"], lines["encryption"]) == \
        (host.netloc, host.hostname, "HTTP/1.1", ""), lines


def test_basic_authentication(device, material, netserver):
    """Without the user and password the server answers 401; with them in the address the film comes."""
    assert failure(film_info(device, f"{netserver.http}/auth/a.mkv")) == (DMXERR_NETWORK, 401)
    assert_every_packet(film_info(device, f"{with_password(netserver.http)}/auth/a.mkv ALL"), material, "a.mkv")


def test_kinora_plays_and_moves_in_a_film_by_url(player, netserver):
    """OPEN takes an address and answers once the film is open; it plays, and a move goes on from the time asked for,
    the film fetched from the key frame before it."""
    player.start()
    player.open(f"{netserver.http}/f/{films.FILM}")
    assert player.playing_at(2000).error == 0
    status = player.on_the_amiga("state = 'PLAYING' & position >= 20000", 15, "SEEK 20000")
    assert status.error == 0 and status.position_ms < 20000 + films.GOP_MS


def test_a_paused_film_by_url_moves_and_stands(player, netserver):
    """A move in a film by URL that stands still: it stands at the time asked for, its picture drawn, and plays on
    from there. The film is fetched from the key frame before the time, and the pictures up to it are passed over."""
    player.start()
    player.open(f"{netserver.http}/f/{films.FILM}")
    player.playing_at(1000)
    player.rexx("PAUSE")
    paused = player.wait_for(lambda s: s.state == "PAUSED", 5, "paused")
    player.rexx("SEEK 29000")
    status = player.wait_for(lambda s: s.shown > paused.shown, 20, "the picture of the time shown")
    assert (status.state, status.position_ms) == ("PAUSED", 29000), status
    time.sleep(1)
    assert player.status().position_ms == 29000
    player.rexx("PLAY")
    assert player.playing_at(29000 + 2000).error == 0


def open_slowly(player, device, netserver) -> str:
    """Have a script of its own OPEN a film that takes minutes to, and wait until it is opening.

    Return: the file the script writes the answer to."""
    script, answer = f"{device.ram}/open.rexx", f"{device.ram}/open.answer"
    url = f"{netserver.http}/paced/{CRAWL_RATE}/{films.FILM}"
    device.upload_bytes(script, OPEN_SCRIPT.format(url=url, answer=answer).encode())
    device.delete(answer)
    device.exec(f"Run >NIL: SYS:Rexxc/rx {script}", timeout=15)
    player.wait_for(lambda s: s.state == "OPENING", 20, "the film opening")
    return answer


def test_the_port_answers_while_a_film_opens(player, device, netserver):
    """While a film opens there is no film to move in or to tell of, and the port says so at once; QUIT ends the open
    and the player."""
    player.start()
    open_slowly(player, device, netserver)
    for command in ("STATISTICS", "TRACKS", "CHAPTERS", "SEEK 5000", "PAUSE"):
        player.rexx(command)
    assert player.status().state == "OPENING"
    began = time.time()
    player.quit()
    assert time.time() - began < QUIT_WITHIN_S


def test_stop_ends_an_open(player, device, netserver):
    """Stop while a film opens ends the open, as Close does: the player stands empty, no failure is told, and the
    OPEN waiting is answered that the opening was ended."""
    player.start()
    answer = open_slowly(player, device, netserver)
    player.rexx("STOP")
    status = player.wait_for(lambda s: s.state == "EMPTY", 20, "the open ended")
    assert status.error == int(ERR_ENDED)
    deadline = time.time() + 20
    while device.size_of(answer) <= 0:
        assert time.time() < deadline, "the OPEN waiting was not answered"
        time.sleep(0.5)
    text = device.download_text(answer)
    assert text.startswith(f"{ERR_ENDED} Its opening was ended"), text
    assert windows(device).count("Kinora") == 1, "a failure told"


def test_kinora_names_the_server_in_the_statistics(player, netserver):
    """STATISTICS names the server that answered: its name and port, its address, the protocol."""
    player.start()
    host = urlsplit(netserver.http)
    player.open(f"{netserver.http}/f/{films.SHORT}")
    player.playing_at(500)
    assert player.statistics()["Server"] == f"{host.netloc} ({host.hostname}), HTTP/1.1"


def test_kinora_reads_a_film_by_url_ahead(player, netserver):
    """A film by URL is read ahead by the setting's ten seconds, not the second a file is: STATISTICS says how far."""
    player.start()
    player.open(f"{netserver.http}/f/{films.FILM}")
    player.playing_at(1000)
    time.sleep(4)
    statistics = player.rexx("STATISTICS")
    ahead = re.search(r"Read ahead: video ([0-9.]+) s", statistics)
    assert ahead and float(ahead.group(1)) >= READ_AHEAD_LEAST_S, statistics
    assert "Network: read ahead 10 s" in statistics, statistics


def test_kinora_says_why_a_film_by_url_does_not_open(player, netserver):
    """OPEN answers a server's error, a film the server cannot send as it has to be read, and a certificate that does
    not verify, as the requester says them."""
    player.start()
    assert player.rexx(f"OPEN {netserver.http}/status/404") == f"{ERR_NETWORK} The server has no such film."
    assert player.rexx(f"OPEN {netserver.http}/whole/b.mp4") == \
        f"{ERR_SEEK} Its index is at its end, but the server sends files only from the start."
    answer = player.rexx(f"OPEN {netserver.https}/f/{films.SHORT}")
    assert answer.startswith(f"{ERR_NETWORK} The server's certificate does not verify"), answer


def test_a_film_with_a_password_stays_out_of_the_recent_films(player, netserver):
    """A film opened with a user and password in its address plays, is not kept among the recent films, and the
    playlist shows its address without the password."""
    player.start()
    player.open(f"{with_password(netserver.http)}/auth/{films.SHORT}")
    player.playing_at(500)
    recent = player.rexx("RECENT")
    assert "/auth/" not in recent, recent
    playlist = player.rexx("PLAYLIST")
    secret = f"{server.USER}:{server.PASSWORD}@"
    assert secret not in playlist and f"{server.USER}@" in playlist, playlist


def test_a_slow_server_buffers_and_plays_on(player, netserver):
    """A server slower than the film: it buffers (the picture stands until three seconds are read ahead) and plays on,
    without an error."""
    player.start()
    player.open(f"{netserver.http}/paced/{PACED_RATE}/{films.FILM}")
    player.playing_at(1000, timeout=PACED_OPEN_S)
    time.sleep(PACED_PLAY_S)
    statistics = player.rexx("STATISTICS")
    assert re.search(r"buffered [1-9][0-9]* times", statistics), statistics
    assert player.status().error == 0
