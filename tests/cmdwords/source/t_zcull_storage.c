#include <stdio.h>

#include "cmdwords.h"

// The 3D class's Zcull storage registers (source/maxwell/engine_3d.def; NVB197_SET_ZCULL_STORAGE_A to D,
// NVB197_STORE_ZCULL, NVB197_LOAD_ZCULL, NVB197_ZCULL_SYNC).
#define SUBCHANNEL_3D 0
#define STORAGE_ADDR_HIGH 0x1FA
#define STORAGE_ADDR_LOW 0x1FB
#define STORAGE_LIMIT_HIGH 0x1FC
#define STORAGE_LIMIT_LOW 0x1FD
#define STORE_ZCULL 0x519
#define LOAD_ZCULL 0x540
#define ZCULL_SYNC 0x65E

static bool written(const Capture* cap, uint32_t method, uint32_t want, const char* what, char* why, size_t whySize)
{
	uint32_t got;
	if (!lastWrite(cap, SUBCHANNEL_3D, method, &got))
		return snprintf(why, whySize, "%s (method 0x%03x) was not written", what, method), false;
	if (got != want)
		return snprintf(why, whySize, "%s (method 0x%03x) is 0x%x, wants 0x%x", what, method, got, want), false;
	return true;
}

static bool storageRange(const Capture* cap, char* why, size_t whySize)
{
	// 0x1000 bytes at 0x123456700: limit is the last byte
	return written(cap, STORAGE_ADDR_HIGH, 0x1, "storage address high", why, whySize) &&
		written(cap, STORAGE_ADDR_LOW, 0x23456700u, "storage address low", why, whySize) &&
		written(cap, STORAGE_LIMIT_HIGH, 0x1, "storage limit high", why, whySize) &&
		written(cap, STORAGE_LIMIT_LOW, 0x234576FFu, "storage limit low", why, whySize);
}

CHECK(zcull_save_words)
{
	(void)device;
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufSaveZcull(cmdbuf, 0x123456700ull, 0x1000);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	uint32_t v;
	if (lastWrite(&cap, SUBCHANNEL_3D, LOAD_ZCULL, &v))
		return snprintf(why, whySize, "saving wrote LOAD_ZCULL"), false;
	return storageRange(&cap, why, whySize) && written(&cap, ZCULL_SYNC, 0, "Zcull sync", why, whySize) &&
		written(&cap, STORE_ZCULL, 0, "store Zcull", why, whySize);
}

CHECK(zcull_restore_words)
{
	(void)device;
	static Capture cap;
	captureBegin(cmdbuf, &cap);
	dkCmdBufRestoreZcull(cmdbuf, 0x123456700ull, 0x1000);
	if (!captureEnd(cmdbuf, &cap, why, whySize))
		return false;
	uint32_t v;
	if (lastWrite(&cap, SUBCHANNEL_3D, STORE_ZCULL, &v))
		return snprintf(why, whySize, "restoring wrote STORE_ZCULL"), false;
	return storageRange(&cap, why, whySize) && written(&cap, LOAD_ZCULL, 0, "load Zcull", why, whySize);
}
