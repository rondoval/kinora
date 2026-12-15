# SPDX-License-Identifier: MPL-2.0
"""demuxer.library through FilmInfo: every packet of five containers, the streams and chapters described, seeking,
times from the film's start, and files that are no films."""
import pytest

from kinoratest import material as films
from kinoratest.tools import (ACC_AAC, ACC_AC3, ACC_EAC3, ACC_MP3, DMXERR_FILE, DMXERR_FORMAT, DMXPF_KEY_FRAME, VCC_H264,
                              VCC_H265, VCC_MPEG2, VCC_MPEG4, assert_every_packet, assert_moved, film_info)

MOVED_READ = 120            # packets read after a move: the sound from before the key frame comes first


@pytest.mark.smoke
@pytest.mark.parametrize("name", films.CONTAINERS)
def test_every_packet_is_read(device, material, name):
    """Each stream of the file gives as many packets as ffprobe counts, and the reading ends at the file's end."""
    info = film_info(device, f"{material.ram(name)} ALL")
    assert_every_packet(info, material, name)


@pytest.mark.parametrize("name, container, video, audio, channels, configured", [
    ("a.mkv", "matroska", VCC_H264, ACC_AAC, 1, True),
    ("b.mp4", "mov", VCC_H265, ACC_AC3, 6, True),
    ("c.ts", "mpegts", VCC_H264, ACC_EAC3, 1, False),
    ("d.avi", "avi", VCC_MPEG4, ACC_MP3, 1, False),
    ("e.vob", "mpeg", VCC_MPEG2, ACC_AC3, 1, False),
])
def test_streams_are_described(device, material, name, container, video, audio, channels, configured):
    """The container's name, and each stream's kind, codec and shape. Matroska and MP4 keep the video's parameter sets
    apart, and they come as the stream's configuration; transport and programme streams have them in the stream only,
    and so has AVI as ffmpeg writes MPEG-4 Part 2 (ffprobe takes them out of the first picture, which the library
    leaves to the decoder)."""
    info = film_info(device, material.ram(name))
    assert container in info.head["format"]
    assert int(info.head["seekable"]) == 1
    kinds = {stream["kind"]: stream for stream in info.streams}
    assert int(kinds["video"]["codec"]) == video and "640x360" in info.text
    assert int(kinds["audio"]["codec"]) == audio
    assert int(kinds["audio"]["rate"]) in (44100, 48000) and int(kinds["audio"]["channels"]) == channels
    assert (int(kinds["video"]["extradata"]) > 0) == configured


def test_tracks_and_chapters_are_described(device, material):
    """The film's two audio tracks with their languages and titles, its subtitle track, its three chapters."""
    info = film_info(device, material.ram(films.FILM))
    assert [stream["kind"] for stream in info.streams] == ["video", "audio", "audio", "subtitle"]
    assert [stream["language"] for stream in info.streams[1:]] == ["eng", "pol", "eng"]
    assert "title=Low" in info.text and "title=High" in info.text
    assert [(int(chapter["start_ms"]), chapter["title"]) for chapter in info.chapters] == \
        [(0, "Opening"), (10000, "Middle"), (25000, "Closing")]
    assert abs(int(info.head["duration_ms"]) - films.FILM_MS) < 200


@pytest.mark.parametrize("seconds", [20, 37, 3])
def test_seek_goes_to_the_key_frame_before(device, material, seconds):
    """After a seek the first video packet is a key frame, at or before the time asked for and within one group of
    pictures of it."""
    info = film_info(device, f"{material.ram(films.FILM)} SEEK {seconds * 1000} PACKETS 12")
    assert_moved(info, seconds * 1000)


def test_times_count_from_the_films_start(device, material):
    """A transport stream whose own clock stands at an hour where the film starts: its packets' times, its length and a
    move count from the film's start."""
    info = film_info(device, f"{material.ram(films.HOUR)} PACKETS 12")
    assert all(0 <= int(packet["pts_ms"]) < films.GOP_MS for packet in info.packets), info.text
    assert abs(int(info.head["duration_ms"]) - films.HOUR_MS) < 200


def video_of(info) -> list[dict[str, str]]:
    """The video packets FilmInfo read, the video being the film's first stream."""
    video = [packet for packet in info.packets if int(packet["stream"]) == 0]
    assert video, info.text
    return video


@pytest.mark.parametrize("name, asked_ms, group_ms", [("d.avi", 2500, films.GOP_MS), ("e.vob", 2500, films.GOP_MS),
                                                      (films.HOUR, 10500, films.GOP_MS),
                                                      (films.GROUPS, 19500, films.GROUPS_GOP_MS)])
def test_a_move_lands_on_the_key_frame_before(device, material, name, asked_ms, group_ms):
    """AVI has an index to move by; in programme and transport streams the library looks for the key frame itself,
    also where they are ten seconds apart. The first video packet after the move is marked as a key frame, at or before
    the time asked for and within one group of pictures of it, and the pictures after it come in the order they are
    shown."""
    info = film_info(device, f"{material.ram(name)} SEEK {asked_ms} PACKETS {MOVED_READ}")
    assert int(info.result["seek"]) == 0, info.text
    video = video_of(info)
    assert int(video[0]["flags"], 16) & DMXPF_KEY_FRAME, info.text
    assert asked_ms - group_ms < int(video[0]["pts_ms"]) <= asked_ms, info.text
    assert all(int(packet["pts_ms"]) > int(video[0]["pts_ms"]) for packet in video[1:]), "nothing shown before it"


@pytest.mark.parametrize("name", ["d.avi", "e.vob", films.HOUR])
def test_a_move_to_the_start_gives_the_first_picture(device, material, name):
    """After a move to 0 the video starts with the packet it started with at the open, though that is decoded before
    the film's first time."""
    opened = video_of(film_info(device, f"{material.ram(name)} PACKETS {MOVED_READ}"))
    moved = video_of(film_info(device, f"{material.ram(name)} SEEK 0 PACKETS {MOVED_READ}"))
    assert moved[0] == opened[0]


def test_a_text_file_is_no_film(device, material):
    """A file that is no container is refused with DMXERR_FORMAT, and the tool fails."""
    info = film_info(device, material.ram("plain.srt"))
    assert info.rc != 0 and f"open failed: {DMXERR_FORMAT}" in info.text


def test_a_missing_file_is_refused(device):
    """A file that is not there is refused with DMXERR_FILE."""
    info = film_info(device, f"{device.ram}/no-such-film.mkv")
    assert info.rc != 0 and f"open failed: {DMXERR_FILE}" in info.text
