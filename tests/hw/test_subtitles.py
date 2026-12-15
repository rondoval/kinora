# SPDX-License-Identifier: MPL-2.0
"""Subtitles as Kinora draws them, from the film and from a file beside it: their text compared with the host's drawing
of it in the same font, their styles, their size and their place."""
import time
from pathlib import Path

import numpy as np
import pytest
from PIL import Image, ImageDraw, ImageFont

from emu68test import screen
from kinoratest import material as films
from kinoratest.player import ERR_FILE, PREFS_KEPT
from kinoratest.windows import window_part

TRACK_FILE = -2             # the number TRACKS gives a subtitle file
FONT = Path(__file__).resolve().parents[2] / "dist" / "fonts" / "DejaVuSans.ttf"       # the font Kinora draws with
OTHER_FONT = Path("/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf")                  # one of the host's, to choose
HOST_FONT_SIZE = 120        # the size the host draws a cue at, to compare shapes
SLANT = 0x3600 / 0x10000    # how far a slanted glyph leans for each unit up (subtitles_font.c)
LOWER_PART = (0.62, 0.17)   # the part of the window where subtitles go, as window_part() takes it
ONE_LINE = (0.75, 0.09)     # and where a cue of one line stands
WHITE = 250                 # a channel of a subtitle's body is at least this
BRIGHT = 170                # and of a pixel at its edge, half covered, this
CHANGED = 40                # a pixel whose channel differs by more is another one


def with_and_without(player, device, part: tuple[float, float]) -> tuple[np.ndarray, np.ndarray]:
    """A part of the window of a film that stands still, with its subtitles and after they were switched off."""
    with_text = window_part(device, "subtitles", part)
    player.rexx("SUBTITLE OFF")         # a film that stands still is drawn again from where it is
    time.sleep(2)
    return with_text, window_part(device, "without", part)


def text_in(shot: np.ndarray, without: np.ndarray) -> np.ndarray:
    """Which pixels of @shot are subtitle text: the bright ones that @without, the same place without subtitles, lacks."""
    return (np.abs(shot - without).max(axis=2) > CHANGED) & (shot.min(axis=2) >= BRIGHT)


def rows_of(text: np.ndarray) -> np.ndarray:
    """The rows that hold text, of the pixels text_in() gives."""
    rows = np.flatnonzero(text.sum(axis=1) > 3)
    assert rows.size > 8, "no text"
    return rows


def cropped(shape: np.ndarray) -> np.ndarray:
    """A shape cut to the box around its pixels."""
    rows, columns = np.flatnonzero(shape.any(axis=1)), np.flatnonzero(shape.any(axis=0))
    assert rows.size and columns.size, "nothing was drawn"
    return shape[rows[0]:rows[-1] + 1, columns[0]:columns[-1] + 1]


def drawn_text(player, device, part: tuple[float, float] = ONE_LINE) -> np.ndarray:
    """The shape of the subtitle text on a film that stands still; the subtitles are off afterwards."""
    return cropped(text_in(*with_and_without(player, device, part)))


def likeness(shape: np.ndarray, text: str, font: Path = FONT, slant: float = 0.0) -> float:
    """How much of @shape and of @text as the host draws it with @font, leaning by @slant and scaled to the same box,
    lie on each other: 0 to 1."""
    face = ImageFont.truetype(str(font), HOST_FONT_SIZE)
    left, top, right, bottom = face.getbbox(text)
    picture = Image.new("L", (right + 2 * HOST_FONT_SIZE, bottom + HOST_FONT_SIZE), 0)
    ImageDraw.Draw(picture).text((HOST_FONT_SIZE // 2, HOST_FONT_SIZE // 2), text, fill=255, font=face)
    if slant:       # each row moves right by its height over the picture's foot
        picture = picture.transform(picture.size, Image.AFFINE, (1, slant, -slant * picture.size[1], 0, 1, 0), Image.BILINEAR)
    host = Image.fromarray(cropped(np.asarray(picture) >= 128)).resize((shape.shape[1], shape.shape[0]), Image.BILINEAR)
    host = np.asarray(host)
    return float((host & shape).sum()) / float((host | shape).sum())


def stand_in_world_cue(player) -> None:
    """The film moved into the one cue of world.srt, and paused there."""
    player.rexx("SEEK 3000")
    player.playing_at(4000)
    player.rexx("PAUSE")
    time.sleep(1)


def test_subtitles_are_drawn(player, device, material):
    """With the film's subtitle track on, a picture inside a cue has white text in its lower part; with it off, none."""
    player.start(material.ram(films.FILM))
    player.playing_at(1000)
    player.rexx(f"SUBTITLE {films.FILM_SUBTITLES}")
    player.rexx("SEEK 5500")            # inside the cue of 5 to 9 s, which the film gives again after the seek
    player.playing_at(6500)
    player.rexx("PAUSE")
    time.sleep(1)
    with_text, without = (int(np.all(shot >= WHITE, axis=2).sum()) for shot in with_and_without(player, device, LOWER_PART))
    assert with_text > without + 400, f"{with_text} white pixels with subtitles, {without} without"


def test_a_subtitle_file_beside_the_film_is_shown(player, material):
    """plain.srt beside plain.mkv is taken without asking and listed as the track shown."""
    material.ram("plain.srt")
    player.start(material.ram(films.PLAIN))
    player.playing_at(500)
    subtitles = [track for track in player.tracks() if track.kind == "SUBTITLE"]
    assert [(track.stream, track.selected) for track in subtitles] == [(TRACK_FILE, True)]


def test_a_subtitle_file_without_a_cue_leaves_the_subtitles_shown(player, device, material):
    """SUBTITLES with a file that holds no cue is refused, and the subtitles shown stay."""
    material.ram("plain.srt")
    player.start(material.ram(films.PLAIN))
    player.playing_at(500)
    empty = f"{device.ram}/empty.srt"
    device.upload_bytes(empty, b"no cue in here\n")
    assert player.rexx(f"SUBTITLES {empty}") == ERR_FILE
    player.rexx("PAUSE")
    player.rexx("SEEK 2000")
    time.sleep(2)
    drawn_text(player, device, LOWER_PART)


def test_a_cue_in_three_alphabets_is_drawn_as_the_font_has_it(player, device, material):
    """A line of Polish, Russian and Greek comes out as the host draws the same line with the same font, and not as
    another line of the same length."""
    player.start(material.ram(films.PLAIN))
    player.playing_at(500)
    assert player.rexx("SUBTITLES " + material.ram(films.WORLD)) == "0"
    stand_in_world_cue(player)
    shape = drawn_text(player, device)
    right, wrong = likeness(shape, films.WORLD_TEXT), likeness(shape, "?" * len(films.WORLD_TEXT))
    assert right > 0.6 and right > wrong + 0.25, f"likeness to the cue {right:.2f}, to question marks {wrong:.2f}"


def test_another_font_is_taken_and_kept(player, device, material):
    """A file that is no font is refused; a font file is drawn with and written to the settings; no file is Kinora's
    own font again."""
    if not OTHER_FONT.exists():
        pytest.skip(f"the host has no {OTHER_FONT}")
    font = f"{device.ram}/{OTHER_FONT.name}"
    device.upload_once(OTHER_FONT, font)
    player.start(material.ram(films.PLAIN))
    player.playing_at(500)
    world = material.ram(films.WORLD)
    assert player.rexx("SUBTITLES " + world) == "0"
    assert player.rexx("FONT " + world) == ERR_FILE
    assert player.rexx("FONT " + font) == "0"
    stand_in_world_cue(player)
    shape = drawn_text(player, device)
    serif, sans = likeness(shape, films.WORLD_TEXT, OTHER_FONT), likeness(shape, films.WORLD_TEXT)
    assert serif > 0.6 and serif > sans + 0.15, f"likeness to the chosen font {serif:.2f}, to Kinora's own {sans:.2f}"
    player.quit()
    assert f"font={font}" in device.download_text(PREFS_KEPT)
    player.start(material.ram(films.SHORT))
    assert player.rexx("FONT") == "0"
    player.quit()
    assert "font=\n" in device.download_text(PREFS_KEPT)


def styled_cue(player, device, at_ms: int, part: tuple[float, float] = ONE_LINE) -> np.ndarray:
    """The shape of the cue of styles.srt shown at @at_ms, in a part of the window; the film plays on."""
    player.rexx(f"SEEK {at_ms}")
    player.wait_for(lambda s: at_ms + 600 <= s.position_ms < at_ms + 5000, 10, "inside the cue")
    player.rexx("PAUSE")
    time.sleep(1)
    shape = drawn_text(player, device, part)
    player.rexx("SUBTITLE FILE")
    player.rexx("PLAY")
    return shape


def test_styles_are_drawn(player, device, material):
    """Slanted words lean as far as the font module says, heavy words have more ink than the same words plain, and a
    cue marked for the top stands in the picture's upper part."""
    player.start(material.ram(films.PLAIN))
    player.playing_at(500)
    assert player.rexx("SUBTITLES " + material.ram(films.STYLES)) == "0"
    slanted = styled_cue(player, device, 1500)
    leaning, upright = likeness(slanted, "Slanted words", slant=SLANT), likeness(slanted, "Slanted words")
    assert leaning > 0.55 and leaning > upright + 0.1, f"likeness to slanted words {leaning:.2f}, to upright ones {upright:.2f}"
    plain = styled_cue(player, device, 9500)
    heavy = styled_cue(player, device, 17500)
    assert likeness(plain, "Heavy words") > 0.6
    assert heavy.sum() > plain.sum() * 1.2, f"{heavy.sum()} pixels of heavy words, {plain.sum()} of plain ones"
    top = styled_cue(player, device, 25500, part=(0.06, 0.12))
    assert likeness(top, "Words at the top") > 0.6


def test_a_cue_goes_into_the_bar_under_a_wide_picture(player, device, material):
    """With the picture shown wider than its box is, a cue of one line stands in the black under it, and is gone from
    there when the subtitles are switched off."""
    material.ram("plain.srt")
    player.start(material.ram(films.PLAIN))
    player.playing_at(500)
    player.rexx("ASPECT 235 100")
    player.rexx("PAUSE")
    player.rexx("SEEK 2000")            # a key frame inside the cue of 1 to 4 s
    time.sleep(2)
    low = (0.70, 0.16)                  # the picture's foot and the bar under it
    with_text, without = with_and_without(player, device, low)
    black = without.max(axis=2) < 16
    bar = np.flatnonzero(black.mean(axis=1) > 0.98)            # the rows that are black from side to side
    assert bar.size > 20, "no bar under the picture"
    text = rows_of(with_text.min(axis=2) >= BRIGHT)
    assert bar[0] <= text[0] and text[-1] <= bar[-1], f"text in rows {text[[0, -1]]}, the bar in {bar[[0, -1]]}"
    assert likeness(cropped((with_text.min(axis=2) >= BRIGHT)[bar[0]:bar[-1] + 1]), "Hello from Kinora") > 0.5


def test_subtitles_take_their_size_and_distance(player, device, material):
    """A cue drawn at 150 % is half as tall again as at 100 %, and at a distance of 20 % from the frame's foot it
    stands well above where it stood at 4 %; the numbers are kept within their ranges."""
    player.start(material.ram(films.PLAIN))
    player.playing_at(500)
    assert player.rexx("SUBTITLESIZE 500") == "200" and player.rexx("SUBTITLEDISTANCE 99") == "30"
    assert player.rexx("SUBTITLES " + material.ram(films.WORLD)) == "0"
    stand_in_world_cue(player)
    player.rexx("SUBTITLESIZE 100")     # each change draws the paused film again from where it is: every shot
    player.rexx("SUBTITLEDISTANCE 4")   # is of that picture, the one the pause showed perhaps not
    time.sleep(2)
    tall = (0.30, 0.66)                 # from above the raised cue down to the picture's foot
    normal = window_part(device, "normal", tall)
    player.rexx("SUBTITLESIZE 150")     # a film that stands still is drawn again with it
    time.sleep(2)
    large = window_part(device, "large", tall)
    player.rexx("SUBTITLESIZE 100")
    player.rexx("SUBTITLEDISTANCE 20")
    time.sleep(2)
    raised = window_part(device, "raised", tall)
    player.rexx("SUBTITLE OFF")
    time.sleep(2)
    without = window_part(device, "without", tall)
    normal_rows, large_rows, raised_rows = (rows_of(text_in(shot, without)) for shot in (normal, large, raised))
    ratio = (large_rows[-1] - large_rows[0] + 1) / (normal_rows[-1] - normal_rows[0] + 1)
    assert 1.3 < ratio < 1.7, f"the cue at 150 % is {ratio:.2f} times as tall"
    _, _, _, window_height = screen.window(device, "Kinora")
    lifted = int(normal_rows[-1] - raised_rows[-1])
    assert lifted > 0.08 * window_height, f"at 20 % the cue's foot stands {lifted} rows higher"
