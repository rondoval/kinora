# SPDX-License-Identifier: MPL-2.0
"""Where ffmpegvideo.codec's pictures live (videocodec-ffmpeg/codec_memory.c, under vamos): in the RAM the VideoCore
reaches, as each board's device tree tells it, in today's form and in the new one."""
from __future__ import annotations

from pathlib import Path

import pytest
from emu68test.vamos import grouped

pytestmark = pytest.mark.logic

PROGRAM = "LogicMemory"
OWN = Path(__file__).resolve().parents[1] / "trees"
CM4 = ("cm4", "cm4-guest")
PI3 = ("pi3", "pi3-guest")
PI5 = ("pi5", "pi5-guest")

# Emu68's RAM as exec lists it on a Pi 4 (TODO.md, 9), each block less its MemHeader
MIDDLE = (0x08000020, 0x31800000)
LOW = (0x01000020, 0x08000000)
HIGH = (0x41000020, 0x78800000)
ACROSS = (0x30000020, 0x50000000)       # made up: a block that crosses the end of the lowest GiB
PI3_RAM = {"pi3": (0x01000020, 0x3B400000), "pi3-guest": (0x01000020, 0x38C00000)}
PI5_RAM = ((0x42000020, 0x78000000), (0x01000020, 0x3A800000))


@pytest.fixture(scope="session")
def blobs(tree_blobs) -> Path:
    """The boards' trees and the suite's own."""
    return tree_blobs(*CM4, *PI3, *PI5, *(path.stem for path in OWN.glob("*.dts")), own=OWN)


@pytest.fixture
def opened(logic_program, blobs):
    """The blocks the pictures come from on a tree with these blocks of RAM; None without a pool."""
    def run(tree: str, *ram: tuple[int, int]) -> list[tuple[int, int]] | None:
        given = [f"ram={start:#x},{end:#x}" for start, end in ram]
        found = logic_program(PROGRAM).run(f"tree=TREES:{tree}.dtb", *given, "open", "close", volumes={"TREES": blobs}).steps()
        assert all(step["forbids"] == "0" for step in found), "Forbid/Permit left unbalanced"
        step, closed = found[-2:]
        assert closed["pool"] == "no"
        if step["pool"] == "no":
            return None
        return [(int(block["start"], 16), int(block["end"], 16)) for block in grouped(step, "ram")]
    return run


@pytest.mark.parametrize("tree", CM4)
def test_a_pi_4_s_pictures_lie_in_the_lowest_gib(opened, tree):
    """A block of RAM across the end cannot be cut, so it is left out whole."""
    assert opened(tree, MIDDLE, LOW, HIGH) == [MIDDLE, LOW]
    assert opened(tree, ACROSS, LOW) == [LOW]


@pytest.mark.parametrize("tree", CM4)
def test_without_ram_in_reach_there_is_no_memory(opened, tree):
    """Never from beyond the reach instead: the converter could not import the picture."""
    assert opened(tree, HIGH, ACROSS) is None


def test_no_pool_gives_no_memory(logic_program, blobs):
    *_, refused = logic_program(PROGRAM).run("tree=TREES:cm4.dtb", "ram=0x41000020,0x79800000", "open", "refused",
                                             volumes={"TREES": blobs}).steps()
    assert refused["refused"] == "yes"


@pytest.mark.parametrize("tree", PI3)
def test_a_pi_3_s_ram_is_all_in_reach(opened, tree):
    assert opened(tree, PI3_RAM[tree]) == [PI3_RAM[tree]]


@pytest.mark.parametrize("tree, ram", [*((tree, PI5_RAM) for tree in PI5), ("vpu-reserved", (MIDDLE, LOW, HIGH))])
def test_without_a_videocore_to_import_them_the_pictures_lie_anywhere(opened, tree, ram):
    """A Pi 5 has no such converter; nor has a machine whose VideoCore Emu68 keeps for itself."""
    assert opened(tree, *ram) == list(ram)


@pytest.mark.parametrize("tree", ["short-reach", "pi3-short-reach"])
def test_the_reach_is_the_tree_s(opened, tree):
    """Made-up trees, a Pi 4's and a Pi 3's, whose VideoCore reaches 512 MiB: each is found by its own name."""
    assert opened(tree, MIDDLE, LOW) == [LOW]


def test_a_videocore_that_reaches_nothing_leaves_no_memory(opened):
    assert opened("no-reach", MIDDLE, LOW, HIGH) is None
