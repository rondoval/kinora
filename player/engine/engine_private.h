/* SPDX-License-Identifier: MPL-2.0 */
/*
 * engine_private.h - the engine's own structures.
 *
 * In the front's task:
 *
 *   engine.c            the front's calls: each sends the engine's task one command (engine_command.h)
 *
 * In the engine's task, which makes no demuxer.library call that can wait:
 *
 *   engine_task.c       the task: its start, its loop, its end
 *   engine_command.c    the front's commands carried out
 *   engine_film.c       a film's life: opened, played, moved in, ended, closed; its clock started and stopped
 *   engine_tracks.c     which of the film's streams are played; its tracks and chapters listed, another track chosen
 *   engine_reader.c     the reader: its jobs given to it, and what it has read taken
 *   engine_buffer.c     how far a film is read ahead, and the buffering of one that comes over the network
 *   engine_video.c      the video decoder: packets in, pictures out
 *   engine_pictures.c   the decoded pictures: waiting for their time, shown by the clock or dropped
 *   engine_audio.c      the audio decoder: packets in, samples to the audio output
 *   engine_stats.c      the statistics: counted, summed up a second
 *   engine_stats_text.c the statistics written as text
 *   engine_failure.c    why a film did not open or its video stopped, written as a sentence
 *
 * In the reader's process:
 *
 *   engine_reader_process.c  opens the film, moves in it, reads its packets ahead into the queues, closes it
 *
 * In both, the reader's share being the hook that demuxer.library calls while the reader opens a film:
 *
 *   engine_variant.c    an HLS film offered in several sizes: which one is played
 *
 * The film's clock, the packets' queues, the skip ladder and the trace have headers of their own (clock.h, queue.h,
 * skip.h, trace.h).
 *
 * A field of struct engine belongs to the engine's task unless its comment says otherwise:
 *
 * - "queue_lock": both tasks use the field, and only with that semaphore held.
 * - "the reader reads it": it needs no lock, as the engine changes it only while the reader does
 *   not run, or as it is one word and the reader is content with its value before or after the
 *   change.
 */
#ifndef KINORA_ENGINE_PRIVATE_H
#define KINORA_ENGINE_PRIVATE_H

#include <exec/ports.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <utility/hooks.h>
#include <libraries/demuxer.h>
#include <libraries/audiocodec.h>

#include "engine.h"
#include "time_units.h"
#include "../wake_timer.h"
#include "clock.h"
#include "queue.h"
#include "skip.h"
#include "../audio/audio_out.h"
#include "../subtitles/subtitles.h"
#include "../display/display.h"
#include "array_count.h"

#define FREE_PACKETS 32        /* the decoder's input packets the engine can hold empty */
#define READY_FRAMES 32        /* the decoded pictures that can wait for their time */
#define NO_STREAM (-1L)        /* video_index, audio_index: the file has none to play */
#define SUBTITLE_NAME_SIZE 512 /* a subtitle file's path, with its NUL */
#define SOURCE_STREAMS 32u     /* the streams DMX_SelectStreams() can name */
#define TITLES_AHEAD 8         /* titles read ahead that can wait for their time; one more drops the oldest */
#define RATE_HUNDREDTHS 100    /* statistics.last_rate counts pictures a second in hundredths */

/* The signals the engine sends the reader (engine_reader.c); the last two also break a wait on the network */
#define READER_LOOK SIGBREAKF_CTRL_F /* something has changed: packets were taken, a queue dropped, a decoder made */
#define READER_END SIGBREAKF_CTRL_C  /* close the film and end */
#define READER_MOVE SIGBREAKF_CTRL_D /* move in the film */

/*
 * The most packets out of demuxer.library at any time: three queues full, and the one the reader reads before it next
 * releases what the engine has done with.
 */
#define PACKETS_OUT_MOST (3 * QUEUE_PACKETS + 1)

/* A title the reader has read, waiting for the clock to reach the sound it names */
struct title_ahead
{
	VCTime time;                  /* the time of the packet that brought it; VC_TIME_UNKNOWN: it is taken at once */
	char title[ENGINE_TEXT_SIZE]; /* the title, UTF-8 */
};

/* How far the reader's open of the film is */
enum reader_open
{
	READER_OPENING, /* under way */
	READER_OPENED,  /* the film is open: engine->source */
	READER_REFUSED, /* it did not open: engine->open_error and open_cause say why */
};

/* How far the film is read ahead of what plays (reader_ahead()), in microseconds: up to the last packet read, wherever
   the packets wait, in a queue or in the decoder */
struct read_ahead
{
	VCTime video;  /* VC_TIME_UNKNOWN where none is decoded, or no packet of it was read yet */
	VCTime audio;  /* the same of the sound; none was read yet of a track just chosen, either */
	BOOL complete; /* no more is read for now (reading_wanted()): the queues hold what was asked for, one has no room
	                  left, or the film is read to its end */
};

/* Why the film's sound is not played (engine->audio_loss) */
enum audio_loss
{
	AUDIO_KEPT,      /* it plays, or the film has none */
	AUDIO_REFUSED,   /* audiocodec.library opened no decoder for it */
	AUDIO_FAILED,    /* its decoder failed */
	AUDIO_RATELESS,  /* its decoder gave samples without a rate */
	AUDIO_UNHEARD,   /* the sound output did not open */
};

#define ENGINE_VARIANTS_REFUSED 8 /* variants of an HLS master the decoder may refuse before the film fails */

/* What the engine counts while it plays */
struct statistics
{
	/* The second being counted */
	VCTime second_start;    /* its E-clock time */
	ULONG frames;           /* pictures shown in it */
	VCTime behind_sum;      /* how far behind their times they were shown, together */
	ULONG behind_measured;  /* the pictures it was measured for */
	VCTime behind_most;     /* the most one was behind */

	/* The second before */
	ULONG last_rate;        /* pictures shown a second, in hundredths (RATE_HUNDREDTHS) */
	LONG last_behind_mean;  /* milliseconds they were behind on average */
	LONG last_behind_most;  /* and at most */
	ULONG last_video_kbps;  /* the video read, in kbit/s */
	ULONG last_audio_kbps;  /* the audio read */

	/* The last picture shown */
	struct VCRect picture_rect; /* where in its frame it was */
	ULONG frame_width;          /* that frame's pixels */
	ULONG frame_height;         /* and rows */

	VCTime seek_target; /* where the last move was to, VC_TIME_UNKNOWN before any */

	/* The panel */
	BOOL panel_on;                   /* it is drawn into the pictures */
	char text[STATISTICS_TEXT_SIZE]; /* its lines */
	ULONG text_version;              /* counts the text's changes */
};

/* What the reader notes of the packets of one stream it reads for its decoder */
struct stream_reads
{
	ULONG packets; /* how many since the film was opened or moved in, or since the audio track was chosen */
	ULONG bytes;   /* their bytes since the engine last asked (reader_bytes_take()) */
	VCTime first;  /* the time of the first since the film was opened or moved in, VC_TIME_UNKNOWN before one */
	VCTime last;   /* the decode time of the last (decode_time()); before one, where the film was opened or moved to */
};

/* And of both */
struct reads
{
	struct stream_reads video;
	struct stream_reads audio;
};

/* The engine */
struct engine
{
	/* The task (engine_task.c) */
	struct engine_setup setup;   /* what the front asked for; the reader reads trust_all */
	struct Process *process;     /* the engine's task; the reader reads it, to signal it */
	struct MsgPort *reply_port;  /* the front's: where its commands come back */
	struct MsgPort *port;        /* the engine's: where the commands go; the process's own port is dos.library's */

	/* The timer that wakes the task for the next picture (engine_wake_in()) */
	struct wake_timer timer; /* the timer */
	VCTime wake_time;        /* the E-clock time it is set for, while it runs */

	/* The playing (engine_film.c) */
	enum engine_state state;  /* what the engine is doing */
	LONG error;               /* ENGINE_ERR_* of what stopped the playing or the last open, 0 for nothing */
	LONG error_cause;         /* the library's reason: an IoErr() with ENGINE_ERR_FILE, a VCERR_* with ENGINE_ERR_VIDEO,
	                             a DMXNE_* or HTTP status with ENGINE_ERR_NETWORK; 0 for none */
	struct clock clock;       /* the film's time */
	ULONG volume;             /* the level, kept across files */
	VCTime audio_delay;       /* the sound behind the picture by this much, kept across files */
	VCTime subtitle_delay;    /* the subtitles behind it by this much */
	struct VCRational aspect; /* the shape to show the picture in; Num 0 for the stream's own */

	/* The file */
	char film_name[FILM_NAME_SIZE]; /* its path, or its http:// or https:// address; the reader reads it */
	VCTime open_from;               /* where it starts once it is open; 0 for its beginning */
	BOOL play_wanted;               /* the front's last word: play (TRUE) or pause; a film plays by it once it is open */
	struct DMXSource *source;       /* the open film, set by the reader before it says READER_OPENED */
	struct DMXInfo file_info;       /* what it is, as it was opened; out of date while no film is open (film_is_open()) */
	VCTime ahead_time;              /* microseconds of each stream the reader keeps read ahead; queue_lock */
	BOOL buffering;                 /* the film stands until its queues have filled (engine_buffer.c) */
	ULONG buffer_count;             /* how often it had to buffer while it played, since the open */

	/* The video decoder (engine_video.c) */
	LONG video_index;                            /* the stream decoded as video, NO_STREAM for none; the reader reads it */
	struct DMXStream video_stream;               /* that stream */
	struct queue video_queue;                    /* its packets read ahead; queue_lock */
	struct VCSession *video_decoder;             /* the decoder, NULL for none; the reader reads whether there is one */
	char video_backend[VC_BACKEND_NAME_SIZE];    /* the backend videocodec.library gave it (VCA_BackendName) */
	char video_converter[VC_BACKEND_NAME_SIZE];  /* the backend of its converter, empty for none (VCA_ConverterName) */
	BYTE video_signal;                           /* the signal it wakes the engine with */
	struct VCPacket *free_packets[FREE_PACKETS]; /* its input packets waiting to be filled */
	ULONG free_packet_count;                     /* how many */
	ULONG head_sent_bytes;                       /* of the queue's first packet, the bytes the decoder has */
	BOOL video_end_sent;                         /* the decoder was told the stream's end */
	BOOL video_done;                             /* it gave its last picture, or it failed and gives none any more */
	struct VCStreamInfo video_shape;             /* the stream's shape as the decoder told it */
	BOOL decoder_sized;                          /* the decoder knows the size to scale to */
	struct display *display;                     /* where pictures go, NULL for nowhere */
	struct display_refusal place_refusal;       /* why the place named last, a full screen or an overlay, does not take the
	                                                pictures; REFUSAL_NONE while it does, and for pictures copied into a window */
	struct skip_ladder skip;                     /* what a decoder that is too slow leaves out (skip.h) */
	enum skip_decode skip_applied;               /* the level of decoding the decoder was last told (VCA_Skip) */
	BOOL jumping;                                /* a jump is under way (skip.h): packets leave the queue unsent up to the
	                                                first key frame still to come */

	/* The pictures it has made (engine_pictures.c) */
	struct VCFrame *ready_frames[READY_FRAMES];  /* decoded pictures waiting for their time, a ring */
	BOOL ready_decoded_late[READY_FRAMES];       /* at the same place as each: it was decoded late (skip.h) */
	ULONG ready_head;                            /* the next to show */
	ULONG ready_count;                           /* how many wait */
	VCTime video_time_last;                      /* the time of the last picture from the decoder, VC_TIME_UNKNOWN after
	                                                an open or a move */
	VCTime video_step;                           /* the shortest time from one picture to the next: by the frame rate, or
	                                                less when pictures came closer; 0 while unknown */
	BOOL first_shown;                            /* a picture was shown since the file was opened or moved in */
	VCTime move_target;                          /* the time the last move to a time asked for, VC_TIME_UNKNOWN for none
	                                                since the open or a move to a key frame: the first picture after it
	                                                is the one of that time, and the sound starts there (film_seek()) */
	BOOL move_skipping;                          /* the decoder leaves the B-pictures out while that move passes the
	                                                pictures before its time over (decoding_wanted()) */
	VCTime move_passed;                          /* the time of the last picture passed over since the move, as it came
	                                                before move_target; VC_TIME_UNKNOWN for none */
	BOOL catching_up;                            /* no picture came in time yet since a move: late ones are not counted as
	                                                dropped */
	ULONG frames_shown;                          /* pictures shown */
	ULONG frames_dropped;                        /* pictures too late to show */
	ULONG frames_decoded_late;                   /* of those, the ones that were decoded late (skip.h) */
	ULONG frames_retimed;                        /* pictures whose time was corrected (frame_retime()) */

	/* The audio (engine_audio.c) */
	LONG audio_index;                  /* the stream decoded as audio, NO_STREAM for none; the reader reads it */
	struct DMXStream audio_stream;     /* that stream */
	struct queue audio_queue;          /* its packets read ahead; queue_lock */
	struct ACSession *audio_decoder;   /* the decoder, NULL for none; the reader reads whether there is one */
	char audio_backend[AC_BACKEND_NAME_SIZE]; /* the backend audiocodec.library gave it (ACA_BackendName) */
	struct audio_out *audio_out;       /* the sound output, opened at the first decoded samples */
	BYTE audio_signal;                 /* the signal the output wakes the engine with */
	BOOL audio_32bit;                  /* ahi.device takes 32-bit samples, so the decoder gives them (audio_open()) */
	BOOL audio_surround;               /* the output plays 7.1: the unit's mode is a 7.1 one (audio_open()) */
	struct ACFrame pending_samples;    /* the samples decoded last, perhaps not yet all in the output's ring; all 0 before
	                                      the film's first */
	BOOL pending_held;                 /* pending_samples holds samples */
	ULONG pending_written;             /* how many of its sample frames are in the ring */
	struct audio_placement placement;  /* 7.1: where AHI's channels are in the pending samples, for the layout last seen */
	BOOL audio_end_sent;               /* the decoder was told the stream's end */
	BOOL audio_done;                   /* and gave its last samples */
	BOOL sound_later;                  /* the film has no sound here, as it starts later or after a gap (sound_early(),
	                                      sound_missing()): the clock does not wait for it */
	BOOL sound_waits;                  /* since an open or a move the sound waits for the first picture's time
	                                      (sound_before_picture()) */
	enum audio_loss audio_loss;        /* why the sound was given up, AUDIO_KEPT while it was not */
	LONG audio_loss_code;              /* the library's word on it: an ACERR_*, or a dos.library or ahi.device error */

	/* The subtitles (engine_tracks.c) */
	struct subtitles *subtitles;            /* the cues of the stream or file chosen */
	LONG subtitle_index;                    /* the stream shown, ENGINE_TRACK_OFF or ENGINE_TRACK_FILE; the reader reads
	                                           it */
	ULONG subtitle_codec;                   /* DMXS_* of that stream */
	char subtitle_name[SUBTITLE_NAME_SIZE]; /* the SubRip file, empty for none */

	/* The reader: the process that opens the film, moves in it, reads it ahead and closes it (engine_reader.c says how
	   the two work together) */
	struct Process *reader;            /* the process, NULL while none runs */
	BYTE reader_signal;                /* the signal it wakes the engine with: the film opened, a packet was read, ... */
	struct SignalSemaphore queue_lock; /* guards what the two share: the three queues, and the fields that name it */
	volatile BOOL reader_gone;         /* set by the reader as the last thing it does; read without the lock */

	/* The reader's open: its outcome, written before opened says that there is one */
	enum reader_open opened; /* how far it is; queue_lock */
	LONG open_error;         /* a refused open: the DMXERR_* */
	LONG open_cause;         /* what was behind it (failure_cause()) */

	/* The reader's jobs, noted by the engine (queue_lock); a queue to empty is marked itself (queue.h) */
	BOOL end_asked;    /* close the film and end */
	ULONG moves_asked; /* counts the moves asked for */
	ULONG moves_made;  /* the count the last move made had: below moves_asked while one is still to make */
	VCTime move_time;  /* where the last one asked for goes */

	/* What the reader has read (queue_lock) */
	volatile BOOL file_end;      /* nothing more comes: the film's last packet was read, or a read failed.  Also read
	                                without the lock, where it does not matter that a TRUE is seen a pass later */
	LONG read_error;             /* the DMXERR_* of the read or the move that failed and so ended the film; 0 at its end */
	LONG read_cause;             /* what was behind it (failure_cause()) */
	LONG net_detail;             /* where demuxer.library writes why it failed with DMXERR_NETWORK (DMXA_DetailPtr): for
	                                the reader alone, without the lock */
	struct queue subtitle_queue; /* subtitle packets, for the engine to make cues of; the other two queues are above */
	struct reads reads;          /* what it noted of that */

	/* Packets on their way back to demuxer.library, each by its DMXPacket.Private */
	APTR done[PACKETS_OUT_MOST];      /* those the engine is done with; queue_lock */
	ULONG done_count;                 /* how many; queue_lock */
	APTR releasing[PACKETS_OUT_MOST]; /* the reader's own: what it releases now, with the lock let go */

	/* A radio's station and titles (queue_lock); a film from a disk has its own title */
	char station[ENGINE_TEXT_SIZE];                /* the station's name, UTF-8; empty for none */
	char title[ENGINE_TEXT_SIZE];                  /* what plays at the clock's time, UTF-8; empty for none */
	ULONG title_count;                             /* how often it changed since the open; changed by the engine alone */
	struct title_ahead titles_ahead[TITLES_AHEAD]; /* titles read ahead of the clock, a ring */
	ULONG titles_ahead_head;                       /* the oldest */
	ULONG titles_ahead_count;                      /* how many wait */

	/* An HLS film offered in several variants (engine_variant.c).  The hook runs in the reader's open and reads these;
	   the engine changes them only for the next open. */
	struct Hook variant_hook;                        /* DMXA_VariantHook */
	ULONG screen_width;                              /* the full screen's pixels: no larger variant is wanted; 0 while not
	                                                    known */
	ULONG screen_height;                             /* and rows */
	BOOL overlay;                                    /* the front may name the display's overlay (engine_overlay()): the
	                                                    video decoder keeps frames of its own for it */
	ULONG variants_refused[ENGINE_VARIANTS_REFUSED]; /* the variants the video decoder refused since the front's open */
	ULONG variants_refused_count;                    /* how many */

	/* An address that answers with a playlist instead of a film */
	BOOL keep_playlist;  /* keep it for the front; FALSE plays its first entry that opens.  The reader reads it */
	char *playlist_text; /* the one kept, until the front takes it (engine_playlist()); NULL for none.  The reader's
	                        until the open has failed, the engine's then */

	struct statistics statistics; /* what is counted */
};

/* engine_task.c */
struct Process *engine_task_start(void);
void engine_wake_in(struct engine *engine, VCTime delay);

/* engine_film.c */
BOOL film_is_open(const struct engine *engine);
BOOL film_by_url(const struct engine *engine);
LONG film_load(struct engine *engine, CONST_STRPTR name, VCTime from, BOOL keep_playlist);
void film_unload(struct engine *engine);
void film_run(struct engine *engine, BOOL run);
LONG film_seek(struct engine *engine, VCTime time, BOOL exact);
void film_reseek(struct engine *engine);
void film_clock_start(struct engine *engine);
void film_clock_stop(struct engine *engine);
void film_pass(struct engine *engine);

/* engine_tracks.c */
LONG tracks_choose(struct engine *engine);
ULONG tracks_list(struct engine *engine, struct engine_track *tracks, ULONG room);
LONG tracks_select(struct engine *engine, enum engine_track_kind kind, LONG track);
LONG tracks_subtitle_file(struct engine *engine, CONST_STRPTR name);
ULONG chapters_list(struct engine *engine, struct engine_chapter *chapters, ULONG room);

/* engine_variant.c */
void variant_setup(struct engine *engine);
void variant_forget(struct engine *engine);
BOOL variant_refuse(struct engine *engine);

/* engine_reader.c */
BOOL reader_start(struct engine *engine);
enum reader_open reader_opened(struct engine *engine);
void reader_end(struct engine *engine);
void reader_move(struct engine *engine, VCTime time);
void reader_drop(struct engine *engine, struct queue *queue);
void reader_wake(struct engine *engine);
const struct DMXPacket *reader_next(struct engine *engine, struct queue *queue, BOOL *ended);
BOOL reader_waiting(struct engine *engine, struct queue *queue);
void reader_take(struct engine *engine, struct queue *queue);
void reader_subtitles(struct engine *engine);
BOOL reading_wanted(const struct engine *engine);
void reader_ahead(struct engine *engine, struct read_ahead *ahead);
void reader_bytes_take(struct engine *engine, ULONG *video, ULONG *audio);
void reader_titles_start(struct engine *engine);
BOOL reader_titles_follow(struct engine *engine, VCTime now);

/* engine_reader_process.c */
struct Process *reader_process_start(struct engine *engine);

/* engine_buffer.c */
void buffer_begin(struct engine *engine);
void buffer_follow(struct engine *engine);
ULONG buffer_filled(struct engine *engine);

/* engine_video.c */
LONG video_open(struct engine *engine);
void video_close(struct engine *engine);
void video_pump(struct engine *engine);
void video_flush(struct engine *engine);
BOOL video_move(struct engine *engine, const struct display_place *place);
void video_place(struct engine *engine, const struct display_place *place);
void video_attach(struct engine *engine);
void video_calm(struct engine *engine);

/* engine_pictures.c */
void pictures_reset(struct engine *engine);
void pictures_moved(struct engine *engine);
void pictures_release(struct engine *engine);
void pictures_add(struct engine *engine, struct VCFrame *frame);
void pictures_show(struct engine *engine);
void pictures_ended(struct engine *engine);

/* engine_audio.c */
void audio_open(struct engine *engine);
void audio_close(struct engine *engine);
void audio_pump(struct engine *engine);
void audio_flush(struct engine *engine);

/* engine_stats.c */
void stats_reset(struct engine *engine);
void stats_count_frame(struct engine *engine, const struct VCFrame *frame);
void stats_tick(struct engine *engine);
BOOL stats_panel_show(struct engine *engine, BOOL on);

/* engine_stats_text.c */
void stats_write(struct engine *engine, char *to, ULONG room, BOOL inside);
const char *video_codec_name(ULONG codec);

/* engine_failure.c */
void failure_write(const struct engine *engine, char *text, ULONG room);

#endif /* KINORA_ENGINE_PRIVATE_H */
