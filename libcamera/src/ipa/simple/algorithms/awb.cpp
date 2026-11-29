/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2024, Red Hat Inc.
 *
 * Auto white balance
 */

#include "awb.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdint.h>

#include <libcamera/base/log.h>

#include <libcamera/control_ids.h>

#include "libipa/colours.h"
#include "simple/ipa_context.h"

#include "control_ids.h"

namespace libcamera {

LOG_DEFINE_CATEGORY(IPASoftAwb)

namespace ipa::soft::algorithms {

int Awb::init([[maybe_unused]] IPAContext &context, const YamlObject &tuningData)
{
	const auto locus = tuningData["locus"].getList<double>();
	if (locus && locus->size() >= 6 && locus->size() % 3 == 0) {
		locus_.clear();
		for (size_t i = 0; i < locus->size(); i += 3) {
			double rg = (*locus)[i];
			double bg = (*locus)[i + 1];
			double ct = (*locus)[i + 2];
			if (rg > 0.0 && bg > 0.0)
				locus_.push_back({ std::log(rg), std::log(bg), ct });
		}
		if (!locus_.empty()) {
			anchor_ = locus_[locus_.size() / 2];
			hasAnchor_ = true;
			LOG(IPASoftAwb, Info)
				<< "Loaded Planckian AWB locus with "
				<< locus_.size() << " knots";
		}
	}

	const auto anchor = tuningData["anchor"].getList<double>();
	if (anchor && anchor->size() == 3 && (*anchor)[0] > 0.0 && (*anchor)[1] > 0.0) {
		anchor_ = { std::log((*anchor)[0]), std::log((*anchor)[1]), (*anchor)[2] };
		hasAnchor_ = true;
	}

	return 0;
}

int Awb::configure(IPAContext &context,
		   [[maybe_unused]] const IPAConfigInfo &configInfo)
{
	auto &gains = context.activeState.awb.gains;
	if (hasAnchor_) {
		gains = { {
			std::clamp(static_cast<float>(std::exp(-anchor_.lx)), 0.25f, 4.0f),
			1.0f,
			std::clamp(static_cast<float>(std::exp(-anchor_.ly)), 0.25f, 4.0f),
		} };
		context.activeState.awb.temperatureK =
			static_cast<unsigned int>(anchor_.ct);
	} else {
		gains = { { 1.0, 1.0, 1.0 } };
	}

	return 0;
}

void Awb::prepare(IPAContext &context,
		  [[maybe_unused]] const uint32_t frame,
		  IPAFrameContext &frameContext,
		  [[maybe_unused]] DebayerParams *params)
{
	auto &gains = context.activeState.awb.gains;
	/* Just report, the gains are applied in LUT algorithm. */
	frameContext.gains.red = gains.r();
	frameContext.gains.blue = gains.b();
}

void Awb::process(IPAContext &context,
		  [[maybe_unused]] const uint32_t frame,
		  IPAFrameContext &frameContext,
		  const SwIspStats *stats,
		  ControlList &metadata)
{
	const SwIspStats::Histogram &histogram = stats->yHistogram;
	const uint8_t blackLevel = context.activeState.blc.level;

	const float maxGain = 1024.0;
	const float mdGains[] = {
		static_cast<float>(frameContext.gains.red / maxGain),
		static_cast<float>(frameContext.gains.blue / maxGain)
	};
	metadata.set(controls::ColourGains, mdGains);

	if (!stats->valid)
		return;

	/*
	 * Black level must be subtracted to get the correct AWB ratios, they
	 * would be off if they were computed from the whole brightness range
	 * rather than from the sensor range. SwStatsCpu excludes highlight bins
	 * (>= 48, Y >= 192) from sumR_/sumG_/sumB_ to avoid clipped-channel
	 * green bias on lamps/sky.
	 */
	constexpr size_t kAwbMaxHistBin = 48;
	const uint64_t nPixels = std::accumulate(
		histogram.begin(), histogram.begin() + kAwbMaxHistBin, uint64_t(0));
	if (nPixels < 64)
		return;
	const uint64_t offset = blackLevel * nPixels;
	const uint64_t minValid = 1;
	const uint64_t sumR = stats->sumR_ > offset ? stats->sumR_ - offset : minValid;
	const uint64_t sumG = stats->sumG_ > offset ? stats->sumG_ - offset : minValid;
	const uint64_t sumB = stats->sumB_ > offset ? stats->sumB_ - offset : minValid;

	/*
	 * Calculate red and blue gains for AWB.
	 * When a calibrated sensor Planckian locus is available, project the
	 * grey-world chromaticity onto the locus in log(R/G), log(B/G) space
	 * and damp toward the neutral anchor when the scene lies far off the
	 * locus (e.g. a single dominant saturated color).
	 */
	auto &gains = context.activeState.awb.gains;
	if (locus_.size() >= 2) {
		const double rg = static_cast<double>(sumR) / static_cast<double>(sumG);
		const double bg = static_cast<double>(sumB) / static_cast<double>(sumG);
		const double lx = std::log(std::max(rg, 1e-4));
		const double ly = std::log(std::max(bg, 1e-4));

		double bestDist2 = std::numeric_limits<double>::max();
		double bestLx = anchor_.lx;
		double bestLy = anchor_.ly;
		double bestCt = anchor_.ct;

		for (size_t i = 0; i + 1 < locus_.size(); i++) {
			const auto &a = locus_[i];
			const auto &b = locus_[i + 1];
			const double dx = b.lx - a.lx;
			const double dy = b.ly - a.ly;
			const double len2 = dx * dx + dy * dy;
			double t = 0.0;
			if (len2 > 1e-9)
				t = std::clamp(((lx - a.lx) * dx + (ly - a.ly) * dy) / len2,
					       0.0, 1.0);
			const double px = a.lx + t * dx;
			const double py = a.ly + t * dy;
			const double d2 = (lx - px) * (lx - px) + (ly - py) * (ly - py);
			if (d2 < bestDist2) {
				bestDist2 = d2;
				bestLx = px;
				bestLy = py;
				bestCt = a.ct + t * (b.ct - a.ct);
			}
		}

		const double dist = std::sqrt(bestDist2);
		constexpr double kDeadband = 0.12;
		constexpr double kSigma = 0.20;
		double w = 1.0;
		if (dist > kDeadband) {
			const double excess = dist - kDeadband;
			w = std::exp(-(excess * excess) / (2.0 * kSigma * kSigma));
		}

		const double fx = w * bestLx + (1.0 - w) * anchor_.lx;
		const double fy = w * bestLy + (1.0 - w) * anchor_.ly;
		const double ct = w * bestCt + (1.0 - w) * anchor_.ct;

		gains = { {
			std::clamp(static_cast<float>(std::exp(-fx)), 0.25f, 4.0f),
			1.0f,
			std::clamp(static_cast<float>(std::exp(-fy)), 0.25f, 4.0f),
		} };
		context.activeState.awb.temperatureK = static_cast<unsigned int>(ct);
	} else {
		gains = { {
			sumR <= sumG / 4 ? 4.0f : static_cast<float>(sumG) / sumR,
			1.0,
			sumB <= sumG / 4 ? 4.0f : static_cast<float>(sumG) / sumB,
		} };

		RGB<double> rgbGains{ { 1 / gains.r(), 1 / gains.g(), 1 / gains.b() } };
		context.activeState.awb.temperatureK = estimateCCT(rgbGains);
	}
	metadata.set(controls::ColourTemperature, context.activeState.awb.temperatureK);

	LOG(IPASoftAwb, Debug)
		<< "gain R/B: " << gains << "; temperature: "
		<< context.activeState.awb.temperatureK;
}

REGISTER_IPA_ALGORITHM(Awb, "Awb")

} /* namespace ipa::soft::algorithms */

} /* namespace libcamera */
