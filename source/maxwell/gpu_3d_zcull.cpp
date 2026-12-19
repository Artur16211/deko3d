#include "../dk_device.h"
#include "../dk_image.h"
#include "../cmdbuf_writer.h"
#include "image_formats.h"

#include "engine_3d.h"

using namespace dk::detail;
using namespace maxwell;

void Device::calcZcullStorageInfo(ZcullStorageInfo& out, uint32_t width, uint32_t height, uint32_t depth, DkImageFormat format, DkMsMode msMode)
{
	const nvioctl_zcull_info& zcullInfo = *getGpuInfo().zcullInfo;

	// Note: Old official software would select a different Zcull format for depth targets
	// having stencil components. In more recent official software, this special Zcull stencil
	// mode must be manually enabled with a flag coming from the image. Presumably this was
	// done as most users won't actually want to spend Zcull resources on storing stencil data.
	// TODO: add and implement a flag to do just that
	//FormatTraits const& traits = formatTraits[format];
	//out.zetaType = traits.stencilBits ? 1 : 2;
	out.zetaType = 2;

	out.width  = (width  + zcullInfo.width_align_pixels - 1)  / zcullInfo.width_align_pixels  * zcullInfo.width_align_pixels;
	out.height = (height + zcullInfo.height_align_pixels - 1) / zcullInfo.height_align_pixels * zcullInfo.height_align_pixels;
	out.depth  = depth;

	out.layerSize = (out.width * out.height + zcullInfo.pixel_squares_by_aliquots - 1) / zcullInfo.pixel_squares_by_aliquots;
	out.imageSize = out.layerSize * out.depth;
	out.totalSize = zcullInfo.region_header_size + out.imageSize * zcullInfo.region_byte_multiplier + zcullInfo.subregion_header_size;
}

uint32_t dkImageGetZcullStorageSize(DkImage const* obj)
{
	DK_ENTRYPOINT(obj->m_memBlock);
	ZcullStorageInfo zinfo;
	obj->m_memBlock->getDevice()->calcZcullStorageInfo(zinfo,
		obj->m_dimensions[0], obj->m_dimensions[1], obj->m_hasLayers ? obj->m_dimensions[2] : 1,
		(DkImageFormat)obj->m_format, (DkMsMode)obj->m_numSamplesLog2);
	return zinfo.totalSize;
}

namespace
{
	void zcullStorageOp(DkCmdBuf obj, DkGpuAddr addr, uint32_t size, bool store)
	{
		DK_DEBUG_BAD_INPUT(addr == DK_GPU_ADDR_INVALID || !size, "invalid storage");
		DK_DEBUG_DATA_ALIGN(addr, DK_ZCULL_STORAGE_ALIGNMENT);
		CmdBufWriter w{obj};
		w.reserve(5 + 1 + 1);
		w << Cmd(3D, ZcullStorageAddr{}, Iova(addr), Iova(addr + size - 1));
		if (store)
		{
			w << CmdInline(3D, ZcullSync{}, 0);
			w << CmdInline(3D, StoreZcull{}, 0);
		}
		else
			w << CmdInline(3D, LoadZcull{}, 0);
	}
}

void dkCmdBufSaveZcull(DkCmdBuf obj, DkGpuAddr addr, uint32_t size)
{
	DK_ENTRYPOINT(obj);
	zcullStorageOp(obj, addr, size, true);
}

void dkCmdBufRestoreZcull(DkCmdBuf obj, DkGpuAddr addr, uint32_t size)
{
	DK_ENTRYPOINT(obj);
	zcullStorageOp(obj, addr, size, false);
}
