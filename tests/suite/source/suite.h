#pragma once
// deko3d_test's checks: each t_*.c (command words, recorded in capture mode) and gpu_*.c (run on the GPU) registers
// its checks with CHECK, and main.c runs them in the order of their names.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <deko3d.h>

#define MAX_WORDS 4096
#define MAX_WRITES 4096

// One register write the words make: the method's subchannel, its index in words and the value.
typedef struct {
	uint32_t subchannel, method, value;
} Write;

typedef struct {
	uint32_t words[MAX_WORDS];
	uint32_t numWords;
	Write writes[MAX_WRITES];
	uint32_t numWrites;
} Capture;

typedef struct Check {
	const char* name;
	bool (*run)(DkDevice device, DkCmdBuf cmdbuf, char* why, size_t whySize);
	struct Check* next;
} Check;

void registerCheck(Check* check);

#define CHECK(fn) \
	static bool fn(DkDevice device, DkCmdBuf cmdbuf, char* why, size_t whySize); \
	static Check fn##_check = { #fn, fn, 0 }; \
	__attribute__((constructor)) static void fn##_register(void) { registerCheck(&fn##_check); } \
	static bool fn(DkDevice device, DkCmdBuf cmdbuf, char* why, size_t whySize)

// Starts capturing @p cmdbuf's words into @p cap.
void captureBegin(DkCmdBuf cmdbuf, Capture* cap);

// Ends the capture and decodes its words into register writes (increasing, non-increasing, inline and
// increase-once headers). False with a sentence in @p why when a header is none of these or runs past the words.
bool captureEnd(DkCmdBuf cmdbuf, Capture* cap, char* why, size_t whySize);

// The last value written to @p method of @p subchannel, or false when none was.
bool lastWrite(const Capture* cap, uint32_t subchannel, uint32_t method, uint32_t* value);

// The device (the debug library) reports its errors to the harness (DkDeviceMaker::cbDebug), which ends the check
// that made one: how many it reported, and the last one's words.
uint32_t errorCount(void);
const char* lastError(void);

// The device's allocations (DkDeviceMaker::cbAlloc and cbFree) not freed yet.
int32_t liveAllocations(void);

// One more result line from inside a check (counted in the summary next to the checks' own lines).
void report(const char* name, bool ok, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
// One "INFO ..." line of the log (measurements that are not checks)
void info(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// The GPU checks share one queue (graphics and compute), one command buffer and one CPU-visible block: its first
// GPU_CMD_SIZE bytes are the command buffer's memory, the rest, from GPU_SCRATCH, is the checks' own.
#define GPU_DATA_SIZE (16u << 20)
#define GPU_CMD_SIZE 0x40000u
#define GPU_SCRATCH GPU_CMD_SIZE
typedef struct {
	DkDevice device;
	DkQueue queue;
	DkCmdBuf cmdbuf;
	DkMemBlock data; // CPU uncached, GPU cached
	uint8_t* cpu;
	DkGpuAddr gpu;
	DkMemBlock code;
	uint32_t codeUsed;
} Gpu;

// The shared objects, made on first use.
Gpu* gpu(void);

// Submits the command buffer, waits for the queue and starts recording again.
void gpuSubmit(void);

// The shader of a DKSH, loaded into the shared code block on first use (again after the GPU objects are remade).
DkShader const* gpuShader(const void* dksh, uint32_t size);

// Draw helpers (gpu_common.c): shaders/rect.vert with shaders/white.frag (white) or shaders/empty.frag (no color),
// no culling, the given depth state; and a rectangle from (x0, y0) to (x1, y1) in clip space at depth z.
#define GPU_RECT_UBO (GPU_DATA_SIZE - 0x1000)
void gpuBindRect(bool white, bool depthTest, bool depthWrite, DkCompareOp depthOp);
void gpuViewport(uint32_t width, uint32_t height);
void gpuRect(float x0, float y0, float x1, float y1, float z);
