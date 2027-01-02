# SPDX-License-Identifier: MPL-2.0
"""Kinora playing, driven through its ARexx port: films of every kind to their end and at their rate, those too heavy for
the 68k, moves, tracks, delays, the sound's unit, the statistics, and what it answers when something cannot be done."""
import re
import time
from pathlib import Path

import numpy as np
import pytest

from emu68test import screen
from kinoratest import material as films
from kinoratest.player import ERR_FILE, ERR_FORMAT, ERR_VIDEO, PREFS_KEPT
from kinoratest.tools import video_decoders
from kinoratest.windows import LAST_BUTTON, picture_point, requester_press, window_part, windows

ROOT = Path(__file__).resolve().parents[2]
HOG = ("ChangeTaskPri 15\n" + "List >NIL: SYS:Libs ALL\nList >NIL: SYS:Devs ALL\n" * 3)    # a job above the audio task's priority
RC_ERROR = 10               # ARexx's return code for a command the port does not know
ABOUT_TITLE = "About Kinora"
DECODED_LATE = r"\((\d+) decoded late\)"     # the Pictures line's count of drops that were decoded late
RETIMED = r", (\d+) retimed"                  # of pictures given a time after the one before
JUMPS = r"; (\d+) jumps to a key frame"       # of jumps
SKIPPING_B = "skipping B-pictures"
RESUME_SLACK_MS = 500       # a film played again may be this far past the time that went by since: what AHI held, the round trip
SILENT_START_S = 8          # what a film with silent parts may take to open, start and be seen at its end
HEAVY_S = 40                # a heavy clip's 20 s played to its end, the jumps' stills and the agent's answers with it
HEAVY_LINES = 3             # lines of its statistics that show what happened on the way
HEAVY_TRIES = 3
MOVE_DRAWN_S = 15           # a move's picture, the pictures from a key frame ten seconds before it decoded unshown first
PLAYED_ON_MS = 1000         # the first time after a film plays on or after a move, read on the Amiga, lies within this
KEY_STEP_MS = 10000         # what a cursor key moves
KEY_FRAME_SLACK_MS = 250    # a key frame's time may lie this far past its place in the film: the B-pictures' delay


def counted(line: str, pattern: str) -> int:
    """A count in the statistics' Pictures line; 0 where the line leaves it out, as it does a count of none."""
    found = re.search(pattern, line)
    return int(found.group(1)) if found else 0


@pytest.fixture
def heavy_is_heavy(device):
    """Skip where the heavy films are not heavy: a Pi 5, told by its lack of VideoCore codecs, decodes 1080p50 MPEG-2
    in time (50.7 pictures a second, none late, 2026-12-28), so nothing there falls behind."""
    if all(row["backend"] != "videocore.codec" for row in video_decoders(device)):
        pytest.skip("this machine decodes the heavy films in time (a Pi 5)")


def pictures_watched(player, film: str) -> list[str]:
    """Play @film to its end, the statistics' Pictures line read every second; the last read at the end.  A film too
    heavy for the 68k leaves the agent little time, and at worst its first answer comes after the end.  Then the film is
    played again, HEAVY_TRIES times at most."""
    player.start()
    for _ in range(HEAVY_TRIES):
        player.open(film)
        lines = played_to_its_end(player)
        if len(lines) >= HEAVY_LINES:
            break
    return lines


def played_to_its_end(player) -> list[str]:
    """The statistics' Pictures line, read every second until the film has ended."""
    lines = []
    deadline = time.time() + HEAVY_S
    while time.time() < deadline:
        time.sleep(1)
        ended = player.status().state == "ENDED"
        lines.append(player.statistics()["Pictures"])
        if ended:
            return lines
    raise AssertionError(f"not at its end after {HEAVY_S} s: {lines[-1]}")


@pytest.mark.smoke
def test_plays_a_film_to_its_end(player, material):
    """A six-second film: every picture shown, the film ended, nothing failed."""
    player.start(material.ram(films.SHORT))
    end = player.wait_for(lambda s: s.state == "ENDED", 20, "the film's end")
    assert end.error == 0 and (end.width, end.height) == (640, 360)
    assert end.shown >= films.SHORT_MS * films.FRAME_RATE // 1000 - 3 and end.dropped <= 2


@pytest.mark.parametrize("name, length_ms", [(films.SPARSE, films.SPARSE_MS), (films.MUTE, films.MUTE_MS)])
def test_a_film_plays_through_its_silent_parts(player, material, name, length_ms):
    """A film whose sound starts late and stops for a while, and one whose sound track holds nothing: both start at
    once and show every picture, none dropped to follow sound that is ahead."""
    player.start(material.ram(name))
    end = player.wait_for(lambda s: s.state == "ENDED", length_ms / 1000 + SILENT_START_S, "the film's end")
    assert end.error == 0 and end.dropped <= 2, end
    assert end.shown >= length_ms * films.FRAME_RATE // 1000 - 3, end


@pytest.mark.parametrize("clip", ["xvid.mkv", "mpeg2.ts", "xvid.avi", "mpeg2.vob"])
def test_plays_a_film_the_68k_decodes(player, material, clip):
    """Six seconds of MPEG-4 Part 2 and of interlaced MPEG-2, in Matroska, a transport stream, AVI and a VOB, decoded
    by ffmpegvideo.codec and converted by the Pi's hardware (the VideoCore, or a Pi 5's image processor) into the
    window: every picture shown, the film ended, nothing failed; the statistics name both."""
    pictures = len(material.path(clip + ".host.md5").read_text().split())
    player.start(material.ram(clip))
    end = player.wait_for(lambda s: s.state == "ENDED", 30, "the film's end")
    assert end.error == 0 and end.width == 720
    assert end.shown >= pictures - 3 and end.dropped <= 2
    codecs = player.statistics()["Codecs"]
    assert codecs.startswith(("video ffmpegvideo.codec, converted by videocore.codec",
                              "video ffmpegvideo.codec, converted by pisp.codec")), codecs


@pytest.mark.parametrize("name", ["d.avi", "e.vob"])
def test_plays_avi_and_a_dvd_with_sound(player, material, name):
    """Four seconds of Xvid with MP3 in AVI and of MPEG-2 with AC-3 in a VOB, sound and picture: the film ended,
    its pictures shown, nothing failed."""
    player.start(material.ram(name))
    end = player.wait_for(lambda s: s.state == "ENDED", 20, "the film's end")
    assert end.error == 0 and end.shown >= 90 and end.dropped <= 2, end


def test_pictures_at_one_time_are_given_times_of_their_own(player, material):
    """Six seconds of MPEG-4 Part 2 whose every fifth picture has the time of the one before: each gets a time after
    it, from the stream's frame rate, and is shown, not dropped as one whose successor is due."""
    player.start(material.ram(films.MISTIMED))
    end = player.wait_for(lambda s: s.state == "ENDED", 20, "the film's end")
    assert end.error == 0 and end.shown >= 147 and end.dropped <= 2, end
    assert counted(player.statistics()["Pictures"], RETIMED) == films.MISTIMED_PICTURES


def test_a_film_too_heavy_without_b_pictures_jumps_to_its_key_frames(player, material, heavy_is_heavy):
    """Twenty seconds of 1080p50 MPEG-2 without B-pictures, more than the 68k decodes in real time: its pictures come
    from the decoder late, leaving out B-pictures is found to leave nothing out and given up for the rest of the film,
    and the engine jumps to the next key frame instead, so the film plays on rather than standing still."""
    lines = pictures_watched(player, material.ram(films.HEAVY_IP))
    last = lines[-1]
    assert counted(last, DECODED_LATE) > 0 and counted(last, JUMPS) > 0, last
    given_up = [i for i in range(1, len(lines)) if SKIPPING_B in lines[i - 1] and SKIPPING_B not in lines[i]]
    if given_up:
        assert all(SKIPPING_B not in line for line in lines[given_up[0]:]), lines


def test_a_film_too_heavy_with_b_pictures_leaves_them_out(player, material, heavy_is_heavy):
    """The same with B-pictures: the decoder leaves them out once its pictures come late, and the proof that this
    leaves pictures out keeps it so, while the engine jumps or after the film caught up."""
    lines = pictures_watched(player, material.ram(films.HEAVY_B))
    assert counted(lines[-1], DECODED_LATE) > 0, lines[-1]
    skipping = [i for i, line in enumerate(lines) if SKIPPING_B in line]
    assert skipping, lines
    assert any(SKIPPING_B in line and counted(line, JUMPS) > 0 for line in lines) or len(skipping) >= 6, lines


def test_keeps_time(player, material):
    """Ten seconds of the host's clock are ten seconds of film, at the film's picture rate."""
    player.start(material.ram(films.FILM))
    player.playing_at(2000)
    moved, shown = player.advance(10)
    assert abs(moved - 10000) < 500
    assert abs(shown - 10 * films.FRAME_RATE) <= 8
    assert player.status().dropped <= 2


def test_pause_holds_the_film(player, material):
    """Paused, the time and the picture stand still; played again, they go on from there."""
    player.start(material.ram(films.FILM))
    player.playing_at(2000)
    player.rexx("PAUSE")
    time.sleep(1)
    moved, shown = player.advance(3)
    held = player.status()
    assert held.state == "PAUSED" and moved == 0 and shown == 0
    began = time.time()
    player.rexx("PLAY")
    resumed = player.playing_at(held.position_ms + 1000)
    assert resumed.position_ms < held.position_ms + (time.time() - began) * 1000 + RESUME_SLACK_MS


def test_close_empties_the_player_and_play_opens_the_film_again(player, device, material):
    """CLOSE: no film, the picture box cleared, no statistics, the playlist as it was; a click on the picture then
    plays the playlist's film from its start."""
    film = material.ram(films.FILM)
    player.start(film)
    player.playing_at(2000)
    player.rexx("CLOSE")
    closed = player.wait_for(lambda s: s.state == "EMPTY", 5, "the film closed")
    assert closed.shown == 0 and closed.error == 0 and player.rexx("STATISTICS") == ""
    assert player.rexx("PLAYLIST").splitlines() == [f"* {film}"]
    box = window_part(device, "closed", (0.15, 0.6))
    assert float(box.std()) < 2, "the picture box cleared to one colour"
    began = time.time()
    screen.click(device, *picture_point(device))
    again = player.playing_at(1000)
    assert again.position_ms < (time.time() - began) * 1000 and again.error == 0, f"not from its start: {again}"


@pytest.mark.parametrize("target", [20000, 5000, 30000])
def test_seeks(player, material, target):
    """A seek, forward or back, plays on from the time asked for."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    status = player.on_the_amiga(f"state = 'PLAYING' & position > {target} & position < {target + PLAYED_ON_MS}", 8,
                                 f"SEEK {target}")
    moved, shown = player.advance(2)
    assert abs(moved - 2000) < 400 and shown >= 40 and status.error == 0


@pytest.mark.parametrize("name, target", [(films.FILM, 5300), (films.GROUPS, 17300), ("e.vob", 2700),
                                          ("xvid.mkv", 3700), ("d.avi", 2900)])
def test_a_move_goes_to_the_time_asked_for(player, material, name, target):
    """A move goes to the time asked for, not to the key frame before it: paused, the film stands there, its picture
    drawn; played, it goes on from there.  The decoder starts at the key frame, and the pictures up to the time are
    passed over, the sound with them.  The transport stream's key frames are ten seconds apart.  The 68k leaves the
    B-pictures out until half a second before the time (Xvid in Matroska and in AVI, whose packets carry their times in
    the order they are decoded in): a picture of the time left out would put the film after it."""
    player.start()
    player.open_and_send(material.ram(name), 1000, "PAUSE")
    paused = player.wait_for(lambda s: s.state == "PAUSED", 5, "paused")
    assert player.rexx(f"SEEK {target}") == "0"
    landed = player.wait_for(lambda s: s.shown > paused.shown, MOVE_DRAWN_S, "the picture of the time asked for")
    time.sleep(1)
    still = player.status()
    assert (landed.position_ms, still.position_ms, still.state) == (target, target, "PAUSED"), f"landed at {landed}"
    playing = player.on_the_amiga(f"state = 'PLAYING' & position ~= {target}", 8, "PLAY")
    assert target < playing.position_ms < target + PLAYED_ON_MS and playing.error == 0, f"played on from {playing}"


def test_the_cursor_keys_step_to_key_frames(player, device, material):
    """The cursor keys move ten seconds, to the key frame at or before the time: its picture comes back at once, where a
    move to the time itself would decode the pictures from that key frame first, which the 68k takes seconds for when
    the key frames are far apart.  The click that pauses the film makes its window the one the keys go to."""
    player.start(material.ram(films.FILM))
    player.playing_at(3200)
    screen.click(device, *picture_point(device))
    paused = player.wait_for(lambda s: s.state == "PAUSED", 5, "paused by the click")
    stood = paused
    for key, step in (("right", KEY_STEP_MS), ("left", -KEY_STEP_MS)):
        device.ami.input_key(key)
        landed = player.wait_for(lambda s, before=stood.shown: s.shown > before, 10, f"the key frame after {key}")
        asked = stood.position_ms + step
        assert asked - films.GOP_MS < landed.position_ms <= asked, f"{key} from {stood.position_ms} ms: {landed}"
        assert landed.position_ms % films.GOP_MS < KEY_FRAME_SLACK_MS and landed.state == "PAUSED", f"{key}: {landed}"
        stood = landed


def test_many_moves_do_not_stop_the_reading(player, material):
    """Forty moves in a film that stands still, then play: the film runs.  The packets a move throws away once stayed
    counted, until the reading stopped for good."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    player.rexx("PAUSE")
    for move in range(40):
        player.rexx(f"SEEK {2000 + (move * 7919) % 30000}")
    player.rexx("PLAY")
    time.sleep(2)
    moved, shown = player.advance(3)
    assert abs(moved - 3000) < 500 and shown >= 3 * films.FRAME_RATE - 10 and player.status().error == 0


def test_the_film_goes_on_after_the_machine_was_held_up(player, device, material):
    """A job above the audio task's priority holds the machine for seconds; afterwards sound and picture run on.
    Both sound blocks then come back from AHI at once, and one sent behind a block that is over was never played."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    device.upload_bytes(f"{device.ram}/hog", HOG.encode())
    for _ in range(3):
        device.exec(f"Execute {device.ram}/hog", timeout=120)
        time.sleep(1)
        moved, shown = player.advance(3)       # the agent may answer late after the job: the film's own time is the measure
        assert moved > 2500 and shown >= moved * films.FRAME_RATE // 1000 - 15, f"after the hold-up: {moved} ms, {shown} pictures"
    assert player.status().error == 0


def test_chapters_are_listed(player, material):
    """The film's three chapters with their times."""
    player.start(material.ram(films.FILM))
    player.playing_at(500)
    assert player.rexx("CHAPTERS").splitlines() == ["0 Opening", "10000 Middle", "25000 Closing"]


def test_tracks_are_listed_and_chosen(player, material):
    """The film's tracks as it has them; choosing the second audio track makes it the one played, and the film goes on."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    tracks = player.tracks()
    assert [(track.kind, track.stream, track.selected) for track in tracks] == \
        [("AUDIO", films.FILM_AUDIO, True), ("AUDIO", films.FILM_AUDIO_2, False), ("SUBTITLE", films.FILM_SUBTITLES, False)]
    assert [track.language for track in tracks] == ["eng", "pol", "eng"]
    assert player.rexx(f"AUDIO {films.FILM_AUDIO_2}") == "0"
    assert [track.selected for track in player.tracks()] == [False, True, False]
    time.sleep(3)                       # the sound output is closed and opened again for the new track
    moved, _ = player.advance(3)
    assert abs(moved - 3000) < 600 and player.status().error == 0


def test_the_languages_preferred_choose_the_tracks(player, material):
    """AUDIOLANGUAGES and SUBTITLELANGUAGES: from the next film on, the audio track and the subtitles of the first
    language preferred the film has (by any of its codes: "pl" is "pol"); none preferred, the film's default and no
    subtitles."""
    film = material.ram(films.FILM)
    player.start()
    assert player.rexx("AUDIOLANGUAGES fre, pl") == "fre, pl"
    assert player.rexx("SUBTITLELANGUAGES eng") == "eng"
    player.open(film)
    player.playing_at(500)
    assert [(track.stream, track.selected) for track in player.tracks()] == \
        [(films.FILM_AUDIO, False), (films.FILM_AUDIO_2, True), (films.FILM_SUBTITLES, True)]
    assert player.rexx("AUDIOLANGUAGES NONE") == ""
    assert player.rexx("SUBTITLELANGUAGES NONE") == ""
    player.open(film)
    player.playing_at(500)
    assert [(track.stream, track.selected) for track in player.tracks()] == \
        [(films.FILM_AUDIO, True), (films.FILM_AUDIO_2, False), (films.FILM_SUBTITLES, False)]


def test_delays_are_taken(player, material):
    """The sound put 200 ms behind the picture: the film goes on, at its rate."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    player.rexx("DELAY 200 500")
    time.sleep(1)
    moved, shown = player.advance(4)
    assert abs(moved - 4000) < 500 and shown >= 4 * films.FRAME_RATE - 10 and player.status().error == 0


def test_the_unit_is_taken_or_shared(player, device, material):
    """The sound takes the unit's hardware through AHI's low-level calls; UNIT n SHARED sends it through ahi.device's
    writes instead (the statistics' audio line says "shared"), and UNIT n takes the hardware again; the film plays on
    through both changes. Needs a unit no other program holds."""
    kept = dict(line.split("=", 1) for line in device.download_text(PREFS_KEPT).splitlines() if "=" in line)
    unit = kept.get("unit", "0")
    player.start(material.ram(films.FILM))
    player.rexx(f"UNIT {unit}")
    player.playing_at(2000)
    shared = lambda: player.statistics()["Audio"].endswith(", shared")
    assert not shared()
    player.rexx(f"UNIT {unit} SHARED")
    time.sleep(1)
    assert shared()
    moved, _ = player.advance(3)
    assert moved > 2500, f"shared: {moved} ms in 3 s"
    player.rexx(f"UNIT {unit}")
    time.sleep(1)
    assert not shared()
    moved, _ = player.advance(3)
    assert moved > 2500 and player.status().error == 0, f"taken again: {moved} ms in 3 s"


def test_statistics_are_told_and_shown(player, device, material):
    """STATISTICS answers what is played and how; with ON a panel of them stands in the picture's corner."""
    player.start(material.ram(films.FILM))
    player.playing_at(3000)
    lines = player.statistics()
    codec, decoder = ("H.264", "videocore.codec") if material.films == "h264" else ("H.265", "rpivid.codec")
    assert lines["Video"].startswith(f"{codec} 1280x720, 25.000 pictures a second")
    assert lines["Audio"].startswith("AAC 48000 Hz, 2 channels")
    assert lines["Codecs"].startswith(f"video {decoder}") and lines["Codecs"].endswith("; audio ffmpegaudio.codec")
    rate = float(lines["Pictures"].split()[0])
    assert 23.5 < rate < 26.5 and "running" in lines["Clock"]
    corner = (0.06, 0.25)
    without = window_part(device, "without", corner)[:, :300]
    player.rexx("STATISTICS ON")
    time.sleep(2)
    panel = window_part(device, "panel", corner)[:, :300]
    player.rexx("STATISTICS OFF")
    dark = lambda shot: float((np.abs(shot - 28).max(axis=2) < 10).mean())    # the panel's box is a dark grey
    assert dark(panel) > 0.3 and dark(without) < 0.05, f"{dark(panel):.2f} of the corner dark with the panel, {dark(without):.2f} without"


def test_a_film_that_does_not_open_says_why(player, device, material):
    """OPEN answers why a film did not open, and a requester beside the player says it without holding the port: a
    file that is not there, one that is no film, a video the decoder refuses (H.265 wider than 4096 pixels). The newest
    failure's requester replaces the one before, its button takes it away, and a film opened afterwards plays."""
    refused, short, nonsense = material.ram(films.TOO_LARGE), material.ram(films.SHORT), material.ram("plain.srt")
    player.start()
    missing = player.rexx(f"OPEN {device.ram}/missing.mkv")
    assert missing.startswith(f"{ERR_FILE} The file could not be read: "), missing
    assert player.rexx(f"OPEN {nonsense}") == f"{ERR_FORMAT} Kinora does not read this kind of file."
    answer = player.rexx(f"OPEN {refused}")
    assert answer == f"{ERR_VIDEO} Its video is more than the decoder can do: H.265, 4160x2336.", answer
    status = player.status()
    assert status.state == "EMPTY" and status.error == int(ERR_VIDEO)
    time.sleep(1)
    assert windows(device).count("Kinora") == 2, "the player and one requester, the newest failure's"
    requester_press(device, LAST_BUTTON)
    time.sleep(1)
    assert windows(device).count("Kinora") == 1, "its button took the requester away"
    player.open(short)
    assert player.playing_at(500).error == 0


def project_version(cmake: Path) -> str:
    """The version a CMake project sets: "0.3"."""
    found = re.search(r"project\(\S+ VERSION (\d+\.\d+)", cmake.read_text())
    assert found, cmake
    return found.group(1)


def test_about_says_the_versions(player, device):
    """ABOUT puts the About requester up and answers its text: Kinora's version and date, and the libraries' as built
    with it; the requester's button takes it away."""
    player.start()
    kinora = project_version(ROOT / "CMakeLists.txt")
    video = project_version(ROOT / "external" / "videocodec-library" / "CMakeLists.txt")
    lines = player.rexx("ABOUT").splitlines()
    assert re.fullmatch(rf"Kinora {re.escape(kinora)} \(\d\d\.\d\d\.\d{{4}}\).*", lines[0]), lines
    for library in (f"demuxer.library {kinora}", f"audiocodec.library {kinora}", f"videocodec.library {video}"):
        assert library in lines, lines
    time.sleep(1)
    assert ABOUT_TITLE in windows(device)
    requester_press(device, LAST_BUTTON)
    time.sleep(1)
    assert ABOUT_TITLE not in windows(device)
    assert player.status().state == "EMPTY", "the player stood by meanwhile"


def test_an_unknown_command_is_refused(player, device, material):
    """A word that is no command comes back with a return code, and the player goes on."""
    player.start(material.ram(films.SHORT))
    _, answer = device.ami.arexx("address KINORA\n'DANCE'\nreturn rc\n")
    assert answer.strip() == str(RC_ERROR)
    assert player.status().state in ("PLAYING", "ENDED")
