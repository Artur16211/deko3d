// Many small submissions in a row: each dkQueueFlush is one kickoff, and the kernel's ring of entries fills when the
// GPU falls behind. A kickoff the kernel refuses as busy is asked again; the time of the slowest flush shows how long
// such a wait takes (libnx slept 100 ms before asking again).
#include <stdio.h>
#include <switch.h>

#include "suite.h"

CHECK(gpu_flood_kickoffs)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	enum { Flushes = 12000 };
	// one command list, submitted again and again: 1 MiB filled by the GPU, so the GPU falls behind the submissions
	// and the kernel's ring of entries fills up
	dkCmdBufFillBuffer(g->cmdbuf, g->gpu + GPU_SCRATCH, 1u << 20, 0x12345678u);
	DkCmdList list = dkCmdBufFinishList(g->cmdbuf);
	u64 worst = 0;
	const u64 start = armGetSystemTick();
	for (int k = 0; k < Flushes; k ++)
	{
		const u64 t0 = armGetSystemTick();
		dkQueueSubmitCommands(g->queue, list);
		dkQueueFlush(g->queue);
		const u64 t = armGetSystemTick() - t0;
		if (t > worst)
			worst = t;
	}
	dkQueueWaitIdle(g->queue);
	const u64 total = armGetSystemTick() - start;
	dkCmdBufClear(g->cmdbuf);
	dkCmdBufAddMemory(g->cmdbuf, g->data, 0, GPU_CMD_SIZE);
	const double worstMs = (double)armTicksToNs(worst) / 1e6, totalMs = (double)armTicksToNs(total) / 1e6;
	const bool ok = !dkQueueIsInErrorState(g->queue) && worstMs < 1000.0;
	info("flood_kickoffs: %d flushes in %.1f ms, slowest %.3f ms", Flushes, totalMs, worstMs);
	report("flood_kickoffs", ok, "%d flushes in %.1f ms, slowest %.3f ms", Flushes, totalMs, worstMs);
	if (!ok)
		snprintf(why, whySize, "slowest flush %.3f ms", worstMs);
	return ok;
}
