// CPU-cached memory written by the CPU and read by the GPU: dkMemBlockCleanCpuCache writes the lines back (the GPU
// copies the right words) and keeps them; its time against dkMemBlockFlushCpuCache on the same range.
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "suite.h"

CHECK(gpu_clean_cpu_cache)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	enum { Size = 4u << 20 };
	DkMemBlockMaker mm;
	dkMemBlockMakerDefaults(&mm, g->device, Size);
	mm.flags = DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached;
	DkMemBlock mem = dkMemBlockCreate(&mm);
	uint32_t* cpu = (uint32_t*)dkMemBlockGetCpuAddr(mem);

	// time both on a small range whose lines are dirty (one constant buffer's worth, written every frame), and the
	// CPU reading it again after
	enum { Small = 64u << 10 };
	volatile uint32_t sink = 0;
	u64 flush = 0, clean = 0, flushRead = 0, cleanRead = 0;
	for (int round = 0; round < 64; round ++)
	{
		memset(cpu, round, Small);
		u64 t0 = armGetSystemTick();
		dkMemBlockFlushCpuCache(mem, 0, Small);
		u64 t1 = armGetSystemTick();
		for (uint32_t k = 0; k < Small / 4; k += 16) sink += cpu[k];
		u64 t2 = armGetSystemTick();
		flush += t1 - t0; flushRead += t2 - t1;
		memset(cpu, round + 1, Small);
		t0 = armGetSystemTick();
		dkMemBlockCleanCpuCache(mem, 0, Small);
		t1 = armGetSystemTick();
		for (uint32_t k = 0; k < Small / 4; k += 16) sink += cpu[k];
		t2 = armGetSystemTick();
		clean += t1 - t0; cleanRead += t2 - t1;
	}
	(void)sink;
	info("cpu cache 64 KiB x64: flush %.1f us + read %.1f us, clean %.1f us + read %.1f us",
		(double)armTicksToNs(flush) / 64e3, (double)armTicksToNs(flushRead) / 64e3,
		(double)armTicksToNs(clean) / 64e3, (double)armTicksToNs(cleanRead) / 64e3);

	// the GPU must see what the CPU wrote, after a clean alone
	for (uint32_t k = 0; k < 4096; k ++)
		cpu[k] = 0xA5000000u + k;
	dkMemBlockCleanCpuCache(mem, 0, 4096 * 4);
	const uint32_t outOff = GPU_SCRATCH;
	memset(g->cpu + outOff, 0, 4096 * 4);
	dkCmdBufCopyBuffer(g->cmdbuf, dkMemBlockGetGpuAddr(mem), g->gpu + outOff, 4096 * 4);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	const uint32_t* out = (const uint32_t*)(g->cpu + outOff);
	int bad = 0;
	for (uint32_t k = 0; k < 4096; k ++)
		bad += out[k] != 0xA5000000u + k || cpu[k] != 0xA5000000u + k;
	dkMemBlockDestroy(mem);
	report("clean_cpu_cache_gpu_reads", bad == 0, "%d of 4096 words wrong", bad);
	if (bad)
		snprintf(why, whySize, "%d words wrong", bad);
	return bad == 0;
}
