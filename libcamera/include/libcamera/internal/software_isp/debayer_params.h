/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Copyright (C) 2023-2025 Red Hat Inc.
 *
 * Authors:
 * Hans de Goede <hdegoede@redhat.com>
 *
 * DebayerParams header
 */

#pragma once

#include <array>
#include <stdint.h>

namespace libcamera {

struct DebayerParams {
	static constexpr unsigned int kRGBLookupSize = 256;

	/*
	 * Lens shading correction grid.
	 *
	 * The gain at a pixel is obtained by bilinear interpolation of the
	 * r/g/b nodes: node (0,0) maps to the top-left and node
	 * (width-1,height-1) to the bottom-right of the processed window.
	 * Gains are normalised so that the central green node equals 1.0: the
	 * r and b nodes correct both colour and luminance shading, the g nodes
	 * correct luminance shading only.  A zero width disables LSC, in which
	 * case the debayer performs no extra per-pixel work at all.
	 */
	static constexpr unsigned int kLscMaxWidth = 33;
	static constexpr unsigned int kLscMaxHeight = 33;

	struct LscGrid {
		uint8_t width = 0;
		uint8_t height = 0;
		/* 8-bit black level, subtracted before and re-added after the gain */
		uint8_t blackLevel = 0;
		std::array<float, kLscMaxWidth * kLscMaxHeight> r{};
		std::array<float, kLscMaxWidth * kLscMaxHeight> g{};
		std::array<float, kLscMaxWidth * kLscMaxHeight> b{};
	};

	struct CcmColumn {
		int16_t r;
		int16_t g;
		int16_t b;
	};

	using LookupTable = std::array<uint8_t, kRGBLookupSize>;
	using CcmLookupTable = std::array<CcmColumn, kRGBLookupSize>;

	/*
	 * Color lookup tables when CCM is not used.
	 *
	 * Each color of a debayered pixel is amended by the corresponding
	 * value in the given table.
	 */
	LookupTable red;
	LookupTable green;
	LookupTable blue;

	/*
	 * Color and gamma lookup tables when CCM is used.
	 *
	 * Each of the CcmLookupTable's corresponds to a CCM column; together they
	 * make a complete 3x3 CCM lookup table. The CCM is applied on debayered
	 * pixels and then the gamma lookup table is used to set the resulting
	 * values of all the three colors.
	 */
	CcmLookupTable redCcm;
	CcmLookupTable greenCcm;
	CcmLookupTable blueCcm;
	LookupTable gammaLut;

	/* Lens shading correction, disabled (width == 0) unless configured */
	LscGrid lsc;
};

} /* namespace libcamera */
