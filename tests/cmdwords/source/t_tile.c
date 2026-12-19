#include <stdio.h>
#include <string.h>

#include "cmdwords.h"

// A one-level 2D image of @p format, @p w x @p h: its size, and the tile height (log2 of gobs) its texture
// descriptor gives the GPU (TIC word 3, bits 3 to 5, source/maxwell/texture_image_control_block.h).
static void layoutOf(DkDevice device, DkImageFormat format, uint32_t w, uint32_t h, uint64_t* size, uint32_t* tileH)
{
	DkImageLayoutMaker maker;
	dkImageLayoutMakerDefaults(&maker, device);
	maker.type = DkImageType_2D;
	maker.format = format;
	maker.dimensions[0] = w;
	maker.dimensions[1] = h;
	DkImageLayout layout;
	dkImageLayoutInitialize(&layout, &maker);
	*size = dkImageLayoutGetSize(&layout);

	DkMemBlockMaker memMaker;
	dkMemBlockMakerDefaults(&memMaker, device, (uint32_t)((*size + DK_MEMBLOCK_ALIGNMENT - 1) & ~(uint64_t)(DK_MEMBLOCK_ALIGNMENT - 1)));
	memMaker.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
	DkMemBlock mem = dkMemBlockCreate(&memMaker);
	DkImage image;
	dkImageInitialize(&image, &layout, mem, 0);
	DkImageView view;
	dkImageViewDefaults(&view, &image);
	DkImageDescriptor desc;
	dkImageDescriptorInitialize(&desc, &view, false, false);
	uint32_t words[8];
	memcpy(words, &desc, sizeof(words));
	*tileH = (words[3] >> 3) & 7;
	dkMemBlockDestroy(mem);
}

// Every 2D image is as big as level 0 laid out with the tile height its descriptor gives the GPU: when the layout
// shrinks level 0's tile but the descriptor does not, the GPU's level 0 runs into level 1 (images 6 to 8 rows of
// blocks tall, such as 24 to 32 pixel BC1 textures).
CHECK(tile_height_level0_fits_layout)
{
	static const struct { DkImageFormat format; uint32_t blockH, widthBytes; } formats[] = {
		{ DkImageFormat_RGBA8_Unorm, 1, 64 * 4 },
		{ DkImageFormat_RGBA_BC1, 4, 16 * 8 },
	};
	for (uint32_t f = 0; f < sizeof(formats) / sizeof(formats[0]); f ++)
		for (uint32_t h = 1; h <= 96; h ++)
		{
			uint64_t size;
			uint32_t tileH;
			layoutOf(device, formats[f].format, 64, h, &size, &tileH);
			uint32_t rows = (h + formats[f].blockH - 1) / formats[f].blockH;
			uint32_t tileRows = 8u << tileH;
			uint64_t gpuSize = (uint64_t)((formats[f].widthBytes + 63) / 64) * ((rows + tileRows - 1) / tileRows) * (512u << tileH);
			if (gpuSize > size)
				return snprintf(why, whySize, "format %u, 64x%u (%u rows): the descriptor's tile is %u gobs, which "
					"makes level 0 0x%llx bytes, and the layout is 0x%llx", (unsigned)formats[f].format, h, rows,
					1u << tileH, (unsigned long long)gpuSize, (unsigned long long)size), false;
		}
	(void)cmdbuf;
	return true;
}
