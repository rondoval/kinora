# SPDX-License-Identifier: MPL-2.0
"""
windows.py - Kinora's windows on the Amiga's screen: listed, looked at, clicked on, and its requesters answered.
"""
from __future__ import annotations

import numpy as np

from emu68test import screen

FIRST_BUTTON = 0x34         # the rawkey of V: with Left Amiga it presses a system requester's leftmost button
LAST_BUTTON = 0x35          # and of B: its rightmost. ReqAttack's (AmiKit) carry no label the agent can find


def windows(device) -> list[str]:
    """The titles of the frontmost screen's windows."""
    return [found.group(5) for line in device.ami.ui_tree().splitlines() if (found := screen.WINDOW_RE.match(line))]


def window_part(device, name: str, part: tuple[float, float]) -> np.ndarray:
    """A @part of Kinora's window across its whole width, as numbers that can be subtracted: from the part's first of
    the window's height down, its second of the height high. The shot is kept in the run's drawer as @name."""
    top, height = part
    screen.wake(device)
    x, y, w, h = screen.window(device, "Kinora")
    return screen.screenshot(device, (x + 20, y + int(h * top), w - 40, int(h * height)), name=name).astype(int)


def picture_point(device) -> tuple[int, int]:
    """A place on the screen where a click hits the picture in Kinora's window."""
    x, y, w, h = screen.window(device, "Kinora")
    return x + w // 2, y + h // 3


def requester_press(device, button: int) -> None:
    """Press a button of the requester Kinora put up, which is the active window: FIRST_BUTTON or LAST_BUTTON."""
    device.ami.input_key(button, qualifiers=device.mod.QUALIFIERS["lamiga"])
