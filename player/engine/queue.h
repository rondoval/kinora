/* SPDX-License-Identifier: MPL-2.0 */
/*
 * queue.h - compressed packets waiting for a decoder.
 *
 * The reader (engine_reader_process.c) reads the film ahead of the decoders: a
 * second of each stream waits here, or as many as the user has set for a film
 * by URL, so that a slow read does not starve a decoder.  A packet in a queue
 * is still demuxer.library's memory; the reader releases it.
 */
#ifndef KINORA_ENGINE_QUEUE_H
#define KINORA_ENGINE_QUEUE_H

#include <exec/types.h>
#include <libraries/demuxer.h>

/* The most packets of one stream that wait: 34 s of video with 60 pictures a second, 43 s of AAC sound at 48 kHz */
#define QUEUE_PACKETS 2048
#define QUEUE_BYTES (32u * 1024 * 1024) /* a queue with this many bytes is full, however few its packets are */

/* One stream's waiting packets, oldest first */
struct queue
{
	struct DMXPacket packets[QUEUE_PACKETS]; /* a ring */
	ULONG head;                              /* the oldest */
	ULONG count;                             /* how many wait */
	ULONG bytes;                             /* their bytes together */
	BOOL dropped;                            /* the engine no longer wants them: the queue counts as empty until the
	                                            reader has emptied it (queue_empty()) */
};

BOOL queue_full(const struct queue *queue);
BOOL queue_push(struct queue *queue, const struct DMXPacket *packet);
const struct DMXPacket *queue_peek(const struct queue *queue);
void queue_pop(struct queue *queue);
VCTime queue_duration(const struct queue *queue);
ULONG queue_empty(struct queue *queue, APTR *into);

#endif /* KINORA_ENGINE_QUEUE_H */
