# SPDX-License-Identifier: MPL-2.0
"""The libraries' resident tags carry the project's version, on every host run.

The loader (ramlib) compares the version a program asks OpenLibrary() for with the resident
tag's before the library's init runs, so a tag older than the library refuses every caller
that asks for its version. libnix's library start-up writes 0 there; scripts/romtag-version.py
writes the version after the link (kinora_libnix_library() in ffmpeg/CMakeLists.txt), and
audiocodec.library has a tag of its own. Here: the script on a load file made for the test, and
the version in each built library's tag.
"""
import importlib.util
import re
import struct
from pathlib import Path

import pytest

pytestmark = pytest.mark.gates

TESTS = Path(__file__).resolve().parents[1]
ROOT = TESTS.parent
LIBRARIES = (
    "demuxer/demuxer.library",
    "audiocodec/audiocodec.library",
    "audiocodec/ffmpegaudio.codec",
    "videocodec-ffmpeg/ffmpegvideo.codec",
)
SPEC = importlib.util.spec_from_file_location("romtag_version", ROOT / "scripts" / "romtag-version.py")
romtag = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(romtag)

DECOY = 4     # a match word and a pointer to itself, but no relocation: data, not a tag
TAG = 32      # the tag the loader takes
CODE_LONGS = 20


def project_version() -> int:
    """The project's version (KINORA_VERSION, LibVersion): CMakeLists.txt's major number."""
    text = (ROOT / "CMakeLists.txt").read_text()
    return int(re.search(r"project\(kinora VERSION (\d+)\.", text).group(1))


def load_file(tag_version: int) -> bytes:
    """A load file of one code hunk: a decoy tag, then a real one with its relocations, and a symbol hunk."""
    code = bytearray(4 * CODE_LONGS)
    struct.pack_into(">HL", code, DECOY, romtag.RTC_MATCHWORD, DECOY)
    struct.pack_into(">HLLBBBb", code, TAG, romtag.RTC_MATCHWORD, TAG, TAG + romtag.TAG_SIZE, 0x80, tag_version,
                     romtag.NT_LIBRARY, 0)
    longs = [romtag.HUNK_HEADER, 0, 1, 0, 0, CODE_LONGS, romtag.HUNK_CODE, CODE_LONGS]
    tail = [romtag.HUNK_RELOC32, 2, 0, TAG + 2, TAG + 6, 0,
            romtag.HUNK_SYMBOL, 1, int.from_bytes(b"_tag", "big"), TAG, 0, romtag.HUNK_END]
    return struct.pack(f">{len(longs)}L", *longs) + bytes(code) + struct.pack(f">{len(tail)}L", *tail)


def test_the_script_sets_the_tag_the_loader_takes_and_leaves_the_rest(tmp_path):
    library = tmp_path / "test.library"
    before = load_file(0)
    library.write_bytes(before)
    assert romtag.tag_version_set(library, 3) == 0
    after = library.read_bytes()
    changed = [index for index in range(len(before)) if before[index] != after[index]]
    assert changed == [romtag.tag_find(before) + romtag.TAG_VERSION]
    assert romtag.tag_version(library) == 3


def test_the_script_refuses_a_file_without_a_tag(tmp_path):
    library = tmp_path / "none.library"
    library.write_bytes(load_file(0).replace(struct.pack(">H", romtag.RTC_MATCHWORD), b"\0\0"))
    with pytest.raises(romtag.RomTagError):
        romtag.tag_version_set(library, 1)


@pytest.mark.parametrize("library", LIBRARIES)
def test_each_built_library_tag_says_the_project_version(request, library):
    path = Path(request.config.getoption("--build-dir")) / library
    assert path.is_file(), f"{path} is not built"
    assert romtag.tag_version(path) == project_version()
