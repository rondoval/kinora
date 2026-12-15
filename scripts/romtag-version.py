#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Give a libnix library's resident tag the library's version, after the link.

    scripts/romtag-version.py <library> <version>

libnix's library start-up (libinit.o, which -ramiga-lib links first) carries the resident tag,
the structure that exec finds a library file by, with a version of 0: C cannot take the
program's LibVersion into it. When a program asks OpenLibrary() for a version, the loader
(ramlib) compares it with the tag's before it runs the library's init, so a library whose tag
says 0 never opens for a version of 1 or more, whatever LibVersion says. This writes the
version into the tag of the built file. The CMake function kinora_libnix_library() runs it
after each such link; the host tier (tests/gates/test_romtag.py) checks the built libraries.

The tag is the one the loader takes: the first in the file's first hunk whose match word
(RTC_MATCHWORD, 0x4AFC) is followed by a pointer to itself, which the hunk's 32-bit
relocations point at that hunk.
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

HUNK_HEADER = 0x3F3
HUNK_CODE = 0x3E9
HUNK_DATA = 0x3EA
HUNK_BSS = 0x3EB
HUNK_RELOC32 = 0x3EC
HUNK_RELOC32SHORT = 0x3FC
HUNK_DREL32 = 0x3F7      # what older linkers wrote for HUNK_RELOC32SHORT in a load file
HUNK_SYMBOL = 0x3F0
HUNK_DEBUG = 0x3F1
HUNK_END = 0x3F2
HUNK_TYPE_MASK = 0x3FFFFFFF  # the top two bits of a type or size say which memory
MEMORY_FLAGS_EXTENDED = 3    # both bits set: a longword of memory flags follows the size

RTC_MATCHWORD = 0x4AFC
NT_LIBRARY = 9
# struct Resident's fields, from its start: UWORD rt_MatchWord, struct Resident *rt_MatchTag, APTR rt_EndSkip,
# UBYTE rt_Flags, rt_Version, rt_Type, BYTE rt_Pri, then the name, id string and init pointers
TAG_MATCHTAG = 2
TAG_VERSION = 11
TAG_TYPE = 12
TAG_SIZE = 26


class RomTagError(Exception):
    """The file is not a load file, or has no resident tag the loader would take."""


class Reader:
    """Big-endian longwords and words out of a load file, from a position that moves on."""

    def __init__(self, data: bytes):
        self.data = data
        self.position = 0

    def long(self) -> int:
        if self.position + 4 > len(self.data):
            raise RomTagError("the file ends inside a hunk")
        (value,) = struct.unpack_from(">L", self.data, self.position)
        self.position += 4
        return value

    def skip_longs(self, count: int) -> None:
        self.position += 4 * count

    def word(self) -> int:
        (value,) = struct.unpack_from(">H", self.data, self.position)
        self.position += 2
        return value


def header_skip(reader: Reader) -> None:
    """Read past HUNK_HEADER: the (empty) resident library names, the hunk table and its sizes."""
    if reader.long() != HUNK_HEADER:
        raise RomTagError("not an AmigaOS load file (no HUNK_HEADER)")
    while (names := reader.long()) != 0:
        reader.skip_longs(names)
    reader.long()  # the table's size
    first = reader.long()
    last = reader.long()
    for _ in range(last - first + 1):
        if reader.long() >> 30 == MEMORY_FLAGS_EXTENDED:
            reader.long()


def relocations_read(reader: Reader, kind: int, hunk: int, offsets: set[int]) -> None:
    """Read one relocation block, keeping in @offsets the places that point into hunk @hunk."""
    short = kind in (HUNK_RELOC32SHORT, HUNK_DREL32)
    read = reader.word if short else reader.long
    while (count := read()) != 0:
        target = read()
        places = [read() for _ in range(count)]
        if target == hunk:
            offsets.update(places)
    if short and reader.position % 4 != 0:
        reader.position += 2


def first_hunk(data: bytes) -> tuple[int, int, set[int]]:
    """The first hunk's code: where it starts in the file, its length, and its relocations into itself."""
    reader = Reader(data)
    header_skip(reader)
    if reader.long() & HUNK_TYPE_MASK != HUNK_CODE:
        raise RomTagError("the first hunk is not code")
    length = 4 * (reader.long() & HUNK_TYPE_MASK)
    start = reader.position
    reader.position += length
    offsets: set[int] = set()
    while reader.position < len(data):
        kind = reader.long() & HUNK_TYPE_MASK
        if kind == HUNK_END:
            break
        if kind in (HUNK_RELOC32, HUNK_RELOC32SHORT, HUNK_DREL32):
            relocations_read(reader, kind, 0, offsets)
        elif kind == HUNK_SYMBOL:
            while (name := reader.long()) != 0:
                reader.skip_longs(name + 1)
        elif kind == HUNK_DEBUG:
            reader.skip_longs(reader.long())
        else:
            raise RomTagError(f"unexpected hunk type {kind:#x} after the first code hunk")
    return start, length, offsets


def tag_find(data: bytes) -> int:
    """Where in @data the loader's resident tag starts: the first in the first hunk."""
    start, length, relocated = first_hunk(data)
    code = data[start:start + length]
    for offset in range(0, length - TAG_SIZE + 1, 2):
        (match, pointer) = struct.unpack_from(">HL", code, offset)
        if match == RTC_MATCHWORD and pointer == offset and offset + TAG_MATCHTAG in relocated:
            return start + offset
    raise RomTagError("no resident tag in the first hunk")


def tag_version(path: Path) -> int:
    """The version the library file's resident tag says."""
    data = path.read_bytes()
    return data[tag_find(data) + TAG_VERSION]


def tag_version_set(path: Path, version: int) -> int:
    """Write @version into the library file's resident tag. Return: the version it said before."""
    if not 0 <= version <= 255:
        raise RomTagError(f"version {version} does not fit the tag's byte")
    data = bytearray(path.read_bytes())
    tag = tag_find(data)
    if data[tag + TAG_TYPE] != NT_LIBRARY:
        raise RomTagError(f"the resident tag's type is {data[tag + TAG_TYPE]}, not NT_LIBRARY")
    before = data[tag + TAG_VERSION]
    if before != version:
        data[tag + TAG_VERSION] = version
        path.write_bytes(data)
    return before


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("library", type=Path, help="the linked library file")
    parser.add_argument("version", type=int, help="its version (LibVersion)")
    arguments = parser.parse_args()
    try:
        before = tag_version_set(arguments.library, arguments.version)
    except (OSError, RomTagError) as error:
        print(f"romtag-version.py: {arguments.library}: {error}", file=sys.stderr)
        return 1
    if before != arguments.version:
        print(f"{arguments.library.name}: resident tag version {before} -> {arguments.version}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
