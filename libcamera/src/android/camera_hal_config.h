/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2021, Google Inc.
 *
 * Camera HAL configuration file manager
 */

#pragma once

#include <map>
#include <string>

#include <libcamera/base/class.h>

struct CameraConfigData {
	int facing = -1;
	int rotation = -1;

	/*
	 * Optional LED class flash node (e.g. /sys/class/leds/white:flash)
	 * used for torch mode. Empty means "use FlashLed::defaultPath".
	 */
	std::string flashLedPath;

	/* Optional deterministic Android HAL camera ID, lens focal length, and sensor size. */
	int cameraId = -1;
	float focalLength = 0.0f;
	float sensorWidthMm = 0.0f;
	float sensorHeightMm = 0.0f;
};

class CameraHalConfig final : public libcamera::Extensible
{
	LIBCAMERA_DECLARE_PRIVATE()

public:
	CameraHalConfig();

	bool exists() const { return exists_; }
	bool isValid() const { return valid_; }

	const CameraConfigData *cameraConfigData(const std::string &cameraId) const;

private:
	bool exists_;
	bool valid_;
	std::map<std::string, CameraConfigData> cameras_;

	int parseConfigurationFile();
};
