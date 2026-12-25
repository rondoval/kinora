/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * memory.c - the logic tier's program for the memory of ffmpegvideo.codec's
 * pictures (videocodec-ffmpeg/codec_memory.c), over a device tree the harness
 * serves.
 *
 *     LogicMemory <step>...
 *
 * Each step, then the state after it as step.N.*:
 *
 *     tree=<file>        the blob to serve
 *     ram=<start>,<end>  one more block of Fast RAM in exec's list; no memory is behind it
 *     open               memory_open(); whether there is a pool, and the blocks it takes from
 *     refused            memory_alloc() without a pool, which gives nothing
 *     close              memory_close()
 */
#include <proto/exec.h>

/* The code under test reads libnix's SysBase; here it gets the harness's exec instead */
static struct ExecBase *tested_exec;
#define SysBase tested_exec
#include "codec_memory.c"
#undef SysBase

#include <exec/execbase.h>
#include <exec/memory.h>

#include <emu68test/kv.h>
#include <emu68test/logic.h>

#define PICTURE_BYTES 3110400u /* a 1080p picture, YUV 4:2:0 */

/* exec's list of RAM, as the steps fill it */
static struct MemHeader blocks[DMA_MEM_MAX_REGIONS];
static ULONG block_count;

/**
 * step_tree() - Serve a blob.
 * @context:  unused
 * @prefix:   unused
 * @operands: the file
 *
 * Return: FALSE for a file that is no tree.
 */
static BOOL step_tree(void *context, const char *prefix, const char *operands)
{
	(void)context;
	(void)prefix;
	return operands != NULL && logic_devicetree_file(operands) != NULL;
}

/**
 * step_ram() - Add a block of Fast RAM to exec's list.
 * @context:  unused
 * @prefix:   unused
 * @operands: its start and its end, exclusive
 *
 * Return: FALSE for operands that are not two numbers, or one block too many.
 */
static BOOL step_ram(void *context, const char *prefix, const char *operands)
{
	ULONG bounds[2];
	(void)context;
	(void)prefix;
	if (!logic_numbers(operands, bounds, LOGIC_COUNT_OF(bounds)) || block_count == LOGIC_COUNT_OF(blocks))
		return FALSE;
	struct MemHeader *block = &blocks[block_count++];
	struct List *list = &tested_exec->MemList;
	block->mh_Attributes = MEMF_FAST | MEMF_PUBLIC;
	block->mh_Lower = (APTR)bounds[0];
	block->mh_Upper = (APTR)bounds[1];
	block->mh_Node.ln_Succ = (struct Node *)&list->lh_Tail;
	block->mh_Node.ln_Pred = list->lh_TailPred;
	list->lh_TailPred->ln_Succ = &block->mh_Node;
	list->lh_TailPred = &block->mh_Node;
	return TRUE;
}

/**
 * step_open() - memory_open(), and what the pool takes from.
 * @context:  unused
 * @prefix:   the step's prefix
 * @operands: none
 *
 * Return: FALSE for operands.
 */
static BOOL step_open(void *context, const char *prefix, const char *operands)
{
	(void)context;
	memory_open();
	logic_print_flag(prefix, ".pool", pool != NULL);
	for (ULONG i = 0; pool != NULL && i < regions.count; i++)
	{
		char key[LOGIC_KEY_TEXT];
		logic_key(key, prefix, ".ram.%lu.start", (unsigned long)i);
		kv_hex(key, regions.regions[i].start);
		logic_key(key, prefix, ".ram.%lu.end", (unsigned long)i);
		kv_hex(key, regions.regions[i].end);
	}
	return operands == NULL;
}

/**
 * step_refused() - Ask for a picture's memory where there is no pool.
 * @context:  unused
 * @prefix:   the step's prefix
 * @operands: none
 *
 * Return: FALSE for operands, or with a pool: no memory is behind its blocks.
 */
static BOOL step_refused(void *context, const char *prefix, const char *operands)
{
	(void)context;
	if (operands != NULL || pool != NULL)
		return FALSE;
	logic_print_flag(prefix, ".refused", memory_alloc(PICTURE_BYTES) == NULL);
	return TRUE;
}

/**
 * step_close() - memory_close().
 * @context:  unused
 * @prefix:   the step's prefix
 * @operands: none
 *
 * Return: FALSE for operands.
 */
static BOOL step_close(void *context, const char *prefix, const char *operands)
{
	(void)context;
	memory_close();
	logic_print_flag(prefix, ".pool", pool != NULL);
	return operands == NULL;
}

/**
 * print_state() - After each step: the balance of Forbid().
 * @context: unused
 * @prefix:  the step's prefix
 */
static void print_state(const void *context, const char *prefix)
{
	char key[LOGIC_KEY_TEXT];
	(void)context;
	logic_key(key, prefix, ".forbids");
	kv_num(key, logic_forbids());
}

static const struct LogicStep steps[] = {
    {"tree", step_tree}, {"ram", step_ram}, {"open", step_open}, {"refused", step_refused}, {"close", step_close},
};

static const struct LogicProgram program = {"memory", steps, LOGIC_COUNT_OF(steps), print_state};

/**
 * main() - Make each step.
 * @argc: the argument count
 * @argv: the steps
 *
 * Return: logic_main()'s.
 */
int main(int argc, char **argv)
{
	tested_exec = logic_exec();
	return logic_main(&program, NULL, argc, argv);
}
