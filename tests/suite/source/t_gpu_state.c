#include <stdio.h>

#include "suite.h"

// Words of the coordinate modes, color reduction and multi-draw calls (3D class registers from
// source/maxwell/engine_3d.def: NVB197_SET_DEPTH_MODE, NVB197_SET_WINDOW_ORIGIN,
// NVB197_SET_REDUCE_COLOR_THRESHOLDS_ENABLE, _UNORM8, _FP11, _SRGB8).
#define SUBCHANNEL_3D 0
#define DEPTH_MODE 0x35F
#define WINDOW_ORIGIN 0x4EB
#define REDUCE_ENABLE 0x367
#define REDUCE_UNORM8 0x433
#define REDUCE_FP11 0x43A
#define REDUCE_SRGB8 0x43C

static bool written(const Capture* cap, uint32_t method, uint32_t want, const char* what, char* why, size_t whySize)
{
	uint32_t got;
	if (!lastWrite(cap, SUBCHANNEL_3D, method, &got))
		return snprintf(why, whySize, "%s (method 0x%03x) was not written", what, method), false;
	if (got != want)
		return snprintf(why, whySize, "%s (method 0x%03x) is 0x%x, wants 0x%x", what, method, got, want), false;
	return true;
}

CHECK(coordinate_modes_words)
{
	(void)device;
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufSetCoordinateModes(cmdbuf, DkDeviceFlags_DepthMinusOneToOne | DkDeviceFlags_OriginLowerLeft);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	bool ok = written(&cap, DEPTH_MODE, 0, "depth mode (minus one to one)", why, whySize) &&
		written(&cap, WINDOW_ORIGIN, 0x10, "window origin (FlipY, bit 4)", why, whySize);
	captureBegin(cmdbuf, &cap);
	dkCmdBufSetCoordinateModes(cmdbuf, 0);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	return ok && written(&cap, DEPTH_MODE, 1, "depth mode (zero to one)", why, whySize) &&
		written(&cap, WINDOW_ORIGIN, 0, "window origin", why, whySize);
}

CHECK(color_reduction_words)
{
	(void)device;
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufSetColorReduction(cmdbuf, true);
	dkCmdBufSetColorReductionThresholds(cmdbuf, DkColorReductionFormat_Unorm8, 0x12, 0x34);
	dkCmdBufSetColorReductionThresholds(cmdbuf, DkColorReductionFormat_Fp11, 0xFF, 0xFF); // 6 bit fields
	dkCmdBufSetColorReductionThresholds(cmdbuf, DkColorReductionFormat_Srgb8, 0xAB, 0xCD);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	return written(&cap, REDUCE_ENABLE, 1, "color reduction enable", why, whySize) &&
		written(&cap, REDUCE_UNORM8, 0x340012, "unorm8 thresholds", why, whySize) &&
		written(&cap, REDUCE_FP11, 0x3F003F, "fp11 thresholds", why, whySize) &&
		written(&cap, REDUCE_SRGB8, 0xCD00AB, "srgb8 thresholds", why, whySize);
}

CHECK(multi_draw_indirect_count_words)
{
	(void)device;
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufDrawIndirectCount(cmdbuf, DkPrimitive_Triangles, 0x100000, 32, 0x200000, 7);
	uint32_t numWords = dkCmdBufEndCaptureCmds(cmdbuf);
	// SelectDriverConstbuf (one inline word), then the macro call: header (count 4 + 7*8), prim, max, extra words
	if (numWords < 5)
		return snprintf(why, whySize, "%u words", numWords), false;
	uint32_t header = cap.words[1];
	uint32_t count = (header >> 16) & 0x1FFF, mode = header >> 29;
	if (mode != 5 || count != 4 + 7 * 8)
		return snprintf(why, whySize, "macro header 0x%08x: mode %u count %u, wants 5 and %u", header, mode, count, 4 + 7 * 8), false;
	if (cap.words[2] != DkPrimitive_Triangles || cap.words[3] != 7 || cap.words[4] != 4)
		return snprintf(why, whySize, "parameters %u %u %u, wants %u 7 4", cap.words[2], cap.words[3], cap.words[4],
			DkPrimitive_Triangles), false;
	return true;
}
