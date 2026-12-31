# SPDX-License-Identifier: GPL-3.0-or-later

"""Starbench: processing of astronomical images.

    import starbench

    image = starbench.load_image("M31.fits")
    for channel in starbench.image_statistics(image):
        print(channel.median, channel.mad)
    starbench.auto_stretch(image, background_target=0.2)
    samples = image.samples            # numpy float32 array (channels, height, width), no copy
    starbench.save_image(image, "M31-stretched.tif", samples="u16")

Images. An Image holds 32-bit floating-point samples, nominally 0 to 1, with header keywords, an
ICC profile and, from an XISF file that has one, a DisplayFunction (how the image is meant to be
shown on the screen; it never changes the samples, and saving as XISF writes it as it is).
Image(array) makes one from an array of shape (height, width) or (channels,
height, width) and any integer or floating-point dtype, converted to float32 and copied.
Image.samples is a writable numpy view of the image's memory, without a copy; it keeps that
memory alive also after the image is deleted. image.copy() makes an independent copy.

Processes. Each process has a function of its name, such as starbench.midtone_stretch(image,
midtone=0.2), generated from its declaration; starbench.apply(image, "midtone_stretch",
midtone=0.2) does the same. Processes change the image in place and return None. A process that
fails, is cancelled or is interrupted by Ctrl-C leaves the image exactly as it was. Views taken
before a process show its result if the image keeps its size; otherwise they keep the samples
from before. starbench.processes() and starbench.process(identifier) give the declarations:
parameters, defaults, allowed values and help texts, and the credits of a process that takes up
another free program's method or code (ProcessDeclaration.credits, also in the docstring).

Header. Image.keywords is the header of an image, a list of Keyword (name, value, comment).
read_header(path) reads that of a file without its pixels, keyword_uses(name) tells what reads a
keyword, and image_properties(image or path) gives the typed properties Starbench holds, such as
the astrometric solution. file_written(path) returns the file timestamp as text or None if absent.
The process image_header edits a header with a list of edits, one per line, applied in place
like every process:

    starbench.image_header(image, edits="set FILTER = 'Ha' / filter used\nremove AIRMASS")

Colour profiles. The samples of every colour image are taken as sRGB. colour_profile(image) says
whether the ICC profile of an image (Image.icc_profile) agrees, and starbench.convert_to_srgb(image)
converts one that is in another colour space, such as Display P3 or ProPhoto RGB.

Documents. A Document is an image as a stack of layers with masks and blend modes, a selection
and one history with undo and redo, as the program shows it:

    document = starbench.Document(image)            # one pixel layer 'Image', a copy
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.2)
    document.set_layer_opacity(curve, 0.5)
    document.select_ellipse(100, 80, 300, 240, feather=4)
    document.apply("gaussian_blur", layer=document.layers[0], radius=2)
    document.undo()
    result = document.flattened_image()             # an Image with the document's metadata

save_project(document, path) writes a document with its layers as a Starbench project, an XISF
file whose image is the composed picture; read_project(path) reads it back.

Layers are named by identifiers (ints that never come to mean another layer); document.layers
gives Layer snapshots, which keep their values when the document changes. A layer clipped to the
layer below it (clipped=True, or set_layer_clipped) acts only on that layer and shows only where it
shows. Images the document hands out (layer pixels and masks, the selection, render()) are
read-only numpy views without a copy, valid for as long as they exist; images given to it are
copied. Errors of the document raise DocumentError. The history keeps older states in a
HistoryStorage: in memory, recomputed or, if a directory is set, on disk.

External tools. Some processes are bridges to programs of other authors (GraXpert, StarNet2,
Siril, the RC-Astro command line, DeepSNR), which Starbench neither contains nor installs: their
declaration names the tool in external_tool. Such a process runs the program as a separate
process and raises ProcessError while the program is not found; unavailable_reason(identifier)
tells why beforehand. set_external_tool_path("graxpert", path) sets a program (the environment
variables STARBENCH_<TOOL> do too), external_tool_status and probe_external_tool tell what was
found and its version, and set_external_time_limit limits how long a program may run.
StarNet2 and DeepSNR run only after the user has read and accepted the licence agreement that
came with them: external_tool_agreement(tool).text is the agreement of the user's installation,
external_tool_licence(tool) tells whether it is accepted, accept_external_tool_licence(tool)
records the user's acceptance (calling it states that the user accepted the terms; revised terms
need the fingerprint of the agreement that was shown) and
withdraw_external_tool_licence(tool) removes it. Acceptances are kept in the file the command
line and the graphical program share (licence_acceptance_file; set_licence_acceptance_file
chooses another).

Frames. combine_frames(paths, ...) combines files of equal size into a master (bias, dark,
flat) and returns (image, report); calibrate_frames(paths, folder, master_bias=...,
master_dark=..., master_flat=...) calibrates files and writes the results into a folder. Both read
the files themselves, a strip of rows at a time within a memory budget, and return their reports
as dicts:

    flat, report = starbench.combine_frames(flat_paths, normalisation="multiplicative",
                                            subtract="master_bias.xisf")
    starbench.save_image(flat, "master_flat.xisf")
    report = starbench.calibrate_frames(light_paths, "calibrated", master_dark="master_dark.xisf",
                                        master_flat="master_flat.xisf")

integrate_frames(paths, ...) integrates registered frames into one image: normalised to a
reference frame, weighted (by default by their noise), with outlying samples rejected, and returns
(image, report); the report holds the statistics of every frame, the noise of the result and the
rejection maps:

    stack, report = starbench.integrate_frames(registered_paths, rejection="sigma_clipping",
                                               weights="noise")
    starbench.save_image(stack, "stack.xisf")
    starbench.save_image(report["low_rejection_map"], "stack_rejection_low.xisf")

With device=open_gpu_device() its rejection and combination run on the GPU device as well, with
the same result, bit for bit.

drizzle_frames(record, ...) drizzles the frames of a registration record onto a finer grid
without interpolating them, raw colour frames straight from their mosaic, with the normalisation,
weights and rejection of integrate_frames, and returns (image, weight_map, report):

    image, weights, report = starbench.drizzle_frames("registered/registration.json", scale=2,
                                                      drop_shrink=0.8)

Both record in the result's header the area all frames cover (the report's "common_area"), or
crop to it with crop_to_common_area=True; crop_area(image) gives the rectangle and crop's
parameters for it, from that record or else from the samples:

    area = starbench.crop_area(stack)
    starbench.apply(stack, "crop", **area["parameters"])

make_defect_map(dark) finds the hot, cold and dead pixels and defective columns of a master dark
and returns (map, report); calibrate_frames replaces the pixels of a saved map
(defect_map=path) and those it finds in each frame (detect_defects=True) by the median of their
neighbours:

    defects, report = starbench.make_defect_map(starbench.load_image("master_dark.xisf"))
    starbench.save_image(defects, "defects.xisf")
    report = starbench.calibrate_frames(light_paths, "calibrated", master_dark="master_dark.xisf",
                                        defect_map="defects.xisf", detect_defects=True)

make_superbias(bias) models the pattern of the columns (and rows) and the large scale of a master
bias without its noise and returns (superbias, report); calibrate_frames takes its saved file as
master_bias, and does the work of cosmetic_correct_frames within the run when cosmetic_correction
is a dict of its arguments (master_dark=True for the calibration's own master dark):

    superbias, report = starbench.make_superbias(starbench.load_image("master_bias.xisf"))
    starbench.save_image(superbias, "master_bias_superbias.xisf")
    report = starbench.calibrate_frames(light_paths, "calibrated",
                                        master_bias="master_bias_superbias.xisf",
                                        master_dark="master_dark.xisf",
                                        cosmetic_correction={"master_dark": True})

cosmetic_correct_frames(paths, folder, ...) replaces the defective pixels of calibrated frames,
from a master dark, a defect map, a list of defects and what it finds in each frame, and
debayer_frames(paths, folder, method="rcd") makes the raw frames of a colour camera into colour
images; both write the results into a folder and return their reports as dicts.
cosmetic_correct_image and debayer_image do the same for one Image and return (image, report):

    report = starbench.cosmetic_correct_frames(calibrated_paths, "corrected",
                                               master_dark="master_dark.xisf")
    report = starbench.debayer_frames([frame["output"] for frame in report["frames"]],
                                      "debayered", method="rcd")

Arrangement and preprocess do all of it in one run, as the program's Preprocessing does: masters
from the raw bias, darks and flats, calibration with cosmetic correction, debayering, registration
per target, the rules of Frame Review and the integration of each stack, into an output folder.
The arrangement holds the frames and the settings of each process, for all and as own settings of
a group, target or stack; check() gives the plan and its findings, and preprocess returns the
report. With existing "skip" a step whose frames and settings are unchanged is taken from the
earlier run into the folder, and Arrangement.resume(folder) gives the arrangement of that run, so
that a run that was cancelled goes on:

    arrangement = starbench.Arrangement()
    arrangement.add("night_1")  # bias, darks, flats and lights, recognised by their headers
    arrangement.output_folder = "out"
    arrangement.set("integration", "sigma_high", 2.5, scope="stack:m31|L|60")
    plan = arrangement.check()
    report = starbench.preprocess(arrangement)
    arrangement.write("night_1.json")
    report = starbench.preprocess(starbench.Arrangement.resume("out"))

measure_stars(image or path) finds and measures the stars of an image (positions, flux, FWHM,
elongation, and their medians); register_frames(paths, folder) aligns frames onto a reference by
their stars (Star Alignment) and writes the resampled frames into a folder, or only a
registration record of their transformations; align_image(reference, image) aligns one image
onto another:

    stars = starbench.measure_stars("light_0001.fits")
    print(stars["count"], stars["median_fwhm"])
    report = starbench.register_frames(calibrated_paths, "registered", distortion=True,
                                       ringing_limit=0.3, record="registration.json")
    red = starbench.align_image(luminance, red)["image"]

inspect_stars(image or path) tells what the stars say about the image and the optics: their
FWHM, eccentricity and half flux diameter with their spreads, the figures of the zones of a grid,
and an evaluation of tilt, field curvature and elongation with a verdict in words; star_mosaic
makes a mosaic of crops from the corners, edges and centre:

    report = starbench.inspect_stars("light_0001.fits", profile="moffat")
    print(report["summary"]["fwhm"]["median"], report["evaluation"]["verdict"])
    mosaic, crops = starbench.star_mosaic("light_0001.fits", crop_size=200)

inspect_illumination(image or path) tells how evenly an image is illuminated: the falloff
towards the corners, its centre, the slope, dust shadows; for a flat-corrected image with its
master flat, whether the flat corrected too much or too little:

    report = starbench.inspect_illumination("light_0001.fits", flat="master_flat.fits")
    print(report["overall"]["falloff"], report["verdict"])

line_profile reads each channel along a path and, with cross_at, across it at a distance
from the start. The distances and channel values are numpy arrays:

    profile = starbench.line_profile(image, [(0.5, 0.5), (100.5, 0.5)], cross_at=50)
    print(profile["distances"], profile["values"][:, 0])

Channels. combine_channels(sources, ...) makes a colour image from one-channel images of the same
size: red, green and blue, a mix given as weights, or a preset palette chosen by the filters of
the sources (their FILTER keyword, or filters=...); replace_lightness(colour, luminance) puts the
CIE L* of a luminance image onto a (stretched) colour image; lrgb_combine(red=..., green=...,
blue=..., luminance=...) makes a colour image with LRGB Combination, or changes colour=...;
split_channels and extract_luminance take a colour image apart. Each returns new images:

    colour = starbench.combine_channels([ha, oiii, sii], preset="sho",
                                        filters=["h_alpha", "o_iii", "s_ii"])
    red, green, blue = starbench.split_channels(colour)

Instead of weights, colours=[...] gives each source a colour: a hue in degrees (0 red, 60 yellow,
120 green, 180 cyan, 240 blue, 300 magenta), or (hue, strength[, saturation]); its weights are
strength times the pure colour of the hue (colour_weights). Every preset is such a set of colours
(channel_presets()[i]["colours"]). add_narrowband_image(colour, source, hue=..., strength=...)
puts a one-channel image in a colour into a colour image, the process add_narrowband:

    hoo = starbench.combine_channels([ha, oiii], colours=[0, (180, 0.8)])
    rgb_ha = starbench.add_narrowband_image(rgb, ha, hue=0, strength=2)

With space= ("hsv", "hsi", "xyz", "lab", "lch"; colour_spaces() lists them) the sources of
combine_channels and the results of split_channels are the components of that colour space
instead, each from 0 to 1: a hue as a fraction of the full turn, L*/100, 0.5 + a*/256,
0.5 + b*/256, C*/200, X/Xn, Y/Yn, Z/Zn relative to the white. Presets and weights mix in RGB
only:

    hue, saturation, value = starbench.split_channels(colour, space="hsv")
    again = starbench.combine_channels([hue, saturation, value], space="hsv")

separate_dual_band(colour, ...) gives H-alpha and O III of a colour image taken through a
dual-band filter as two images, with the parameters of the process dual_band_separation:

    lines = starbench.separate_dual_band(colour, matrix="filter_bands", camera="colour",
                                         colour_sensor="spcc.sony_imx571")
    print(lines["messages"])
    hoo = starbench.combine_channels([lines["h_alpha"], lines["oiii"]], preset="hoo")

subtract_continuum(narrowband, images, continuum=..., ...) takes the continuum out of a linear
narrowband image with broadband images of the same field (the process continuum_subtraction):
the weights are measured from the stars, then applied, and the parameters returned repeat the
result without measuring:

    line = starbench.subtract_continuum(ha, {"R": red}, continuum="R")
    print(line["candidates"], line["messages"])
    again = starbench.subtract_continuum(ha, {"R": red}, **line["parameters"])

pixel_math_images(image, expression, images, ...) runs Pixel Math where the expression reads
other images by name, image("name") or image("name", r), all of the image's width and height;
with new_image=True the result's channels follow the expression, so grey images make a colour
image. The image given stays as it is; a new Image is returned:

    palette = starbench.pixel_math_images(
        ha, 'by_channel(image("Ha"), (image("Ha") + image("OIII")) / 2, image("OIII"))',
        {"Ha": ha, "OIII": oiii}, new_image=True)

Mosaics. sky_grid(fields) plans the sky grid of plate-solved fields, which the process
sky_grid_reprojection puts each field onto (its box of the grid only); refine_placement brings
their placements together by the stars of their overlaps first (its corrections go to the
process as placement="recorded"); match_fields brings the fields on one grid to one brightness
and background by one solution over all overlaps (reference="catalogue" ties the gains to the
star catalogue); join_fields joins them into one image by a feathered mean weighted by their
noise, or along seam lines with seam="line":

    grid = starbench.sky_grid({"P1": p1, "P2": p2})
    for field in (p1, p2):
        starbench.apply(field, "sky_grid_reprojection", grid="given",
                        centre_ra=grid["centre_ra"], centre_dec=grid["centre_dec"],
                        scale=grid["scale"], rotation=grid["rotation"])
    matched = starbench.match_fields({"P1": p1, "P2": p2})
    print("\n".join(matched["messages"]))
    joined = starbench.join_fields(matched["fields"], feather=150, maps=True)
    print("\n".join(joined["messages"]))

Colour from spectra. spectral_curves() lists the curves over wavelength (filters, sensors,
white references; import_spectral_curve keeps a curve file of your own); synthetic_signals gives
the signals of spectra in a camera's channels; fit_colour fits the colour factors from measured
and expected signals of stars; calibrate_colour_from_spectra does all of it on an image, from
star positions and their spectra:

    signals = starbench.synthetic_signals(wavelength, fluxes, ["ideal_red", "ideal_green",
                                                               "ideal_blue"], sensor="flat_qe")
    result = starbench.calibrate_colour_from_spectra(image, positions, wavelength, fluxes,
                                                     ["ideal_red", "ideal_green", "ideal_blue"])
    if result["refusal"] is None:
        red, green, blue = result["factors"]
        starbench.colour_balance(image, red=red, green=green, blue=blue,
                                 keep_brightness=False)
        starbench.neutral_background(image)

Execution options. Processes take the keyword arguments device (a GpuDevice from
open_gpu_device(), or None for the CPU), threads (0: one per processor core), progress (a
callable that receives the fraction done), max_tile_pixels and gpu_accuracy (for GPU devices:
"reference", the default, or "fast" for a process's fast variant in 32-bit floating point).
Document.render, flattened_image and the merging functions take gpu_accuracy as well: "fast"
computes the adjustment layers whose fast variant may be kept (masked_stretch) with it.

Threads. Loading, saving, statistics, line profiles, processes and long document operations
(processes, render, undo) release the GIL, so threads can work at once on different images and
documents. Operations on one image or one document are serialised. A progress callback must not use
the image or document it reports on (RuntimeError), and it should not use one that another thread
is processing: it waits for that process, and two callbacks that wait for each other's images never
finish. External tools that use the graphics card run one at a time, and a run waits for its turn
with its image locked: a callback of the running tool must not use the image of a run that waits
behind it, which never finishes either; starting such a run from a callback fails at once.
Writing to a view of an image while another thread processes the image is a data race, as with any
numpy array shared between threads.

World coordinates and stars. read_world_coordinates(image) gives the astrometric solution in
an image's header keywords as a WorldCoordinates (TAN with optional SIP distortion), which maps
pixels to the sky and back; write_world_coordinates puts one there. approximate_pointing(image)
reads where the telescope pointed from RA/DEC or OBJCTRA/OBJCTDEC, FOCALLEN and XPIXSZ.
query_catalogue(centre, radius, limit=...) gives the stars of Gaia DR3 in a cone, brightest
first, from a local catalogue, the cache or online: the Gaia archive of ESA, and its files for
bulk download (hundreds of MB once for a new region) then VizieR at the CDS or its mirrors
where the archive does not answer (sent are sky positions, the radius, the magnitude limit,
Gaia source_id and names of files); download_catalogue fetches the whole sky or a region
once for use without a network (plan_catalogue_download says first what that takes). The data
are ESA/Gaia/DPAC's under CC BY-NC 3.0 IGO:

    result = starbench.query_catalogue((83.82, -5.39), 1.0, limit=12, spectra=True)
    print(len(result["stars"]), result["complete_through"])

solve(image) finds the astrometric solution of an image from its stars and those of the catalogue
around the centre its earlier solution or its header gives (or centre=, scale=), and writes it into
the header keywords:

    result = starbench.solve(image, centre=(83.82, -5.39), scale=1.5)
    print(result["solution"].pixel_scale, len(result["matches"]), result["rms_arcsec"])

calibrate_colour(image, ...) calibrates the colours of a linear, plate-solved colour image with the
stars of its field whose spectra the catalogue has (spectrophotometric_colour_calibration): it
fits the channel factors and applies them; the result says how many stars were used:

    result = starbench.calibrate_colour(image, white_reference="galaxy_sb")
    print(result["factors"], result["stars_used"], result["scatter"])

For a linear H-alpha and O III OSC image, calibrate_colour(image, duo_narrowband=True,
colour_sensor=...) uses a line reference. With equal channel gains the independent process
duo_narrowband_calibration(image, factors="response", colour_sensor=...) also works without stars.

calibrate_flux(image, ...) measures, on the same stars, how much light one unit of the samples
stands for in each channel (flux_calibration) and writes it into the header as AB zero points;
read_flux_scale(image) reads them back. A later process that changes what a sample unit stands
for (a colour balance, a stretch) removes them from the header, and read_flux_scale then returns
None:

    result = starbench.calibrate_flux(image)
    print(result["zero_points"], result["sky_brightness"], starbench.read_flux_scale(image))

annotate(image, ...) marks and names the objects of a plate-solved picture, with a coordinate
grid, a compass, a scale bar and a caption. Its object catalogue (OpenNGC, the IAU Catalog of
Star Names, the Bright Star Catalogue; about 4.5 MB) is not part of Starbench:
download_object_catalogue() fetches it once on request, install_object_catalogue_files(files)
installs it from files got by other means, and field_objects(image) keeps the objects of a
field in the parameter objects, so that the result can be drawn again without it. Further
catalogues (object_catalogue_sets(): Sharpless, Lynds, Barnard, van den Bergh, Arp, Hickson,
UGC, Abell, Strasbourg-ESO) and the boundaries of the constellations are fetched one by one in the
same way, and only when asked for:

    starbench.download_object_catalogue()
    starbench.annotate(image, labels="few", objects=starbench.field_objects(image))
    starbench.download_object_catalogue(sets=["sharpless"])
    starbench.annotate(image, catalogues="sharpless")

fit_to_reference(image, reference) matches the levels of a linear image to those of a registered
reference image of the same field, channel by channel (the process linear_fit), and says which
line it fitted to each channel:

    result = starbench.fit_to_reference(oiii, ha, high_limit=0.9)
    print([(c["offset"], c["scale"]) for c in result["channels"]])

convolve_with_image(image, kernel) convolves an image with another one, such as a star cut out of an
exposure (the process convolution with kernel="image"):

    starbench.convolve_with_image(image, star, kernel_centre="centroid")

remove_halo(image, x=..., y=..., more_stars=...) removes the halos of one or more bright stars (the
process halo_removal) and returns what it found per star; propose_halo_stars(image) proposes the
bright stars whose halo is worth removing:

    stars = starbench.propose_halo_stars(image)
    more = "; ".join(f"{s['x']}, {s['y']}" for s in stars[1:])
    found = starbench.remove_halo(image, x=stars[0]["x"], y=stars[0]["y"], more_stars=more)
    print([(s["alpha"], s["reach"]) for s in found["stars"]], found["warnings"])

statistical_stretch_clipping(image, ...) says what the black points of statistical_stretch would
clip with the same parameters, measured as the process measures them, before it is applied: per
black point the samples above 0 at or below it, which the stretch makes black:

    for point in starbench.statistical_stretch_clipping(image, shadow_clipping=5.0):
        print(point["subject"], point["clipped"], point["share"])

detail_preserving_stretch_settings(image, ...) says what detail_preserving_stretch measures with
the same parameters (the offsets of a neutral sky, the sky, its noise, the black point, the
midtone and the knee), as the process measures it, before it is applied:

    settings = starbench.detail_preserving_stretch_settings(image, background_target=0.2)
    print(settings["black_point"], settings["midtone"])

Errors. ParameterError (a ValueError) for parameter values that are not allowed, ProcessError (a
RuntimeError) for failed processes, ImageIoError (an OSError) for files that cannot be read or
written, GpuError (a RuntimeError) for GPU devices that fail, DocumentError (a RuntimeError)
for operations a document refuses, CatalogueError (a RuntimeError) for stars that cannot be
had and PlateSolveError (a RuntimeError) for an image the plate solver finds no solution for.
"""

from . import _engine
from ._engine import (
    ChannelStatistics,
    ChoiceOption,
    Credit,
    DisplayFunction,
    Document,
    DocumentError,
    ExternalTool,
    ExternalToolAgreement,
    ExternalToolLicence,
    ExternalToolStatus,
    GpuDevice,
    GpuDeviceInfo,
    GpuDeviceList,
    GpuError,
    HistoryEvent,
    HistoryStep,
    HistoryStorage,
    HistoryUsage,
    Image,
    ImageIoError,
    Keyword,
    Layer,
    ParameterDeclaration,
    ParameterError,
    ProcessDeclaration,
    ProcessError,
    RenderStatistics,
    Selection,
    StateInfo,
    Target,
    accept_external_tool_licence,
    align_image,
    available_formats,
    blend_mode_name,
    blend_modes,
    calibrate_frames,
    combine_frames,
    external_time_limit,
    external_tool_agreement,
    external_tool_discovery,
    external_tool_licence,
    external_tool_path,
    external_tool_status,
    external_tools,
    gpu_devices,
    grey_weights,
    image_statistics,
    inspect_illumination,
    inspect_stars,
    licence_acceptance_file,
    line_profile,
    list_images,
    load_image,
    luminance_statistics,
    make_defect_map,
    make_superbias,
    measure_stars,
    open_gpu_device,
    probe_external_tool,
    read_project,
    register_frames,
    save_image,
    save_project,
    set_external_time_limit,
    set_external_tool_discovery,
    set_external_tool_path,
    set_licence_acceptance_file,
    set_skyshot_index,
    skyshot_index,
    star_mosaic,
    unavailable_reason,
    withdraw_external_tool_licence,
)
from ._processes import EXECUTION_OPTIONS, apply, process, processes

# Matching the levels of an image to a reference image (the process linear_fit).
from ._engine import fit_to_reference
# Convolution with a kernel given as an image (the process convolution).
from ._engine import convolve_with_image
# Gradient removal against a reference image of the same sky, or a survey's map fetched for the
# field (the process reference_gradient_removal).
from ._catalogue import remove_gradient_by_reference
# Halo Removal with what it found per star, and the stars it proposes.
from ._engine import propose_halo_stars, remove_halo
# What the black points of statistical_stretch clip, before it is applied.
from ._engine import statistical_stretch_clipping
# What detail_preserving_stretch measures, before it is applied.
from ._engine import detail_preserving_stretch_settings
# The settings of auto_stretch that give the picture of the app's display stretch.
from ._engine import display_stretch_settings
# Pixel Math with the other images its expression names (the process pixel_math).
from ._engine import pixel_math_images
# Continuum Subtraction with the continuum images given (the process continuum_subtraction).
from ._engine import subtract_continuum
# Mosaics: the sky grid of plate-solved fields (the process sky_grid_reprojection), their
# placement refined from the stars of their overlaps, and the join of fields on one grid (the
# process field_join); match_fields comes with the catalogue functions below.
from ._engine import join_fields, refine_placement, sky_grid
# The header: its keywords read from a file, what reads them, the typed properties. Edits are
# the process image_header.
from ._engine import file_written, image_properties, keyword_uses, read_header

# What the ICC colour profile of an image says; the process convert_to_srgb converts by it.
from ._engine import colour_profile

# Channels: colour images from one-channel images and back.
from ._engine import (
    add_narrowband_image,
    channel_filters,
    channel_presets,
    colour_of_weights,
    colour_spaces,
    colour_weights,
    combine_channels,
    extract_luminance,
    image_filter,
    lrgb_combine,
    replace_lightness,
    separate_dual_band,
    split_channels,
)

# Spectrophotometric colour calibration: curves, synthetic photometry and the fit.
from ._engine import (
    calibrate_colour_from_spectra,
    camera_suggestions,
    curve_signals,
    fit_colour,
    import_spectral_curve,
    measure_star_fluxes,
    read_spectral_curve,
    set_spectral_curve_folder,
    spectral_curve,
    download_spcc_database,
    spcc_database_installed,
    import_temperature_table,
    reset_temperature_table,
    temperature_table_status,
    temperature_from_bp_rp,
    bp_rp_from_temperature,
    spectral_curve_folder,
    spectral_curves,
    synthetic_signals,
)

#: The version of Starbench, such as "0.1.0".
__version__ = _engine.version()

__all__ = [
    "ChannelStatistics",
    "ChoiceOption",
    "Credit",
    "DisplayFunction",
    "Document",
    "DocumentError",
    "EXECUTION_OPTIONS",
    "ExternalTool",
    "ExternalToolAgreement",
    "ExternalToolLicence",
    "ExternalToolStatus",
    "GpuDevice",
    "GpuDeviceInfo",
    "GpuDeviceList",
    "GpuError",
    "HistoryEvent",
    "HistoryStep",
    "HistoryStorage",
    "HistoryUsage",
    "Image",
    "ImageIoError",
    "Keyword",
    "Layer",
    "ParameterDeclaration",
    "ParameterError",
    "ProcessDeclaration",
    "ProcessError",
    "RenderStatistics",
    "Selection",
    "StateInfo",
    "Target",
    "accept_external_tool_licence",
    "align_image",
    "apply",
    "available_formats",
    "blend_mode_name",
    "blend_modes",
    "calibrate_frames",
    "combine_frames",
    "convolve_with_image",
    "detail_preserving_stretch_settings",
    "display_stretch_settings",
    "external_time_limit",
    "external_tool_agreement",
    "external_tool_discovery",
    "external_tool_licence",
    "external_tool_path",
    "external_tool_status",
    "external_tools",
    "fit_to_reference",
    "gpu_devices",
    "grey_weights",
    "image_statistics",
    "inspect_illumination",
    "inspect_stars",
    "licence_acceptance_file",
    "line_profile",
    "list_images",
    "load_image",
    "luminance_statistics",
    "make_defect_map",
    "make_superbias",
    "measure_stars",
    "open_gpu_device",
    "probe_external_tool",
    "process",
    "propose_halo_stars",
    "processes",
    "read_project",
    "register_frames",
    "remove_gradient_by_reference",
    "remove_halo",
    "save_image",
    "save_project",
    "set_external_time_limit",
    "set_external_tool_discovery",
    "set_external_tool_path",
    "set_licence_acceptance_file",
    "set_skyshot_index",
    "skyshot_index",
    "star_mosaic",
    "statistical_stretch_clipping",
    "unavailable_reason",
    "withdraw_external_tool_licence",
]

# The header.
__all__ += [
    "file_written",
    "image_properties",
    "keyword_uses",
    "read_header",
]

# The colour profile.
__all__ += ["colour_profile"]

# Channels: colour images from one-channel images and back.
__all__ += [
    "add_narrowband_image",
    "channel_filters",
    "channel_presets",
    "colour_of_weights",
    "colour_spaces",
    "colour_weights",
    "combine_channels",
    "extract_luminance",
    "image_filter",
    "lrgb_combine",
    "replace_lightness",
    "separate_dual_band",
    "split_channels",
]

# Pixel Math with other images.
__all__ += ["pixel_math_images"]

# Continuum Subtraction with the continuum images given.
__all__ += ["subtract_continuum"]
# Mosaics.
__all__ += ["join_fields", "match_fields", "refine_placement", "sky_grid"]

# Spectrophotometric colour calibration: curves, synthetic photometry and the fit.
__all__ += [
    "calibrate_colour_from_spectra",
    "camera_suggestions",
    "curve_signals",
    "fit_colour",
    "import_spectral_curve",
    "measure_star_fluxes",
    "read_spectral_curve",
    "set_spectral_curve_folder",
    "spectral_curve",
    "download_spcc_database",
    "spcc_database_installed",
    "import_temperature_table",
    "reset_temperature_table",
    "temperature_table_status",
    "temperature_from_bp_rp",
    "bp_rp_from_temperature",
    "spectral_curve_folder",
    "spectral_curves",
    "synthetic_signals",
]

# Integration of registered frames and drizzle integration.
from ._engine import crop_area, drizzle_frames, integrate_frames

__all__ += ["crop_area", "drizzle_frames", "integrate_frames"]

# Cosmetic correction and debayering of frames and of single images.
from ._engine import cosmetic_correct_frames, cosmetic_correct_image, debayer_frames, debayer_image

__all__ += [
    "cosmetic_correct_frames",
    "cosmetic_correct_image",
    "debayer_frames",
    "debayer_image",
]

# Local normalisation of registered frames.
from ._engine import (
    apply_local_normalisation,
    load_local_normalisation,
    local_normalisation_path,
    measure_star_signal,
    normalise_frames_locally,
)

__all__ += [
    "apply_local_normalisation",
    "load_local_normalisation",
    "local_normalisation_path",
    "measure_star_signal",
    "normalise_frames_locally",
]

# World coordinates and the star catalogue (Gaia DR3).
from ._engine import (
    CatalogueError,
    PlateSolveError,
    WorldCoordinates,
    approximate_pointing,
    parse_sexagesimal,
    read_world_coordinates,
    remove_world_coordinates,
    write_world_coordinates,
)
from ._catalogue import (
    SPECTRUM_WAVELENGTHS,
    build_local_catalogue,
    calibrate_colour,
    calibrate_flux,
    catalogue_cache_folder,
    catalogue_coverage,
    clear_catalogue,
    download_catalogue,
    local_catalogue_folder,
    match_fields,
    plan_catalogue_download,
    query_catalogue,
    read_flux_scale,
    solve,
    urllib_transport,
)

from ._annotation import (
    download_object_catalogue,
    field_constellation_lines,
    field_constellations,
    field_objects,
    install_object_catalogue_files,
    object_catalogue_credit,
    object_catalogue_files,
    object_catalogue_folder,
    object_catalogue_sets,
)

__all__ += [
    "CatalogueError",
    "PlateSolveError",
    "SPECTRUM_WAVELENGTHS",
    "WorldCoordinates",
    "approximate_pointing",
    "build_local_catalogue",
    "calibrate_colour",
    "calibrate_flux",
    "catalogue_cache_folder",
    "catalogue_coverage",
    "clear_catalogue",
    "download_catalogue",
    "download_object_catalogue",
    "field_constellation_lines",
    "field_constellations",
    "field_objects",
    "install_object_catalogue_files",
    "local_catalogue_folder",
    "object_catalogue_credit",
    "object_catalogue_files",
    "object_catalogue_folder",
    "object_catalogue_sets",
    "parse_sexagesimal",
    "plan_catalogue_download",
    "query_catalogue",
    "read_flux_scale",
    "read_world_coordinates",
    "remove_world_coordinates",
    "solve",
    "urllib_transport",
    "write_world_coordinates",
]


# Preprocessing: an arrangement of frames, checked and run from raw frames to stacks.
from ._engine import Arrangement, preprocessing_parameters
from ._preprocessing import preprocess

__all__ += ["Arrangement", "preprocess", "preprocessing_parameters"]


def _install_process_functions():
    from ._processes import process_functions

    namespace = globals()
    for identifier, function in process_functions().items():
        if identifier in namespace:
            raise ImportError(f"the process {identifier!r} has the name of something else in "
                              "the package starbench")
        namespace[identifier] = function
        __all__.append(identifier)


_install_process_functions()
del _install_process_functions
