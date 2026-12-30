#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# The suite's material: test films, and what the host makes of them to compare with.
#
#   tests/material/make.sh         after scripts/docker-build.sh (it needs the patched FFmpeg source)
#
# The films come from the host's ffmpeg. The references come from host builds of the very
# FFmpeg source the Amiga libraries are built from, in the same configurations: ffprobe's
# packet counts, each audio film's packets (pkdump) decoded by the same decoders (adec-host), so
# that the Amiga's samples can be asked to match to the last bit but one, and each video
# film's packets decoded by the same decoders (vdec-host), an MD5 a picture, which the
# Amiga's must equal.
#
# Needs gcc, make and ffmpeg (with libx264, libx265, libmp3lame, libopus, libvorbis, libxvid,
# libtheora, libvpx) on the host. Everything lands in build/test-material/; what is there is
# left alone while the configurations below and the clips' list stay as they are, so delete
# the directory to make it all again.
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
HERE="$ROOT/tests/material"
SOURCE="$ROOT/build/ffmpeg/source"
# KINORA_TEST_FILMS=h265 makes the player's films (plain.mkv and what is cut from it, short.mkv, groups.ts, HLS's
# 360p and 720p variants) in H.265, into build/test-material-h265/: for a machine no hardware of which decodes
# H.264 (a Pi 5), where the 68k decodes it only at standard definition. Everything else is the same in both.
FILMS=${KINORA_TEST_FILMS:-h264}
case "$FILMS" in
h264)
	OUT="$ROOT/build/test-material"
	FILM_VIDEO="-c:v libx264"
	FILM_GROUPS="-x264-params keyint=250:min-keyint=250:scenecut=0"
	FILM_CODECS="avc1.4d401e avc1.4d401f"   # RFC 6381 names of the 360p and the 720p variant
	FILM_FMP4=""
	;;
h265)
	OUT="$ROOT/build/test-material-h265"
	FILM_VIDEO="-c:v libx265 -x265-params log-level=error:open-gop=0"
	FILM_GROUPS="-x265-params log-level=error:open-gop=0:keyint=250:min-keyint=250:scenecut=0"
	FILM_CODECS="hvc1.1.6.L90.B0 hvc1.1.6.L93.B0"
	FILM_FMP4="-tag:v hvc1"
	;;
*)
	echo "KINORA_TEST_FILMS is h264 or h265, not $FILMS" >&2
	exit 2
	;;
esac
HOST="$ROOT/build/host"
[ -f "$SOURCE/configure" ] || { echo "build first: scripts/docker-build.sh" >&2; exit 1; }

COMMON="--disable-everything --disable-programs --disable-doc --disable-network --disable-pthreads
	--disable-autodetect --disable-asm --disable-inline-asm --disable-debug --disable-avdevice
	--disable-avfilter --disable-swscale --disable-iconv --enable-static --pkg-config=false"
# scripts/build-ffmpeg.sh's configurations, and the file protocol the host's demuxer reads by
DEMUXER="--disable-swresample --enable-demuxer=matroska,mov,mpegts,avi,mpegps,mpegvideo,m4v,mp3,aac,ogg,flac,hls,ac3,eac3 --enable-protocol=file
	--enable-parser=h264,hevc,aac,aac_latm,ac3,mpegaudio,dca,opus,vorbis,flac,mpegvideo,mpeg4video
	--enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,aac_adtstoasc,mpeg4_unpack_bframes"
AUDIO="--disable-avformat --enable-swresample
	--enable-decoder=aac,aac_latm,ac3_fixed,eac3,dca,mp3,mp2,opus,vorbis,flac,truehd
	--enable-decoder=pcm_s16le,pcm_s16be,pcm_s24le,pcm_s24be,pcm_s32le,pcm_s32be,pcm_u8,pcm_f32le,pcm_f32be
	--enable-decoder=pcm_dvd,pcm_alaw,pcm_mulaw,adpcm_ima_wav,adpcm_ms"
VIDEO="--disable-avformat --disable-swresample
	--enable-decoder=mpeg1video,mpeg2video,mpeg4,msmpeg4v1,msmpeg4v2,msmpeg4v3,h263,h263i,flv,theora,h264
	--enable-parser=mpegvideo,mpeg4video,h264"
CLIPS="h264_720 toolarge radio hls 7 mpeg1_ip skip jump sparse mute hour groups" # the clips' list below: a new one makes everything again

# The material made from another list or configurations is made again
STAMP=$(printf '%s\n' "$DEMUXER" "$AUDIO" "$VIDEO" "$CLIPS" "$FILM_VIDEO" "$(cat "$SOURCE/.kinora-source")" | sha256sum | cut -d' ' -f1)
if [ -f "$OUT/.complete" ] && [ "$(cat "$OUT/.complete")" = "$STAMP" ]; then
	echo "material in $OUT (complete)"
	exit 0
fi
rm -rf "$OUT"
mkdir -p "$OUT" "$HOST"

host_ffmpeg() # <name> <options>
{
	local wanted
	wanted=$(printf '%s\n%s\n' "$2" "$(cat "$SOURCE/.kinora-source")")
	if [ -f "$HOST/$1/libavutil/libavutil.a" ] && [ "$(cat "$HOST/$1/kinora-config" 2>/dev/null)" = "$wanted" ]; then
		return
	fi
	rm -rf "${HOST:?}/$1"
	mkdir -p "$HOST/$1"
	# shellcheck disable=SC2086
	(cd "$HOST/$1" && "$SOURCE/configure" $COMMON $2 > configure.log && make -j"$(nproc)" > make.log 2>&1)
	printf '%s\n' "$wanted" > "$HOST/$1/kinora-config"
}
host_ffmpeg demuxer "$DEMUXER"
host_ffmpeg audio "$AUDIO"
host_ffmpeg video "$VIDEO"

gcc -O2 -I"$HOST/demuxer" -I"$SOURCE" "$HERE/pkdump.c" -o "$OUT/pkdump" \
	-L"$HOST/demuxer/libavformat" -L"$HOST/demuxer/libavcodec" -L"$HOST/demuxer/libavutil" -lavformat -lavcodec -lavutil -lm
gcc -O2 -I"$HOST/demuxer" -I"$SOURCE" "$HERE/pkcount.c" -o "$OUT/pkcount" \
	-L"$HOST/demuxer/libavformat" -L"$HOST/demuxer/libavcodec" -L"$HOST/demuxer/libavutil" -lavformat -lavcodec -lavutil -lm
gcc -O2 -I"$HOST/audio" -I"$SOURCE" "$HERE/adec.c" -o "$OUT/adec-host" \
	-L"$HOST/audio/libavcodec" -L"$HOST/audio/libswresample" -L"$HOST/audio/libavutil" -lavcodec -lswresample -lavutil -lm
gcc -O2 -I"$HOST/video" -I"$SOURCE" "$HERE/vdec.c" -o "$OUT/vdec-host" \
	-L"$HOST/video/libavcodec" -L"$HOST/video/libavutil" -lavcodec -lavutil -lm

cd "$OUT"
FF="ffmpeg -nostdin -loglevel error -y"
PROBE="ffprobe -v error"

# five containers, four seconds each: H.264 + AAC + SubRip, H.265 + AC-3 5.1, H.264 + E-AC-3 in a transport stream,
# Xvid with B-pictures + MP3 in AVI, MPEG-2 + AC-3 in a DVD's programme stream
printf '1\n00:00:01,000 --> 00:00:03,000\nHello Kinora\n' > hello.srt
PICTURE="-f lavfi -i testsrc2=s=640x360:r=25:d=4"
TONE="-f lavfi -i sine=f=440:d=4"
$FF $PICTURE $TONE -i hello.srt -c:v libx264 -c:a aac -c:s srt a.mkv
$FF $PICTURE $TONE -c:v libx265 -x265-params log-level=error -tag:v hvc1 -c:a ac3 -ac 6 b.mp4
$FF $PICTURE $TONE -c:v libx264 -c:a eac3 c.ts
$FF $PICTURE $TONE -c:v libxvid -bf 2 -g 25 -c:a libmp3lame d.avi
$FF $PICTURE $TONE -c:v mpeg2video -bf 2 -c:a ac3 -ar 48000 e.vob
for clip in a.mkv b.mp4 c.ts d.avi e.vob; do
	$PROBE -count_packets -show_entries stream=codec_name,nb_read_packets -of csv=p=0 "$clip" > "$clip.ffprobe"
done

# twenty seconds of pink noise and a tone per audio codec, with the host's decode of each
SOUND="-f lavfi -i anoisesrc=d=20:c=pink:r=48000:a=0.3 -f lavfi -i sine=f=440:d=20:r=48000"
audio_clip() # <file> <layout> <encoder options>
{
	local name=$1 layout=$2
	shift 2
	$FF $SOUND -filter_complex "[0][1]amix=inputs=2,aformat=channel_layouts=$layout" -t 20 "$@" "$name"
	./pkdump "$name" "$name.kpk"
	./adec-host "$name.kpk" "$name.host.raw" 1 > /dev/null
}
audio_clip aac_st.mkv stereo -c:a aac -b:a 160k
audio_clip aac_51.mkv 5.1 -c:a aac -b:a 384k
audio_clip ac3_51.mkv 5.1 -c:a ac3 -b:a 448k
audio_clip eac3_51.mkv 5.1 -c:a eac3 -b:a 384k
audio_clip dts_51.mkv 5.1 -c:a dca -strict -2 -b:a 1509k
audio_clip mp3_st.mkv stereo -c:a libmp3lame -b:a 192k
audio_clip opus_51.mkv 5.1 -c:a libopus -b:a 256k
audio_clip flac_st.mkv stereo -c:a flac
audio_clip vorbis_st.mkv stereo -c:a libvorbis
# the sound of AVI from cameras and of DVDs: in the containers they come in
audio_clip ima_st.avi stereo -c:a adpcm_ima_wav
audio_clip msadpcm_st.avi stereo -c:a adpcm_ms
audio_clip alaw_st.avi stereo -c:a pcm_alaw
audio_clip mulaw_st.avi stereo -c:a pcm_mulaw
audio_clip lpcm_st.vob stereo -c:a pcm_dvd

# the demuxers a radio's stream comes through, by their files: twenty seconds of each, with the packets the very
# FFmpeg the library is built from counts in them (pkdump), in ffprobe's form. The MP3 has no tags and no Xing frame,
# as a radio's stream has none: played over and over, it is one stream of frames
radio_clip() # <file> <encoder options>
{
	local name=$1
	shift
	$FF $SOUND -filter_complex "[0][1]amix=inputs=2,aformat=channel_layouts=stereo" -t 20 "$@" "$name"
	./pkdump "$name" "$name.kpk" | sed -E 's/.* packets=([0-9]+)$/audio,\1/' > "$name.ffprobe"
	rm "$name.kpk"
}
radio_clip radio.mp3 -c:a libmp3lame -b:a 128k -write_xing 0 -id3v2_version 0
radio_clip radio.aac -c:a aac -b:a 128k -f adts
radio_clip radio.ogg -c:a libvorbis
radio_clip radio.opus -c:a libopus -b:a 96k
radio_clip radio.flac -c:a flac
# an Ogg radio's titles: two links of ten seconds, each with its title in its comments, chained; the first's packets
# beside it, where the second title comes
radio_clip first.ogg -c:a libvorbis -t 10 -fflags +bitexact -metadata artist=Kinora -metadata title="First song"
radio_clip second.ogg -c:a libvorbis -t 10 -fflags +bitexact -serial_offset 7 -metadata artist=Kinora -metadata title="Second song"
cat first.ogg second.ogg > chained.ogg
./pkdump chained.ogg chained.ogg.kpk | sed -E 's/.* packets=([0-9]+)$/audio,\1/' > chained.ogg.ffprobe
rm chained.ogg.kpk second.ogg second.ogg.ffprobe

# the player's film: forty seconds of 720p with a frame counter, two audio tracks, subtitles, three chapters;
# and the same picture with one audio track and the subtitles in a file beside it
printf '1\n00:00:01,000 --> 00:00:04,000\nHello from <i>Kinora</i>\n\n2\n00:00:05,000 --> 00:00:09,000\nZwei Zeilen: Gr\xc3\xbc\xc3\x9fe, caf\xc3\xa9\nand a second line\n\n3\n00:00:10,000 --> 00:00:14,000\nA rather long line of subtitle text that should be wrapped because it does not fit the width of a small window at all\n\n4\n00:00:20,000 --> 00:00:30,000\nLate cue at twenty seconds\n' > plain.srt
# a cue no 8-bit character set holds: Polish, Russian and Greek in one line
printf '1\n00:00:01,000 --> 00:00:39,000\nZa\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87 g\xc4\x99\xc5\x9bl\xc4\x85 \xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82 \xce\xa9\xce\xbc\xce\xad\xce\xb3\xce\xb1\n' > world.srt
# cues with the styles that are honoured: slanted, plain and heavy to compare, at the top
printf '1\n00:00:01,000 --> 00:00:08,000\n<i>Slanted words</i>\n\n2\n00:00:09,000 --> 00:00:16,000\nHeavy words\n\n3\n00:00:17,000 --> 00:00:24,000\n<b>Heavy words</b>\n\n4\n00:00:25,000 --> 00:00:32,000\n{\\an8}Words at the top\n' > styles.srt
printf ';FFMETADATA1\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=10000\ntitle=Opening\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=10000\nEND=25000\ntitle=Middle\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=25000\nEND=40000\ntitle=Closing\n' > chapters.txt
$FF -f lavfi -i testsrc2=size=1280x720:rate=25 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 40 \
	$FILM_VIDEO -pix_fmt yuv420p -g 50 -b:v 2M -c:a aac -ac 2 plain.mkv
$FF -i plain.mkv -f lavfi -t 40 -i sine=frequency=880:sample_rate=48000 -i plain.srt -i chapters.txt \
	-map 0:v -map 0:a -map 1:a -map 2 -map_metadata 3 -map_chapters 3 -c:v copy -c:a:0 copy -c:a:1 ac3 -ac:a:1 2 -c:s srt \
	-metadata:s:a:0 language=eng -metadata:s:a:0 title=Low -metadata:s:a:1 language=pol -metadata:s:a:1 title=High \
	-metadata:s:s:0 language=eng film.mkv
# the plain film with a sound track that has gaps: none before 3 s nor from 8 to 12 s; and with one that holds nothing
$FF -i plain.mkv -itsoffset 3 -i plain.mkv -map 0:v -map 1:a -t 16 -c copy -bsf:a "noise=drop='between(pts*tb,8,12)'" sparse.mkv
$FF -i plain.mkv -map 0:v -map 0:a -t 8 -c copy -bsf:a noise=drop=1 mute.mkv
# its first twenty seconds as a broadcast's recording comes: a transport stream whose clock stands at an hour
$FF -i plain.mkv -t 20 -c copy -output_ts_offset 3600 hour.ts
# a transport stream whose key frames are ten seconds apart
$FF -f lavfi -i testsrc2=s=640x360:r=25:d=30 -f lavfi -i sine=f=440:d=30:r=48000 ${FILM_VIDEO%% -x265-params*} -preset veryfast \
	$FILM_GROUPS -c:a aac groups.ts
# a short film for the playlist
$FF -f lavfi -i testsrc2=size=640x360:rate=25 -f lavfi -i sine=frequency=660:sample_rate=48000 -t 6 \
	$FILM_VIDEO -pix_fmt yuv420p -g 25 -c:a aac -ac 2 short.mkv

# six seconds of each video codec the 68k decodes (ffmpegvideo.codec), a moving picture with
# B-pictures where the codec has them, in the containers they come in; the host's decode of
# each, an MD5 a picture. VP8 is there to be refused.
MOVING="-f lavfi -i testsrc2=s=720x400:r=25:d=6"
CIF="-f lavfi -i testsrc2=s=352x288:r=25:d=6"
PAL="-f lavfi -i testsrc2=s=720x576:r=50:d=6"
INTERLACE="tinterlace=interleave_top,setfield=tff"
video_references() # <name>: the host's decode of its pictures
{
	./pkdump "$1" "$1.kpv" video > /dev/null
	./vdec-host "$1.kpv" "$1.host.md5" > "$1.vdec"
}
video_clip() # <name> <input> <encoder options>
{
	local name=$1 input=$2
	shift 2
	# shellcheck disable=SC2086
	$FF $input -an "$@" "$name"
	video_references "$name"
}
video_clip mpeg1.mkv "$MOVING" -c:v mpeg1video -b:v 2M -bf 2 -g 15
video_clip mpeg2.ts "$PAL" -vf "$INTERLACE" -r 25 -c:v mpeg2video -b:v 5M -bf 2 -g 12 -flags +ilme+ildct -top 1 -alternate_scan 1
video_clip mpeg4.mkv "$MOVING" -c:v mpeg4 -b:v 1500k -bf 2 -g 50 -flags +mv4+qpel
# libxvid through ffmpeg gives Matroska its B-pictures' times in decode order, as AVI has them
video_clip xvid.mkv "$MOVING" -c:v libxvid -b:v 1200k -bf 2 -g 50
video_clip divx3.mkv "$MOVING" -c:v msmpeg4 -b:v 1200k -g 50 -vtag DIV3
video_clip msmpeg4v2.mkv "$MOVING" -c:v msmpeg4v2 -b:v 1200k -g 50 -vtag MP42
video_clip h263.mkv "$CIF" -c:v h263 -b:v 800k -g 50
video_clip flv1.mkv "$MOVING" -c:v flv -b:v 1200k -g 50
video_clip theora.mkv "$MOVING" -c:v libtheora -b:v 1200k -g 50
$FF $MOVING -an -c:v libvpx -b:v 1200k vp8.webm
# the engine's skipping (architecture 6.3): twenty seconds of 1080p50 MPEG-2, more than the 68k decodes in real time,
# with B-pictures and without; and MPEG-4 Part 2 whose every fifth picture has the time of the one before (FFmpeg's
# setts filter: the encoder's time base is the frame rate's)
HEAVY="-f lavfi -i testsrc2=s=1920x1080:r=50:d=20 -an -c:v mpeg2video -q:v 8 -g 12"
# shellcheck disable=SC2086
$FF $HEAVY -bf 2 heavy_b.ts
# shellcheck disable=SC2086
$FF $HEAVY -bf 0 heavy_ip.ts
# shellcheck disable=SC2086
$FF $MOVING -an -c:v mpeg4 -b:v 1200k -bf 0 -g 25 \
	-bsf:v "setts=pts=if(eq(mod(N\,5)\,3)\,PTS-1\,PTS):dts=if(eq(mod(N\,5)\,3)\,DTS-1\,DTS)" mistimed.mkv
# a second of H.264 at 720p whatever the films' codec: past what the 68k's H.264 row takes
$FF -f lavfi -i testsrc2=s=1280x720:r=25:d=1 -an -c:v libx264 -pix_fmt yuv420p h264_720.mkv
# a second of H.265 wider than the 4096 pixels rpivid.codec decodes: the player's word on a film that does not open
# (a 10-bit film above 1080p served until rpivid.codec took those)
$FF -f lavfi -i testsrc2=s=4160x2336:r=25:d=1 -an -c:v libx265 -preset ultrafast -x265-params log-level=error -pix_fmt yuv420p toolarge.mkv

# the same codecs in AVI and in programme streams: times in decode order (Xvid, and DivX 5's packed B-pictures,
# which tests/material/avi_pack.py makes), and an MPEG-1 and a DVD's MPEG-2 programme stream
video_clip xvid.avi "$MOVING" -c:v libxvid -b:v 1200k -bf 2 -g 50
video_clip divx3.avi "$MOVING" -c:v msmpeg4 -b:v 1200k -g 50 -vtag DIV3
video_clip mpeg1.mpg "$MOVING" -c:v mpeg1video -b:v 2M -bf 2 -g 15
# MPEG-1 without B-pictures, its pictures small enough that a PES packet often holds two and leaves the second
# untimed: its time comes from the decode delay the parser tells (FFmpeg patch 0006)
video_clip mpeg1_ip.mpg "$MOVING" -c:v mpeg1video -b:v 300k -bf 0 -g 15
video_clip mpeg2.vob "$PAL" -vf "$INTERLACE" -r 25 -c:v mpeg2video -b:v 5M -bf 2 -g 12 -flags +ilme+ildct -top 1 -alternate_scan 1
# shellcheck disable=SC2086
$FF $MOVING -an -c:v mpeg4 -b:v 1200k -bf 1 -g 50 -vtag DX50 divx_unpacked.avi
python3 "$HERE/avi_pack.py" divx_unpacked.avi divx_packed.avi
rm divx_unpacked.avi
video_references divx_packed.avi

# HLS (architecture 4.2), each with the packets the library's own FFmpeg reads from it (pkcount): the plain film's
# first twenty seconds in two-second segments of a transport stream, a recorded playlist (which the test server also
# plays live, a window moving along it); its first twelve as fragmented MP4, the sound a rendition of its own under a
# master; and a master of four variants of four seconds: 360p and 720p H.264, which fit a 1080p screen, 4K H.264,
# which the VideoCore does not decode, and 10-bit 4K H.265, which rpivid.codec takes only up to 1080p; and a stream
# whose server starts its times again (which the test server plays live): eight seconds of the plain film timed from
# 20,000 s, then the next eight timed from 600 s, so far below the first that FFmpeg takes the transport stream's
# 33-bit clock for gone round and adds 2^33 ticks (26.5 hours), as a live channel's "no signal" stub did; and the
# first twenty seconds again as one file, each segment a byte range of it (EXT-X-BYTERANGE)
HLS_VOD="-f hls -hls_time 2 -hls_list_size 0 -hls_playlist_type vod"
mkdir -p hls_ts hls_single hls_fmp4 hls_variants hls_jump
# shellcheck disable=SC2086
$FF -i plain.mkv -t 20 -c copy $HLS_VOD -hls_segment_filename hls_ts/seg%02d.ts hls_ts/index.m3u8
# shellcheck disable=SC2086
$FF -i plain.mkv -t 20 -c copy $HLS_VOD -hls_flags single_file hls_single/index.m3u8
# shellcheck disable=SC2086
$FF -i plain.mkv -t 12 -map 0:v -map 0:a -c copy $FILM_FMP4 $HLS_VOD -hls_segment_type fmp4 \
	-var_stream_map "v:0,agroup:sound a:0,agroup:sound,language:eng,default:yes" -master_pl_name master.m3u8 \
	-hls_segment_filename "hls_fmp4/%v/seg%d.m4s" "hls_fmp4/%v/index.m3u8"
hls_variant() # <drawer> <picture> <encoder options>
{
	local drawer=$1 size=$2
	shift 2
	mkdir -p "hls_variants/$drawer"
	# shellcheck disable=SC2086
	$FF -f lavfi -i testsrc2=s="$size":r=25:d=4 -f lavfi -i sine=f=440:d=4:r=48000 "$@" -c:a aac -ac 2 $HLS_VOD \
		-hls_segment_filename "hls_variants/$drawer/seg%d.ts" "hls_variants/$drawer/index.m3u8"
	./pkcount "hls_variants/$drawer/index.m3u8" > "hls_variants/$drawer/index.m3u8.ffprobe"
}
# shellcheck disable=SC2086
hls_variant v360 640x360 $FILM_VIDEO -profile:v main -g 50 -b:v 600k
# shellcheck disable=SC2086
hls_variant v720 1280x720 $FILM_VIDEO -profile:v main -g 50 -b:v 2M
hls_variant v2160 3840x2160 -c:v libx264 -preset ultrafast -profile:v high -g 50 -b:v 8M
hls_variant v2160hdr 3840x2160 -c:v libx265 -preset ultrafast -pix_fmt yuv420p10le -x265-params log-level=error:keyint=50 -b:v 8M
printf '%s\n' '#EXTM3U' '#EXT-X-VERSION:3' \
	'#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,FRAME-RATE=25.000,CODECS="'"${FILM_CODECS% *}"',mp4a.40.2"' 'v360/index.m3u8' \
	'#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,FRAME-RATE=25.000,CODECS="'"${FILM_CODECS#* }"',mp4a.40.2"' 'v720/index.m3u8' \
	'#EXT-X-STREAM-INF:BANDWIDTH=12000000,RESOLUTION=3840x2160,FRAME-RATE=25.000,CODECS="avc1.640033,mp4a.40.2"' 'v2160/index.m3u8' \
	'#EXT-X-STREAM-INF:BANDWIDTH=16000000,RESOLUTION=3840x2160,FRAME-RATE=25.000,CODECS="hvc1.2.4.L153.B0,mp4a.40.2"' \
	'v2160hdr/index.m3u8' > hls_variants/master.m3u8
# a master that misleads: its first variant says 360p and names no codecs, and is the 4K H.264, which the VideoCore
# refuses once it sees the stream; the player then opens the second, 720p
printf '%s\n' '#EXTM3U' '#EXT-X-VERSION:3' '#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=640x360' 'v2160/index.m3u8' \
	'#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="'"${FILM_CODECS#* }"',mp4a.40.2"' 'v720/index.m3u8' \
	> hls_variants/misleading.m3u8
hls_jump_part() # <name> <first second> <time of its first packet>
{
	# shellcheck disable=SC2086
	$FF -ss "$2" -i plain.mkv -t 8 -c copy -output_ts_offset "$3" $HLS_VOD -hls_segment_filename "hls_jump/$1%d.ts" \
		"hls_jump/$1.m3u8"
}
hls_jump_part before 0 20000
hls_jump_part after 8 600
{
	printf '%s\n' '#EXTM3U' '#EXT-X-VERSION:3' '#EXT-X-TARGETDURATION:2' '#EXT-X-MEDIA-SEQUENCE:0' \
		'#EXT-X-PLAYLIST-TYPE:VOD'
	grep -A1 '^#EXTINF' hls_jump/before.m3u8 | grep -v '^--$'
	echo '#EXT-X-DISCONTINUITY'
	grep -A1 '^#EXTINF' hls_jump/after.m3u8 | grep -v '^--$'
	echo '#EXT-X-ENDLIST'
} > hls_jump/index.m3u8
rm hls_jump/before.m3u8 hls_jump/after.m3u8
./pkcount hls_ts/index.m3u8 > hls_ts/index.m3u8.ffprobe
./pkcount hls_single/index.m3u8 > hls_single/index.m3u8.ffprobe
./pkcount hls_fmp4/master.m3u8 > hls_fmp4/master.m3u8.ffprobe
./pkcount hls_jump/index.m3u8 > hls_jump/index.m3u8.ffprobe

printf '%s\n' "$STAMP" > .complete
echo "material in $OUT"
