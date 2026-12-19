#include <stdio.h>
#include <string.h>

#include "cmdwords.h"

// The 3D class's vertex array registers (source/maxwell/engine_3d.def): VertexArray[i].Start at 0x701+4*i (high,
// low) and VertexArrayLimit[i] at 0x7C0+2*i (high, low).
#define SUBCHANNEL_3D 0
#define VERTEX_ARRAY_START(i) (0x701 + 4 * (i))
#define VERTEX_ARRAY_LIMIT(i) (0x7C0 + 2 * (i))

#define NUM_BUFFERS 16
#define WORDS_PER_BUFFER 6 // two increasing writes a buffer, each a header and an address (high, low)
#define GUARD 0xDEADBEEFu

typedef struct {
	DkMemBlock mem;
	uint32_t next; // the byte offset the add-mem callback hands out next
	uint32_t calls;
} CmdMem;

static void addMem(void* userData, DkCmdBuf cmdbuf, size_t minReqSize)
{
	CmdMem* m = (CmdMem*)userData;
	m->calls ++;
	dkCmdBufAddMemory(cmdbuf, m->mem, m->next, (uint32_t)minReqSize);
	m->next += 0x1000;
}

// Binding all the vertex buffers when the command memory holds fewer words than they make but more than five a
// buffer: deko3d must ask for new memory instead of writing past the end of the old one.
CHECK(vbo_bind_buffers_reserves_its_words)
{
	CmdMem m = { 0, 0x1000, 0 };
	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, device, 0x4000);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	m.mem = dkMemBlockCreate(&memMaker);
	uint32_t* words = (uint32_t*)dkMemBlockGetCpuAddr(m.mem);
	for (uint32_t i = 0; i < 0x4000 / 4; i ++)
		words[i] = GUARD;

	DkCmdBufMaker cmdbufMaker;
	dkCmdBufMakerDefaults(&cmdbufMaker, device);
	cmdbufMaker.userData = &m;
	cmdbufMaker.cbAddMem = addMem;
	DkCmdBuf own = dkCmdBufCreate(&cmdbufMaker);
	(void)cmdbuf;

	// Room for 4 words less than the buffers make: enough for 5 words a buffer
	const uint32_t room = NUM_BUFFERS * WORDS_PER_BUFFER - 4;
	dkCmdBufAddMemory(own, m.mem, 0, room * 4);

	DkBufExtents buffers[NUM_BUFFERS];
	for (uint32_t i = 0; i < NUM_BUFFERS; i ++)
		buffers[i] = (DkBufExtents){ 0x200000000ull + i * 0x10000, 0x1000 };
	dkCmdBufBindVtxBuffers(own, 0, buffers, NUM_BUFFERS);

	bool ok = true;
	for (uint32_t i = room; i < 0x1000 / 4 && ok; i ++)
		if (words[i] != GUARD)
			{ snprintf(why, whySize, "%u buffers in a chunk of %u words wrote word %u past its end (0x%08x)",
				NUM_BUFFERS, room, i - room, words[i]); ok = false; }
	if (ok && m.calls != 1)
		{ snprintf(why, whySize, "%u buffers in a chunk of %u words asked for memory %u times, wants once",
			NUM_BUFFERS, room, m.calls); ok = false; }

	// The words went to the new chunk whole: decode them like a capture
	if (ok)
	{
		static Capture cap;
		memset(&cap, 0, sizeof(cap));
		cap.numWords = NUM_BUFFERS * WORDS_PER_BUFFER;
		memcpy(cap.words, words + 0x1000 / 4, cap.numWords * 4);
		for (uint32_t i = 0; i < cap.numWords && ok;)
		{
			uint32_t header = cap.words[i++];
			uint32_t method = header & 0x1FFF, subchannel = (header >> 13) & 7, arg = (header >> 16) & 0x1FFF;
			if (header >> 29 != 1 || i + arg > cap.numWords)
				{ snprintf(why, whySize, "word %u, 0x%08x, is not an increasing write that fits", i - 1, header); ok = false; }
			else
				for (uint32_t k = 0; k < arg; k ++)
					cap.writes[cap.numWrites++] = (Write){ subchannel, method + k, cap.words[i++] };
		}
		for (uint32_t b = 0; b < NUM_BUFFERS && ok; b ++)
		{
			uint64_t start = buffers[b].addr, limit = buffers[b].addr + buffers[b].size - 1;
			uint32_t sh, sl, lh, ll;
			if (!lastWrite(&cap, SUBCHANNEL_3D, VERTEX_ARRAY_START(b), &sh) ||
				!lastWrite(&cap, SUBCHANNEL_3D, VERTEX_ARRAY_START(b) + 1, &sl) ||
				!lastWrite(&cap, SUBCHANNEL_3D, VERTEX_ARRAY_LIMIT(b), &lh) ||
				!lastWrite(&cap, SUBCHANNEL_3D, VERTEX_ARRAY_LIMIT(b) + 1, &ll))
				{ snprintf(why, whySize, "buffer %u's start or limit was not written", b); ok = false; }
			else if (sh != (uint32_t)(start >> 32) || sl != (uint32_t)start || lh != (uint32_t)(limit >> 32) ||
				ll != (uint32_t)limit)
				{ snprintf(why, whySize, "buffer %u is 0x%08x%08x to 0x%08x%08x, wants 0x%010llx to 0x%010llx", b,
					sh, sl, lh, ll, (unsigned long long)start, (unsigned long long)limit); ok = false; }
		}
	}

	dkCmdBufDestroy(own);
	dkMemBlockDestroy(m.mem);
	return ok;
}
