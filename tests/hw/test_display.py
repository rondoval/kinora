# SPDX-License-Identifier: MPL-2.0
"""Where Kinora shows the picture: in its window at the window's size, clicked on, in other shapes, and on the full
screen, with the controls and the pointer there and in the screen mode chosen."""
import time

import numpy as np
import pytest

from emu68test import screen
from kinoratest import material as films
from kinoratest.player import PREFS_KEPT, PREFS_NOW
from kinoratest.windows import picture_point

QUITS = 4       # on the full screen: whether the decoder is writing at that moment is chance


def test_the_picture_follows_the_window(player, material):
    """The window made smaller, then larger: the picture is shown at the new size each time, and the film runs on."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    shown_at = lambda: tuple(int(n) for n in player.statistics()["Video"].split("shown at ")[1].split("x"))
    first = shown_at()
    player.rexx("SIZE 700 460")
    time.sleep(3)
    small = shown_at()
    player.rexx("SIZE 1300 800")
    time.sleep(3)
    large = shown_at()
    assert small[0] < first[0] < large[0] and small[1] < first[1] < large[1], f"shown at {first}, then {small}, then {large}"
    moved, _ = player.advance(2)
    assert abs(moved - 2000) < 500 and player.status().error == 0


def test_a_click_on_the_picture_pauses_and_plays(player, device, material):
    """A click on the picture in the window holds the film, the next one lets it run again."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    screen.click(device, *picture_point(device))
    player.wait_for(lambda s: s.state == "PAUSED", 5, "paused by the click")
    screen.click(device, *picture_point(device))
    player.wait_for(lambda s: s.state == "PLAYING", 5, "playing again after the second click")


@pytest.mark.parametrize("shape", ["4 3", "16 9", "-1 0", "0 0"])
def test_shape_changes_while_paused(player, material, shape):
    """Another shape for a film that stands still: the picture is drawn again, and nothing fails."""
    player.start(material.ram(films.FILM))
    player.playing_at(2000)
    player.rexx("PAUSE")
    time.sleep(1)
    before = player.status()
    player.rexx(f"ASPECT {shape}")
    after = player.wait_for(lambda s: s.shown > before.shown, 8, "the picture drawn again")
    assert after.state == "PAUSED" and after.error == 0


def test_a_double_click_moves_the_picture_to_the_full_screen_and_back(player, device, material):
    """A double click on the picture in the window puts it on the full screen, the film playing as before; a double
    click there brings it back."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    point = picture_point(device)
    device.ami.input_click(*point, count=2)
    full = player.wait_for(lambda s: s.full_screen, 8, "on the full screen after the double click")
    player.wait_for(lambda s: s.state == "PLAYING", 5, "playing on the full screen")
    assert full.error == 0
    time.sleep(1)
    device.ami.input_click(*point, count=2)
    player.wait_for(lambda s: not s.full_screen and s.state == "PLAYING", 8, "back in the window, playing")


def test_full_screen_and_back(player, material):
    """The picture moves to a screen of its own and back while the film plays, at the film's rate in both."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    assert player.rexx("FULLSCREEN") == "1"
    time.sleep(2)
    moved, shown = player.advance(6)
    assert player.status().full_screen and abs(moved - 6000) < 500 and shown >= 6 * films.FRAME_RATE - 10
    assert player.rexx("FULLSCREEN") == "0"
    time.sleep(2)
    moved, shown = player.advance(4)
    status = player.status()
    assert not status.full_screen and status.error == 0
    assert abs(moved - 4000) < 500 and shown >= 4 * films.FRAME_RATE - 10


def test_a_film_opened_in_full_screen_comes_back_to_the_window(player, material):
    """The playlist's next film opens on the full screen; leaving full screen then shows it in the window."""
    player.start(material.ram(films.SHORT), material.ram(films.FILM))
    player.playing_at(500)
    player.rexx("FULLSCREEN")
    player.rexx("NEXT")
    player.playing_at(2000)
    player.rexx("FULLSCREEN")
    time.sleep(2)
    _, shown = player.advance(3)
    assert shown >= 3 * films.FRAME_RATE - 10 and player.status().error == 0


def screen_size(device) -> tuple[int, int]:
    """The front screen's width and height, as the agent's tree of the user interface says them."""
    return next(tuple(int(n) for n in line.split()[2].split("x")) for line in device.ami.ui_tree().splitlines()
                if line.startswith("S "))


def test_the_full_screen_controls_are_in_every_part(player, device, material):
    """A move of the pointer brings the controls up along the full screen's foot.  The picture goes on being flipped
    between the screen's parts, so each part must carry the controls' rows, and the film keeps its rate."""
    width, height = screen_size(device)
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    assert player.rexx("FULLSCREEN") == "1"
    time.sleep(2)
    for step in range(3):
        device.ami.input_move(700 + 30 * step, height // 2)
        time.sleep(0.1)
    time.sleep(1.5)
    feet = []
    for part in range(3):
        # the controls go three seconds after the last move, and a "move" to where the pointer is moves nothing: each
        # goes somewhere new (the warm-up's last was to 760, which part 0's move once repeated)
        device.ami.input_move(800 + 20 * part, height // 2)
        feet.append(screen.screenshot(device, (0, part * height + height - 40, width, 30), name=f"foot{part}").astype(int))
    assert feet[0].std() > 5, "no controls at the screen's foot"
    for part in (1, 2):
        same = float((np.abs(feet[part] - feet[0]).max(axis=2) < 30).mean())
        assert same > 0.97, f"part {part} carries {same:.2f} of the controls' rows"
    device.ami.input_move(900, height // 2)
    moved, shown = player.advance(2)
    assert abs(moved - 2000) < 500 and shown >= 2 * films.FRAME_RATE * 3 // 5, f"with the controls up: {moved} ms, {shown} pictures in 2 s"
    assert player.rexx("FULLSCREEN") == "0"


def test_the_full_screen_pointer_shows_only_while_the_film_stands_still(player, device, material):
    """In full screen the pointer stays hidden while the film plays, the controls up or not: the picture flips under
    it, and VideoCore.card would move it a blank after the picture. Paused, it shows, and stays when the controls go.
    With the picture on the display's overlay nothing flips, and the pointer shows all the time."""
    _, height = screen_size(device)
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    assert player.rexx("FULLSCREEN") == "1"
    time.sleep(1)
    device.ami.input_move(700, height // 2)                     # the controls come up
    time.sleep(1)
    overlay = player.rexx("OVERLAY").split()[2] == "1"
    assert player.status().pointer == overlay, f"the pointer while the film plays, on the overlay: {overlay}"
    player.rexx("PAUSE")
    device.ami.input_move(720, height // 2)                     # the controls stay up
    player.wait_for(lambda s: s.pointer, 2, "the pointer shown while the film stands still")
    time.sleep(4)                                               # the controls go three seconds after the last move
    assert player.status().pointer, "the pointer went with the controls, the film standing still"
    player.rexx("PLAY")
    device.ami.input_move(740, height // 2)
    player.wait_for(lambda s: s.pointer == overlay, 2, "the pointer as before the pause while the film plays")
    assert player.rexx("FULLSCREEN") == "0"


def test_quitting_on_the_full_screen_leaves_the_workbench_as_it_was(player, device, material):
    """QUIT while the film plays on the full screen: the decoder writes its pictures into the screen's memory, which is
    the Workbench's again once the screen is gone, so it has to be done before that."""
    width, height = screen_size(device)
    corner = (0, 0, width // 4, height // 4)
    before = screen.screenshot(device, corner, name="workbench").astype(int)
    for quit_number in range(QUITS):
        player.start(material.ram(films.FILM))
        player.playing_at(1000)
        assert player.rexx("FULLSCREEN") == "1"
        time.sleep(2)
        player.quit()
        time.sleep(2)                                           # the Workbench is drawn again
        after = screen.screenshot(device, corner, name=f"workbench{quit_number}").astype(int)
        same = float((np.abs(after - before).max(axis=2) < 30).mean())
        assert same > 0.97, f"quit {quit_number}: {same:.2f} of the Workbench's corner is as before"


def test_the_full_screen_uses_the_displays_overlay_only_where_there_is_one(player, material):
    """OVERLAY says the setting, whether this machine's display has an overlay (a VideoCore.card with
    videoplane.resource, and hvs.codec) and whether the picture is shown on it now, here on the full screen.  Without one the setting
    does nothing; with one, a film the overlay does not take gets the screen the decoder writes into.  Either way the
    film goes on playing on the full screen, and with OVERLAY OFF the overlay is not used."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    before = player.rexx("OVERLAY").split()[0]
    try:
        setting, usable, _ = player.rexx("OVERLAY ON").split()
        assert setting == "1", "the setting was not taken"
        assert player.rexx("FULLSCREEN") == "1"
        position = player.status().position_ms
        player.playing_at(position + 2000)
        shown = player.rexx("OVERLAY").split()[2]
        assert usable == "1" or shown == "0", "a full screen on an overlay the display does not have"
        assert player.rexx("FULLSCREEN") == "0"
        assert player.rexx("OVERLAY OFF").split() == ["0", usable, "0"]
        assert player.rexx("FULLSCREEN") == "1"
        position = player.status().position_ms
        player.playing_at(position + 2000)
        assert player.rexx("OVERLAY").split()[2] == "0", "the overlay is used though the setting is off"
        assert player.rexx("FULLSCREEN") == "0"
    finally:
        player.rexx("OVERLAY " + ("ON" if before == "1" else "OFF"))


def test_the_window_uses_the_overlay_while_nothing_covers_the_picture(player, device, material):
    """With an overlay and the setting on, a film opened in the window goes onto the display's plane, and plays on.
    With the setting off the picture leaves the plane at once and is copied into the window, as on a machine without
    an overlay, where nothing of this happens.  Kinora's window must lie open on its screen for this: a window over
    the picture keeps it off the overlay, and what such a window does is not tried here."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    before = player.rexx("OVERLAY").split()[0]
    try:
        usable = player.rexx("OVERLAY ON").split()[1]
        player.open(material.ram(films.FILM))                   # the setting counts for the films opened from now on
        player.playing_at(1000)
        assert player.rexx("OVERLAY").split()[2] == usable, "the window's picture is not where the display's overlay says"
        _, shown = player.advance(2)
        assert shown >= 2 * films.FRAME_RATE * 3 // 5, f"on the overlay: {shown} pictures in 2 s"
        player.rexx("OVERLAY OFF")
        time.sleep(1)
        assert player.rexx("OVERLAY").split()[2] == "0", "the overlay is used though the setting is off"
        _, shown = player.advance(2)
        assert shown >= 2 * films.FRAME_RATE * 3 // 5, f"copied into the window: {shown} pictures in 2 s"
    finally:
        player.rexx("OVERLAY " + ("ON" if before == "1" else "OFF"))


def full_screen_at(player, device, width: int, why: str) -> None:
    """The full screen opened and closed again, checked to be @width wide and a whole number of the Workbench's
    heights tall (it is its parts tall)."""
    _, height = screen_size(device)         # the Workbench's, in front while the picture is in the window
    assert player.rexx("FULLSCREEN") == "1", f"{why}: no full screen"
    time.sleep(2)
    full_width, full_height = screen_size(device)
    assert player.rexx("FULLSCREEN") == "0"
    assert full_width == width and full_height % height == 0, f"{why}: a full screen of {full_width}x{full_height}"


def test_the_full_screen_takes_the_mode_chosen_or_else_the_workbenchs(player, device, material):
    """SCREENMODE takes the Workbench's mode or a display ID and refuses one the full screen cannot be in (a native
    mode); the full screen opens in the mode chosen; a mode in the settings that cannot be used (gone with another
    monitor) gives the Workbench's."""
    width, _ = screen_size(device)
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    setting, workbench = player.rexx("SCREENMODE WORKBENCH").split()
    assert setting == "WORKBENCH"
    assert player.rexx("SCREENMODE 0x00000000").split() == ["WORKBENCH", workbench], "a native mode was taken"
    assert player.rexx(f"SCREENMODE {workbench}").split() == [workbench, workbench]
    full_screen_at(player, device, width, "the mode chosen")
    player.quit()
    prefs = device.download_text(PREFS_KEPT)
    assert f"screenmode={workbench}" in prefs
    gone = prefs.replace(f"screenmode={workbench}", "screenmode=0x00000000")
    device.upload_bytes(PREFS_NOW, gone.encode("latin-1"))
    player.start()
    player.open(material.ram(films.FILM))           # OPEN does not ask whether to go on where the film was left
    player.playing_at(1000)
    assert player.rexx("SCREENMODE").split() == ["0x00000000", workbench]
    full_screen_at(player, device, width, "a mode that cannot be used")


def test_a_film_stopped_on_the_overlay_stands_at_its_start(player, material):
    """STOP on the overlay, several times: the film stands at its start each time.  While a film stands still on the
    overlay the player holds every frame of the decoder, which then has pictures decoded and no frame for them; such a
    picture once came out after the move to the start, was shown as the first one there, and took the film's time to
    its own, a second or two on."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    before = player.rexx("OVERLAY").split()[0]
    try:
        player.rexx("OVERLAY ON")
        player.open(material.ram(films.FILM))                   # the setting counts for the films opened from now on
        for stop in range(8):
            player.rexx("PLAY")
            player.playing_at(1200)
            player.rexx("STOP")
            time.sleep(1.5)                                     # the first picture shown says where the film stands
            stopped = player.status()
            assert stopped.state == "PAUSED" and stopped.position_ms < 1000, f"stop {stop}: at {stopped}"
    finally:
        player.rexx("OVERLAY " + ("ON" if before == "1" else "OFF"))
