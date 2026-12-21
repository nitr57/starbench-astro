// SPDX-License-Identifier: GPL-3.0-or-later

// Gradient Removal by Reference: removes from a plate-solved linear image what differs at large
// scales from a reference image of the same sky, brought onto the image through both
// astrometric solutions and scaled to it, so that large faint nebulae the reference shows stay.
// docs/architecture.md (section "Gradient removal by reference") has the method and its limits.
//
// Fitting reads the reference image, applying the model does not. The parameter "model" is
// "fit", which reads the reference, or "given", which applies the model in "given_model". The
// reference is what "reference_source" says: "image", the image named in "reference", read
// through ExecutionContext::images; or a survey of sky_surveys() (starbench/sky_survey.h), such
// as "halpha_survey", whose cutout for the image's field comes through
// ExecutionContext::catalogue (StarCatalogue::survey_cutout). A document settles a step that fits
// (Process::settle) into one with the model given, which its history computes again without the
// reference, the network and the cache.

#pragma once

#include <string_view>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view reference_gradient_identifier = "reference_gradient_removal";

} // namespace starbench
