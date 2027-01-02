// SPDX-License-Identifier: GPL-3.0-or-later

#include "pipeline_texts.h"

#include "calibration_texts.h"
#include "file_io.h"
#include "language.h"
#include "master_assignment.h"

#include <starbench/debayer.h>
#include <starbench/preprocessing_report.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QLocale>
#include <QStringList>

#include <algorithm>
#include <map>
#include <memory>
#include <regex>
#include <utility>

namespace starbench::app::pipeline {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(PreprocessingTexts)
};

constexpr const char* finding_context = "starbench::app::PreprocessingFindings";
constexpr const char* run_context = "starbench::app::PreprocessingRun";

// The forms of the findings (plan_message_forms), each the text the window shows: the engine's
// form translated, its values in the same places.
const char* const finding_forms[] = {
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings", "Choose an output folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings", "The output folder {1} is a file."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "There is nothing to do: add frames."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The path {1} is longer than the system takes ({2} characters)."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The run needs {1} at its peak, but {2} are free on the drive of the output "
                      "folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The run needs {1} at its peak, and only {2} are free on the drive of the "
                      "output folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings", "No file can be written in {1}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} exists already; choose Replace for existing results or another output "
                      "folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} file(s) cannot be read and are left out."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} file(s) are of unknown kind and are left out."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the {2} fits with a doubt: {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings", "{1}: no {2} fits: {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: no master to calibrate them with."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "Groups sharing a master need the same overscan regions."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: overscan lies outside the frame."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the setting {2} does not fit: {3}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the setting {2} has no effect in Preprocessing; the file format of the "
                      "run decides."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the setting {2} has no effect in Preprocessing; the run's choice for "
                      "existing results decides."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the setting {2} has no effect in Preprocessing; a frame that fails "
                      "never stops the others."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the setting {2} has no effect in Preprocessing; calibrated lights are "
                      "always 32-bit floating point."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the setting {2} has no effect while Cosmetic Correction is on, whose "
                      "settings decide."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} has own settings of {2}, which is not among the frames of the plan; "
                      "they are not used."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "Lights {1}: only {2} light(s); rejection needs at least {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: only {2} light(s); rejection needs at least {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: {2} lights are fewer than the {3} that the defects that recur need; "
                      "none are looked for."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The lights {1} are of a colour camera and are not debayered: registration "
                      "mixes the colours of their filters, and their integration is grey."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The lights {1} have a pattern of colour filters that Debayer does not know, "
                      "such as X-Trans ({2}). With Debayer off for them, they give a grey image "
                      "without their colours."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} file(s) hold several images; only the first image of each is used."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The reference chosen for {1}, {2}, is not among its lights; the light of "
                      "the sharpest stars is chosen in the run."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "Integration needs Star Alignment, which is off."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} needs Integration, which is off."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "Frame Review of {1}: {2} of its rules cannot be read and are left out."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "Review before integrating is on for {1} stack(s): the run of the "
                      "Preprocessing window stops for their review before local normalisation "
                      "and integration; the command line, Python and assistants do not stop and "
                      "integrate the lights the rules keep."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: {2} light(s) are left out by hand at its review."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} light(s) left out by hand are in no stack of the plan, such as {2}; "
                      "they change nothing."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} integrates lights of {2} exposures together: {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} weighs by a header keyword, which an arrangement does not name: choose "
                      "the weights by noise, by PSF signal or by exposure time instead."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "Another run of preprocessing writes into {1}: wait until it has ended, or "
                      "choose another output folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} of {2} steps are taken from an earlier run: their settings are "
                      "unchanged, and their frames by path, size and time of change."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} of {2} steps are taken from an earlier run: their settings are "
                      "unchanged, and their frames by their content."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The record of the earlier run in {1} is not trusted, as {2}: no result is "
                      "taken from it."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} exists already, but the record of the earlier run does not know it; "
                      "choose Replace for existing results or another output folder."),
    QT_TRANSLATE_NOOP(
        "starbench::app::PreprocessingFindings",
        "The output folder holds {1} result(s) of the plan, such as {2}, but no trusted "
        "record of the run that made them: Skip takes results only through that "
        "record. Choose Replace for existing results to make them again, or another "
        "output folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} takes its reference from a file, which an arrangement does not name: "
                      "choose the best frames or the best frame."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} takes local normalisation data, but the stack is not normalised "
                      "locally: switch Local Normalisation on or choose another normalisation."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "Lights of {1} have names in common: the data of its local normalisation "
                      "are written beside the registered lights."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the scale of {2} px needs lights of twice its size; {3} px is used, "
                      "the largest that fits {4} x {5} px."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: the lights of {2} x {3} px are smaller than twice the least scale of "
                      "Local Normalisation; the stack is integrated without it."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} weights the lights by {2}, {3} by {4}: a stack and its drizzled stack "
                      "are weighted differently."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} has several stacks of {2}; the colour images take the one whose "
                      "integration holds the most exposure, by the plan {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} is not made: Masters is off for these frames."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The lights {1} are not calibrated: Calibration is off for them."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} takes no own settings of a {3}: those of {2} are not used."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1} needs {2}, which is off for {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "The memory budget of {1} lies outside what a run takes ({2} to {3} "
                      "MiB)."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: no colour image of the palette {2} is made: no stack of {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: its stacks make no colour image: there are no stacks of red, green and "
                      "blue, nor of H-alpha and O III."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingFindings",
                      "{1}: its stacks are cropped each to the area its own lights cover; the "
                      "colour image {2} needs stacks of one size."),
};

// The forms of the texts a run and a plan compose (preprocessing_run.cpp, preprocessing_plan.cpp
// and the remarks of preprocessing_masters.cpp), each the text the window shows. A text is
// matched whole first, so the more particular of two forms that both match stands first.
const char* const run_forms[] = {
    // Titles of steps and parts of titles.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Master bias: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Master dark: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Master flat: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Lights {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Calibration: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Line Pattern: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Debayer: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Reference of {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Star Alignment: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Frame Review: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Local Normalisation: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Local Normalisation of {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Integration: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Integration of {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Drizzle Integration: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Drizzle Integration of {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Combine Channels: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Combine Channels of {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Plate Solve: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "no filter"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "no exposure"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Bias frames"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Kind unknown"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Files that cannot be read"),
    // The masters' roles, and the notes that name them.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master to subtract"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master dark"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master flat"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master bias"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master to subtract: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master dark: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master flat: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "master bias: {1}"),
    // The remarks about masters.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another size ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another binning ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another gain ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another offset ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another readout mode ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another exposure ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "the frames record no exposure time"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "records no exposure time"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another filter ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "the lights record no exposure time"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another temperature ({1} against {2})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "from another night ({1})"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "the night cannot be compared"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1} fits as well"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "the master of {1} frames {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "another master"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "scaled from {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "the master chosen before is no longer in the list"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "no bias or dark fits: the flats are combined without subtracting one, so "
                      "their master keeps the bias"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "no dark of {1} fits"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "no dark fits"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "there are darks of {1}: scale the dark, or add a dark of the lights' "
                      "exposure"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "no flat fits"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "no flat of filter {1} fits"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "no bias fits"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "scaling the dark needs a master bias, and none fits"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "the dark holds no bias, and no master bias fits"),
    // Notes of the steps.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Drizzled from the calibrated colour mosaics, colour by colour."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Drizzled from the debayered lights: superpixel debayering halves them, so "
                      "their mosaics do not fit the registration."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Drizzled from the debayered lights: the weights by PSF signal need them; "
                      "other weights drizzle the colour mosaics."),
    // The states the run gives a step.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "{1} exists already; choose Replace for existing results to make it again."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Not run: {1} did not succeed."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Cancelled."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "The logs cannot be written: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Not run: none of its lights was calibrated in this run."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Not run: none of its lights was registered in this run."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Not run: the stack was not integrated in this run."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Not run: none of the lights the integration took is in the registration."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Not run: the run was given no star catalogue."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Not run: {1} was not made in this run."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The record of the run cannot be written, so the step writes nothing: {1}"),
    // The review before integrating.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Waits for the review of {1}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Waits for {1}, which waits for the review."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Every light of the stack is left out."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Waiting for the review of {1} stack(s) after {2}: look through their "
                      "lights in Frame Review, then continue the run."),
    // What a step to complete took of its earlier run.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: took the existing {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Took the {1} existing calibrated light(s) in {2}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Took the {1} existing debayered light(s) in {2}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Took the {1} existing light(s) without the line pattern in {2}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Took {1} that existed."),
    // Masters.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Made {1} from {2} frame(s)."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Subtracted {1}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Combined on {1}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Resampled on {1}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: median {2}, noise {3}, scale {4}"),
    // Calibration, line pattern and debayering.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Calibrated {1} of {2} light(s) into {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Defects that recur: {1} hot and {2} cold pixels."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Too few lights to look for defects that recur."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: calibrated into {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "the dark fits and is not scaled, its factor measures {1} +- {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "dark scaled by {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1} defective pixels replaced"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: not started"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Removed the line pattern from {1} of {2} light(s) into {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Debayered {1} of {2} light(s) by {3} into {4}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: debayered into {2}"),
    // The reference and the registration.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "None of the target's lights was calibrated in this run."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "No light of the target has stars."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Chose {1} among {2} light(s): {3} stars, FWHM {4} px."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Of the lights with at least three quarters of the most stars, it has the "
                      "smallest median FWHM, then elongation."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "The target has no reference."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The chosen reference {1} was not produced or taken in this run."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "The review stop could not be saved."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Registered {1} of {2} light(s) onto {3} into {4}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: {2} stars, FWHM {3} px"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "the reference"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1} pairs, RMS {2} px"),
    // Frame Review.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "No rules: all {1} light(s) are kept."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Fewer than {1} lights: all {2} are kept."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Kept {1} of {2} light(s); {3} left out by the rules."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: left out by hand at the review"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: left out by {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "{1}: FWHM {2} px, {3} stars, eccentricity {4}, PSF signal weight {5}, "
                      "weight {6}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "{1}: FWHM {2} px, {3} stars, eccentricity {4}, PSF signal weight {5}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "The rules left every light out."),
    // Integration.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "{1}: left out, it has no local normalisation data."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "No light has local normalisation data."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Integrated {1} of {2} light(s) into {3} with {4} (automatic by count: {5} "
                      "lights), weights by {6}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Integrated {1} of {2} light(s) into {3} with {4}, weights by {5}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Normalised locally."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Normalised locally for the rejection."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Normalised locally for the result."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Written as its red, green and blue channels as well."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Written as its red, green and blue channels."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Noise {1}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Sensor noise model: gain {1} e-/DN from the header (EGAIN), read noise {2} "
                      "e-."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Sensor noise model: gain {1} e-/DN, read noise {2} e-."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: weight {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: left out, {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: left out"),
    // Local normalisation.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: marked invalid, {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: brightness {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Normalised {1} of {2} light(s) at the scale {3} px to {4}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1} marked invalid."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: into {2}"),
    // Drizzle, colour images and plate solving.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Drizzled {1} of {2} light(s) into {3} at {4} x, {5} x {6} px, from the "
                      "colour mosaics colour by colour."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Drizzled {1} of {2} light(s) into {3} at {4} x, {5} x {6} px."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Made {1} from {2}, the lightness from {3}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Made {1} from {2}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1} stays unsolved: {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Solved {1}: centre RA {2} deg, Dec {3} deg, {4} arcsec/px, rotation {5} "
                      "deg, RMS {6} arcsec from {7} stars."),
    // Arrangement files.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The file is no arrangement of Preprocessing: it is no JSON object."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The file is no arrangement of Preprocessing: its format is not "
                      "\"starbench-preprocessing\"."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The arrangement has no version this program knows."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The arrangement is of version 1, which the earlier Preprocessing window "
                      "wrote; arrangements of that version are not read."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "Add its frames to Preprocessing anew."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The arrangement is of version {1}, written by a newer program; this one "
                      "reads version 2."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "The arrangement {1} cannot be read."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The arrangement cannot be written: {1}."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The folder {1} holds no record or arrangement of a run (logs/journal.json, "
                      "logs/arrangement.json)."),
    // A run refused (run_plan): the output folder is another run's, cannot be written, or holds
    // results that Skip cannot take (in its sentences, as translate splits them).
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Another run of preprocessing writes into {1}: wait until it has ended, or "
                      "choose another output folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "The output folder holds {1} result(s) of the plan, such as {2}, but no "
                      "trusted record of the run that made them: Skip takes results only through "
                      "that record."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Choose Replace for existing results to make them again, or another output "
                      "folder."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "No file can be written in {1}."),
    // The frame files of a file or folder (frame_files).
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: there is no such file or folder"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "{1}: the folder cannot be read: {2}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "{1}: the folder holds no FITS, XISF, TIFF or camera raw file"),
    // The record of an earlier run (preprocessing_journal.cpp): why it is not trusted, and what
    // a step taken from it says.
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "it cannot be read"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "it is no JSON object"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "it is of another format version"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "it was written by version {1} of the program"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "it is of another format"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "it has no member {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its member {1} is no text"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its member {1} is no number"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its member {1} is not a valid count"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its member {1} is no list"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its member {1} is no object"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its member {1} holds what is no path"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "a step lacks its key, digest or state"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its measures are no list"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its publication log is invalid"),
    QT_TRANSLATE_NOOP(
        "starbench::app::PreprocessingRun",
        "the lights of the finished step {1} disagree with the plan or its producers"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its steps or files are no list"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "a file lacks its size"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "a step is of a kind not known: {1}"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "the finished step {1} lacks its files"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "the finished step {1} lacks its reference"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "the finished step {1} lacks the lights it kept"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "the finished step {1} lacks the lights it integrated"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "the finished step {1} lacks its registration record, or it cannot be read"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun", "its latest run is no object"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "it lists {1} among the files of a step, which the plan does not make in "
                      "the output folder"),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "Its intermediate files were removed after the earlier run; no step of this "
                      "run needs them."),
    QT_TRANSLATE_NOOP("starbench::app::PreprocessingRun",
                      "{1}: its integration took {2} s, the most of the {3} stacks of its "
                      "filter."),
};

/// The form as a pattern that captures its values. A value holds no end of a sentence and no
/// "; ", which join the sentences and parts of a text (translate splits them).
std::regex pattern_of(std::string_view form) {
    std::string pattern;
    for (std::size_t i = 0; i < form.size(); ++i) {
        if (form[i] == '{') {
            pattern += "((?:(?!; |\\. ).)+?)";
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

const std::vector<std::regex>& run_patterns() {
    static const std::vector<std::regex> made = [] {
        std::vector<std::regex> all;
        for (const char* form : run_forms) {
            all.push_back(pattern_of(form));
        }
        return all;
    }();
    return made;
}

/// The engine's words that the window translates as they stand: the labels of the processes
/// and the options of the choices a run names by their identifiers (the rejection, the weights,
/// the method of debayering).
const std::map<std::string, QString>& own_words() {
    // Made anew when the language changes: the map is small.
    thread_local std::map<std::string, QString> words;
    thread_local QString made_for;
    const QString language = QCoreApplication::translate(run_context, "Cancelled.");
    if (words.empty() || made_for != language) {
        words.clear();
        made_for = language;
        for (const pre::ProcessId process : pre::all_process_ids()) {
            words[pre::process_declaration(process).label] = process_name(process);
        }
        const auto add_options = [](pre::ProcessId process, const char* parameter) {
            const ProcessDeclaration& english = pre::process_declaration(process);
            const ProcessDeclaration& shown = declaration(process);
            for (std::size_t p = 0; p < english.parameters.size(); ++p) {
                if (english.parameters[p].identifier != parameter) {
                    continue;
                }
                const auto* choice = std::get_if<ChoiceParameter>(&english.parameters[p].kind);
                const auto* translated = std::get_if<ChoiceParameter>(&shown.parameters[p].kind);
                if (choice == nullptr || translated == nullptr) {
                    continue;
                }
                for (std::size_t o = 0;
                     o < choice->options.size() && o < translated->options.size(); ++o) {
                    words[choice->options[o].identifier] = to_qstring(translated->options[o].label);
                }
            }
        };
        add_options(pre::ProcessId::integration, "rejection");
        add_options(pre::ProcessId::integration, "weights");
        add_options(pre::ProcessId::debayer, "method");
    }
    return words;
}

struct Translated {
    QString text;
    bool known = false;
};

Translated translate(const std::string& text, int depth);

/// A value put into a form: translated where it is one of the engine's words, else as it is.
QString value_text(const std::string& value, int depth) {
    if (const auto found = own_words().find(value); found != own_words().end()) {
        return found->second;
    }
    const Translated translated = translate(value, depth + 1);
    return translated.known ? translated.text : QString::fromStdString(value);
}

/// The text by the first form that matches it whole.
std::optional<QString> by_form(const std::string& text, int depth) {
    const std::vector<std::regex>& patterns = run_patterns();
    for (std::size_t i = 0; i < patterns.size(); ++i) {
        std::smatch match;
        if (!std::regex_match(text, match, patterns[i])) {
            continue;
        }
        QString shown = QCoreApplication::translate(run_context, run_forms[i]);
        for (std::size_t value = 1; value < match.size(); ++value) {
            shown.replace(QStringLiteral("{%1}").arg(value), value_text(match[value].str(), depth));
        }
        return shown;
    }
    return std::nullopt;
}

/// Splits the text at each separator.
std::vector<std::string> split(const std::string& text, std::string_view separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t end = text.find(separator, start);
        if (end == std::string::npos) {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, end - start));
        start = end + separator.size();
    }
}

Translated translate(const std::string& text, int depth) {
    if (text.empty()) {
        return {QString(), true};
    }
    if (depth > 4) {
        return {QString::fromStdString(text), false};
    }
    if (const auto found = own_words().find(text); found != own_words().end()) {
        return {found->second, true};
    }
    // Sentences first, then the text by its form, then the parts of a detail and of a title.
    if (text.find(". ") != std::string::npos) {
        std::vector<std::string> parts = split(text, ". ");
        for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
            parts[i] += '.';
        }
        QStringList shown;
        bool known = true;
        for (const std::string& part : parts) {
            const Translated each = translate(part, depth + 1);
            shown << each.text;
            known = known && each.known;
        }
        return {shown.join(QLatin1Char(' ')), known};
    }
    if (const auto shown = by_form(text, depth)) {
        return {*shown, true};
    }
    if (text.find("; ") != std::string::npos) {
        QStringList shown;
        bool known = true;
        for (const std::string& part : split(text, "; ")) {
            const Translated each = translate(part, depth + 1);
            shown << each.text;
            known = known && each.known;
        }
        return {shown.join(QStringLiteral("; ")), known};
    }
    if (text.find(" · ") != std::string::npos) {
        // A title: its parts are the engine's words or the frames' own (a filter, a name).
        QStringList shown;
        for (const std::string& part : split(text, " · ")) {
            shown << value_text(part, depth);
        }
        return {shown.join(QStringLiteral(" · ")), true};
    }
    return {QString::fromStdString(text), false};
}

} // namespace

const std::vector<pre::ProcessId>& shown_processes() {
    static const std::vector<pre::ProcessId> processes{pre::ProcessId::masters,
                                                       pre::ProcessId::calibration,
                                                       pre::ProcessId::cosmetic_correction,
                                                       pre::ProcessId::debayer,
                                                       pre::ProcessId::star_alignment,
                                                       pre::ProcessId::frame_review,
                                                       pre::ProcessId::local_normalisation,
                                                       pre::ProcessId::integration,
                                                       pre::ProcessId::drizzle_integration,
                                                       pre::ProcessId::combine_channels,
                                                       pre::ProcessId::plate_solve};
    return processes;
}

const ProcessDeclaration& declaration(pre::ProcessId process) {
    // One per process and language: a form keeps the declaration it was made from, so a
    // declaration made once stays.
    static std::map<std::pair<pre::ProcessId, QString>, std::unique_ptr<ProcessDeclaration>> made;
    const QString language = QCoreApplication::translate(run_context, "Cancelled.");
    auto& slot = made[{process, language}];
    if (!slot) {
        slot = std::make_unique<ProcessDeclaration>(
            translated_command_declaration(pre::process_declaration(process)));
    }
    return *slot;
}

QString process_name(pre::ProcessId process) {
    return to_qstring(translated_engine_text(pre::process_identifier(process),
                                             pre::process_declaration(process).label));
}

QString preset_name(pre::Preset preset) {
    switch (preset) {
    case pre::Preset::quick:
        return Texts::tr("Quick");
    case pre::Preset::balanced:
        return Texts::tr("Balanced");
    case pre::Preset::thorough:
        break;
    }
    return Texts::tr("Thorough");
}

QString severity_name(pre::Severity severity) {
    switch (severity) {
    case pre::Severity::problem:
        return Texts::tr("Problem");
    case pre::Severity::warning:
        return Texts::tr("Warning");
    case pre::Severity::note:
        break;
    }
    return Texts::tr("Note");
}

QString severity_heading(pre::Severity severity) {
    switch (severity) {
    case pre::Severity::problem:
        return Texts::tr("Problems");
    case pre::Severity::warning:
        return Texts::tr("Warnings");
    case pre::Severity::note:
        break;
    }
    return Texts::tr("Notes");
}

QString state_name(pre::StepState state) {
    switch (state) {
    case pre::StepState::waiting:
        return Texts::tr("waiting");
    case pre::StepState::running:
        return Texts::tr("running");
    case pre::StepState::done:
        return Texts::tr("done");
    case pre::StepState::done_with_failures:
        return Texts::tr("partly done");
    case pre::StepState::failed:
        return Texts::tr("failed");
    case pre::StepState::not_run:
        return Texts::tr("not run");
    case pre::StepState::cancelled:
        break;
    }
    return Texts::tr("cancelled");
}

QString kind_name(pre::FrameKind kind) {
    switch (kind) {
    case pre::FrameKind::bias:
        return Texts::tr("Bias");
    case pre::FrameKind::dark:
        return Texts::tr("Darks");
    case pre::FrameKind::flat:
        return Texts::tr("Flats");
    case pre::FrameKind::light:
        break;
    }
    return Texts::tr("Lights");
}

QString kind_singular(pre::FrameKind kind) {
    switch (kind) {
    case pre::FrameKind::bias:
        return Texts::tr("Bias");
    case pre::FrameKind::dark:
        return Texts::tr("Dark");
    case pre::FrameKind::flat:
        return Texts::tr("Flat");
    case pre::FrameKind::light:
        break;
    }
    return Texts::tr("Light");
}

QString role_name(pre::Role role) {
    switch (role) {
    case pre::Role::subtract:
        return Texts::tr("Subtract");
    case pre::Role::dark:
        return Texts::tr("Dark");
    case pre::Role::flat:
        return Texts::tr("Flat");
    case pre::Role::bias:
        break;
    }
    return Texts::tr("Bias");
}

QString existing_name(ExistingResults existing) {
    switch (existing) {
    case ExistingResults::fail:
        return Texts::tr("Fail");
    case ExistingResults::replace:
        return Texts::tr("Replace");
    case ExistingResults::skip:
        break;
    }
    return Texts::tr("Skip");
}

QString intermediates_name(pre::Intermediates intermediates) {
    switch (intermediates) {
    case pre::Intermediates::remove:
        return Texts::tr("Remove");
    case pre::Intermediates::keep_calibrated:
        return Texts::tr("Keep Calibrated");
    case pre::Intermediates::keep_all:
        break;
    }
    return Texts::tr("Keep All");
}

QString keep_apart_name(pre::KeepApartScope scope) {
    switch (scope) {
    case pre::KeepApartScope::groups:
        return Texts::tr("in groups");
    case pre::KeepApartScope::stacks:
        return Texts::tr("in stacks");
    case pre::KeepApartScope::both:
        break;
    }
    return Texts::tr("in both");
}

QString place_name(const pre::Place& place) {
    switch (place.kind) {
    case pre::PlaceKind::frames:
        return Texts::tr("Frames");
    case pre::PlaceKind::masters:
        return place.process ? process_name(*place.process) : Texts::tr("Calibration");
    case pre::PlaceKind::process:
        return place.process ? process_name(*place.process) : Texts::tr("Check");
    case pre::PlaceKind::run:
        break;
    }
    return Texts::tr("Run");
}

QString finding_text(const pre::Finding& finding) {
    for (const char* form : finding_forms) {
        if (finding.form != form) {
            continue;
        }
        QString shown = QCoreApplication::translate(finding_context, form);
        for (std::size_t i = 0; i < finding.values.size(); ++i) {
            QString value = value_text(finding.values[i], 0);
            // The setting, by its label.
            if (i == 1 && finding.form.starts_with("{1}: the setting {2} ") &&
                finding.place.process) {
                for (const ParameterDeclaration& parameter :
                     declaration(*finding.place.process).parameters) {
                    if (parameter.identifier == finding.values[i]) {
                        value = to_qstring(parameter.label);
                    }
                }
            }
            shown.replace(QStringLiteral("{%1}").arg(i + 1), value);
        }
        return shown;
    }
    return QString::fromStdString(finding.text());
}

bool has_finding_text(std::string_view form) {
    return std::any_of(std::begin(finding_forms), std::end(finding_forms),
                       [&](const char* known) { return form == known; });
}

std::size_t finding_text_count() { return std::size(finding_forms); }

QString engine_text(const std::string& text) { return translate(text, 0).text; }

bool engine_text_known(const std::string& text) { return translate(text, 0).known; }

QString report_line_text(const std::string& line) {
    const std::size_t colon = line.find(": ");
    if (colon == std::string::npos) {
        return engine_text(line);
    }
    const Translated translated = translate(line, 0);
    if (translated.known) {
        return translated.text;
    }
    return QString::fromStdString(line.substr(0, colon + 2)) +
           calibration::message_text(line.substr(colon + 2));
}

QString group_title(const pre::Group& group, const std::vector<pre::Frame>& frames) {
    return engine_text(pre::group_title(group, frames));
}

QString remark_text(const pre::Remark& remark, const std::vector<pre::Group>& groups,
                    const std::vector<pre::Frame>& frames) {
    preprocessing::RemarkSubjects subjects;
    subjects.size = [&groups](std::size_t group) {
        if (group >= groups.size()) {
            return QString();
        }
        const pre::FrameFacts& facts = groups[group].facts;
        QString text = QStringLiteral("%1 × %2").arg(facts.width).arg(facts.height);
        if (facts.channels > 1) {
            text += Texts::tr(", %n channels", nullptr, static_cast<int>(facts.channels));
        }
        return text;
    };
    subjects.master = [&groups, &frames](std::size_t group) {
        if (group >= groups.size()) {
            return QString();
        }
        const pre::Group& master = groups[group];
        if (master.master && !master.frames.empty()) {
            return QFileInfo(QString::fromStdString(frames[master.frames.front()].path)).fileName();
        }
        return Texts::tr("the master of %1 %2")
            .arg(master.kind ? kind_name(*master.kind).toLower() : QString(),
                 pipeline::group_title(master, frames));
    };
    return preprocessing::remark_text(remark, subjects);
}

QString bytes_text(std::uint64_t bytes) { return to_qstring(pre::bytes_text(bytes)); }

QString exposure_tolerance_text(const pre::Tolerance& tolerance) {
    const auto number = [](double value) { return QLocale::c().toString(value, 'g', 6); };
    switch (tolerance.kind) {
    case pre::Tolerance::Kind::any:
        return Texts::tr("any");
    case pre::Tolerance::Kind::seconds:
        return Texts::tr("%1 s").arg(number(tolerance.value));
    case pre::Tolerance::Kind::relative:
        break;
    }
    return Texts::tr("%1 %").arg(number(tolerance.value * 100.0));
}

std::optional<pre::Tolerance> exposure_tolerance_from_text(const QString& text) {
    QString plain = text.trimmed();
    if (plain.compare(Texts::tr("any"), Qt::CaseInsensitive) == 0 ||
        plain.compare(QStringLiteral("any"), Qt::CaseInsensitive) == 0) {
        return pre::Tolerance{pre::Tolerance::Kind::any, 0.0};
    }
    // "2,5 %" as "2.5%": the decimal comma of the user's language, and no spaces.
    plain.remove(QLatin1Char(' '));
    plain.replace(QLatin1Char(','), QLatin1Char('.'));
    if (plain.endsWith(QLatin1Char('S'))) {
        plain.chop(1);
        plain += QLatin1Char('s');
    }
    return pre::tolerance_from_text(plain.toStdString());
}

QString recognition_summary(const pre::RecognitionOptions& options) {
    QStringList parts;
    parts << (options.kind_from_path ? Texts::tr("kinds from names")
                                     : Texts::tr("kinds from the header"));
    if (!options.path_values) {
        parts << Texts::tr("no values from the path");
    } else if (options.path_before_header) {
        parts << Texts::tr("path values first");
    } else {
        parts << Texts::tr("path values");
    }
    if (options.xisf_properties) {
        parts << Texts::tr("XISF properties");
    }
    return parts.join(QStringLiteral(" · "));
}

namespace {

/// Where a value of a frame came from, as a tooltip says it.
QString source_text(pre::ValueSource source) {
    switch (source) {
    case pre::ValueSource::user:
        return Texts::tr("set here");
    case pre::ValueSource::header:
        return Texts::tr("from the header");
    case pre::ValueSource::xisf_property:
        return Texts::tr("from an XISF property");
    case pre::ValueSource::folder_name:
        return Texts::tr("from a folder name");
    case pre::ValueSource::file_name:
        return Texts::tr("from the file name");
    case pre::ValueSource::none:
        break;
    }
    return Texts::tr("not known");
}

} // namespace

QStringList recognised_lines(const pre::Frame& frame) {
    QStringList lines;
    if (frame.kind_choice) {
        lines << Texts::tr("%1, set here").arg(kind_singular(*frame.kind_choice));
    }
    if (!frame.facts) {
        return lines;
    }
    const pre::FrameFacts& facts = *frame.facts;
    if (!frame.kind_choice) {
        if (!facts.kind) {
            lines << Texts::tr("Kind unknown: set it in the menu");
        } else if (facts.kind.source == pre::ValueSource::header) {
            lines << Texts::tr("%1, from IMAGETYP").arg(kind_singular(*facts.kind));
        } else {
            lines << Texts::tr("%1, %2").arg(kind_singular(*facts.kind),
                                             source_text(facts.kind.source));
        }
    }
    const auto number = [](double value) { return QLocale::c().toString(value, 'g', 6); };
    const auto from_elsewhere = [&](const QString& what, const auto& value, const QString& shown) {
        if (value && value.source != pre::ValueSource::header &&
            value.source != pre::ValueSource::none) {
            lines << Texts::tr("%1 %2, %3").arg(what, shown, source_text(value.source));
        }
    };
    if (facts.filter) {
        from_elsewhere(Texts::tr("Filter"), facts.filter, QString::fromStdString(*facts.filter));
    }
    if (facts.exposure) {
        from_elsewhere(Texts::tr("Exposure"), facts.exposure,
                       Texts::tr("%1 s").arg(number(*facts.exposure)));
    }
    if (facts.gain) {
        from_elsewhere(Texts::tr("Gain"), facts.gain, number(*facts.gain));
    }
    if (facts.temperature) {
        from_elsewhere(Texts::tr("Temperature"), facts.temperature,
                       Texts::tr("%1 °C").arg(number(*facts.temperature)));
    }
    for (const pre::PathConflict& conflict : facts.path_conflicts) {
        lines << (conflict.path_taken
                      ? Texts::tr("%1: the header says %2, the path %3; the path's is taken.")
                      : Texts::tr("%1: the header says %2, the path %3; the header's is taken."))
                     .arg(QString::fromStdString(conflict.key),
                          QString::fromStdString(conflict.header_value),
                          QString::fromStdString(conflict.path_value));
    }
    return lines;
}

QString earlier_time_text(const std::string& earlier) {
    const QDateTime time = QDateTime::fromString(QString::fromStdString(earlier), Qt::ISODate);
    if (!time.isValid()) {
        return QString::fromStdString(earlier);
    }
    return time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString taken_state_text(const std::string& earlier) {
    return Texts::tr("taken from the run of %1").arg(earlier_time_text(earlier));
}

QString report_text(const pre::Plan& plan, const std::vector<pre::StepReport>& reports) {
    QString text = Texts::tr("Preprocessing into %1")
                       .arg(QString::fromStdString(plan.output_folder.string())) +
                   QLatin1Char('\n');
    text += Texts::tr("Room on disk: %1 at the peak, %2 at the end")
                .arg(bytes_text(plan.peak_bytes), bytes_text(plan.final_bytes)) +
            QLatin1Char('\n');
    for (const pre::Severity severity :
         {pre::Severity::problem, pre::Severity::warning, pre::Severity::note}) {
        QStringList lines;
        for (const pre::Finding& finding : plan.findings) {
            if (finding.severity == severity) {
                lines << QStringLiteral("  %1 (%2)")
                             .arg(finding_text(finding), place_name(finding.place));
            }
        }
        if (!lines.isEmpty()) {
            text += QStringLiteral("%1 (%2)\n").arg(severity_heading(severity)).arg(lines.size()) +
                    lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
        }
    }
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const pre::Step& step = plan.steps[i];
        const pre::StepReport waiting;
        const pre::StepReport& report = i < reports.size() ? reports[i] : waiting;
        text += QStringLiteral("\n%1. %2: %3\n")
                    .arg(i + 1)
                    .arg(engine_text(step.title), report.earlier.empty()
                                                      ? state_name(report.state)
                                                      : taken_state_text(report.earlier));
        if (!report.summary.empty()) {
            text += QStringLiteral("  ") + engine_text(report.summary) + QLatin1Char('\n');
        }
        if (!report.reason.empty()) {
            text += QStringLiteral("  ") + engine_text(report.reason) + QLatin1Char('\n');
        }
        for (const std::string& note : step.notes) {
            text += QStringLiteral("  ") + Texts::tr("Note: %1").arg(engine_text(note)) +
                    QLatin1Char('\n');
        }
        for (const std::string& failure : report.failures) {
            text += QStringLiteral("  ") + Texts::tr("Failed: %1").arg(report_line_text(failure)) +
                    QLatin1Char('\n');
        }
        for (const std::string& warning : report.warnings) {
            text += QStringLiteral("  ") + Texts::tr("Warning: %1").arg(report_line_text(warning)) +
                    QLatin1Char('\n');
        }
        for (const std::string& detail : report.details) {
            text += QStringLiteral("    ") + engine_text(detail) + QLatin1Char('\n');
        }
    }
    return text;
}

} // namespace starbench::app::pipeline
