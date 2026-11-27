/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Android camera HAL torch helper backed by the Linux LED class flash node.
 *
 * On vangogh (SM7250) the single white PM8150L flash LED is exposed by the
 * upstream leds-qcom-flash driver as /sys/class/leds/white:flash, with the
 * usual led-class-flash attributes:
 *
 *   max_brightness        LED_CLASS_FLASH torch range (0 .. max), here 255
 *   max_flash_brightness  flash range in microamps, here 2000000
 *   brightness            torch mode current selector (0 = off)
 *
 * Torch mode only ever touches "brightness"; flash (flash_brightness /
 * flash_strobe) is intentionally not driven.
 */

#pragma once

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <unistd.h>

class FlashLed
{
public:
	/* Fallback node when the HAL configuration does not name one. */
	static constexpr const char *defaultPath = "/sys/class/leds/white:flash";

	FlashLed() = default;

	explicit FlashLed(const std::string &path)
		: path_(path)
	{
		refresh();
	}

	/*
	 * Availability is a static property of the hardware: the LED class
	 * device either was registered by the driver or it was not. Probing
	 * existence (not the write permission bits) keeps the reported static
	 * metadata independent from the order in which init applies the
	 * chown/chmod that opens the node to the camera group.
	 */
	bool available() const
	{
		return !path_.empty() && maxBrightness_ > 0;
	}

	unsigned int maxBrightness() const { return maxBrightness_; }

	/*
	 * Conservative torch brightness: half of max_brightness. The vendor
	 * PM8150L configuration drives 300 mA per flash channel in torch mode
	 * (pm8150l.dtsi: qcom,torch_0/1 qcom,current-ma = <300>); both channels
	 * are wired in parallel to the one white LED, so the merged
	 * led-max-microamp is 600 mA and brightness 255 maps to that total.
	 * Half of the range (~300 mA) stays below the factory torch current.
	 */
	int torchBrightness() const
	{
		return maxBrightness_ > 0 ? maxBrightness_ / 2 : 0;
	}

	/* Enable or disable torch mode. Returns 0 or a negative errno. */
	int setTorch(bool enable) const
	{
		if (path_.empty())
			return -ENODEV;

		std::string value = enable ? std::to_string(torchBrightness()) : "0";
		std::string file = path_ + "/brightness";

		int fd = ::open(file.c_str(), O_WRONLY | O_CLOEXEC);
		if (fd < 0)
			return -errno;

		ssize_t ret = ::write(fd, value.c_str(), value.size());
		int err = ret < 0 ? -errno : 0;

		::close(fd);
		return err;
	}

private:
	void refresh()
	{
		maxBrightness_ = 0;
		if (path_.empty())
			return;

		std::string file = path_ + "/max_brightness";
		FILE *fh = std::fopen(file.c_str(), "r");
		if (!fh)
			return;

		unsigned int value = 0;
		int ret = std::fscanf(fh, "%u", &value);
		std::fclose(fh);

		if (ret == 1 && value > 0 && ::access((path_ + "/brightness").c_str(), F_OK) == 0)
			maxBrightness_ = value;
	}

	std::string path_;
	unsigned int maxBrightness_ = 0;
};
