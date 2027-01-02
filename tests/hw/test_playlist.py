# SPDX-License-Identifier: MPL-2.0
"""Kinora's lists of films: the playlist, gone through, changed in its window and filled from playlist files and
addresses, and the recent films, kept in the settings with their titles and the places they were left at."""
from kinoratest import material as films
from kinoratest.player import PREFS, PREFS_KEPT
from kinoratest.windows import FIRST_BUTTON, LAST_BUTTON, requester_press, windows

LONG_PLAYLIST = 200            # a playlist's films, their PLAYLIST lines some 8,000 characters
RECENT_LINE = "recentfilm="    # a recent film's line in the settings: where it was left, a space, its path
BEGAN_SLACK_MS = 500           # how far the pictures shown may be out in telling where a film went on from


def test_playlist_goes_on_and_back(player, material):
    """At a film's end the next one plays; PREVIOUS and NEXT move between them."""
    short, film = material.ram(films.SHORT), material.ram(films.FILM)
    player.start(short, film)
    player.wait_for(lambda s: s.duration_ms > 30000 and s.state == "PLAYING", 25, "the second film playing")
    assert player.rexx("PLAYLIST").splitlines() == [f"- {short}", f"* {film}"]
    player.rexx("PREVIOUS")
    player.wait_for(lambda s: s.duration_ms < 10000 and s.state == "PLAYING", 10, "the first film again")
    player.rexx("NEXT")
    player.wait_for(lambda s: s.duration_ms > 30000 and s.state == "PLAYING", 10, "the second film again")


def test_the_playlist_window_and_the_words_its_buttons_stand_for(player, device, material):
    """PLAYLIST SHOW opens the playlist window and HIDE closes it, its place kept in the settings. Moving the open
    film down takes its mark along; taking it out leaves it playing, unmarked, the film before its place being the
    previous one; clearing the list leaves the film playing too."""
    short, film = material.ram(films.SHORT), material.ram(films.FILM)
    player.start(film, short)
    player.playing_at(500)
    player.rexx("PLAYLIST SHOW")
    assert "Kinora: Playlist" in windows(device)
    assert player.rexx("PLAYLIST DOWN 1").splitlines() == [f"- {short}", f"* {film}"]
    assert player.rexx("PLAYLIST REMOVE 2").splitlines() == [f"- {short}"]
    assert player.status().state == "PLAYING"
    player.rexx("PREVIOUS")
    player.wait_for(lambda s: s.duration_ms < 10000 and s.state == "PLAYING", 10, "the film before the place playing")
    assert player.rexx("PLAYLIST").splitlines() == [f"* {short}"]
    assert player.rexx("PLAYLIST CLEAR") == "" and player.status().error == 0
    player.rexx("PLAYLIST HIDE")
    assert "Kinora: Playlist" not in windows(device)
    player.quit()
    assert "playlistwindow=" in device.download_text(PREFS_KEPT)


def test_kinora_opens_a_playlist_file(player, device, material, netserver):
    """OPEN of an M3U puts its entries in the playlist, a name beside the file joined to its drawer, each with the
    title its #EXTINF gives it, and plays the first; ADD of a .pls puts its entries behind them, an address among them
    with its TitleN."""
    short, clip = material.ram(films.SHORT), material.ram("a.mkv")
    device.upload_bytes(f"{device.ram}/list.m3u", f"#EXTM3U\r\n#EXTINF:6,Short\r\n{films.SHORT}\r\n\r\n{clip}\r\n".encode())
    url = f"{netserver.http}/f/a.mkv"
    device.upload_bytes(f"{device.ram}/list.pls", f"[playlist]\nNumberOfEntries=1\nFile1={url}\nTitle1=A\n".encode())
    player.start()
    player.open(f"{device.ram}/list.m3u")
    assert player.playing_at(1000).error == 0
    player.rexx("PAUSE")                            # or the short film may end, and the next one play, before the answers
    assert player.rexx("PLAYLIST").splitlines() == [f"* {short}\tShort", f"- {clip}"]
    player.rexx(f"ADD {device.ram}/list.pls")
    assert player.rexx("PLAYLIST").splitlines() == [f"* {short}\tShort", f"- {clip}", f"- {url}\tA"]


def test_playlist_lists_a_long_playlist_whole(player, device, material):
    """PLAYLIST answers every film of a long playlist: 200 entries with their titles, in order."""
    clip = material.ram("a.mkv")
    entries = [(clip, f"Channel {number}") for number in range(1, LONG_PLAYLIST + 1)]
    text = "#EXTM3U\n" + "".join(f"#EXTINF:-1,{title}\n{path}\n" for path, title in entries)
    device.upload_bytes(f"{device.ram}/long.m3u", text.encode())
    player.start()
    player.rexx(f"ADD {device.ram}/long.m3u")
    assert player.rexx("PLAYLIST").splitlines() == [f"- {path}\t{title}" for path, title in entries]


def test_kinora_puts_a_playlist_by_address_in_its_playlist(player, netserver):
    """OPEN of an address that answers with an M3U puts the M3U's entries in the address's place, with their titles,
    and answers once the first is open and playing. That entry is a .pls: the library follows it, its entry playing,
    and it is not put in the playlist in its turn."""
    base = netserver.http
    player.start()
    player.open(f"{base}/list/m3u/list/pls/f/{films.FILM}")
    assert player.rexx("PLAYLIST").splitlines() == [f"* {base}/list/pls/f/{films.FILM}\tEntry 1"]
    assert player.playing_at(1000).error == 0


def recent_in_settings(device) -> list[tuple[int, str]]:
    """The recent films the settings file keeps, newest first: where each was left (milliseconds) and its path."""
    films = []
    for line in device.download_text(PREFS_KEPT).splitlines():
        if line.startswith(RECENT_LINE):
            left, path = line[len(RECENT_LINE):].split(" ", 1)
            films.append((int(left), path))
    return films


def left_at(player) -> int:
    """Where the newest recent film was left, as RESUME says it: milliseconds, 0 for its start."""
    return int(player.rexx("RESUME").splitlines()[0])


def test_recent_films_are_kept_newest_first_and_opened(player, device, material):
    """Each film that starts playing goes first among the five recent ones, and one played again moves up; RECENT n
    plays one in place of the playlist, as the Open recent menu does; the list is in the settings after the run."""
    short, film = material.ram(films.SHORT), material.ram(films.FILM)
    player.start()
    player.open(short)
    player.playing_at(500)
    player.open(film)
    player.wait_for(lambda s: s.duration_ms > 30000 and s.state == "PLAYING", 10, "the second film playing")
    assert player.rexx("RECENT").splitlines()[:2] == [film, short]
    player.rexx("RECENT 2")
    player.wait_for(lambda s: s.duration_ms < 10000 and s.state == "PLAYING", 10, "the recent film playing")
    assert player.rexx("RECENT").splitlines()[:2] == [short, film]
    assert player.rexx("PLAYLIST").splitlines() == [f"* {short}"]
    player.quit()
    recent = [path for _, path in recent_in_settings(device)]
    assert recent[:2] == [short, film] and len(recent) <= 5


def test_an_older_settings_file_s_recent_films_are_read(player, device, material):
    """A settings file of an older Kinora names a recent film by its path alone (recent=): it is among the recent films,
    from its start, and the settings written after the run name it the new way."""
    film = material.ram(films.FILM)
    for name in PREFS:
        device.upload_bytes(name, f"recent={film}\n".encode())
    player.start()
    assert player.rexx("RECENT").splitlines() == [film]
    assert left_at(player) == 0
    player.quit()
    assert recent_in_settings(device) == [(0, film)]


def test_a_recent_film_keeps_its_title_from_its_playlist(player, device, material):
    """A film played from a playlist that names it is among the recent films under that name: RECENT gives the name
    after a tab, the settings keep it on a recenttitle line after the film's, and in the next run RECENT n plays the
    film with its name in the playlist."""
    short = material.ram(films.SHORT)
    device.upload_bytes(f"{device.ram}/titled.m3u", f'#EXTM3U\n#EXTINF:-1 tvg-id="x",Short one\n{short}\n'.encode())
    player.start()
    player.open(f"{device.ram}/titled.m3u")
    player.playing_at(500)
    assert player.rexx("RECENT").splitlines()[0] == f"{short}\tShort one"
    player.quit()
    lines = device.download_text(PREFS_KEPT).splitlines()
    film = next(i for i, line in enumerate(lines) if line.startswith(RECENT_LINE) and line.endswith(f" {short}"))
    assert lines[film + 1] == "recenttitle=Short one", lines
    player.start()
    player.rexx("RECENT 1")
    player.wait_for(lambda s: s.state == "PLAYING", 10, "the recent film playing")
    assert player.rexx("PLAYLIST").splitlines() == [f"* {short}\tShort one"]
    assert player.rexx("RECENT").splitlines()[0] == f"{short}\tShort one"


def question_answer(player, device, button: int) -> None:
    """Wait for the question whether a film goes on where it was left, press a button of it, and see it go."""
    player.wait_for(lambda _: windows(device).count("Kinora") == 2, 10, "the question")
    requester_press(device, button)
    player.wait_for(lambda _: windows(device).count("Kinora") == 1, 10, "the question answered")


def began_at(status) -> int:
    """The film's time a film in play went on from: its time now, less the pictures shown since.  The agent may have
    answered seconds late."""
    return status.position_ms - status.shown * 1000 // films.FRAME_RATE


def test_a_film_goes_on_where_it_was_left(player, device, material):
    """A film closed on its way keeps its place among the recent films; opened again from there, it asks: Continue
    goes on from the place, From the start from the start. One that played to its end, or was closed in its first
    ten seconds, plays from its start without asking; the place is in the settings after the run. OPEN never asks."""
    film = material.ram(films.FILM)
    player.start()
    player.open(film)
    player.playing_at(500)
    player.rexx("SEEK 20000")
    player.playing_at(20500)
    player.rexx("CLOSE")
    left = left_at(player)
    assert 20000 <= left < 30000
    player.rexx("RECENT 1")
    question_answer(player, device, FIRST_BUTTON)
    began = began_at(player.playing_at(20000 - films.GOP_MS))
    assert left - films.GOP_MS - BEGAN_SLACK_MS <= began <= left + BEGAN_SLACK_MS, f"left at {left} ms, it went on from {began} ms"
    player.rexx("CLOSE")
    player.rexx("RECENT 1")
    question_answer(player, device, LAST_BUTTON)
    assert began_at(player.playing_at(500)) < BEGAN_SLACK_MS, "it started from its start"
    player.rexx("SEEK 37000")
    player.wait_for(lambda s: s.state == "ENDED", 20, "the film's end")
    player.rexx("CLOSE")
    assert left_at(player) == 0, "a film that ended plays from its start"
    player.open(film)
    player.playing_at(3000)
    player.rexx("CLOSE")
    assert left_at(player) == 0, "a film closed in its first seconds plays from its start"
    player.rexx("RECENT 1")
    player.playing_at(500)                          # no question
    player.rexx("SEEK 30000")
    player.playing_at(30500)
    player.open(film)                               # OPEN, a script's, never asks
    assert began_at(player.playing_at(500)) < BEGAN_SLACK_MS, "it started from its start"
    player.rexx("SEEK 15000")
    player.playing_at(15500)
    player.quit()
    places = {path: left for left, path in recent_in_settings(device)}
    assert 15000 <= places[film] < 21000
