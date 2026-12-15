# SPDX-License-Identifier: MPL-2.0
"""Kinora's settings: the settings window, and the file they are kept in."""
import time

from kinoratest import material as films
from kinoratest.player import PREFS_KEPT
from kinoratest.windows import window_part, windows

CONTROLS = (0.88, 0.11)      # the part of the window where the row of controls is, as window_part() takes it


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
