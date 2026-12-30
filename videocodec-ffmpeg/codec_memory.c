/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * codec_memory.c - the memory the frames' pictures live in: where the VPU reaches.
 *
 * A converter behind the decoder (videocore.codec's ISP) imports the frames'
 * memory and reads it itself, and the VPU addresses only a part of the Pi's
 * RAM, the lowest GiB at most (videocodec-library's architecture, section
 * 5.6).  Plain Fast RAM lies there only while it is not full: with a large
 * file in RAM: it comes from above, the import fails and so does the session.
 * So the pictures come from emu68-common's DMA pool over the regions of
 * Emu68's RAM wholly within the reach, as rpivid.codec's do.  A region is a
 * MemHeader the pool allocates anywhere in, so one that crosses the reach's
 * end is left out whole.  Memory beyond the reach is never taken instead: a
 * converter could not import it, so a picture without room within the reach
 * fails the session.
 *
 * The device tree tells the reach, at the node of the VPU's message interface
 * (VCHIQ), through which the converter is driven.  A machine without that node
 * (a Pi 5) has no converter that imports, so there every region will do.
 *
 * The pool takes Forbid() for itself: the sets are made in the sessions'
 * processes and given back from the clients' tasks too.
 */
#include <proto/exec.h>

#include <array_count.h>
#include <devtree.h>
#include <dma_mem.h>

#include "codec_memory.h"

/* What the VCHIQ node is compatible with: on a Pi 4, on a Pi 3 */
static const char *const vchiq_names[] = {"brcm,bcm2711-vchiq", "brcm,bcm2836-vchiq"};

static struct dma_mem_ctx regions; /* Emu68's RAM within the reach; the pool's, for its life */
static struct dma_pool *pool;      /* the pictures' pool, NULL when no region lies within the reach */

/**
 * vchiq_node() - Find the node of the VPU's message interface.
 * @tree: devicetree.resource
 *
 * Return: the node, NULL when the machine has none that a driver may use.
 */
static APTR vchiq_node(APTR tree)
{
	APTR node = NULL;
	for (ULONG i = 0; i < ARRAY_COUNT(vchiq_names) && node == NULL; i++)
		node = CDT_FindKeyByCompatible(tree, NULL, (CONST_STRPTR)vchiq_names[i], DT_STATUS_OKAY);
	return node;
}

/**
 * regions_limit() - Forget the regions the VPU does not reach whole.
 *
 * Return: TRUE when a region is left.
 */
static BOOL regions_limit(void)
{
	APTR tree = OpenResource((CONST_STRPTR) "devicetree.resource");
	APTR node = tree != NULL ? vchiq_node(tree) : NULL;
	struct dt_dma_window reach;
	if (node == NULL)
		return regions.count != 0;
	return dma_mem_find_window(&regions, tree, node, DMA_BUS_32BIT, &reach) && dma_mem_limit(&regions, &reach, DMA_BUS_32BIT);
}

/**
 * memory_open() - Make the pool over the regions of Emu68's RAM wholly within the VPU's reach; the library's init calls it.
 *
 * Without such a region there is no pool, and no picture gets memory.
 */
void memory_open(void)
{
	dma_mem_init(&regions, SysBase);
	pool = regions_limit() ? dma_pool_create(&regions) : NULL;
}

/**
 * memory_close() - Give the pool back; the library's cleanup calls it, every set given back.
 */
void memory_close(void)
{
	if (pool != NULL)
		dma_pool_delete(pool);
	pool = NULL;
}

/**
 * memory_alloc() - Memory for a set's pictures, on a cache line and within the VPU's reach.
 * @size: its bytes
 *
 * Return: the memory, NULL when there is no room within the reach (or no pool); give it back with memory_free().
 */
APTR memory_alloc(ULONG size)
{
	return pool != NULL ? dma_alloc(pool, MEMORY_ALIGN, size) : NULL;
}

/**
 * memory_free() - Give back what memory_alloc() gave.
 * @memory: the memory; NULL is passed over
 */
void memory_free(APTR memory)
{
	if (memory != NULL && pool != NULL)
		dma_free(pool, memory);
}
