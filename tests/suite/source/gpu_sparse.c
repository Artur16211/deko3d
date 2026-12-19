// DkMemBlockFlags_Sparse with dkMemBlockMapPages / dkMemBlockUnmapPages: a 4 page sparse block with one page mapped
// copies out as zeros around the mapped page's data; a fill through another mapped page lands in the memory behind it;
// a fill of an unmapped page goes nowhere; after unmapping, the page reads zeros again.
#include <stdio.h>
#include <string.h>

#include "suite.h"

#define PAGE DK_SPARSE_PAGE_SIZE

static bool allBytes(const uint8_t* p, uint32_t size, uint8_t value, uint32_t* bad)
{
	for (uint32_t i = 0; i < size; i ++)
		if (p[i] != value)
			return *bad = i, false;
	return true;
}

static void copyOut(Gpu* g, DkMemBlock sparse, uint8_t* out, DkGpuAddr outAddr)
{
	memset(out, 0xEE, 4 * PAGE);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
	dkCmdBufCopyBuffer(g->cmdbuf, dkMemBlockGetGpuAddr(sparse), outAddr, 4 * PAGE);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
}

CHECK(gpu_sparse_memory)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	bool ok = true, part;
	uint32_t bad = 0;

	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, g->device, 4 * PAGE);
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Sparse;
	DkMemBlock sparse = dkMemBlockCreate(&memMaker);
	dkMemBlockMakerDefaults(&memMaker, g->device, 2 * PAGE);
	memMaker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
	DkMemBlock phys = dkMemBlockCreate(&memMaker);
	uint8_t* physCpu = dkMemBlockGetCpuAddr(phys);
	for (uint32_t i = 0; i < PAGE; i ++)
		physCpu[i] = (uint8_t)(i * 7 + 3) | 1;
	memset(physCpu + PAGE, 0, PAGE);

	part = dkMemBlockGetCpuAddr(sparse) == NULL && dkMemBlockGetSize(sparse) == 4 * PAGE &&
		dkMemBlockGetGpuAddr(sparse) != DK_GPU_ADDR_INVALID;
	report("sparse_block_has_gpu_addresses_only", part, "CPU address %p, size 0x%x", dkMemBlockGetCpuAddr(sparse),
		dkMemBlockGetSize(sparse));
	ok &= part;

	// sparse page 1 -> memory page 0
	DkResult res = dkMemBlockMapPages(sparse, PAGE, phys, 0, PAGE);
	report("sparse_map_page", res == DkResult_Success, "DkResult %d", res);
	ok &= res == DkResult_Success;

	uint8_t* out = g->cpu + GPU_SCRATCH;
	DkGpuAddr outAddr = g->gpu + GPU_SCRATCH;
	copyOut(g, sparse, out, outAddr);
	part = allBytes(out, PAGE, 0, &bad);
	report("sparse_unmapped_page_reads_zero", part, "byte %u of page 0 is 0x%02x", bad, out[bad]);
	ok &= part;
	part = memcmp(out + PAGE, physCpu, PAGE) == 0;
	report("sparse_mapped_page_reads_memory", part, "page 1 does not read the mapped memory");
	ok &= part;
	part = allBytes(out + 2 * PAGE, 2 * PAGE, 0, &bad);
	report("sparse_pages_after_read_zero", part, "byte %u of pages 2 and 3 is 0x%02x", bad, out[2 * PAGE + bad]);
	ok &= part;

	// sparse page 3 -> memory page 1; fill pages 2 (unmapped) and 3 through the sparse block
	res = dkMemBlockMapPages(sparse, 3 * PAGE, phys, PAGE, PAGE);
	ok &= res == DkResult_Success;
	dkCmdBufFillBuffer(g->cmdbuf, dkMemBlockGetGpuAddr(sparse) + 2 * PAGE, 2 * PAGE, 0x5A5A5A5A);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	part = allBytes(physCpu + PAGE, PAGE, 0x5A, &bad);
	report("sparse_write_reaches_mapped_memory", part, "byte %u of memory page 1 is 0x%02x", bad, physCpu[PAGE + bad]);
	ok &= part;
	copyOut(g, sparse, out, outAddr);
	part = allBytes(out + 2 * PAGE, PAGE, 0, &bad);
	report("sparse_write_to_unmapped_page_dropped", part, "byte %u of page 2 is 0x%02x", bad, out[2 * PAGE + bad]);
	ok &= part;

	// unmap page 1: zeros again, the memory keeps its data
	res = dkMemBlockUnmapPages(sparse, PAGE, PAGE);
	ok &= res == DkResult_Success;
	copyOut(g, sparse, out, outAddr);
	part = allBytes(out + PAGE, PAGE, 0, &bad) && physCpu[0] == 3;
	report("sparse_unmapped_again_reads_zero", part, "byte %u of page 1 is 0x%02x", bad, out[PAGE + bad]);
	ok &= part;

	dkMemBlockDestroy(sparse);
	dkMemBlockDestroy(phys);
	if (!ok)
		snprintf(why, whySize, "a part failed%s", dkQueueIsInErrorState(g->queue) ? " (the queue is in error state)" : "");
	return ok;
}
