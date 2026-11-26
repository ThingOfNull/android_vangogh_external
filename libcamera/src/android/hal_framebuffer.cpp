/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2022, Google Inc.
 *
 * HAL Frame Buffer Handling
 */

#include "hal_framebuffer.h"

#include <errno.h>
#include <sys/stat.h>

#include <hardware/camera3.h>

#include <libcamera/base/log.h>

using namespace libcamera;

LOG_DECLARE_CATEGORY(HAL)

static void logFrameBufferHandle(const char *where, buffer_handle_t h)
{
	struct stat st = {};
	int fd = h && h->numFds > 0 ? h->data[0] : -1;
	int ret = fd >= 0 ? fstat(fd, &st) : -1;

	LOG(HAL, Debug) << where << ": handle=" << static_cast<const void *>(h)
			<< " numFds=" << (h ? h->numFds : -1)
			<< " fd0=" << fd
			<< " fstat=" << ret;
}

HALFrameBuffer::HALFrameBuffer(std::unique_ptr<Private> d,
			       buffer_handle_t handle)
	: FrameBuffer(std::move(d)), handle_(handle)
{
	logFrameBufferHandle("HALFrameBuffer ctor(priv)", handle_);
}

HALFrameBuffer::HALFrameBuffer(const std::vector<Plane> &planes,
			       buffer_handle_t handle)
	: FrameBuffer(planes), handle_(handle)
{
	logFrameBufferHandle("HALFrameBuffer ctor(planes)", handle_);
}

HALFrameBuffer::~HALFrameBuffer()
{
	logFrameBufferHandle("~HALFrameBuffer", handle_);
}
