// SPDX-License-Identifier: GPL-3.0-or-later

#include "calibration_texts.h"

#include <starbench/calibration.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <cstddef>
#include <regex>
#include <utility>
#include <vector>

namespace starbench::app::calibration {

namespace {

constexpr const char* context = "starbench::app::CalibrationMessages";

/// A form of the engine's and the window's text for it.
struct Form {
    std::string_view engine;
    const char* window;
};

constexpr auto forms = std::to_array<Form>({
    // The masters before they are loaded.
    {"the rows of {1} are read from the bottom up, as the hot pixels of the master dark lie in the "
     "lights: the file does not record their order (ROWORDER)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Turned upside down: {1} does not record the order of its rows (ROWORDER). "
                       "The hot pixels of the master dark lie in the lights that way.")},
    {"the rows of {1} are read from the bottom up, as the hot pixels of the defect map lie in the "
     "lights: the file does not record their order (ROWORDER)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Turned upside down: {1} does not record the order of its rows (ROWORDER). "
                       "The hot pixels of the defect map lie in the lights that way.")},
    {"the rows of {1} are read from the bottom up, as those of the lights are stored: the file "
     "does not record their order (ROWORDER)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Turned upside down: {1} does not record the order of its rows (ROWORDER). "
                       "The lights are stored from the bottom up.")},
    // The masters as they are loaded.
    {"the master bias {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the bounds "
     "of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be damaged and "
     "should be written again",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "May be damaged: the master bias {1}; {2} of {3} samples ({4} %) are "
                       "infinite or lie far outside its bounds ({5} to {6}), the samples range "
                       "from {7} to {8}. Write the file again.")},
    {"the master dark {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the bounds "
     "of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be damaged and "
     "should be written again",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "May be damaged: the master dark {1}; {2} of {3} samples ({4} %) are "
                       "infinite or lie far outside its bounds ({5} to {6}), the samples range "
                       "from {7} to {8}. Write the file again.")},
    {"the master flat {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the bounds "
     "of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be damaged and "
     "should be written again",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "May be damaged: the master flat {1}; {2} of {3} samples ({4} %) are "
                       "infinite or lie far outside its bounds ({5} to {6}), the samples range "
                       "from {7} to {8}. Write the file again.")},
    {"the master flat-dark {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the "
     "bounds of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be "
     "damaged and should be written again",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "May be damaged: the master flat-dark {1}; {2} of {3} samples ({4} %) are "
                       "infinite or lie far outside its bounds ({5} to {6}), the samples range "
                       "from {7} to {8}. Write the file again.")},
    {"the master bias {1} was in data numbers; its samples were multiplied by {2}",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "In data numbers: the master bias {1}; its samples were multiplied by {2}.")},
    {"the master dark {1} was in data numbers; its samples were multiplied by {2}",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "In data numbers: the master dark {1}; its samples were multiplied by {2}.")},
    {"the master flat {1} was in data numbers; its samples were multiplied by {2}",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "In data numbers: the master flat {1}; its samples were multiplied by {2}.")},
    {"the master flat-dark {1} was in data numbers; its samples were multiplied by {2}",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "In data numbers: the master flat-dark {1}; its samples were multiplied by {2}.")},
    {"the master dark {1} is on the scale of another bit depth, as for the same exposure its hot "
     "pixels are {2} +- {3} times as strong in the lights; its samples were multiplied by {4}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Scale of another bit depth: the master dark {1}. For the same exposure its "
                       "hot pixels are {2} ± {3} times as strong in the lights; its samples were "
                       "multiplied by {4}.")},
    {"the master dark {1} may be on the scale of another bit depth, as for the same exposure its "
     "hot pixels are {2} +- {3} times as strong in the lights; its samples are not multiplied, "
     "because "
     "that is certain only with the same exposure, temperature and gain in both headers and a dark "
     "that then lies no higher than the lights",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "Perhaps on the scale of another bit depth: the master dark {1}. For the "
         "same exposure its hot pixels are {2} ± {3} times as strong in the lights. "
         "Its samples are not multiplied, because that is certain only with the same "
         "exposure, temperature and gain in both headers and a dark that then lies no "
         "higher than the lights.")},
    {"the master bias {1} is on the scale on which the master dark was; its samples were "
     "multiplied by {2} too",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "On the scale on which the master dark was: the master bias {1}; its "
                       "samples were multiplied by {2} too.")},
    {"the master bias {1} is taken as it is: its level does not tell whether it is on the scale on "
     "which the master dark was",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Taken as it is: the master bias {1}. Its level does not tell whether it is "
                       "on the scale on which the master dark was.")},
    {"the defect map {1} marks {2} % of the pixels; is it a defect map?",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "Many defects: the defect map {1} marks {2} % of the pixels. Is it a defect map?")},
    {"the defect map {1} marks {2} % of the pixels of channel {3}; is it a defect map?",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Many defects: the defect map {1} marks {2} % of the pixels of channel {3}. "
                       "Is it a defect map?")},
    {"the master flat had a master subtracted from its frames when it was made, and the master "
     "flat-dark is subtracted again",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Subtracted twice: the master flat had a master subtracted from its frames "
                       "when it was made, and the master flat-dark is subtracted again.")},
    {"the master bias is not used: the master dark contains the bias and is subtracted as it is",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "Master bias not used: the master dark contains the bias and is subtracted as it is.")},
    {"the master dark does not contain the bias and there is no master bias: the bias stays in "
     "the results",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The bias stays in the results: the master dark does not contain it, and "
                       "there is no master bias.")},
    {"there is neither a master bias nor a master dark: the flat divides the bias with the light, "
     "which leaves the vignetting partly in the results",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Vignetting stays in part: without a master bias or a master dark, the flat "
                       "divides the bias with the light.")},
    {"the HISTORY of the master flat says that nothing was subtracted from its frames when it was "
     "made, and there is no master flat-dark: the flat still holds its bias and corrects the "
     "vignetting too little",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Vignetting stays in part: the master flat still holds its bias. Its "
                       "HISTORY says that nothing was subtracted from its frames. Give a master "
                       "flat-dark, or make the flat again with a bias or dark subtracted.")},
    {"the master dark seems to hold no bias (median {1} against {2} of the master bias): taken as "
     "containing it, part of the bias stays in the results",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Part of the bias stays in the results: the master dark seems to hold no "
                       "bias (median {1}, the master bias {2}), but is taken as containing it.")},
    {"the master dark seems to hold no bias (median {1} against {2} of the master bias): taken as "
     "containing it, the bias stays in the results",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The bias stays in the results: the master dark seems to hold no bias "
                       "(median {1}, the master bias {2}), but is taken as containing it.")},
    {"the master dark seems to contain the bias (median {1} against {2} of the master bias): taken "
     "as dark current only, the bias is subtracted twice",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The bias is subtracted twice: the master dark seems to contain it (median "
                       "{1}, the master bias {2}), but is taken as dark current only.")},
    {"the HISTORY of the master dark says a master was subtracted from it when it was made; taken "
     "as containing the bias, the bias may be subtracted twice",
     QT_TRANSLATE_NOOP(
         "starbench::app::CalibrationMessages",
         "The bias may be subtracted twice: the HISTORY of the master dark says a master was "
         "subtracted from it when it was made, but it is taken as containing the bias.")},
    {"the CFA pattern of the master bias ({1}) differs from that of the master flat ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another CFA pattern: the master bias {1}, the master flat {2}.")},
    {"the CFA pattern of the master dark ({1}) differs from that of the master flat ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another CFA pattern: the master dark {1}, the master flat {2}.")},
    {"cosmetic correction: {1}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages", "Cosmetic correction: {1}")},
    // The run.
    {"the memory budget of {1} is less than the masters and one frame need ({2}); the frames are "
     "calibrated one at a time",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "One light at a time: the memory budget of {1} is less than the masters and "
                       "one light need ({2}).")},
    {"the memory budget of {1} is less than the series of defects needs with the masters ({2}); "
     "its "
     "lights are calibrated one at a time",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "One light at a time for the series: the memory budget of {1} is less than "
                       "the series of defects and the masters need ({2}).")},
    // A light's remarks.
    {"{1} of {2} samples ({3} %) are infinite or lie far outside the bounds of the file ({4} to "
     "{5}), and the samples range from {6} to {7}; the file may be damaged and should be written "
     "again",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "May be damaged: {1} of {2} samples ({3} %) are infinite or lie far outside "
                       "the file's bounds ({4} to {5}), the samples range from {6} to {7}. Write "
                       "the file again.")},
    {"the frame is empty (all its samples are 0 or none is finite) and is left out",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Empty: every sample is 0, or none is finite. No result was written.")},
    {"the frame was in data numbers; its samples were multiplied by {1}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "In data numbers: its samples were multiplied by {1}.")},
    {"its CFA pattern ({1}) differs from that of the master bias ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another CFA pattern: {1}, the master bias {2}.")},
    {"its CFA pattern ({1}) differs from that of the master dark ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another CFA pattern: {1}, the master dark {2}.")},
    {"its CFA pattern ({1}) differs from that of the master flat ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another CFA pattern: {1}, the master flat {2}.")},
    {"it records no CFA pattern; that of the master flat is taken for it",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "No CFA pattern: that of the master flat is taken for it.")},
    {"its exposure ({1} s) differs from that of the master dark ({2} s)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another exposure: {1} s, the master dark {2} s.")},
    {"its temperature ({1} degrees C) differs from that of the master dark ({2} degrees C)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another temperature: {1} °C, the master dark {2} °C.")},
    {"its gain ({1}) differs from that of the master dark ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another gain: {1}, the master dark {2}.")},
    {"its offset ({1}) differs from that of the master dark ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another offset: {1}, the master dark {2}.")},
    {"its horizontal binning ({1}) differs from that of the master dark ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another horizontal binning: {1}, the master dark {2}.")},
    {"its vertical binning ({1}) differs from that of the master dark ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another vertical binning: {1}, the master dark {2}.")},
    {"its gain ({1}) differs from that of the master bias ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another gain: {1}, the master bias {2}.")},
    {"its offset ({1}) differs from that of the master bias ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another offset: {1}, the master bias {2}.")},
    {"its horizontal binning ({1}) differs from that of the master bias ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another horizontal binning: {1}, the master bias {2}.")},
    {"its vertical binning ({1}) differs from that of the master bias ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another vertical binning: {1}, the master bias {2}.")},
    {"its horizontal binning ({1}) differs from that of the master flat ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another horizontal binning: {1}, the master flat {2}.")},
    {"its vertical binning ({1}) differs from that of the master flat ({2})",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another vertical binning: {1}, the master flat {2}.")},
    {"it has no exposure time (DIT, EXPTIME or EXPOSURE), so the two cannot be compared",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "No exposure time (DIT, EXPTIME or EXPOSURE): it cannot be compared with "
                       "the master dark.")},
    {"the master dark has no exposure time (DIT, EXPTIME or EXPOSURE), so the two cannot be "
     "compared",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The master dark has no exposure time (DIT, EXPTIME or EXPOSURE): the two "
                       "cannot be compared.")},
    {"its HISTORY says it was calibrated already",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Calibrated already, as its HISTORY says.")},
    {"the master dark fits it by the assignment of masters, but the factor of its dark current "
     "measures {1} +- {2}, clearly not 1; the dark is subtracted as it is",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The master dark fits by the assignment of masters, but the factor of its "
                       "dark current measures {1} ± {2}, clearly not 1: it may fit by its header "
                       "only. It is subtracted as it is.")},
    {"the master dark fits it by the headers, but the factor of its dark current measures {1} +- "
     "{2}, clearly not 1; the dark is subtracted as it is",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The master dark fits by the headers, but the factor of its dark current "
                       "measures {1} ± {2}, clearly not 1: it may fit by its header only. It is "
                       "subtracted as it is.")},
    {"the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
     "subtracted as it is",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1} ± {2}. The master dark is subtracted as "
                       "it is.")},
    {"the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
     "subtracted as it is, although its exposure ({3} s) differs from that of the master dark "
     "({4} s): the dark current subtracted is wrong by their ratio",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1} ± {2}. The master dark is subtracted as "
                       "it is, although the exposures differ ({3} s, the master dark {4} s): the "
                       "dark current subtracted is wrong by their ratio.")},
    {"the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
     "subtracted as it is, though without its exposure time it cannot be checked whether the dark "
     "current subtracted is wrong by the ratio of the exposures",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1} ± {2}. The master dark is subtracted as "
                       "it is; without the frame's exposure time it cannot be checked whether "
                       "the dark current subtracted is wrong by the ratio of the exposures.")},
    {"the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
     "subtracted as it is, though without the exposure time of the master dark it cannot be "
     "checked whether the dark current subtracted is wrong by the ratio of the exposures",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1} ± {2}. The master dark is subtracted as "
                       "it is; without its exposure time it cannot be checked whether the dark "
                       "current subtracted is wrong by the ratio of the exposures.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
     "few to estimate it; the dark is subtracted as it is",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; {2} usable samples are too few to "
                       "estimate it. The master dark is subtracted as it is.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
     "few to estimate it; the dark is subtracted as it is, although its exposure ({3} s) differs "
     "from that of the master dark ({4} s): the dark current subtracted is wrong by their ratio",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; {2} usable samples are too few to "
                       "estimate it. The master dark is subtracted as it is, although the "
                       "exposures differ ({3} s, the master dark {4} s): the dark current "
                       "subtracted is wrong by their ratio.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
     "few to estimate it; the dark is subtracted as it is, though without its exposure time it "
     "cannot be checked whether the dark current subtracted is wrong by the ratio of the "
     "exposures",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; {2} usable samples are too few to "
                       "estimate it. The master dark is subtracted as it is; without the frame's "
                       "exposure time it cannot be checked whether the dark current subtracted is "
                       "wrong by the ratio of the exposures.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
     "few to estimate it; the dark is subtracted as it is, though without the exposure time of "
     "the master dark it cannot be checked whether the dark current subtracted is wrong by the "
     "ratio of the exposures",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; {2} usable samples are too few to "
                       "estimate it. The master dark is subtracted as it is; without its exposure "
                       "time it cannot be checked whether the dark current subtracted is wrong by "
                       "the ratio of the exposures.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
     "little among its {2} usable samples; the dark is subtracted as it is",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; the dark current varies too little among "
                       "its {2} usable samples. The master dark is subtracted as it is.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
     "little among its {2} usable samples; the dark is subtracted as it is, although its exposure "
     "({3} s) differs from that of the master dark ({4} s): the dark current subtracted is wrong "
     "by their ratio",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; the dark current varies too little among "
                       "its {2} usable samples. The master dark is subtracted as it is, although "
                       "the exposures differ ({3} s, the master dark {4} s): the dark current "
                       "subtracted is wrong by their ratio.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
     "little among its {2} usable samples; the dark is subtracted as it is, though without its "
     "exposure time it cannot be checked whether the dark current subtracted is wrong by the "
     "ratio of the exposures",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; the dark current varies too little among "
                       "its {2} usable samples. The master dark is subtracted as it is; without "
                       "the frame's exposure time it cannot be checked whether the dark current "
                       "subtracted is wrong by the ratio of the exposures.")},
    {"the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
     "little among its {2} usable samples; the dark is subtracted as it is, though without the "
     "exposure time of the master dark it cannot be checked whether the dark current subtracted "
     "is wrong by the ratio of the exposures",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Dark factor too uncertain: {1}; the dark current varies too little among "
                       "its {2} usable samples. The master dark is subtracted as it is; without "
                       "its exposure time it cannot be checked whether the dark current "
                       "subtracted is wrong by the ratio of the exposures.")},
    {"{1} defective pixels were found in the frame, more than 1 % of its samples; the limits may "
     "be too low or the star FWHM too high",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Many defects: {1} pixels, more than 1 % of the samples. The limits may be "
                       "too low, or the star FWHM too high.")},
    {"the automatic pedestal is limited to {1}, which leaves {2} samples below 0",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Samples below 0: the automatic pedestal is limited to {1}, which leaves "
                       "{2} samples below 0.")},
    {"the median of the calibrated frame lies more than half the level of the bias below 0; was "
     "the bias subtracted twice?",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Median below 0, by more than half the level of the bias. Was the bias "
                       "subtracted twice?")},
    // A light's failures.
    {"the result {1} exists already, and existing results fail rather than being replaced or kept",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The result exists already: {1}. Existing results is set to Fail.")},
    {"the result {1} appeared during the run and is not replaced; the light took part in the "
     "series of defects, so it fails rather than being kept",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The result appeared during the run: {1}. It is not replaced, and the "
                       "light, part of the series of defects, is not kept either.")},
    {"the frame is empty (all its samples are 0 or none is finite)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Empty: every sample is 0, or none is finite. No result was written.")},
    {"not enough memory",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages", "Not enough memory.")},
    {"is {1}, but the master bias is {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1}, the master bias {2}.")},
    {"is {1}, but the master dark is {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1}, the master dark {2}.")},
    {"is {1}, but the master flat is {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1}, the master flat {2}.")},
    {"is {1} after the overscan correction, but the master bias is {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1} after the overscan correction, the master bias {2}.")},
    {"is {1} after the overscan correction, but the master dark is {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1} after the overscan correction, the master dark {2}.")},
    {"is {1} after the overscan correction, but the master flat is {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1} after the overscan correction, the master flat {2}.")},
    {"is {1}, but the defect map is {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1}, the defect map {2}.")},
    {"is {1}, but the defect sources of the cosmetic correction are {2}",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Another size: {1}, the defect sources of the cosmetic correction {2}.")},
    {"cannot scale the master dark: {1} has no exposure time (DARKTIME, else DIT, else EXPTIME or "
     "EXPOSURE where no TEXPTIME is given)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The master dark cannot be scaled: {1} has no exposure time (DARKTIME, "
                       "else DIT, else EXPTIME or EXPOSURE where no TEXPTIME is given).")},
    {"cannot scale the master dark: it has no exposure time above 0 (DARKTIME, else DIT, else "
     "EXPTIME or EXPOSURE where no TEXPTIME is given)",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "The master dark cannot be scaled: it has no exposure time above 0 "
                       "(DARKTIME, else DIT, else EXPTIME or EXPOSURE where no TEXPTIME is "
                       "given).")},
    {"has a median above 1: it is above the range of the samples",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Above the range of the samples: its median is above 1.")},
    {"has a median above 1 even taken as 16-bit data numbers: it is above the range of the "
     "samples",
     QT_TRANSLATE_NOOP("starbench::app::CalibrationMessages",
                       "Above the range of the samples: its median is above 1 even taken as 16-bit "
                       "data numbers.")},
});

/// The form as a pattern that captures its values.
std::regex pattern_of(std::string_view form) {
    std::string pattern;
    for (std::size_t i = 0; i < form.size(); ++i) {
        if (form[i] == '{') {
            pattern += "(.+?)";
            i = form.find('}', i);
            continue;
        }
        if (std::string_view("\\^$.|?*+()[]{}").find(form[i]) != std::string_view::npos) {
            pattern += '\\';
        }
        pattern += form[i];
    }
    return std::regex(pattern);
}

const std::vector<std::regex>& patterns() {
    static const std::vector<std::regex> made = [] {
        std::vector<std::regex> all;
        all.reserve(forms.size());
        for (const Form& form : forms) {
            all.push_back(pattern_of(form.engine));
        }
        return all;
    }();
    return made;
}

/// A value as the window shows it: a path as its file name, a size as "32 × 24".
QString value_text(const std::string& value) {
    QString text = QString::fromStdString(value);
    static const QRegularExpression size(
        QStringLiteral(R"(^(\d+) x (\d+) pixels with (\d+) channels?$)"));
    if (const QRegularExpressionMatch match = size.match(text); match.hasMatch()) {
        QString shown = match.captured(1) + QStringLiteral(" × ") + match.captured(2);
        if (match.captured(3) != QStringLiteral("1")) {
            shown += QStringLiteral(" × ") + match.captured(3);
        }
        return shown;
    }
    if (text.contains(QLatin1Char('/')) || text.contains(QLatin1Char('\\'))) {
        return QFileInfo(text).fileName();
    }
    return text;
}

/// The message without the subject in front.
std::string without_subject(const std::string& message, const std::string& subject) {
    if (subject.empty()) {
        return message;
    }
    for (const std::string& front : {subject + ": ", subject + " "}) {
        if (message.starts_with(front)) {
            return message.substr(front.size());
        }
    }
    return message;
}

QString capitalised(QString text) {
    if (!text.isEmpty()) {
        text[0] = text[0].toUpper();
    }
    return text;
}

} // namespace

QString message_text(const std::string& message, const std::string& subject) {
    const std::string text = without_subject(message, subject);
    const std::vector<std::regex>& all = patterns();
    for (std::size_t i = 0; i < forms.size(); ++i) {
        std::smatch match;
        if (!std::regex_match(text, match, all[i])) {
            continue;
        }
        QString shown = QCoreApplication::translate(context, forms[i].window);
        for (std::size_t value = 1; value < match.size(); ++value) {
            shown.replace(QStringLiteral("{%1}").arg(value), value_text(match[value].str()));
        }
        return shown;
    }
    return capitalised(QString::fromStdString(text));
}

bool has_message_text(std::string_view form) {
    return std::any_of(forms.begin(), forms.end(),
                       [&](const Form& known) { return known.engine == form; });
}

std::size_t message_text_count() { return forms.size(); }

} // namespace starbench::app::calibration
