# SPDX-License-Identifier: MPL-2.0
"""Kinora's units of plain C on the host (architecture 13): each test program, built with the host's compiler with warnings
as errors, and run.

- parsers_test.c: parsers/: text, UTF-8, the ICY layer, playlists, HLS master playlists, the languages preferred;
- skip_test.c: the engine's skip ladder (architecture 6.3): its steps, proofs, jumps and steps back;
- timeline_test.c: a live source's timeline (architecture 4.2): its times kept running where the server's times jump;
- film_time_test.c: a film's times as people read and type them;
- film_name_test.c: a film's path or address as people see it, a password in it never shown;
- subrip_test.c: the cues of SubRip files, good ones and those that people's files hold;
- audio_ring_test.c: the ring of decoded sound between the engine and the audio task, and its film times;
- display_refusal_test.c: why a full screen does not take the pictures, as the requester says it."""
import shutil
import subprocess
from pathlib import Path

import pytest

pytestmark = pytest.mark.gates

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
FLAGS = ["-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-Wconversion", "-Wsign-conversion", "-Wshadow",
         "-Wmissing-prototypes", "-Wstrict-prototypes"]
INCLUDES = ["include", "parsers", "player", "player/engine", "player/audio", "demuxer/src"]

# each test program, and the sources it tests
PROGRAMS = {
    "parsers_test": [f"parsers/{unit}.c" for unit in ("icy", "playlist", "text", "utf8", "hls", "hls_codecs", "languages")],
    "skip_test": ["player/engine/skip.c"],
    "timeline_test": ["demuxer/src/demuxer_timeline.c"],
    "film_time_test": ["player/film_time.c"],
    "film_name_test": ["player/gui/film_name.c", "parsers/text.c"],
    "subrip_test": ["parsers/subrip.c", "parsers/text.c"],
    "audio_ring_test": ["player/audio/audio_ring.c"],
    "display_refusal_test": ["player/display/display_refusal.c"],
}


@pytest.mark.parametrize("program", PROGRAMS)
def test_a_unit_on_the_host(tmp_path, program):
    """Every check of the program holds."""
    compiler = shutil.which("cc") or shutil.which("gcc")
    if compiler is None:
        pytest.skip("no host compiler")
    binary = tmp_path / program
    sources = [str(HERE / f"{program}.c"), *(str(ROOT / source) for source in PROGRAMS[program])]
    includes = [f"-I{ROOT / drawer}" for drawer in INCLUDES]
    built = subprocess.run([compiler, *FLAGS, *includes, *sources, "-o", str(binary)], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
    assert run.returncode == 0, run.stdout + run.stderr
