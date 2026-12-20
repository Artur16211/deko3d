// Vertex programs marked as reading no draw parameters (DKSH program flag NoDrawParameters, set by a uam that knows
// it): their draws skip updating gl_BaseVertex/gl_BaseInstance in the driver constbuf. Each draw kind must give the
// same results with the flag as with the same program with the flag cleared, and a program that reads them, bound
// afterwards, must see the right values.
#include <stdio.h>
#include <string.h>

#include "suite.h"
#include "shaders.h"

typedef struct {
	uint32_t count, a, b, sumInstanceId;
} Acc;

static const uint32_t ACC_OFF = GPU_SCRATCH, COUNT_OFF = GPU_SCRATCH + 0x100, IDX_OFF = GPU_SCRATCH + 0x1000,
	ENTRIES_OFF = GPU_SCRATCH + 0x2000;

#define PROGRAM_FLAG_NO_DRAW_PARAMETERS 1u

static uint32_t* programFlags(void* dksh)
{
	uint32_t programsOff = ((uint32_t*)dksh)[4];
	return (uint32_t*)((uint8_t*)dksh + programsOff + 60);
}

static void bindCounting(Gpu* g, DkShader const* vs)
{
	gpuBindRect(false, false, false, DkCompareOp_Always);
	dkCmdBufBindShaders(g->cmdbuf, DkStageFlag_Vertex, &vs, 1);
	DkRasterizerState rast;
	dkRasterizerStateDefaults(&rast);
	rast.rasterizerEnable = 0;
	dkCmdBufBindRasterizerState(g->cmdbuf, &rast);
	dkCmdBufBindStorageBuffer(g->cmdbuf, DkStage_Vertex, 0, g->gpu + ACC_OFF, sizeof(Acc));
}

enum { KIND_DRAW, KIND_DRAW_INDEXED, KIND_MULTI, KIND_MULTI_INDEXED, NUM_KINDS };
static const char* const s_kindNames[] = { "draw", "draw_indexed", "multi_draw", "multi_draw_indexed" };

// Runs one draw kind with vs, then (when after is set) a plain draw and an indexed draw with after, which reads the
// draw parameters; returns both accumulations
static void run(Gpu* g, DkShader const* vs, int kind, DkShader const* after, Acc* got, Acc* gotAfter)
{
	Acc* acc = (Acc*)(g->cpu + ACC_OFF);
	memset(acc, 0, sizeof(*acc));
	bindCounting(g, vs);
	dkCmdBufBindIdxBuffer(g->cmdbuf, DkIdxFormat_Uint32, g->gpu + IDX_OFF);
	switch (kind)
	{
		case KIND_DRAW: dkCmdBufDraw(g->cmdbuf, DkPrimitive_Points, 3, 2, 4, 5); break;
		case KIND_DRAW_INDEXED: dkCmdBufDrawIndexed(g->cmdbuf, DkPrimitive_Points, 4, 2, 2, 3, 6); break;
		case KIND_MULTI:
			dkCmdBufDrawIndirectCount(g->cmdbuf, DkPrimitive_Points, g->gpu + ENTRIES_OFF, 16, g->gpu + COUNT_OFF, 4);
			break;
		case KIND_MULTI_INDEXED:
			dkCmdBufDrawIndexedIndirectCount(g->cmdbuf, DkPrimitive_Points, g->gpu + ENTRIES_OFF + 0x100, 20,
				g->gpu + COUNT_OFF, 4);
			break;
	}
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	*got = *acc;
	if (!after)
		return;
	memset(acc, 0, sizeof(*acc));
	bindCounting(g, after);
	dkCmdBufBindIdxBuffer(g->cmdbuf, DkIdxFormat_Uint32, g->gpu + IDX_OFF);
	dkCmdBufDraw(g->cmdbuf, DkPrimitive_Points, 2, 1, 0, 0);            // bases 0
	dkCmdBufDrawIndexed(g->cmdbuf, DkPrimitive_Points, 3, 1, 0, 10, 20); // base vertex 10, base instance 20
	dkCmdBufBarrier(g->cmdbuf, DkBarrier_Full, 0);
	gpuSubmit();
	*gotAfter = *acc;
}

CHECK(gpu_draw_params_skip)
{
	(void)device; (void)cmdbuf;
	Gpu* g = gpu();

	// The same program with and without the flag
	// (a static copy: the harness caches shaders by address)
	static uint8_t cleared[0x2000] __attribute__((aligned(256)));
	uint32_t size = countplain_vert_dksh_size;
	if (size > sizeof(cleared))
	{
		snprintf(why, whySize, "shader too big for the copy");
		return false;
	}
	memcpy(cleared, countplain_vert_dksh, size);
	bool flagged = (*programFlags((void*)countplain_vert_dksh) & PROGRAM_FLAG_NO_DRAW_PARAMETERS) != 0;
	bool readerFlagged = (*programFlags((void*)count_vert_dksh) & PROGRAM_FLAG_NO_DRAW_PARAMETERS) != 0;
	*programFlags(cleared) &= ~PROGRAM_FLAG_NO_DRAW_PARAMETERS;
	report("draw_params_flag_set_by_compiler", flagged, flagged ? NULL : "build the shaders with a uam that sets it");
	report("draw_params_flag_not_on_a_reader", !readerFlagged, NULL);
	bool ok = flagged && !readerFlagged;

	DkShader const* withFlag = gpuShader(countplain_vert_dksh, size);
	DkShader const* withoutFlag = gpuShader(cleared, size);
	DkShader const* reader = gpuShader(count_vert_dksh, count_vert_dksh_size);

	uint32_t* idx = (uint32_t*)(g->cpu + IDX_OFF);
	for (uint32_t i = 0; i < 64; i ++)
		idx[i] = i;
	static const uint32_t arrays[4][4] = { { 3, 2, 0, 5 }, { 4, 1, 10, 0 }, { 2, 3, 7, 2 }, { 9, 9, 0, 9 } };
	static const uint32_t elements[4][5] = { { 4, 2, 0, 3, 1 }, { 5, 1, 8, 7, 0 }, { 2, 2, 1, 0, 4 }, { 9, 9, 0, 9, 9 } };
	memcpy(g->cpu + ENTRIES_OFF, arrays, sizeof(arrays));
	memcpy(g->cpu + ENTRIES_OFF + 0x100, elements, sizeof(elements));
	*(uint32_t*)(g->cpu + COUNT_OFF) = 3;

	for (int kind = 0; kind < NUM_KINDS; kind ++)
	{
		Acc a, b, after, unused;
		run(g, withoutFlag, kind, NULL, &a, &unused);
		run(g, withFlag, kind, reader, &b, &after);
		char name[96];
		bool same = memcmp(&a, &b, sizeof(a)) == 0 && a.count != 0;
		snprintf(name, sizeof(name), "draw_params_%s_same_with_flag", s_kindNames[kind]);
		report(name, same, "%u invocations, gl_VertexID sum %u, gl_InstanceID sum %u; without the flag %u, %u, %u",
			b.count, b.a, b.sumInstanceId, a.count, a.a, a.sumInstanceId);
		// after: 2 + 3 invocations; gl_BaseVertex sum 3*10, gl_BaseInstance sum 3*20
		bool right = after.count == 5 && after.a == 30 && after.b == 60;
		snprintf(name, sizeof(name), "draw_params_%s_then_reader_sees_right_bases", s_kindNames[kind]);
		report(name, right, "%u invocations, gl_BaseVertex sum %u, gl_BaseInstance sum %u; wants 5, 30, 60",
			after.count, after.a, after.b);
		ok &= same && right;
	}
	if (!ok)
		snprintf(why, whySize, "a part failed");
	return ok;
}
