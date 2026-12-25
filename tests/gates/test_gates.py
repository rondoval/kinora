# SPDX-License-Identifier: MPL-2.0
"""The code gates on Kinora's own C (emu68test/gates.py), on every host run: a kernel-doc comment on
every function, the complexity limit and no peripheral's address. FFmpeg and FreeType (external/) are not ours
to gate."""
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
from emu68test.gates import Gates

pytestmark = pytest.mark.gates

TESTS = Path(__file__).resolve().parents[1]
ROOT = TESTS.parent
FOLDERS = ("demuxer", "audiocodec", "videocodec-ffmpeg", "ffmpeg", "player", "tools", "include", "parsers")
INHERITED = "0.0:"                 # no code predates the gate, so no ceiling is inherited
COMPLEXITY_LIMIT = 10              # without an entry in complexity-allow.txt
COMPLEXITY_ALLOWED = 15            # the highest ceiling an entry gives
SOURCES = sorted(path for folder in (*FOLDERS, "tests/logic") for path in (ROOT / folder).rglob("*.[ch]"))
GATES = Gates(ROOT, SOURCES, TESTS / "complexity-allow.txt", INHERITED, COMPLEXITY_LIMIT, COMPLEXITY_ALLOWED)
ADDRESS_CHECK = ROOT / "external" / "emu68-common" / "scripts" / "address-literal-check.py"
ADDRESS_LIST = "address-literals.txt"


def test_every_function_has_its_kernel_doc():
    assert GATES.kerneldoc_findings() == []


def test_every_function_stays_within_its_complexity_limit_and_the_allow_list_only_goes_down():
    assert GATES.complexity_findings() == []


def test_no_source_holds_a_peripheral_s_address(tmp_path):
    """An address comes from the device tree; address-literals.txt lists the numbers that are none. The check takes
    a whole tree, so it gets one of Kinora's own folders alone: install/ has its headers again, of the last build."""
    tree = tmp_path / ROOT.name
    for folder in FOLDERS:
        shutil.copytree(ROOT / folder, tree / folder)
    shutil.copy(ROOT / ADDRESS_LIST, tree)
    done = subprocess.run([sys.executable, "-I", str(ADDRESS_CHECK), str(tree)], capture_output=True, text=True)
    assert done.returncode == 0, done.stdout + done.stderr
