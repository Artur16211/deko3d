#include <stdio.h>

#include "cmdwords.h"

// The copy class's registers (source/maxwell/engine_copy.def), on the subchannel deko3d binds it to
// (source/maxwell/helpers.h).
#define SUBCHANNEL_COPY 4
#define LAUNCH_DMA 0x0c0
#define OFFSET_OUT_HIGH 0x102
#define OFFSET_OUT_LOW 0x103
#define PITCH_OUT 0x105
#define LINE_LENGTH_IN 0x106
#define LINE_COUNT 0x107
#define REMAP_CONST_A 0x1c0
#define REMAP_COMPONENTS 0x1c2

static bool expect(const Capture* cap, uint32_t method, uint32_t want, const char* what, char* why, size_t whySize)
{
	uint32_t got;
	if (!lastWrite(cap, SUBCHANNEL_COPY, method, &got))
		return snprintf(why, whySize, "%s (method 0x%03x) was not written", what, method), false;
	if (got != want)
		return snprintf(why, whySize, "%s (method 0x%03x) is 0x%x, wants 0x%x", what, method, got, want), false;
	return true;
}

// 1000 words: one pitch line of 1000 four-byte elements, all the constant
CHECK(fill_buffer_one_line)
{
	(void)device;
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufFillBuffer(cmdbuf, 0x123456000ull, 4000, 0xCAFEF00Du);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	// DstX = RemapConst[0] (4), DstY = RemapConst[1] (5), DstZ/DstW = no write (6), four-byte components, one each
	uint32_t comps = 4 | 5 << 4 | 6 << 8 | 6 << 12 | 3 << 16;
	// non-pipelined, flush, multi-line, remap, source and destination pitch
	uint32_t launch = 2 | 1 << 2 | 1 << 7 | 1 << 8 | 1 << 9 | 1 << 10;
	return expect(&cap, REMAP_CONST_A, 0xCAFEF00Du, "remap constant A", why, whySize) &&
		expect(&cap, REMAP_COMPONENTS, comps, "remap components", why, whySize) &&
		expect(&cap, OFFSET_OUT_HIGH, 0x1, "destination high", why, whySize) &&
		expect(&cap, OFFSET_OUT_LOW, 0x23456000u, "destination low", why, whySize) &&
		expect(&cap, PITCH_OUT, 4000, "destination pitch", why, whySize) &&
		expect(&cap, LINE_LENGTH_IN, 1000, "line length", why, whySize) &&
		expect(&cap, LINE_COUNT, 1, "line count", why, whySize) &&
		expect(&cap, LAUNCH_DMA, launch, "launch", why, whySize);
}

// 0x8000 * 3 + 5 words: three lines of 0x8000, then a line of 5 after them
CHECK(fill_buffer_lines_and_rest)
{
	(void)device;
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufFillBuffer(cmdbuf, 0x200000000ull, (0x8000 * 3 + 5) * 4, 7);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	// the last DMA is the rest
	return expect(&cap, OFFSET_OUT_LOW, 0x8000 * 3 * 4, "rest's destination low", why, whySize) &&
		expect(&cap, LINE_LENGTH_IN, 5, "rest's line length", why, whySize) &&
		expect(&cap, LINE_COUNT, 1, "rest's line count", why, whySize);
}
