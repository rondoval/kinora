/* SPDX-License-Identifier: MPL-2.0 */
/*
 * queue.c - compressed packets waiting for a decoder (queue.h).
 */
#include "queue.h"

/**
 * queue_full() - Whether a queue takes no more packets.
 * @queue: the queue
 *
 * Return: TRUE when no place is left in it, or it holds QUEUE_BYTES.
 */
BOOL queue_full(const struct queue *queue)
{
	return queue->count == QUEUE_PACKETS || queue->bytes >= QUEUE_BYTES;
}

/**
 * queue_push() - Add a packet behind the others.
 * @queue:  the queue
 * @packet: the packet as DMX_ReadPacket() filled it
 *
 * Return: TRUE, FALSE when the queue is full.
 */
BOOL queue_push(struct queue *queue, const struct DMXPacket *packet)
{
	if (queue_full(queue))
		return FALSE;
	queue->packets[(queue->head + queue->count) % QUEUE_PACKETS] = *packet;
	queue->count++;
	queue->bytes += packet->Length;
	return TRUE;
}

/**
 * queue_peek() - The oldest packet, left in the queue.
 * @queue: the queue
 *
 * Return: the packet, NULL when the queue is empty.
 */
const struct DMXPacket *queue_peek(const struct queue *queue)
{
	return queue->count != 0 ? &queue->packets[queue->head] : NULL;
}

/**
 * queue_pop() - Take the oldest packet out; releasing it is the caller's.
 * @queue: the queue, not empty
 */
void queue_pop(struct queue *queue)
{
	queue->bytes -= queue->packets[queue->head].Length;
	queue->head = (queue->head + 1) % QUEUE_PACKETS;
	queue->count--;
}

/**
 * queue_duration() - How much playing time waits.
 * @queue: the queue
 *
 * Return: from the oldest packet's decode time to the newest's; 0 with fewer than two or without times.
 */
VCTime queue_duration(const struct queue *queue)
{
	if (queue->count < 2)
		return 0;
	VCTime first = queue->packets[queue->head].Dts;
	VCTime last = queue->packets[(queue->head + queue->count - 1) % QUEUE_PACKETS].Dts;
	return first == VC_TIME_UNKNOWN || last == VC_TIME_UNKNOWN || last < first ? 0 : last - first;
}

/**
 * queue_empty() - Empty a queue, its packets' Private pointers given out to be released.
 * @queue: the queue
 * @into:  gets the pointers, room for every packet the queue holds
 *
 * Return: how many it held.
 */
ULONG queue_empty(struct queue *queue, APTR *into)
{
	ULONG count = queue->count;
	for (ULONG i = 0; i < count; i++)
		into[i] = queue->packets[(queue->head + i) % QUEUE_PACKETS].Private;
	queue->head = 0;
	queue->count = 0;
	queue->bytes = 0;
	queue->dropped = FALSE;
	return count;
}
