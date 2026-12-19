// dkCmdBufDrawIndirectCount / dkCmdBufDrawIndexedIndirectCount: point draws with rasterization off run
// shaders/count.vert, which counts its invocations and adds up gl_BaseVertex and gl_BaseInstance. The sums must be
// those of the entries below the GPU's draw count (and maxDrawCount), with entries of any stride; after the multi-draw
// a plain draw must see both back at 0.
#include <stdio.h>
#include <string.h>

#include "suite.h"
#include "shaders.h"

typedef struct {
	uint32_t count, sumBaseVertex, sumBaseInstance, sumInstanceId;
} Acc;

static const uint32_t ACC_OFF = GPU_SCRATCH, COUNT_OFF = GPU_SCRATCH + 0x100, IDX_OFF = GPU_SCRATCH + 0x1000,
	ENTRIES_OFF = GPU_SCRATCH + 0x2000;

static void bindCounting(Gpu* g)
{
	gpuBindRect(false, false, false, DkCompareOp_Always); // fragment shader and the other state
	DkShader const* shaders[] = { gpuShader(count_vert_dksh, count_vert_dksh_size) };
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Vertex, shaders, 1);
	DkRasterizerState rast;
	dkRasterizerStateDefaults(&rast);
	rast.rasterizerEnable = 0;
	dkCmdBufBindRasterizerState(g->cmdbuf, &rast);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Vertex, 0, g->gpu + ACC_OFF, sizeof(Acc));
}

static Acc run(Gpu* g, bool indexed, uint32_t count, uint32_t maxDrawCount, uint32_t stride, bool plainDrawAfter)
{
	Acc* acc = (Acc*)(g->cpu + ACC_OFF);
	memset(acc, 0, sizeof(*acc));
	*(uint32_t*)(g->cpu + COUNT_OFF) = count;
	bindCounting(g);
	if (indexed)
	{
		dkCmdBufBindIdxBuffer(g->cmdbuf, DkIdxFormat_Uint32, g->gpu + IDX_OFF);
		dkCmdBufDrawIndexedIndirectCount(g->cmdbuf, DkPrimitive_Points, g->gpu + ENTRIES_OFF, stride, g->gpu + COUNT_OFF, maxDrawCount);
	}
	else
		dkCmdBufDrawIndirectCount(g->cmdbuf, DkPrimitive_Points, g->gpu + ENTRIES_OFF, stride, g->gpu + COUNT_OFF, maxDrawCount);
	if (plainDrawAfter)
		dkCmdBufDraw(g->cmdbuf, DkPrimitive_Points, 2, 1, 0, 0);
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	return *acc;
}

static bool expect(const char* name, Acc got, uint32_t count, uint32_t sumBaseVertex, uint32_t sumBaseInstance)
{
	bool ok = got.count == count && got.sumBaseVertex == sumBaseVertex && got.sumBaseInstance == sumBaseInstance;
	report(name, ok, "%u invocations, gl_BaseVertex sum %u, gl_BaseInstance sum %u (gl_InstanceID sum %u); wants %u, %u, %u",
		got.count, got.sumBaseVertex, got.sumBaseInstance, got.sumInstanceId, count, sumBaseVertex, sumBaseInstance);
	return ok;
}

CHECK(gpu_multi_draw_indirect_count)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();
	bool ok = true;

	// For comparison: deko3d's plain instanced draw, 3 points x 2 instances from instance 5
	{
		Acc* acc = (Acc*)(g->cpu + ACC_OFF);
		memset(acc, 0, sizeof(*acc));
		bindCounting(g);
		dkCmdBufDraw(g->cmdbuf, DkPrimitive_Points, 3, 2, 0, 5);
		dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
		gpuSubmit();
		ok &= expect("multi_draw_reference_plain_instanced_draw", *acc, 6, 0, 30);
	}

	// Non-indexed entries, 6 words apart: vertex count, instance count, first vertex, first instance, 2 extra words
	static const uint32_t arrays[5][6] = {
		{ 3, 2, 0, 5, 0xDEAD, 0xBEEF },
		{ 4, 1, 10, 0, 0xDEAD, 0xBEEF },
		{ 2, 3, 7, 2, 0xDEAD, 0xBEEF },
		{ 100, 100, 0, 9, 0xDEAD, 0xBEEF },
		{ 50, 1, 0, 1, 0xDEAD, 0xBEEF },
	};
	memcpy(g->cpu + ENTRIES_OFF, arrays, sizeof(arrays));
	ok &= expect("multi_draw_count_below_max", run(g, false, 3, 5, 24, false), 16, 0, 42);
	ok &= expect("multi_draw_count_above_max", run(g, false, 9, 2, 24, false), 10, 0, 30);
	ok &= expect("multi_draw_count_zero", run(g, false, 0, 5, 24, false), 0, 0, 0);

	// Indexed entries, packed (5 words): index count, instance count, first index, vertex offset, first instance
	uint32_t* idx = (uint32_t*)(g->cpu + IDX_OFF);
	for (uint32_t i = 0; i < 64; i ++)
		idx[i] = i;
	static const uint32_t elements[3][5] = {
		{ 4, 2, 0, 3, 1 },
		{ 5, 1, 8, 7, 0 },
		{ 60, 50, 0, 1, 1 },
	};
	memcpy(g->cpu + ENTRIES_OFF, elements, sizeof(elements));
	ok &= expect("multi_draw_indexed_count_below_max", run(g, true, 2, 3, 20, false), 13, 59, 8);
	ok &= expect("multi_draw_indexed_then_plain_draw_bases_reset", run(g, true, 2, 3, 20, true), 15, 59, 8);

	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
