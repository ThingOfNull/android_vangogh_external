/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2021, Google Inc.
 *
 * Generic Android frame buffer backend
 */

#include "../camera_buffer.h"

#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <libcamera/base/log.h>

#include "libcamera/internal/formats.h"
#include "libcamera/internal/mapped_framebuffer.h"

#include <cros_gralloc_handle.h>

using namespace libcamera;

LOG_DECLARE_CATEGORY(HAL)

namespace {

/* From external/minigbm/cros_gralloc/cros_gralloc_helpers.h. */
constexpr uint32_t kCrosGrallocMagic = 0xABCDDCBA;

/*
 * Buffers allocated by the Android gralloc allocator may be cros_gralloc
 * (minigbm) handles, which describe the layout of every plane. Detect them by
 * their magic and by the size of the handle, which carries all the private
 * fields.
 */
const struct cros_gralloc_handle *crosGrallocHandle(const buffer_handle_t handle)
{
	if (handle->version != (int)sizeof(native_handle_t))
		return nullptr;

	if ((size_t)handle->numFds + (size_t)handle->numInts !=
	    (sizeof(struct cros_gralloc_handle) - sizeof(native_handle_t)) /
		    sizeof(int))
		return nullptr;

	const struct cros_gralloc_handle *cros =
		reinterpret_cast<const struct cros_gralloc_handle *>(handle);

	return cros->magic == kCrosGrallocMagic ? cros : nullptr;
}

} /* namespace */

class CameraBuffer::Private : public Extensible::Private,
			      public MappedBuffer
{
	LIBCAMERA_DECLARE_PUBLIC(CameraBuffer)

public:
	Private(CameraBuffer *cameraBuffer, buffer_handle_t camera3Buffer,
		PixelFormat pixelFormat, const Size &size, int flags);
	~Private();

	unsigned int numPlanes() const;

	Span<uint8_t> plane(unsigned int plane);

	unsigned int stride(unsigned int plane) const;
	unsigned int offset(unsigned int plane) const;
	unsigned int size(unsigned int plane) const;

	size_t jpegBufferSize(size_t maxJpegBufferSize) const;

private:
	struct PlaneInfo {
		unsigned int stride;
		unsigned int offset;
		unsigned int size;
	};

	int initFromCrosGrallocHandle(buffer_handle_t camera3Buffer,
				      PixelFormat pixelFormat, const Size &size);
	void map();

	int fd_;
	int flags_;
	off_t bufferLength_;
	unsigned int bufferWidth_;
	bool mapped_;
	std::vector<PlaneInfo> planeInfo_;
};

CameraBuffer::Private::Private([[maybe_unused]] CameraBuffer *cameraBuffer,
			       buffer_handle_t camera3Buffer,
			       PixelFormat pixelFormat,
			       const Size &size, int flags)
	: fd_(-1), flags_(flags), bufferLength_(-1), bufferWidth_(0),
	  mapped_(false)
{
	error_ = 0;

	const auto &info = PixelFormatInfo::info(pixelFormat);
	if (!info.isValid()) {
		error_ = -EINVAL;
		LOG(HAL, Error) << "Invalid pixel format: " << pixelFormat;
		return;
	}

	/*
	 * cros_gralloc (minigbm) handles describe the layout of every plane.
	 * Use it when available, as the buffer may have padded strides and
	 * plane offsets that differ from a tightly packed layout.
	 */
	int ret = initFromCrosGrallocHandle(camera3Buffer, pixelFormat, size);
	if (ret > 0)
		return;
	if (ret < 0) {
		error_ = -EINVAL;
		return;
	}

	/*
	 * As Android doesn't offer an API to query buffer layouts, assume for
	 * now that the buffer is backed by a single dmabuf, with planes being
	 * stored contiguously.
	 */
	for (int i = 0; i < camera3Buffer->numFds; i++) {
		if (camera3Buffer->data[i] == -1 || camera3Buffer->data[i] == fd_)
			continue;

		if (fd_ != -1) {
			error_ = -EINVAL;
			LOG(HAL, Error) << "Discontiguous planes are not supported";
			return;
		}

		fd_ = camera3Buffer->data[i];
	}

	if (fd_ == -1) {
		error_ = -EINVAL;
		LOG(HAL, Error) << "No valid file descriptor";
		return;
	}

	bufferLength_ = lseek(fd_, 0, SEEK_END);
	if (bufferLength_ < 0) {
		int err = errno;
		error_ = -err;
		char path[64];
		char target[192] = {};
		struct stat st = {};
		snprintf(path, sizeof(path), "/proc/self/fd/%d", fd_);
		if (readlink(path, target, sizeof(target) - 1) < 0)
			target[0] = '\0';
		if (fstat(fd_, &st) < 0)
			st.st_dev = st.st_ino = 0;
		LOG(HAL, Error) << "Failed to get buffer length (generic):"
				<< " fd=" << fd_
				<< " errno=" << err
				<< " fdlink=" << target
				<< " dev=" << st.st_dev
				<< " ino=" << st.st_ino
				<< " handle=" << static_cast<const void *>(camera3Buffer)
				<< " version=" << camera3Buffer->version
				<< " numFds=" << camera3Buffer->numFds
				<< " numInts=" << camera3Buffer->numInts
				<< " data0=" << (camera3Buffer->numFds > 0
						 ? camera3Buffer->data[0] : -1);
		return;
	}

	const unsigned int numPlanes = info.numPlanes();
	planeInfo_.resize(numPlanes);

	unsigned int offset = 0;
	for (unsigned int i = 0; i < numPlanes; ++i) {
		const unsigned int planeSize = info.planeSize(size, i);

		planeInfo_[i].stride = info.stride(size.width, i, 1u);
		planeInfo_[i].offset = offset;
		planeInfo_[i].size = planeSize;

		if (bufferLength_ < offset + planeSize) {
			LOG(HAL, Error) << "Plane " << i << " is out of buffer:"
					<< " plane offset=" << offset
					<< ", plane size=" << planeSize
					<< ", buffer length=" << bufferLength_;
			return;
		}

		offset += planeSize;
	}

	LOG(HAL, Debug) << "Using generic buffer layout: fd=" << fd_
			<< ", buffer length " << bufferLength_
			<< ", handle=" << static_cast<const void *>(camera3Buffer)
			<< ", numFds=" << camera3Buffer->numFds
			<< ", numInts=" << camera3Buffer->numInts;
}

/*
 * Fill the plane information from a cros_gralloc handle.
 *
 * \return 0 if the buffer isn't a cros_gralloc handle and the generic layout
 * assumptions should be used, 1 on success, or a negative error code if the
 * buffer is a cros_gralloc handle that can't be supported.
 */
int CameraBuffer::Private::initFromCrosGrallocHandle(buffer_handle_t camera3Buffer,
						     PixelFormat pixelFormat,
						     const Size &size)
{
	const struct cros_gralloc_handle *handle = crosGrallocHandle(camera3Buffer);
	if (!handle)
		return 0;

	const auto &info = PixelFormatInfo::info(pixelFormat);

	/*
	 * The handle describes the buffer layout and is authoritative for the
	 * plane count, which may be smaller than the number of planes of the
	 * pixel format. This is the case for the JPEG stream, whose
	 * destination is a single-plane BLOB buffer while the stream
	 * configuration carries the format of the source image. Handles that
	 * describe more planes than the pixel format can't be mapped here, so
	 * fall back to the generic assumptions for those.
	 */
	const unsigned int numPlanes = handle->num_planes;
	if (numPlanes == 0 || numPlanes > info.numPlanes() ||
	    numPlanes > DRV_MAX_PLANES ||
	    camera3Buffer->numFds < static_cast<int>(numPlanes))
		return 0;

	fd_ = handle->fds[0];
	bufferWidth_ = handle->width;
	if (fd_ == -1) {
		LOG(HAL, Error) << "No valid file descriptor";
		return -EINVAL;
	}

	bufferLength_ = lseek(fd_, 0, SEEK_END);
	if (bufferLength_ < 0) {
		int err = errno;
		LOG(HAL, Error) << "Failed to get buffer length (cros):"
				<< " fd=" << fd_
				<< " errno=" << err
				<< " handle=" << static_cast<const void *>(camera3Buffer)
				<< " version=" << camera3Buffer->version
				<< " numFds=" << camera3Buffer->numFds
				<< " numInts=" << camera3Buffer->numInts
				<< " data0=" << (camera3Buffer->numFds > 0
						 ? camera3Buffer->data[0] : -1)
				<< " num_planes=" << handle->num_planes;
		return -err;
	}

	/*
	 * The plane file descriptors may be duplicated aliases of the same
	 * dmabuf. Distinct buffers can't be mapped as a single region yet.
	 */
	struct stat firstStat = {};
	if (fstat(fd_, &firstStat) < 0) {
		LOG(HAL, Error) << "Failed to stat buffer";
		return -errno;
	}

	for (unsigned int i = 1; i < numPlanes; ++i) {
		struct stat stat = {};

		if (fstat(handle->fds[i], &stat) < 0 ||
		    stat.st_dev != firstStat.st_dev ||
		    stat.st_ino != firstStat.st_ino) {
			LOG(HAL, Error) << "Discontiguous planes are not supported";
			return -EINVAL;
		}
	}

	planeInfo_.resize(numPlanes);

	for (unsigned int i = 0; i < numPlanes; ++i) {
		const unsigned int planeSize = info.planeSize(size, i);
		const unsigned int stride = handle->strides[i];
		const unsigned int offset = handle->offsets[i];
		const unsigned int length = handle->sizes[i];

		if (stride == 0 || length < planeSize ||
		    bufferLength_ < static_cast<off_t>(offset) + length) {
			LOG(HAL, Error) << "Invalid buffer plane " << i << ":"
					<< " stride=" << stride
					<< ", offset=" << offset
					<< ", length=" << length
					<< ", plane size=" << planeSize
					<< ", buffer length=" << bufferLength_;
			return -EINVAL;
		}

		planeInfo_[i].stride = stride;
		planeInfo_[i].offset = offset;
		planeInfo_[i].size = length;
	}

	LOG(HAL, Debug) << "Using cros_gralloc buffer layout: "
			<< numPlanes << " plane(s), stride "
			<< planeInfo_[0].stride << ", buffer length "
			<< bufferLength_ << ", width " << handle->width
			<< ", height " << handle->height
			<< ", fd=" << fd_
			<< ", handle=" << static_cast<const void *>(camera3Buffer)
			<< ", numFds=" << camera3Buffer->numFds
			<< ", numInts=" << camera3Buffer->numInts;

	return 1;
}

CameraBuffer::Private::~Private()
{
}

unsigned int CameraBuffer::Private::numPlanes() const
{
	return planeInfo_.size();
}

Span<uint8_t> CameraBuffer::Private::plane(unsigned int plane)
{
	if (!mapped_)
		map();
	if (!mapped_)
		return {};

	return planes_[plane];
}

unsigned int CameraBuffer::Private::stride(unsigned int plane) const
{
	if (plane >= planeInfo_.size())
		return 0;

	return planeInfo_[plane].stride;
}

unsigned int CameraBuffer::Private::offset(unsigned int plane) const
{
	if (plane >= planeInfo_.size())
		return 0;

	return planeInfo_[plane].offset;
}

unsigned int CameraBuffer::Private::size(unsigned int plane) const
{
	if (plane >= planeInfo_.size())
		return 0;

	return planeInfo_[plane].size;
}

size_t CameraBuffer::Private::jpegBufferSize(size_t maxJpegBufferSize) const
{
	ASSERT(bufferLength_ >= 0);

	/*
	 * The JPEG blob trailer goes in the last bytes of the buffer. The
	 * camera framework describes a BLOB buffer with the buffer width and a
	 * height of one row, and reads the trailer from the end of that region,
	 * while the dmabuf can be larger as the stride is padded and the
	 * metadata region follows the planes. Use the buffer width when the
	 * handle provides it.
	 */
	unsigned int size = bufferLength_;
	if (bufferWidth_ != 0 && bufferWidth_ < size)
		size = bufferWidth_;

	return std::min<unsigned int>(size, maxJpegBufferSize);
}

void CameraBuffer::Private::map()
{
	ASSERT(fd_ != -1);
	ASSERT(bufferLength_ >= 0);

	void *address = mmap(nullptr, bufferLength_, flags_, MAP_SHARED, fd_, 0);
	if (address == MAP_FAILED) {
		error_ = -errno;
		LOG(HAL, Error) << "Failed to mmap plane";
		return;
	}
	maps_.emplace_back(static_cast<uint8_t *>(address), bufferLength_);

	planes_.reserve(planeInfo_.size());
	for (const auto &info : planeInfo_) {
		planes_.emplace_back(
			static_cast<uint8_t *>(address) + info.offset, info.size);
	}

	mapped_ = true;
}

PUBLIC_CAMERA_BUFFER_IMPLEMENTATION
