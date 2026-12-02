# SPDX-License-Identifier: MPL-2.0
"""parsers/ on the host (architecture 13): the ICY layer, the playlists, HLS master playlists and the languages preferred,
through parsers_test.c built with the host's compiler, warnings as errors."""
import shutil
import subprocess
from pathlib import Path

import pytest

pytestmark = pytest.mark.gates

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
FLAGS = ["-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-Wconversion", "-Wshadow"]


def test_the_parsers_on_the_host(tmp_path):
    """Every check of parsers_test.c holds."""
    compiler = shutil.which("cc") or shutil.which("gcc")
    if compiler is None:
        pytest.skip("no host compiler")
    program = tmp_path / "parsers_test"
    parsers = ROOT / "parsers"
    sources = [str(parsers / name) for name in ("icy.c", "playlist.c", "lines.c", "hls.c", "languages.c")]
    built = subprocess.run([compiler, *FLAGS, "-I", str(parsers), str(HERE / "parsers_test.c"), *sources, "-o", str(program)],
                           capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    run = subprocess.run([str(program)], capture_output=True, text=True, timeout=60)
    assert run.returncode == 0, run.stdout + run.stderr
