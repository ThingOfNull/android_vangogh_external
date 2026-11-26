/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2021, Google Inc.
 *
 * Allocate FrameBuffer using a dma-buf heap
 */

#include <memory>
#include <vector>

#include <libcamera/base/log.h>
#include <libcamera/base/shared_fd.h>
#include <libcamera/base/unique_fd.h>

#include "libcamera/internal/dma_buf_allocator.h"
#include "libcamera/internal/formats.h"

#include <hardware/camera3.h>
#include <hardware/hardware.h>

#include "../camera_device.h"
#include "../frame_buffer_allocator.h"
#include "../hal_framebuffer.h"

using namespace libcamera;

LOG_DECLARE_CATEGORY(HAL)

/*
 * The legacy gralloc0 alloc_device_t API is not usable on this platform (only
 * a gralloc4 module is present and gralloc_open() with GPU0 fails with
 * -EINVAL), so internal frames are allocated from the kernel dma-buf system
 * heap instead. The buffers are contiguous and share a single dmabuf across all
 * planes, which is the layout the software ISP and post processors expect.
 */

class PlatformFrameBufferAllocator::Private : public Extensible::Private
{
	LIBCAMERA_DECLARE_PUBLIC(PlatformFrameBufferAllocator)

public:
	Private([[maybe_unused]] CameraDevice *const cameraDevice)
		: cameraDevice_(cameraDevice)
	{
	}

	std::unique_ptr<HALFrameBuffer>
	allocate(int halPixelFormat, const libcamera::Size &size, uint32_t usage);

private:
	const CameraDevice *const cameraDevice_;
};

std::unique_ptr<HALFrameBuffer>
PlatformFrameBufferAllocator::Private::allocate(int halPixelFormat,
						const libcamera::Size &size,
						[[maybe_unused]] uint32_t usage)
{
	const libcamera::PixelFormat pixelFormat =
		cameraDevice_->capabilities()->toPixelFormat(halPixelFormat);
	const PixelFormatInfo &info = PixelFormatInfo::info(pixelFormat);
	const unsigned int numPlanes = info.numPlanes();

	if (numPlanes == 0) {
		LOG(HAL, Error) << "Invalid pixel format " << pixelFormat;
		return nullptr;
	}

	/*
	 * Compute the plane layout of a single contiguous buffer. The stride is
	 * aligned to 128 pixels to match the Direct streams, whose gralloc
	 * buffers the HAL pads to alignUp(width, 128) and which the software ISP
	 * debayer writes to at that padded stride. Internal (Mapped) streams such
	 * as the JPEG capture can share the same libcamera stream as the Direct
	 * preview, so the debayer writes them at the padded stride too; sizing the
	 * buffer identically prevents the debayer from writing out of bounds.
	 */
	std::vector<FrameBuffer::Plane> planes(numPlanes);
	size_t totalSize = 0;
	for (unsigned int i = 0; i < numPlanes; ++i) {
		const unsigned int stride = info.stride(size.width, i, 128);
		const size_t planeSize = info.planeSize(size.height, i, stride);

		planes[i].offset = totalSize;
		planes[i].length = planeSize;
		totalSize += planeSize;
	}

	DmaBufAllocator allocator(DmaBufAllocator::DmaBufAllocatorFlag::SystemHeap);
	if (!allocator.isValid()) {
		LOG(HAL, Error) << "Failed to open the dma-buf system heap";
		return nullptr;
	}

	UniqueFD dmabuf = allocator.alloc("libcamera-internal", totalSize);
	if (!dmabuf.isValid()) {
		LOG(HAL, Error) << "Failed to allocate " << totalSize
				<< " bytes from the dma-buf heap";
		return nullptr;
	}

	/* Share the single dmabuf across all planes; each Plane owns a reference. */
	SharedFD fd{ std::move(dmabuf) };
	if (!fd.isValid()) {
		LOG(HAL, Error) << "Failed to reference the dma-buf";
		return nullptr;
	}

	for (FrameBuffer::Plane &plane : planes)
		plane.fd = fd;

	return std::make_unique<HALFrameBuffer>(planes, nullptr);
}

PUBLIC_FRAME_BUFFER_ALLOCATOR_IMPLEMENTATION
