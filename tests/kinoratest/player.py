# SPDX-License-Identifier: MPL-2.0
"""
player.py - Kinora on the Amiga, started detached and driven through its ARexx port KINORA, and its settings files.
"""
from __future__ import annotations

import contextlib
import re
import time
from dataclasses import dataclass

PORT_WAIT_S = 20
PREFS_KEPT = "ENVARC:Kinora.prefs"                      # the settings for every later run
PREFS_NOW = "ENV:Kinora.prefs"                          # and those until the next reboot: what Kinora reads
PREFS = (PREFS_KEPT, PREFS_NOW)
PLACE = re.compile(rb"^recentfilm=\d+ ")                # a recent film's line, up to its path: where it was left
# the settings that are the user's taste, by their lines' starts: how subtitles look, the languages, the network, the screen
CHOICES = (b"subtitlesize=", b"subtitledistance=", b"font=", b"audiolanguages=", b"subtitlelanguages=", b"readahead=",
           b"trustall=", b"screenmode=")
OVERLAY = b"overlay="
STATES = ("EMPTY", "PAUSED", "PLAYING", "ENDED", "OPENING")
# ENGINE_ERR_* of player/engine/engine.h, as the port answers them: "0" for a command that went well
ERR_FILE, ERR_VIDEO, ERR_SEEK, ERR_FORMAT, ERR_NETWORK, ERR_ENDED = "-2", "-4", "-5", "-6", "-7", "-8"

# An ARexx program that waits on the Amiga for the film to be somewhere and then sends a command, between the wait and the
# command no answer that could come late.  It returns "late" when the film is not there in time, or else the STATUS that
# ended the wait.  %(first)s is a command before the wait, %(then)s the one after it, either may be empty.
ON_THE_AMIGA = """options results
if ~show('P', 'KINORA') then return 'no port'
if ~show('L', 'rexxsupport.library') then call addlib('rexxsupport.library', 0, -30, 0)
address KINORA
%(first)s
call time('R')
do forever
  'STATUS'
  found = result
  parse var found state position .
  if %(there)s then leave
  if time('E') > %(timeout)d then return 'late' found
  call delay(%(ticks)d)
end
%(then)s
return found
"""
POLL_TICKS = 5              # between two looks at the film in it: a tenth of a second


def quoted(command: str) -> str:
    """@command as a string of an ARexx program."""
    return "'" + command.replace("'", "''") + "'"


def settings_to_test_with(kept: bytes) -> bytes:
    """The machine's settings as the tests need them: the lines of CHOICES left out, which gives Kinora's own values, and
    no place a film was left at (the number a recentfilm= line starts with, made 0), or the next test's film would ask
    whether to go on from there. What belongs to the machine stays: the sound's unit, the volume, the windows.
    The display's overlay is off: the tests read the picture from the screen's bitmap, where an overlay's picture is
    not, and the tests of the overlay turn it on themselves."""
    lines = [line for line in kept.splitlines(keepends=True) if not line.startswith(CHOICES + (OVERLAY,))]
    lines.append(OVERLAY + b"0\n")
    return b"".join(PLACE.sub(b"recentfilm=0 ", line) for line in lines)


@contextlib.contextmanager
def settings_for_tests(device):
    """The settings settings_to_test_with() makes while the block runs, and the machine's own put back after it."""
    try:
        old = device.download(PREFS_KEPT)
    except device.mod.AmigaError:
        old = None
    if old is not None:
        for name in PREFS:
            device.upload_bytes(name, settings_to_test_with(old))
    try:
        yield
    finally:
        if old is not None:
            for name in PREFS:
                device.upload_bytes(name, old)
        else:
            device.delete(*PREFS)


@dataclass
class Status:
    """The answer to STATUS."""

    state: str
    position_ms: int
    duration_ms: int
    width: int
    height: int
    shown: int
    dropped: int
    error: int
    full_screen: bool
    pointer: bool       # the full screen shows the pointer: the film not playing, or the picture on the overlay


@dataclass
class Track:
    """One line of the answer to TRACKS."""

    kind: str           # AUDIO or SUBTITLE
    stream: int
    selected: bool
    channels: int
    language: str
    title: str


class Player:
    """One run of Kinora."""

    def __init__(self, device, program: str):
        self.device = device
        self.program = program
        self.job = None

    def start(self, *films: str, options: str = "") -> "Player":
        """Start Kinora with @films and wait for its ARexx port."""
        self.device.break_all("Kinora")
        self.job = self.device.start(self.program, " ".join(films) + (" " + options if options else ""))
        deadline = time.time() + PORT_WAIT_S
        while time.time() < deadline:
            time.sleep(1)
            try:
                self.status()
                return self
            except (AssertionError, self.device.mod.AmigaError):
                continue
        raise AssertionError(f"Kinora's ARexx port did not appear within {PORT_WAIT_S} s")

    def rexx(self, command: str) -> str:
        """One command to the port; its RESULT. Fails when the port refuses it, or is not there: asked first, for a
        command to a missing port has ARexx print its error in a window of its own, left open on the screen."""
        source = ("options results\nif ~show('P', 'KINORA') then return 'no port | '\naddress KINORA\n%s\n"
                  "return rc '|' result\n" % quoted(command))
        _, answer = self.device.retry(lambda: self.device.ami.arexx(source))
        code, _, result = answer.partition(" | ")
        assert code.strip() == "0", f"{command}: the port answered {answer!r}"
        return "" if result.strip() == "RESULT" else result

    def open(self, film: str) -> None:
        """OPEN @film, a path or an address: answered once it is open. Fails when it does not open."""
        answer = self.rexx(f"OPEN {film}")
        assert answer == "0", f"OPEN {film}: {answer}"

    def statistics(self) -> dict[str, str]:
        """STATISTICS's lines by the word before their colon."""
        return dict(line.split(": ", 1) for line in self.rexx("STATISTICS").splitlines() if ": " in line)

    def status(self) -> Status:
        """STATUS, read."""
        return self.read_status(self.rexx("STATUS"))

    @staticmethod
    def read_status(answer: str) -> Status:
        """A STATUS line, read."""
        words = answer.split()
        assert len(words) == 10 and words[0] in STATES, f"STATUS answered {words}"
        numbers = [int(word) for word in words[1:]]
        return Status(words[0], *numbers[:7], bool(numbers[7]), bool(numbers[8]))

    def on_the_amiga(self, there: str, timeout: float, first: str = "", then: str = "") -> Status:
        """Send the command @first, wait until the film is @there, an ARexx condition on state and position (ms), and
        send the command @then at once: one program on the Amiga, which a late answer cannot come between.  The status
        that ended the wait.  For what has to happen at a time of the film, and for films so short that they end while
        an answer is late."""
        source = ON_THE_AMIGA % {"first": quoted(first) if first else "", "then": quoted(then) if then else "",
                                 "there": there, "timeout": timeout, "ticks": POLL_TICKS}
        _, answer = self.device.retry(lambda: self.device.ami.arexx(source))
        assert answer.split(" ", 1)[0] in STATES, f"{first or 'the film'}, waiting for {there}: {answer!r}"
        return self.read_status(answer)

    def open_and_send(self, film: str, position_ms: int, command: str, timeout: float = 20) -> Status:
        """OPEN @film and send @command as soon as it plays at or past @position_ms; the status before the command."""
        return self.on_the_amiga(f"state = 'PLAYING' & position >= {position_ms}", timeout, f"OPEN {film}", command)

    def tracks(self) -> list[Track]:
        """TRACKS, read."""
        found = []
        for line in self.rexx("TRACKS").splitlines():
            kind, stream, selected, channels, language, *title = line.split(" ", 5)
            found.append(Track(kind, int(stream), selected == "1", int(channels), language, title[0] if title else ""))
        return found

    def wait_for(self, what, timeout: float, why: str) -> Status:
        """Poll STATUS until @what(status) holds; the last status. Fails after @timeout."""
        deadline = time.time() + timeout
        while True:
            status = self.status()
            if what(status):
                return status
            assert time.time() < deadline, f"{why}: not within {timeout} s, last {status}"
            time.sleep(0.5)

    def playing_at(self, position_ms: int, timeout: float = 15) -> Status:
        """Wait until the film plays at or past @position_ms."""
        return self.wait_for(lambda s: s.state == "PLAYING" and s.position_ms >= position_ms, timeout,
                             f"playing at {position_ms} ms")

    def timed_status(self) -> tuple[Status, float]:
        """STATUS, and the host's time when its answer came."""
        status = self.status()
        return status, time.time()

    def advance(self, seconds: float) -> tuple[int, int]:
        """How far the film's time and its count of pictures shown move in @seconds of the host's time.

        About one request in ten is answered one to three seconds late, whatever the machine does, but the Amiga reads
        the position right before it answers.  So the time between the two answers counts, and what the film did in it
        is given for @seconds.  The film needs a few seconds more than @seconds to its end."""
        before, answered_before = self.timed_status()
        time.sleep(seconds)
        after, answered_after = self.timed_status()
        share = seconds / (answered_after - answered_before)
        return round((after.position_ms - before.position_ms) * share), round((after.shown - before.shown) * share)

    def quit(self) -> None:
        """QUIT, and wait for the program to be gone; Ctrl-C when the port does not answer."""
        try:
            self.rexx("QUIT")
        except (AssertionError, self.device.mod.AmigaError):
            pass
        deadline = time.time() + 15
        while self.device.procs("Kinora") and time.time() < deadline:
            time.sleep(1)
        if self.device.procs("Kinora"):
            self.device.break_all("Kinora")
        assert not self.device.procs("Kinora"), "Kinora did not end"
