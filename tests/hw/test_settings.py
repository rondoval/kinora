# SPDX-License-Identifier: MPL-2.0
"""Kinora's settings: the settings window, and the file they are kept in."""
import time

import pytest

from kinoratest import material as films
from kinoratest.player import PREFS_KEPT
from kinoratest.windows import window_part, windows

CONTROLS = (0.88, 0.11)      # the part of the window where the row of controls is, as window_part() takes it
# changes the settings window makes, as ARexx makes them through the same calls, and whether each draws a film that
# stands still again: the sound's unit, the subtitles' look, and Cancel putting back the look changed in the window
STILL_CHANGES = (("UNIT {unit} SHARED", True), ("UNIT {unit}", True), ("SUBTITLESIZE 150", True),
                 ("SUBTITLEDISTANCE 20", True), ("SETTINGS", False), ("SUBTITLESIZE 120", True),
                 ("SETTINGS CANCEL", True))
PAUSED_AT_MS = 1200          # where a film is paused for them: between two of every test film's key frames, and the agent may
                             # answer seconds late before e.vob, four seconds long, ends


def test_settings_are_kept(player, device, material):
    """The volume set in one run is in the settings file after it."""
    player.start(material.ram(films.SHORT))
    player.rexx("VOLUME 70")
    player.quit()
    assert "volume=70" in device.download_text(PREFS_KEPT)


def test_the_volume_slider_follows_the_volume(player, device, material):
    """VOLUME moves the slider in the window's row of controls: of a film that stands still, nothing else there changes."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    player.rexx("PAUSE")
    player.rexx("VOLUME 10")
    time.sleep(1)
    low, still = window_part(device, "low", CONTROLS), window_part(device, "still", CONTROLS)
    assert not (low != still).any()
    player.rexx("VOLUME 90")
    time.sleep(1)
    assert (window_part(device, "high", CONTROLS) != low).any()


def test_the_settings_window_puts_back_on_cancel_and_saves_at_once(player, device, material):
    """SETTINGS opens the settings window; what is changed while it is open goes back with CANCEL, SAVE writes the
    settings at once, and the window closes either way."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    before = player.rexx("SUBTITLESIZE"), player.rexx("SUBTITLEDISTANCE"), player.rexx("SCREENMODE")
    setting, workbench = before[2].split()
    assert player.rexx("SETTINGS") == "1"
    assert "Kinora: Settings" in windows(device)
    player.rexx("SUBTITLESIZE 150")
    player.rexx("SUBTITLEDISTANCE 12")
    player.rexx("SCREENMODE " + (workbench if setting == "WORKBENCH" else "WORKBENCH"))
    assert player.rexx("SETTINGS CANCEL") == "0"
    assert "Kinora: Settings" not in windows(device)
    assert (player.rexx("SUBTITLESIZE"), player.rexx("SUBTITLEDISTANCE"), player.rexx("SCREENMODE")) == before
    player.rexx("SETTINGS")
    player.rexx("SUBTITLESIZE 120")
    assert player.rexx("SETTINGS SAVE") == "0"
    assert "subtitlesize=120" in device.download_text(PREFS_KEPT), "Save did not write the settings"


@pytest.mark.parametrize("name", ["e.vob", films.GROUPS, films.FILM])
@pytest.mark.parametrize("how", ["STOP", "PAUSE"])
def test_settings_leave_a_film_standing_still_where_it_stands(player, device, material, name, how):
    """A film stopped stands at its start, one paused where it was paused, and the settings that draw it again leave it
    there: each such change starts the film again from where it is.  In a programme stream (.vob, .mpg) that once
    landed on the next group of pictures, so every change moved the film on; and a film paused between two key frames
    went back to the one before.  A transport stream and an indexed film are checked beside it."""
    kept = dict(line.split("=", 1) for line in device.download_text(PREFS_KEPT).splitlines() if "=" in line)
    unit = kept.get("unit", "0")
    player.start(material.ram(name))
    player.playing_at(1500 if how == "STOP" else PAUSED_AT_MS)
    player.rexx(how)
    player.wait_for(lambda s: s.state == "PAUSED", 5, how)
    time.sleep(2)                                   # the first picture shown says where a stopped film stands
    stopped = player.status()
    standing = stopped.position_ms < 1000 if how == "STOP" else stopped.position_ms >= PAUSED_AT_MS
    assert standing and stopped.error == 0, f"{how}: at {stopped}"
    for change, draws in STILL_CHANGES:
        command = change.format(unit=unit)
        drawn = player.status().shown
        player.rexx(command)
        if draws:
            player.wait_for(lambda s: s.shown > drawn, 8, f"{command}: the film drawn again")
        now = player.status()
        assert now.state == "PAUSED" and now.position_ms == stopped.position_ms and now.error == 0, \
            f"{command}: {now}, standing at {stopped.position_ms} ms"
