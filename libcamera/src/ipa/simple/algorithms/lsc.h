/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Lens shading correction (grid based)
 */

#pragma once

#include "algorithm.h"

namespace libcamera {

namespace ipa::soft::algorithms {

class Lsc : public Algorithm
{
public:
	Lsc() = default;
	~Lsc() = default;

	int init(IPAContext &context, const YamlObject &tuningData) override;
	void prepare(IPAContext &context,
		     const uint32_t frame,
		     IPAFrameContext &frameContext,
		     DebayerParams *params) override;

private:
	DebayerParams::LscGrid grid_;
	bool valid_ = false;
};

} /* namespace ipa::soft::algorithms */

} /* namespace libcamera */
