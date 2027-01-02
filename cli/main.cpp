// SPDX-License-Identifier: GPL-3.0-or-later

#include "cli_support.h"
#include "preprocess.h"
#include "profile_csv.h"
#include "profile_request.h"

#include <starbench/annotation.h>
#include <starbench/calibration.h>
#include <starbench/camera_suggestions.h>
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/channels.h>
#include <starbench/common_area.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/data_numbers.h>
#include <starbench/debayer.h>
#include <starbench/display.h>
#include <starbench/drizzle.h>
#include <starbench/dual_band.h>
#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>
#include <starbench/field_matching.h>
#include <starbench/flux_scale.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_commands.h>
#include <starbench/gpu.h>
#include <starbench/header_keywords.h>
#include <starbench/illumination.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/line_pattern.h>
#include <starbench/local_normalisation.h>
#include <starbench/lrgb_combine.h>
#include <starbench/memory_allocator.h>
#include <starbench/notices.h>
#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>
#include <starbench/sky_mosaic.h>
#include <starbench/spcc_database.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_catalogue.h>
#include <starbench/star_colour.h>
#include <starbench/star_field.h>
#include <starbench/star_measurement.h>
#include <starbench/statistics.h>
#include <starbench/superbias.h>
#include <starbench/version.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iomanip>
#include <ios>
#include <iostream>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

constexpr int exit_file_error = 1;
constexpr int exit_usage_error = 2;

using Arguments = std::span<const std::string>;

/// A mistake in the command line. Reported with the usage text and exit code 2.
using starbench::cli::UsageError;

struct Command {
    std::string_view name;
    std::string_view synopsis;
    std::string_view description;
    int (*run)(Arguments arguments);
};

int run_info(Arguments arguments);
int run_stats(Arguments arguments);
int run_line_profile(Arguments arguments);
int run_convert(Arguments arguments);
int run_header(Arguments arguments);
int run_processes(Arguments arguments);
int run_describe(Arguments arguments);
int run_apply(Arguments arguments);
int run_devices(Arguments arguments);
int run_tools(Arguments arguments);
int run_licences(Arguments arguments);
int run_combine(Arguments arguments);
int run_integrate(Arguments arguments);
int run_normalise(Arguments arguments);
int run_drizzle(Arguments arguments);
int run_calibrate(Arguments arguments);
int run_stars(Arguments arguments);
int run_aberration(Arguments arguments);
int run_illumination(Arguments arguments);
int run_register(Arguments arguments);
int run_defect_map(Arguments arguments);
int run_superbias(Arguments arguments);
int run_cosmetic_correction(Arguments arguments);
int run_debayer(Arguments arguments);
// Channels: colour images from one-channel images and back.
int run_combine_channels(Arguments arguments);
int run_lrgb(Arguments arguments);
// Mosaics: fields on one sky grid matched to each other and joined into one image.
int run_match_fields(Arguments arguments);
int run_join_fields(Arguments arguments);
int run_split_channels(Arguments arguments);
int run_extract_luminance(Arguments arguments);
int run_separate_dual_band(Arguments arguments);
// Curves over wavelength for the colour calibration.
int run_curves(Arguments arguments);
// Stars of the Gaia catalogue.
int run_catalogue(Arguments arguments);
// The plate solver.
int run_solve(Arguments arguments);
// The object catalogue of Annotation.
int run_objects(Arguments arguments);
// Preprocessing: from raw frames to stacks (preprocess.cpp).
using starbench::cli::run_preprocess;

constexpr std::array commands{
    Command{"info", "info <file> [--image <index or id>]",
            "Show format, size, sample format and number of header keywords of an image file,\n"
            "when the file says it was written ('written': DATE of a FITS file, in UTC, or\n"
            "XISF:CreationTime of an XISF file; Starbench sets it with every save),\n"
            "and the display function of an XISF file that has one: how the image is meant to\n"
            "be shown on the screen, its parameters m (midtones balance), s and h (shadows and\n"
            "highlights clipping points), l and r (range expansion), each for red or grey,\n"
            "green, blue and lightness.\n"
            "\n"
            "An XISF file, and a camera raw file with a series of exposures, can hold several\n"
            "images. Then 'images' says how many, a line for each\n"
            "gives its index (from 0), id, size and sample format, or why it cannot be read, and\n"
            "the rest describes the image --image names, by its index or id: the first without\n"
            "it. info, stats, line-profile, convert and apply take --image. A Starbench project\n"
            "(XISF with layers) is read as its composite; 'project' says that it is one.",
            &run_info},
    Command{"stats",
            "stats <file> [--with <statistic>,...] [--range <low,high>] "
            "[--region <x,y,width,height>] [--luminance] [--image <index or id>]",
            "Show statistics of every channel of an image file: the number of finite samples and\n"
            "of NaN or infinite ones (which the other values ignore), minimum, maximum, mean,\n"
            "standard deviation, median and MAD, the median absolute deviation from the median.\n"
            "MAD x 1.4826 estimates the standard deviation of the background noise.\n"
            "\n"
            "--with adds columns, in this order whatever the order given: variance (of the\n"
            "population, as the standard deviation), average_deviation (the mean absolute\n"
            "deviation from the median; x 1.2533 estimates the standard deviation),\n"
            "biweight_midvariance (with the tuning constant 9; its square root / 1.009179\n"
            "estimates the standard deviation), noise (the standard deviation of the first\n"
            "starlet layer where no layer holds structure: stars and nebulae are left out),\n"
            "extreme_positions (the first pixel x,y from the top left, row by row, of the minimum\n"
            "and of the maximum), extreme_counts (how many samples equal the minimum and the\n"
            "maximum: thousands at the maximum are a clipped image), or all. --range leaves out "
            "the samples at or below low and\n"
            "at or above high, such as 0,1 for black edges and saturated stars, and adds the\n"
            "column of the finite samples it left out; the other values are of the rest.\n"
            "--region measures only that rectangle, in pixels from the top left. --luminance\n"
            "adds a row for the luminance 0.2126 R + 0.7152 G + 0.0722 B of a colour image.\n"
            "The median and the MAD are exact: no sample is skipped.",
            &run_stats},
    Command{
        "line-profile",
        "line-profile <file> --points \"x,y; x,y; ...\" [--width <pixels>] [--spacing <pixels>] "
        "[--most-samples <n>] [--cross-at <pixels>] [--cross-length <pixels>] "
        "[--csv <file>] [--cross-csv <file>] [--overwrite] [--image <index or id>]",
        "Read each channel along a line or path of 2 to 1000 points. The top left pixel\n"
        "centre is 0.5,0.5. Average over --width pixels across the path (0.01 to 200,\n"
        "default 1). The step along it is --spacing pixels (0.01 to 1000000, default 1).\n"
        "It grows if needed to fit --most-samples (2 to 10000, default 500).\n"
        "--cross-at also reads a line at right angles to the path, centred that many\n"
        "pixels from its start (0 to 1000000000, at most the length of the path).\n"
        "--cross-length (0.01 to 1000000 pixels, default 40) and --cross-csv need --cross-at.\n"
        "\n"
        "Each profile prints as a table (- for a missing value). To write a CSV file\n"
        "(nan for a missing value), use --csv for the path or --cross-csv for the cross line.\n"
        "With an astrometric solution, CSV adds approximate distances in arcseconds.\n"
        "Use different files for input and outputs, and --overwrite to replace a CSV file.",
        &run_line_profile},
    Command{"convert",
            "convert <input> <output> [--samples u8|u16|u32|f32] [--checksums] "
            "[--quality <1-100>] [--longest-side <pixels>] [--as-stored] "
            "[--image <index or id>]",
            "Convert an image file. The output format follows the output file name extension;\n"
            "the samples are stored as 32-bit floating point unless --samples says otherwise.\n"
            "Integer samples (u8, u16, u32) hold 0 to 1 only: samples above 1 or below 0, and\n"
            "infinite ones and those without a value, are limited, and a warning line on the\n"
            "error stream says how many there were, with the highest and lowest; the file is\n"
            "written all the same.\n"
            "The display function of an XISF file is kept when the output is XISF.\n"
            "--checksums adds SHA-256 checksums to the data blocks of an XISF output, so that\n"
            "damage to the file is noticed when it is read.\n"
            "Warning lines name what the output format does not hold, such as the header\n"
            "keywords in a TIFF file, and which format does. An existing output is replaced,\n"
            "but not a Starbench project, nor one that holds several images, or tables beside\n"
            "its image.\n"
            "A floating-point input whose samples are data numbers (more than half of them\n"
            "above 1) is divided by 65535 to the range 0 to 1, as the program opens it, with a\n"
            "note; --as-stored keeps the samples as the file has them.\n"
            "\n"
            "An output ending in .png, .jpg or .jpeg is an export for sharing, written as\n"
            "File > Export of the program writes it: 8 bits per sample unless --samples u16\n"
            "(PNG only); --quality for JPEG (default 92; chroma at full resolution from 90\n"
            "up); --longest-side resamples the image so that its longer side has that many\n"
            "pixels. The samples are taken as sRGB and the file is tagged so; values outside\n"
            "0 to 1 are clipped and NaN becomes 0, with a warning line as above. Grey for an\n"
            "image of one or two channels, colour from the first three otherwise. No header\n"
            "keyword goes into the file. The samples are written as they are: stretch a\n"
            "linear image first (auto_stretch).",
            &run_convert},
    Command{"header",
            "header <file> [--json] [--properties] | header <input> <output> --edit <edit>... "
            "[--edits <file>] [--samples u8|u16|u32|f32] [--overwrite]",
            "Show the header of an image file, or write a copy with the header edited.\n"
            "\n"
            "With one file, every record of its header (the FITS keywords of a FITS or XISF\n"
            "file) is printed as a FITS header line: the name, '= ', the value and '/ ' with\n"
            "the comment, or the text of a COMMENT or HISTORY record. --json prints them as\n"
            "JSON, with each value typed and the processes that read the keyword.\n"
            "--properties adds the typed properties Starbench holds about the image: its size,\n"
            "the astrometric solution of its keywords, the ICC profile, the display function.\n"
            "The records the file writers write themselves (SIMPLE, BITPIX, NAXIS..., BZERO,\n"
            "BSCALE, ROWORDER, DATE, END) are not part of the header and are not shown; DATE\n"
            "is the time a FITS file was written, which the writer sets with every save and\n"
            "'starbench-cli info' shows.\n"
            "\n"
            "With --edit (any number of times) or --edits (a file with one edit per line), the\n"
            "edits of the process image_header are applied in their order and the image is\n"
            "written to <output>, which must be a FITS or XISF file name and is not replaced\n"
            "unless --overwrite is given; the input stays as it is. The samples keep the\n"
            "format the input stores them in (32-bit floating point for other formats) unless\n"
            "--samples says otherwise. An edit is one of:\n"
            "  set NAME = VALUE / COMMENT    add NAME [before|after OTHER] = VALUE / COMMENT\n"
            "  set HISTORY#2 'text'          add HISTORY [at start] 'text'\n"
            "  remove NAME[#n]               rename NAME to NEWNAME\n"
            "  move NAME before|after OTHER  move NAME at start|at end\n"
            "Without #n, remove takes every record of the name and every other edit the first:\n"
            "set HISTORY 'text' replaces the first HISTORY record, add HISTORY appends one.\n"
            "VALUE is 'text' (a quote inside doubled), T, F, a number, or nothing for an\n"
            "undefined value. 'starbench-cli describe image_header' explains them in full; an\n"
            "edit that cannot run stops with a message and nothing is written.",
            &run_header},
    Command{"processes", "processes",
            "List the identifier and summary of every process. Processes marked with * can also\n"
            "run on a GPU device; those marked with + run an external program that is not part\n"
            "of Starbench (see 'starbench-cli tools').",
            &run_processes},
    Command{"describe", "describe <process>",
            "Show the description of a process and its parameters: command-line option, type,\n"
            "allowed values, default and help, and whether it can run on a GPU device. The\n"
            "settings of the commands for frame files are shown by the names that the windows'\n"
            "process icons use: calibration, cosmetic_correction, debayer, star_alignment,\n"
            "local_normalisation, integration, drizzle_integration, plate_solve and masters.",
            &run_describe},
    Command{"apply",
            "apply <process> <input> <output> [--<parameter> <value>]... "
            "[--samples u8|u16|u32|f32] [--checksums] [--device cpu|gpu|gpu:<index>] "
            "[--gpu-accuracy reference|fast] "
            "[--external-tool <tool>=<program>]... [--external-time-limit <seconds>] "
            "[--licence-file <file>] [--local <folder>] [--cache <folder>] [--offline] "
            "[--bulk-limit <MB>] [--as-stored] [--common-area] [--image <index or id>]",
            "Apply a process to an image file and save the result. Parameters that are not given\n"
            "keep their defaults; 'starbench-cli describe <process>' lists them. A parameter\n"
            "identifier such as black_point is given as --black-point. The header keywords, the\n"
            "ICC profile and the display function (XISF) of the input are kept; convert_to_srgb\n"
            "replaces the profile by that of sRGB, and a process that stretches the image drops\n"
            "the display function, which would show the result stretched twice. The output\n"
            "format follows the output file name extension; the samples are stored as 32-bit\n"
            "floating point unless --samples says otherwise.\n"
            "--checksums adds SHA-256 checksums to the data blocks of an XISF output.\n"
            "Integer samples limit those outside 0 to 1, with a warning line that says how\n"
            "many; the output is written all the same. An existing output is replaced, but not\n"
            "a Starbench project, nor one that holds several images, or tables beside its image.\n"
            "\n"
            "--device chooses where the process runs:\n"
            "  cpu          on the processor, with all its cores (the default);\n"
            "  gpu          on the GPU device chosen automatically, the one marked with * by\n"
            "               'starbench-cli devices';\n"
            "  gpu:<index>  on the GPU device with that index in 'starbench-cli devices'.\n"
            "On a GPU device the result agrees with the CPU result within the tolerance that\n"
            "'starbench-cli describe <process>' states. A process that has no GPU implementation\n"
            "runs on the CPU, with a note. If the device fails, the command fails and writes no\n"
            "output; only where the device runs out of memory does the CPU compute the result,\n"
            "with a warning.\n"
            "--gpu-accuracy fast runs the fast variant of a process that has one (see\n"
            "'starbench-cli describe <process>'), in 32-bit floating point within the tolerance\n"
            "stated there, as the program's previews do; the default, reference, gives the\n"
            "result described above. It needs a GPU device.\n"
            "\n"
            "Processes marked with + in 'starbench-cli processes' run an external program, such\n"
            "as GraXpert, that is not part of Starbench and that you install yourself.\n"
            "--external-tool <tool>=<program> sets the program of a tool for this run (see\n"
            "'starbench-cli tools'; the environment variables STARBENCH_<TOOL> do the same),\n"
            "and --external-time-limit the longest it may run, in seconds (0: no limit; the\n"
            "default is one hour). Ctrl-C stops the program and writes no output. A tool whose\n"
            "licence must be accepted first runs only after 'starbench-cli tools accept <tool>'\n"
            "(--licence-file as there).\n"
            "\n"
            "A process that asks the star catalogue, such as\n"
            "spectrophotometric_colour_calibration, takes its stars from the local catalogue,\n"
            "the cache and the online services as 'catalogue query' does (--local, --cache,\n"
            "--offline); what it finds, such as the fitted factors, goes to the error stream.\n"
            "\n"
            "A process that reads another image, such as linear_fit, reads it from the file\n"
            "that its option names (--reference <file>). It must have the size of the input,\n"
            "except for a process that takes images of any size, such as\n"
            "reference_gradient_removal, convolution or field_match. What the process finds,\n"
            "such as the fitted lines, goes to the error stream.\n"
            "\n"
            "What a process warns about, such as a background model of gradient_removal that\n"
            "may hold light of an object, samples outside 0 to 1 that a bridge limited before\n"
            "its tool saw them, or samples outside 0 to 1 that pixel_math gave, goes to the error\n"
            "stream as a line that starts with 'starbench-cli: warning:'; the output is written\n"
            "all the same.\n"
            "\n"
            "A floating-point input whose samples are data numbers (more than half of them\n"
            "above 1, as some programs write counts of 0 to 65535) is divided by 65535 to the\n"
            "range 0 to 1 before the process, as the program opens it, with a note; so is an\n"
            "image the process reads. --as-stored keeps the samples as the files have them, and\n"
            "the stretches and Curves then refuse such an image.\n"
            "\n"
            "--common-area, for crop only, crops to the area all frames of a stack cover: the\n"
            "rectangle that integrate and drizzle record in the stack's header (CAREAX and the\n"
            "others), or for an image that records none the largest rectangle whose pixels all\n"
            "hold values (NaN at the edge, as a mosaic of join leaves it, or a border of exact\n"
            "zeros where the picture has none). The rectangle goes to the error stream; an\n"
            "image whose border cannot be told from the picture is refused.",
            &run_apply},
    Command{"devices", "devices",
            "List the GPU devices Starbench can use: index, name, kind, driver, device memory,\n"
            "the Vulkan version the driver supports and whether kernels can compute in 64-bit\n"
            "floating point (which dynamic_range_compression needs; without it, it runs on the\n"
            "CPU). The device marked with * is the one chosen when no device is given. Devices\n"
            "that do not meet the requirements are listed below with the reason; if there is\n"
            "no usable device, the reason is shown.",
            &run_devices},
    Command{"tools",
            "tools [accept <tool> [--agreement <file>] [--path-only] [--i-accept-the-licence] "
            "| withdraw <tool>] "
            "[--external-tool <tool>=<program>]... [--licence-file <file>]",
            "List the external tools that some processes run: programs of other authors that are\n"
            "not part of Starbench and that you install yourself. For each: whether its program\n"
            "was found and where (--external-tool, the environment variable STARBENCH_<TOOL>,\n"
            "PATH or the place its installer uses), and the version it reports, for which the\n"
            "program is run with its version option. A tool that is not found is listed with\n"
            "where it comes from and how to set its path.\n"
            "\n"
            "The licence of some tools (StarNet2, DeepSNR) lets Starbench run them only after\n"
            "you have read and accepted the agreement that came with them; the list shows\n"
            "whether you have. 'tools accept <tool>' prints the agreement (--path-only for its\n"
            "path). Use --agreement <file> to select the original text, including when the\n"
            "only file found is in a shared folder. Starbench records your acceptance once\n"
            "you have typed the word accept; in a script, --i-accept-the-licence states it\n"
            "instead. Revised terms must be accepted again, by a script only without\n"
            "--path-only, so that they are shown. 'tools withdraw <tool>' removes the\n"
            "acceptance. Acceptances are kept in a file that the program and Python share;\n"
            "--licence-file names another one.",
            &run_tools},
    Command{"licences", "licences [<name>]",
            "List the software and data of other authors that this build of Starbench contains\n"
            "or uses, each with its name for this command, version and licence, as the file\n"
            "THIRD-PARTY-NOTICES.txt of a package lists them. With a name, show that entry and\n"
            "its licence texts; 'starbench' shows the licence of Starbench, the GNU General\n"
            "Public License version 3.",
            &run_licences},
    Command{"combine",
            "combine <output> <frame>... [--list <file>] [--rejection <method>] "
            "[--normalisation <method>] [--sigma-low <number>] [--sigma-high <number>] "
            "[--min-max-low <count>] [--min-max-high <count>] [--percentile-low <number>] "
            "[--percentile-high <number>] [--subtract <master>] "
            "[--no-cfa-sites] [--large-scale-flats] [--overscan <rectangles>] "
            "[--memory <MiB>] [--temporary-folder <folder>] [--threads <count>] "
            "[--device cpu|gpu|gpu:<index>] [--overwrite] [--quiet]",
            "Combine frames of equal size into one image, such as a master bias, dark or flat:\n"
            "the mean of every pixel over the frames, after normalisation and with outlying\n"
            "samples rejected. Multiplicative scaling matches Bayer sites separately unless\n"
            "--no-cfa-sites is set. --large-scale-flats grows rejected areas in scaled flats.\n"
            "The output is 32-bit floating point, FITS or XISF by its\n"
            "extension, with the header keywords of the first frame, NCOMBINE and HISTORY\n"
            "entries. A report goes to standard output: the methods used, the samples\n"
            "rejected, and the median, noise (1.4826 x MAD), scale and rejected samples of\n"
            "every frame.\n"
            "\n"
            "Frames are given as arguments, or listed in a text file with --list, one per line\n"
            "(UTF-8; empty lines and lines that start with # are skipped; relative names are\n"
            "relative to the current folder), or both.\n"
            "\n"
            "--rejection, how samples that do not fit the others of their pixel are left out:\n"
            "  automatic                  by the number of frames: none for 1 or 2,\n"
            "                             percentile_clipping for 3 to 5 (min_max with\n"
            "                             --normalisation none),\n"
            "                             robust_sigma_clipping for 6 to 9 and\n"
            "                             winsorised_sigma_clipping for 10 and more (default);\n"
            "  none                       every sample counts;\n"
            "  min_max                    the lowest and highest samples, as many as\n"
            "                             --min-max-low and --min-max-high say (1 each);\n"
            "  percentile_clipping        samples more than --percentile-low (0.2) times the\n"
            "                             median below it or --percentile-high (0.1) times it\n"
            "                             above it, in one pass (as integrate, but where\n"
            "                             every sample would go none does); the limits\n"
            "                             follow the level of the frames, not their noise, and\n"
            "                             suit frames far above 0, such as flats;\n"
            "  sigma_clipping             samples more than --sigma-low (4) or --sigma-high (3)\n"
            "                             standard deviations below or above the median,\n"
            "                             repeated while some are left out (as integrate);\n"
            "  robust_sigma_clipping      the same with 1.4826 times the median absolute\n"
            "                             deviation as the spread: finds outliers among few\n"
            "                             frames, but leaves out more good samples;\n"
            "  winsorised_sigma_clipping  as robust_sigma_clipping, with centre and spread\n"
            "                             measured on winsorised samples; it is integrate's\n"
            "                             robust_winsorised_sigma_clipping, not its\n"
            "                             winsorised_sigma_clipping.\n"
            "--normalisation, how the frames are brought to the level of the first:\n"
            "  none                       as they are, for bias and dark frames (default);\n"
            "  multiplicative             scaled by the ratio of the medians, for flat frames;\n"
            "  additive                   shifted by the difference of the medians;\n"
            "  additive_with_scaling      shifted, and the spread scaled to the first frame's.\n"
            "--subtract subtracts a master from every frame first, such as a master bias or a\n"
            "dark of the flats' exposure from flat frames.\n"
            "Frames of a sensor with covered areas are corrected and cut to the image area\n"
            "before stacking with --overscan (rectangles as for calibrate).\n"
            "\n"
            "--device chooses where the rejection and combination run, as for integrate: cpu\n"
            "(the default), gpu or gpu:<index>. On a GPU device the CPU's threads combine a\n"
            "share of the rows as well, and the result and the report are the same, bit for\n"
            "bit, as on the CPU; a device that cannot compute them exactly, or fails, leaves\n"
            "the work to the CPU, and a note says so. Reading and the statistics of the frames\n"
            "run on the CPU.\n"
            "\n"
            "The frames are read in strips of rows that fit into --memory MiB (by default a\n"
            "quarter of the installed memory, at least 2048 and at most 32768) for all frames\n"
            "together; the result does not depend on it or on\n"
            "--threads (0, the default, uses every processor core). Frames whose rows cannot\n"
            "be read directly (compressed XISF, TIFF) are first decoded, one at a time, to\n"
            "temporary files in --temporary-folder (the system's by default), which are removed\n"
            "at the end. An existing output is replaced only with --overwrite. Progress goes to\n"
            "standard error unless --quiet. Ctrl-C stops the command; no output is written.",
            &run_combine},
    Command{"integrate",
            "integrate <output> <frame>... [--list <file>] [--combination <method>] "
            "[--normalisation <method>] [--rejection-normalisation <method>] "
            "[--scale <estimator>] [--weights <method>] [--weight-keyword <name>] "
            "[--weight-formula <expression>] "
            "[--minimum-weight <number>] [--weight-overshoot none|median|leave_out] "
            "[--overshoot-limit <factor>] [--reference <number>|best] [--rejection <method>] "
            "[--sigma-low <number>] [--sigma-high <number>] [--min-max-low <count>] "
            "[--min-max-high <count>] [--percentile-low <number>] [--percentile-high <number>] "
            "[--no-clip-low] [--no-clip-high] [--gain <e/DN>|header] [--read-noise <e>] "
            "[--scale-noise <number>] [--full-scale <DN>] [--cutoff <number>] "
            "[--fit-low <number>] [--fit-high <number>] [--esd-outliers <share>] "
            "[--esd-significance <number>] [--esd-low-relaxation <number>] "
            "[--large-scale low|high|both] [--large-scale-layers <low>,<high>] "
            "[--large-scale-growth <low>,<high>] "
            "[--range-low <number>|off] "
            "[--range-high <number>|off] [--maps] [--no-range-in-maps] [--no-noise] "
            "[--region <x,y,width,height>] [--common-area-share <share>] "
            "[--crop-to-common-area] "
            "[--local-normalisation <folder>] [--no-local-rejection] [--no-local-output] "
            "[--local-fallback] [--memory <MiB>] [--temporary-folder <folder>] "
            "[--threads <count>] [--device cpu|gpu|gpu:<index>] [--overwrite] [--quiet]",
            "Integrate registered frames of equal size into one image: each frame normalised to\n"
            "the reference frame, outlying samples of every pixel rejected, the rest combined\n"
            "with the frames' weights. The output is 32-bit floating point, FITS or XISF by its\n"
            "extension, with the reference frame's header keywords, NCOMBINE, NOISE00.. (the\n"
            "noise of the result, from the frames' noise), MNOISE00.. (the noise measured on\n"
            "the result) and HISTORY entries. A report goes to standard output: the\n"
            "methods, the samples rejected, the noise of the result and its noise reduction\n"
            "against the reference frame, and per frame its location (median), scale, noise,\n"
            "weight and rejected samples. Frames are given as for combine.\n"
            "\n"
            "--combination: average (weighted; default), median, minimum or maximum.\n"
            "--normalisation of the samples combined, --rejection-normalisation of those the\n"
            "rejection judges (both additive_with_scaling by default): none, additive,\n"
            "multiplicative, additive_with_scaling or multiplicative_with_scaling (k v m0 / m,\n"
            "k the ratio of the scales), by the median and the scale of each channel against\n"
            "the reference frame, or local (the frames' local normalisation data, from\n"
            "--local-normalisation or else beside the frames). --scale chooses the scale: mad,\n"
            "average_absolute_deviation or biweight_midvariance (default).\n"
            "--weights: noise (inverse variance, default), snr, psf_signal (the light of the\n"
            "stars inside their fitted profiles times its concentration, over the noise and\n"
            "the background spread), psf_snr (the stars' light squared over the noise\n"
            "squared), exposure_time, keyword, stored, formula or none. --weight-formula accepts\n"
            "fwhm, eccentricity, stars (detected candidates), noise, background (or median),\n"
            "psf_signal, snr (or psf_snr) and exposure. Noise comes from NOISE00.., the PSF\n"
            "signal from PSFFLX00.. (calibration writes them for mono frames, debayer for colour\n"
            "frames); both are measured where they are missing (on registered frames less\n"
            "exactly, which the report cautions about). The frame table shows the PSF signal\n"
            "weight and ratio of every frame that has them. Frames below --minimum-weight (0.005)\n"
            "of the highest weight are left out; a reference among them gives its place to the\n"
            "frame of the highest weight. A frame of more than 3 times the median weight is named\n"
            "in a warning. --weight-overshoot median or leave_out protects against a weight that\n"
            "overshoots, above --overshoot-limit (10) times the upper quartile of the weights in\n"
            "a channel (from four frames with a weight): the frame counts with the median weight,\n"
            "or is left out; none (default) keeps every weight.\n"
            "--reference is the number of the frame the others are normalised to\n"
            "(1, the first, by default), or best for the highest weight.\n"
            "--rejection:\n"
            "  none, min_max (--min-max-low, --min-max-high; 1 each),\n"
            "  percentile_clipping (--percentile-low 0.2, --percentile-high 0.1, as fractions\n"
            "                       of the median),\n"
            "  sigma_clipping and winsorised_sigma_clipping (default; --sigma-low 4,\n"
            "                       --sigma-high 3; median and standard deviation of the\n"
            "                       stack; winsorised_sigma_clipping first leaves out\n"
            "                       samples beyond --cutoff 5 deviations, 0 for none),\n"
            "  averaged_sigma_clipping (--sigma-low, --sigma-high; the spread of a sensor\n"
            "                       that counts photons, a factor times the square root of\n"
            "                       the median, the factor measured on each image row of\n"
            "                       all frames; for few frames),\n"
            "  sensor_noise_clipping (the noise model of a sensor: --gain 1 e-/DN, or header\n"
            "                       for EGAIN of the frames, which also limits the read noise\n"
            "                       to what the noise measured on the frames allows,\n"
            "                       --read-noise 10 e-, --scale-noise 0, --full-scale 65535 DN\n"
            "                       for a sample of 1, in each frame's own units, scaled to\n"
            "                       the noise measured on each frame and at least the spread\n"
            "                       of the stack; it assumes the normalisation brings the\n"
            "                       frames' signal to one level, as local normalisation does\n"
            "                       or frames of like transparency and exposure),\n"
            "  robust_sigma_clipping, robust_winsorised_sigma_clipping (those of combine:\n"
            "                       the median absolute deviation as the spread),\n"
            "  linear_fit_clipping  (--fit-low 5, --fit-high 4; a straight line fitted to the\n"
            "                       sorted samples, the spread twice their mean absolute\n"
            "                       deviation from it; from 5 frames),\n"
            "  generalised_esd      (the generalised extreme Studentised deviate test: up to\n"
            "                       --esd-outliers 0.3 of the samples at --esd-significance\n"
            "                       0.05, deviations below the mean divided by\n"
            "                       --esd-low-relaxation 1).\n"
            "--no-clip-low and --no-clip-high keep every sample below or above the centre.\n"
            "--large-scale low, high or both: after the pixel rejection, where a frame lost a\n"
            "large area on that side (a trail, a cloud), its samples around it are rejected too.\n"
            "Each frame's map of rejected samples is smoothed by the first --large-scale-layers\n"
            "starlet layers (2 for low and for high); where it reaches 1/2 the area is large,\n"
            "and it grows by --large-scale-growth (2) times 2^(layers - 1) pixels. An isolated\n"
            "rejected pixel is not grown. The frames are read twice.\n"
            "--range-low (0 by default) and --range-high (off by default) leave out samples at\n"
            "or below, at or above the limit before anything else; off switches one off.\n"
            "--maps writes the low and high rejection maps beside the output, named with the\n"
            "suffixes _rejection_low and _rejection_high: the fraction of the frames rejected at\n"
            "each pixel, samples left out by the range rejection included unless\n"
            "--no-range-in-maps. --no-noise does not estimate the noise of the result. --region\n"
            "integrates only a rectangle of the frames, for a trial; the frames' statistics are\n"
            "those of the whole frames, so it gives the same samples as a whole run.\n"
            "\n"
            "The area all frames cover is found in every run: the largest upright rectangle\n"
            "where at least --common-area-share (0.9, rounded to whole frames; 1 asks every\n"
            "frame) of the frames combined have data at every pixel, from the first to the last\n"
            "sample with data in every row of every frame. It is recorded in the output's header\n"
            "(CAREAX, CAREAY, CAREAW, CAREAH, CAREANX, CAREANY, CAREAFRM, CAREAREQ, CAREASHR),\n"
            "for 'apply crop --common-area', and the report gives it with the frames that limit\n"
            "it most. --crop-to-common-area writes the output and the maps cropped to it.\n"
            "\n"
            "--local-normalisation names the folder of the frames' local normalisation data\n"
            "(see normalise): each frame is then brought to the reference of the data pixel by\n"
            "pixel, for the rejection and for the result; --no-local-rejection and\n"
            "--no-local-output keep the global normalisation for one of them. A frame without\n"
            "data is an error, unless --local-fallback, which normalises every frame globally\n"
            "then. Frames whose data are marked invalid are left out.\n"
            "\n"
            "--device chooses where the rejection and combination run: cpu (the default), gpu\n"
            "(the GPU device marked with * by 'starbench-cli devices') or gpu:<index>. On a GPU\n"
            "device the CPU's threads combine a share of the rows as well, and the result, the\n"
            "maps and the report are the same, bit for bit, as on the CPU. A device that cannot\n"
            "compute them exactly (without 64-bit floating point, with too little memory) leaves\n"
            "the work to the CPU, and one that fails during the run leaves it the rest; a note\n"
            "says so. Reading, the statistics, the noise and the weights run on the CPU.\n"
            "\n"
            "--memory, --temporary-folder, --threads, --overwrite and --quiet work as for\n"
            "combine. Ctrl-C stops the command; no output is written.",
            &run_integrate},
    Command{"normalise",
            "normalise <output-folder> <frame>... [--list <file>] [--scale <pixels>] "
            "[--samples-per-scale <count>] [--no-brightness] [--no-outlier-rejection] "
            "[--frame-threshold <number>] [--reference-threshold <number>] "
            "[--lowest <number>] [--highest <number>] [--hot-pixel-radius <pixels>] "
            "[--fill-spacing <pixels>] [--faintest-snr <number>] [--rejection-limit <number>] "
            "[--growth <number>] [--most-stars <count>] [--saturation <number>] "
            "[--least-stars <count>] [--unmeasured skip|mark_invalid|offsets_only] "
            "[--reference best_frames|best_frame|<file>] [--reference-frames <count>] "
            "[--best-by star_signal|psf_signal_weight|stars] [--write-reference <file>] "
            "[--normalised-frames] [--suffix <text>] "
            "[--no-truncate] [--memory <MiB>] [--temporary-folder <folder>] "
            "[--threads <count>] [--device cpu|gpu|gpu:<index>] [--overwrite] [--quiet]",
            "Normalise registered frames of equal size locally: for each frame and channel a\n"
            "map v' = k(x, y) (v - C) + B(x, y) that brings it to a reference pixel by pixel,\n"
            "written as <name>.sbnorm into the output folder for 'integrate\n"
            "--local-normalisation'. k is the mean ratio of the fluxes of the stars that the\n"
            "reference and the frame show, or a plane fitted to those ratios where they change\n"
            "across the frame by more than their scatter allows, as under a gradient of\n"
            "transparency (at least --least-stars ratios spread over the frame);\n"
            "B, kept on a grid of nodes and interpolated by a cubic B-spline, matches the\n"
            "frame's structures larger than --scale pixels (1024, one of 32, 48, 64, 96, ...,\n"
            "6144, 8192; the nearest is taken) to the reference's, so that gradients of the sky\n"
            "follow the reference and smaller structures stay for the rejection to judge.\n"
            "\n"
            "--reference: best_frames (default), an integration of the best frames (a third\n"
            "of them, at least 3, at most --reference-frames, 20); best_frame, the best frame;\n"
            "or an image file of the frames' size. --best-by ranks the frames: star_signal\n"
            "(default; the light of the stars and how concentrated it is, against the noise\n"
            "and the background), psf_signal_weight (the PSF signal weight of integrate's\n"
            "weights; slower) or stars (the number of stars). --write-reference saves the\n"
            "reference used.\n"
            "--samples-per-scale (8): nodes per scale length. --no-brightness keeps k at 1.\n"
            "Samples at or below --lowest (0.000045) or at or above --highest (0.85) take no\n"
            "part. Structures of a frame that stand --frame-threshold (3.2) noise widths above\n"
            "its background where the reference stands less than --reference-threshold (3) above\n"
            "its own are left out of the frame's background (--no-outlier-rejection keeps them),\n"
            "unless a median filter of --hot-pixel-radius (2) pixels removes them. The\n"
            "background is sampled every --fill-spacing (32) pixels. Stars below --faintest-snr\n"
            "(40) in either image do not count for k, nor ratios that robust Chauvenet rejection\n"
            "(--rejection-limit 0.3) removes; the aperture is --growth (1) times half the full\n"
            "width at a tenth of the maximum, and k is corrected for the light outside it as\n"
            "single stars measured in 2.5 FWHM show; at most --most-stars (24576) of the\n"
            "brightest; none with a pixel above --saturation (0.75) of the brightest sample. A\n"
            "frame with fewer than --least-stars (10) ratios has no k: --unmeasured skip\n"
            "(default) writes no data for it, mark_invalid writes data that integrate leaves\n"
            "out, offsets_only uses k = 1.\n"
            "--normalised-frames also writes each frame normalised, named with --suffix (_n),\n"
            "limited to 0 to 1 unless --no-truncate.\n"
            "\n"
            "The report gives the reference and per frame its star-signal weight, k at the\n"
            "middle of the frame, how much k changes across the frame (corner to corner, 0 %\n"
            "where it is the same everywhere), the aperture correction (the factor for the stars'\n"
            "light outside the aperture: \"x 1.0123\" where k holds it, in brackets where it is\n"
            "not sure enough to be used, - where it was not measured), the stars k came from, the\n"
            "range of the offsets\n"
            "and the share of samples left out as outliers. A frame that fails is reported and the "
            "others go on; exit code 3 means\n"
            "that some frames were not normalised.\n"
            "\n"
            "--device chooses where the reference of best_frames is combined, as for integrate:\n"
            "cpu (the default), gpu or gpu:<index>. Everything else runs on the CPU, and the\n"
            "data written are the same, bit for bit.\n"
            "\n"
            "--memory MiB defaults to a quarter of the\n"
            "installed memory, at least 2048 and at most 32768; it, --temporary-folder,\n"
            "--threads, --overwrite and --quiet work as for combine; the results do not depend\n"
            "on --memory or --threads. Ctrl-C stops the command; the files written are complete.",
            &run_normalise},
    Command{"drizzle",
            "drizzle <output> <record> [--scale <number>] [--drop-shrink <number>] "
            "[--kernel <kernel>] [--normalisation <method>] [--rejection-normalisation <method>] "
            "[--scale-estimator <estimator>] [--reference record|best] [--weights <method>] "
            "[--weight-keyword <name>] "
            "[--weight-formula <expression>] "
            "[--minimum-weight <number>] [--weight-overshoot none|median|leave_out] "
            "[--overshoot-limit <factor>] [--rejection <method>] [--sigma-low <number>] "
            "[--sigma-high <number>] [--min-max-low <count>] [--min-max-high <count>] "
            "[--percentile-low <number>] [--percentile-high <number>] [--cutoff <number>] "
            "[--fit-low <number>] [--fit-high <number>] [--esd-outliers <share>] "
            "[--esd-significance <number>] [--esd-low-relaxation <number>] [--no-clip-low] "
            "[--no-clip-high] [--gain <e/DN>|header] [--read-noise <e>] [--scale-noise <number>] "
            "[--full-scale <DN>] [--range-low <number>|off] [--range-high <number>|off] "
            "[--tolerance <number>] [--no-grow] [--no-weight-map] [--common-area-share <share>] "
            "[--crop-to-common-area] [--memory <MiB>] "
            "[--temporary-folder <folder>] [--threads <count>] "
            "[--device cpu|gpu|gpu:<index>] [--overwrite] [--quiet]",
            "Drizzle the frames of a registration record (written by register --record) onto a\n"
            "grid finer than the reference's: every pixel of a frame shrunk to a drop, the drop\n"
            "mapped through the frame's transformation and added to the output pixels it covers\n"
            "by the area they share, without interpolation. Raw frames of a colour sensor\n"
            "(BAYERPAT) are drizzled colour by colour straight from their mosaic into a colour\n"
            "image. The output is 32-bit floating point, FITS or XISF by its extension, with the\n"
            "reference frame's header keywords, its astrometric solution and pixel size scaled to\n"
            "the grid, NCOMBINE and HISTORY entries; output pixels no drop reached are NaN. The\n"
            "weight map (the sum of the drops' areas times the frames' weights; with --kernel\n"
            "point each sample counts 1 in place of an area) is written beside it with the suffix\n"
            "_weights unless --no-weight-map. A report goes to standard output. Frames the record\n"
            "lists are found as it gives them or else in its folder; frames that were not\n"
            "registered, are missing or do not fit are left out with the reason.\n"
            "\n"
            "--scale: output pixels per reference pixel, 1 to 4 (2). --drop-shrink: the side of\n"
            "a drop in frame pixels, above 0 to 1 (0.8). --kernel: square (the exact overlap of\n"
            "the drop; default), point (each sample into the pixel of its centre), gaussian\n"
            "(a Gaussian of the square drop's spread) or circular (a disc of the square drop's\n"
            "area, its exact overlap).\n"
            "--normalisation, --rejection-normalisation, --weights, --weight-keyword,\n"
            "--minimum-weight, --weight-overshoot, --overshoot-limit, --rejection and its\n"
            "limits, --no-clip-low, --no-clip-high, the sensor options and --range-low,\n"
            "--range-high work as for integrate; --scale-estimator is integrate's --scale.\n"
            "--reference chooses the frame the others are normalised to and weighed against:\n"
            "record (the record's reference frame; default) or best (the frame of the highest\n"
            "weight). The rejection compares every sample with the integration of the frames\n"
            "registered by interpolation, mapped back into the frame; a sample is rejected\n"
            "beyond the limits of the rejection plus --tolerance (0.8) times what the shape of\n"
            "that integration allows there: its change across the sample's pixel plus its\n"
            "curvature times the larger of a pixel's area and the stars' variance (from the\n"
            "median FWHM the record gives), so that the cores of undersampled stars and of\n"
            "stars whose FWHM varies by 30 % from frame to frame stay. The limits of the\n"
            "rejection are --sigma-low and --sigma-high there, whatever the method; those of the\n"
            "methods that have their own (--cutoff, --fit-low, --fit-high, the ESD options, ...)\n"
            "act when that integration is made. The limits are at least\n"
            "those of the spread of the samples that integration kept, so that groups of\n"
            "frames it keeps (the two sides of a meridian flip) stay too. The neighbours of a\n"
            "rejected sample go too beyond half their limits unless --no-grow. It needs 3\n"
            "frames. Its frames go to --temporary-folder (the system's by default) and are\n"
            "removed at the end.\n"
            "\n"
            "The area all frames cover is found from the frames' transformations (an output\n"
            "pixel counts for a frame where its centre lies within the frame's drops) and\n"
            "recorded as by integrate; --common-area-share and --crop-to-common-area work as\n"
            "there, the weight map cropped alike.\n"
            "\n"
            "--device chooses where the integration for the rejection is combined, as for\n"
            "integrate: cpu (the default), gpu or gpu:<index>. The drops run on the CPU, and the\n"
            "result is the same, bit for bit.\n"
            "\n"
            "--memory, --threads, --overwrite and --quiet work as for integrate. Ctrl-C stops\n"
            "the command; no output is written.",
            &run_drizzle},
    Command{"calibrate",
            "calibrate <output-folder> <frame>... [--list <file>] [--bias <master>] "
            "[--dark <master>] [--flat <master>] [--flat-dark <master>] [--dark-without-bias] "
            "[--detect-dark-bias] "
            "[--dark-scaling automatic|optimise|exposure_time|none] [--scale-dark] "
            "[--optimisation-threshold <sigma>] [--optimisation-window <pixels>] "
            "[--overscan <rectangles>] "
            "[--flat-normalisation automatic|per_channel|per_cfa_colour|per_cfa_site] "
            "[--flat-trim <share>] [--minimum-flat <number>] "
            "[--input-pedestal none|keyword|literal] [--input-pedestal-keyword <name>] "
            "[--input-pedestal-value <DN>] [--pedestal <DN>|automatic] [--pedestal-limit <share>] "
            "[--clip] [--no-clip] [--keep-data-numbers] [--keep-empty] [--no-noise] "
            "[--defect-map <map>] "
            "[--detect-defects] [--series-defects] [--hot-sigma <number>] "
            "[--cold-sigma <number>] "
            "[--star-fwhm <pixels>|automatic] [--defect-neighbours automatic|adjacent|cfa] "
            "[--cosmetic] [--cosmetic-dark] [--cosmetic-dark-hot-sigma <number>] "
            "[--cosmetic-dark-cold-sigma <number>] [--cosmetic-dark-hot-share <number>] "
            "[--cosmetic-dark-cold-share <number>] [--cosmetic-dark-hot-level <number>] "
            "[--cosmetic-dark-column-sigma <number>] [--cosmetic-defect-map <map>] "
            "[--cosmetic-defect-list <file>] [--cosmetic-no-detect] [--cosmetic-no-series] "
            "[--cosmetic-hot-sigma <number>] [--cosmetic-cold-sigma <number>] "
            "[--cosmetic-star-fwhm <pixels>|automatic] [--cosmetic-no-cfa-star-test] "
            "[--cosmetic-neighbours automatic|adjacent|cfa] "
            "[--format fits|xisf] [--sample-format float32|uint16|uint32] [--suffix <text>] "
            "[--existing fail|replace|skip] [--overwrite] [--stop-on-error] [--memory <MiB>] "
            "[--threads <count>] [--quiet]",
            "Calibrate frames with master frames and write each result into the output folder\n"
            "(made if needed) as 32-bit floating point (or --sample-format; the integer formats\n"
            "limit the results to 0 to 1), named after its frame with the suffix\n"
            "(_calibrated unless --suffix says otherwise) and the extension of --format (by\n"
            "default that of the frame if it is FITS or XISF, else FITS). The result keeps the\n"
            "frame's header keywords and gets HISTORY entries that say what was applied.\n"
            "Frames are given as for combine.\n"
            "\n"
            "The pedestal of every input, frames and masters, is subtracted first\n"
            "(--input-pedestal: keyword, the default, reads the absolute value of PEDESTAL or\n"
            "--input-pedestal-keyword in 16-bit data numbers, DN; a value whose comment says\n"
            "\"units of the samples\" is in units of the samples, as earlier versions of this\n"
            "program wrote it; literal subtracts\n"
            "--input-pedestal-value DN from every input; none subtracts nothing). An input in\n"
            "data numbers rather than 0 to 1 (a floating-point file whose median is above 1, or\n"
            "32-bit integers within 0 to 65535) is taken back to 0 to 1 unless\n"
            "--keep-data-numbers, which also leaves a master dark on the scale of another bit\n"
            "depth as it is. A frame whose samples are all 0 (or none is finite) is skipped\n"
            "unless --keep-empty.\n"
            "\n"
            "The result is (frame - bias - dark) / (flat / mean of the flat) + pedestal:\n"
            "  --bias      a master bias;\n"
            "  --dark      a master dark. It is taken to contain the bias, as a master made of\n"
            "              plain dark frames does, and is subtracted as it is; the master bias is\n"
            "              then not needed. With --dark-without-bias it holds the dark current\n"
            "              only, and the master bias is subtracted as well. --detect-dark-bias\n"
            "              decides it from the masters: without the bias where the dark's\n"
            "              HISTORY says a master was subtracted when it was made, else, with\n"
            "              --bias, whether the dark's median lies above half the bias's.\n"
            "  --dark-scaling how the dark current is fitted to each light: automatic (the\n"
            "              default) subtracts a dark that fits the light as it is (exposures\n"
            "              within 1 %, temperatures within 1 degree, the same gain, where both\n"
            "              headers record them) and optimises one that does not; for a dark that\n"
            "              fits it measures the factor all the same, if there is --bias or the\n"
            "              dark is free of the bias, prints it and warns where it lies more than\n"
            "              three standard errors and more than 0.1 from 1.\n"
            "              optimise finds for each light the factor that leaves the least noise,\n"
            "              measured on the pixels whose dark current lies more than\n"
            "              --optimisation-threshold (3) standard deviations above its median,\n"
            "              within the central square of --optimisation-window pixels (0, the\n"
            "              whole frame), each less the median of its neighbours in the light and\n"
            "              in the dark, so that stars, nebulae, gradients and vignetting do not\n"
            "              move it; pixels in stars and outliers are left out. The factor is\n"
            "              printed with its standard error; one uncertain by more than 5 % of\n"
            "              it and 0.025 is not used, and the dark is subtracted as it is with a\n"
            "              warning. A dark that contains the bias needs --bias for this,\n"
            "              without it the dark is subtracted as it is. exposure_time (also\n"
            "              --scale-dark) scales by the ratio of the dark times (DARKTIME, else\n"
            "              DIT, else EXPTIME or EXPOSURE where no TEXPTIME is given; a dark\n"
            "              that contains the bias needs --bias);\n"
            "              none subtracts the dark as it is.\n"
            "  --overscan  for sensors with covered areas: the image area as x,y,width,height,\n"
            "              then for each of up to four regions source > target, separated by\n"
            "              semicolons (\"8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000\"). The median\n"
            "              of each source is subtracted from its target and the frames are cut to\n"
            "              the image area, after the input pedestal; masters of the image area's\n"
            "              size count as corrected already. Works without a master too, as for\n"
            "              the frames of a master bias before combine.\n"
            "  --flat      a master flat free of bias and dark signal (see combine --subtract),\n"
            "              or one from which --flat-dark (a master dark of the flats' exposure)\n"
            "              is subtracted first. It is scaled to a mean of 1 per channel, per\n"
            "              CFA colour (red, green, blue, the two greens together; automatic for\n"
            "              a flat whose Bayer pattern is known) or per place of the 2 x 2 cell\n"
            "              (--flat-normalisation), by the mean trimmed by --flat-trim (0.05) at\n"
            "              each end. Where the scaled flat is below --minimum-flat (0.005) the\n"
            "              result is NaN.\n"
            "  --pedestal  added to every result in DN, recorded as PEDESTAL; automatic, the\n"
            "              default unless --no-clip is given (then 0), gives each frame the\n"
            "              smallest whole number of DN that leaves at most --pedestal-limit\n"
            "              (0.0001) of its samples below 0, at most 1000 DN;\n"
            "  --no-clip   keeps values below 0 and above 1; by default the results are\n"
            "              limited to 0 to 1 (--clip, accepted as well).\n"
            "The noise of each channel is written as NOISE00, NOISE01, ... (0 to 1) unless\n"
            "--no-noise.\n"
            "\n"
            "Defective pixels (hot, cold, dead) are left alone unless asked for. Each is then\n"
            "replaced in the calibrated frame, before the limiting to 0 to 1, by the median of\n"
            "its neighbours\n"
            "that are finite and not defective, or set to NaN if there is none:\n"
            "  --defect-map      a defect map, made from a master dark with defect-map: the\n"
            "                    pixels it marks are replaced in every frame, but for hot\n"
            "                    pixels in stars that are not sharper than --star-fwhm allows;\n"
            "  --detect-defects  finds defects in each calibrated frame itself: pixels more\n"
            "                    than --hot-sigma (5) noise units above the median of their\n"
            "                    neighbours and sharper than a star whose core is --star-fwhm\n"
            "                    pixels wide at half its height can be, and pixels more\n"
            "                    than --cold-sigma (5) units below it and below the darker\n"
            "                    quarter of the pixels around;\n"
            "  --series-defects  finds the defects that recur in the frames (at least 8; with\n"
            "                    fewer it finds nothing): every frame is calibrated once more\n"
            "                    before, levelled and divided by its noise, and the average is\n"
            "                    judged as one frame is, with --hot-sigma, --cold-sigma and\n"
            "                    --star-fwhm, in its own noise; a pixel found that stands above\n"
            "                    (or below) its neighbours in nine of ten of the frames with a\n"
            "                    value there is replaced in every frame as a pixel of the\n"
            "                    defect map is. Finds hot pixels too faint for the test of a\n"
            "                    single frame; in raw colour data one brighter than\n"
            "                    --hot-sigma in a frame is kept;\n"
            "  --star-fwhm       automatic (the default) measures the stars of each frame and\n"
            "                    takes 0.8 x the median FWHM along their shortest axis, at\n"
            "                    most 2; 1 with fewer than 10 stars; for raw data of a colour\n"
            "                    filter array 2 where defects are found with the test across\n"
            "                    the colours, else 1. A value set by hand above the stars'\n"
            "                    width gets a warning;\n"
            "  --defect-neighbours  the eight adjacent pixels, or those of the same colour two\n"
            "                    pixels away for raw data of a colour filter array; automatic\n"
            "                    (the default) chooses cfa for a single-channel frame whose\n"
            "                    header names a Bayer pattern (BAYERPAT).\n"
            "\n"
            "--cosmetic does the work of cosmetic-correction within the calibration, with its\n"
            "sources, limits and defaults, at the same place: after the bias, the dark, the flat\n"
            "and a fixed pedestal, before an automatic pedestal is chosen, the noise measured\n"
            "and the results limited (so before debayer). It takes the place of --defect-map\n"
            "and --detect-defects. Each --cosmetic-... option implies it:\n"
            "  --cosmetic-dark   the defects of the master dark (--dark, as the calibration\n"
            "                    loaded it): --cosmetic-dark-hot-sigma, -cold-sigma (20),\n"
            "                    -hot-share, -cold-share (0), -hot-level and -column-sigma (5)\n"
            "                    as the --dark-... options of cosmetic-correction;\n"
            "  --cosmetic-defect-map, --cosmetic-defect-list  a defect map or list of the\n"
            "                    calibrated frames' size;\n"
            "  detection         in each calibrated frame, unless --cosmetic-no-detect:\n"
            "                    --cosmetic-hot-sigma and --cosmetic-cold-sigma (5),\n"
            "                    --cosmetic-star-fwhm (automatic, as --star-fwhm), the test\n"
            "                    across the colours of raw frames unless\n"
            "                    --cosmetic-no-cfa-star-test, and --cosmetic-neighbours as\n"
            "                    --defect-neighbours;\n"
            "  the series        the defects that recur in the frames, as --series-defects\n"
            "                    with the limits of detection, unless --cosmetic-no-series.\n"
            "Each frame's counts go to standard output and its HISTORY, and what the series\n"
            "found to standard output.\n"
            "\n"
            "Exposure, temperature, gain, offset, binning or CFA pattern that differ between a\n"
            "frame and a master, and a bias that seems subtracted twice, are reported as\n"
            "warnings. A frame that fails is reported and the others are\n"
            "calibrated, unless --stop-on-error. An input is never overwritten; a frame whose\n"
            "result exists fails (--existing fail, the default), has it replaced (replace, also\n"
            "--overwrite) or keeps it and is not read (skip, reported as kept). Several frames\n"
            "are calibrated at once as --memory MiB allow (by default a quarter of the\n"
            "installed memory, at least 2048 and at most 32768); the results do not depend on\n"
            "it. Exit code 3 means that some frames were not calibrated (skipped empty frames\n"
            "and kept results do not count). Progress goes to standard error unless --quiet.",
            &run_calibrate},
    Command{"stars",
            "stars <frame>... [--list <file>] [--faintest <sigma>] [--largest <pixels>] "
            "[--profile gaussian|moffat] [--beta <beta>] [--brightest <count>] [--csv <file>] "
            "[--threads <count>] [--quiet]",
            "Find and measure the stars of frames: per frame the number of stars, the spots left\n"
            "out as hot pixels, cosmic ray hits or unfittable, the saturated stars, the median\n"
            "FWHM in pixels (and in arcseconds where the header gives a plate solution or the\n"
            "focal length and pixel size), elongation (longest over shortest axis) and\n"
            "eccentricity (sqrt(1 - (shortest / longest)^2)) of the unsaturated stars, the median\n"
            "brightness (background), the noise of one pixel, and a weight: (S / (noise x\n"
            "FWHM))^2 with S the median flux of the brightest cleanly measured stars, relative to\n"
            "the best frame of the list, by which bad frames are sorted out. Frames are given as\n"
            "for combine; --csv writes the table into a file as well.\n"
            "\n"
            "Stars are found as star_selection finds them: --faintest is how far above the noise\n"
            "a star must stand (5 noise widths by default), --largest the size in pixels beyond\n"
            "which spots count as extended objects (16), unless they are round as a bright star\n"
            "or thin as its spikes. Each star is measured by fitting an elliptical Gaussian\n"
            "(--profile gaussian, the default) or Moffat profile (--profile moffat, with --beta\n"
            "fixed from 1.5 to 10, or fitted per star without it).\n"
            "--brightest <count> lists that many of the brightest stars of each frame: position\n"
            "(x to the right, y downwards, the centre of the top left pixel at 0.5, 0.5), flux,\n"
            "FWHM, elongation, eccentricity, angle of the longest axis, signal to noise ratio and\n"
            "saturation. Exit code 3 means that some frames could not be read.",
            &run_stars},
    Command{
        "aberration",
        "aberration <file> [--faintest <sigma>] [--largest <pixels>] "
        "[--profile gaussian|moffat] [--beta <beta>] [--grid <count>] [--mosaic <output>] "
        "[--crop-size <pixels>] [--magnify <factor>] [--reduce <factor>] [--linear] "
        "[--separation <pixels>] [--threads <count>] [--quiet]",
        "Measure the stars of an image and tell what they say about the optics: the stars\n"
        "found, used and left out (saturated, faint, crowded, at the edge, poor fits); the\n"
        "median, mean and spread of FWHM, eccentricity, axis ratio and half flux diameter\n"
        "(in pixels, and in arcseconds where the header gives the scale); the median FWHM\n"
        "and eccentricity in each zone of a --grid x --grid grid (3 by default); and a fit\n"
        "of FWHM over the field that tells a tilt (a plane: the difference between the best\n"
        "and the worst corner, and where the stars grow), field curvature (how much wider the\n"
        "stars are at the corners than at the centre, without the tilt and the difference of\n"
        "two sides) and two worse opposite sides apart, and of the stars' elongations: a\n"
        "direction shared by all stars (tracking) or one along or across the radius\n"
        "(spacing of a flattener or corrector). Findings need 10 % of the median FWHM (an\n"
        "eccentricity of 0.4) and three standard errors; the verdict says them in words. One\n"
        "frame in focus cannot tell on which side of the focus a part of the field lies.\n"
        "\n"
        "--mosaic writes a mosaic of crops from a grid over the image (the corners, the\n"
        "middles of the edges and the centre for 3), --crop-size pixels square (256), magnified\n"
        "(--magnify) or reduced (--reduce) by 1 to 8, --separation pixels apart (4, from 0 to\n"
        "64), with the display stretch that makes a linear image visible (as the image\n"
        "windows apply it) unless --linear. Stars are found and fitted as by the command\n"
        "stars.",
        &run_aberration},
    Command{
        "illumination",
        "illumination <file> [--situation light|flat|corrected|stack] [--flat <file>] "
        "[--bias <file> | --dark <file>] [--cells <count>] [--tolerance <sigma>] [--no-dust] "
        "[--no-cfa] [--background <output>] [--flattened <output>] [--as-stored] "
        "[--threads <count>] [--quiet]",
        "Measure how evenly an image is illuminated and say it in figures and words: how much\n"
        "darker the corners are than the centre (in per cent and magnitudes, with standard\n"
        "errors), where the falloff is centred, the slope from one side to the other, the\n"
        "median of 3 x 3 tiles, a radial profile and the profiles along both diagonals, dust\n"
        "shadows, and a corner or edge brighter than the falloff explains. The sky background\n"
        "is measured on a grid of --cells cells along the longer side (48), each the clipped\n"
        "median of its samples at --tolerance noise widths (2.5), and a radial falloff about a\n"
        "free centre times a plane is fitted to it. Each channel, and each place of the colour\n"
        "filter array of a raw frame whose header names it (unless --no-cfa), is measured on\n"
        "its own too.\n"
        "\n"
        "The situation comes from the header unless --situation gives it: a flat (IMAGETYP\n"
        "names a flat), a stack (NCOMBINE, STACKCNT, NSTACK or SNAPSHOT above 1, STACKED,\n"
        "IMAGETYP naming a stack or a master light, or the HISTORY of Integration, Drizzle\n"
        "Integration or Join Fields), a flat-corrected light (the calibration HISTORY of\n"
        "Starbench, Siril or Seti Astro Suite Pro, or CALSTAT, says it was divided by a flat),\n"
        "else an uncalibrated light. For a light, --bias or\n"
        "--dark gives a master that is subtracted first; without it, and unless the header\n"
        "says one was subtracted, the falloff is a lower bound. A stack is measured as it is:\n"
        "whether its frames were divided by a flat is said only where its header says so, its\n"
        "zero point is not known, its errors are lower limits, dust shadows in it are blurred,\n"
        "and a mosaic has no single falloff. For a corrected image or a stack, --flat gives its\n"
        "master flat: the background is fitted against the flat's shape plus a plane for the\n"
        "sky, which tells whether the flat corrected too much or too little, by how much at\n"
        "its dimmest part, and which offset in data units would explain it. Without --flat it\n"
        "is looked for: the file the HISTORY names, else a master flat (a name holding\n"
        "\"flat\"), in the image's folder, the folder above, and in each their subfolders\n"
        "masters, master, Master_Calibration_Files, calibration, calib, flats, flat and\n"
        "process (any case; one level, at most 1000 entries a folder, 32 headers in all). It\n"
        "must have the image's size and channels, and where both headers say them its\n"
        "binning, camera and filter; of several that fit none is taken: they are listed for\n"
        "--flat. A flat of another size is not compared. A falloff is named from 2 %\n"
        "(slight; marked from 10 %, strong from 25 %), its centre from a falloff of 3 %, a\n"
        "correction error from 0.5 % and three standard errors.\n"
        "\n"
        "--background writes the smooth background, --flattened the image divided by it (over\n"
        "its value at the centre). Floating-point samples stored as data numbers are divided by\n"
        "65535 unless --as-stored.",
        &run_illumination},
    Command{"register",
            "register <output-folder> <frame>... [--list <file>] [--reference <frame>] "
            "[--model similarity|affine|projective] "
            "[--interpolation lanczos3|bicubic|bilinear|nearest] [--faintest <sigma>] "
            "[--largest <pixels>] [--minimum-pairs <count>] [--match-radius <pixels>] "
            "[--scale-tolerance <fraction>] [--allow-mirrored] [--distortion] "
            "[--align-channels] [--ringing-limit <fraction>] [--minimum-stars <count>] "
            "[--maximum-fwhm-ratio <ratio>] [--maximum-elongation <ratio>] "
            "[--maximum-rms <pixels>] [--record <file>] [--transforms-only] "
            "[--format fits|xisf] [--suffix <text>] [--overwrite] [--stop-on-error] "
            "[--memory <MiB>] [--threads <count>] [--device cpu|gpu|gpu:<index>] [--quiet]",
            "Align frames onto a reference frame by their stars and write each result into the\n"
            "output folder (made if needed) as 32-bit floating point, named after its frame with\n"
            "the suffix (_registered unless --suffix says otherwise) and the extension of\n"
            "--format (by default that of the frame if it is FITS or XISF, else FITS). The result\n"
            "keeps the frame's header keywords (a world coordinate system is replaced by the\n"
            "reference's) and gets HISTORY entries with the transformation. Frames are given as\n"
            "for combine.\n"
            "\n"
            "The stars of every frame are found and measured as by the command stars (--faintest,\n"
            "--largest). --reference names the reference, one of the frames or another file;\n"
            "without it the reference is the frame with the smallest median FWHM among those\n"
            "with at least three quarters of the most stars. The stars of each frame are matched\n"
            "with the reference's by similar triangles, whatever the shift and rotation (a frame\n"
            "turned by 180 degrees after a meridian flip too), with a scale that differs by at\n"
            "most --scale-tolerance (0.1); mirrored frames only with --allow-mirrored. The\n"
            "transformation (--model, projective by default: projective where the stars show\n"
            "perspective, as across a meridian flip with a tilted sensor, else affine) is\n"
            "fitted to all pairs of stars, which must be at least --minimum-pairs (6); pairs are\n"
            "made within --match-radius pixels (3) at first. Where the brightest stars give no\n"
            "match, as when the frames overlap only partly (mosaic panels), the triangles of\n"
            "each star with its nearest neighbours are searched as well. With --distortion a\n"
            "smooth thin-plate spline follows what the stars show beyond the matrix (the\n"
            "distortion of a lens, as at the edges of a wide field); it is kept only where it\n"
            "predicts pairs it was not fitted to better than the matrix alone. On frames with\n"
            "very little noise it can follow lopsided stars at the edges (coma, a tilted sensor)\n"
            "across a meridian flip as well, and then the stack gets no sharper. Each frame is\n"
            "resampled onto the reference's grid with --interpolation (lanczos3, limited to the\n"
            "range of the samples it reads); --ringing-limit (0.3) narrows that range for bicubic\n"
            "and lanczos3 towards the four nearest samples (more along an axis reduced by 2 or\n"
            "more), against dark rings next to bright stars (0 allows no step beyond them, 1 the\n"
            "whole step). The light the limit changes is given back to the pixels near by, so\n"
            "that stars keep their light. Pixels without a source are NaN, which combine leaves\n"
            "out. The reference itself is not resampled.\n"
            "\n"
            "With --align-channels the red, green and blue of colour frames are aligned each by\n"
            "itself onto the reference's green (all stars of a mono reference), against the\n"
            "dispersion of the air and the lateral colour of the optics, which leave coloured\n"
            "fringes on the stars of a stack: the stars of every channel are measured, a shift\n"
            "and a scale of each channel against the frame's transformation are fitted to them\n"
            "(the shift alone from fewer than 8 pairs), and each channel is resampled once with\n"
            "its own transformation, the reference's red and blue too. A channel with fewer pairs\n"
            "than --minimum-pairs, such as blue through a narrowband filter, keeps the frame's\n"
            "transformation, with a warning. Mono frames are aligned as a whole. The record then\n"
            "keeps each channel's shift and scale (version 2), which drizzle uses.\n"
            "\n"
            "Frames below a quality are left out (rejected): fewer stars than --minimum-stars,\n"
            "a median FWHM above --maximum-fwhm-ratio times the reference's, a median\n"
            "elongation above --maximum-elongation, or a residual of the pairs (RMS) above\n"
            "--maximum-rms pixels; none of these limits is set by default. --record writes the\n"
            "transformations of all frames into a registration record (JSON, described in\n"
            "docs/formats/registration-record.md; a relative name is taken in the output\n"
            "folder); with --transforms-only no image is written, only the record, which\n"
            "--record must then name.\n"
            "\n"
            "The report gives per frame the stars, their median FWHM and elongation, the pairs,\n"
            "the model fitted (+spline with a distortion model), the residual of the pairs (RMS\n"
            "and largest, in pixels), and the shift (of the reference's centre), rotation\n"
            "(degrees, clockwise) and scale of the frame against the reference; * marks the\n"
            "reference. A frame that fails (too few stars, no match) is reported and the others\n"
            "are registered, unless --stop-on-error; a rejected frame is reported with its\n"
            "reason and never stops the others. An input is never overwritten; an existing\n"
            "result is replaced only with --overwrite. Several frames are registered at once as\n"
            "--memory MiB allows (by default a quarter of the installed memory, at least 2048\n"
            "and at most 32768); the results do not depend on it or on\n"
            "--threads. Exit code 3 means that some frames were not registered (failed or\n"
            "rejected). Progress goes to standard error unless --quiet.\n"
            "\n"
            "--device chooses where lanczos3 and bicubic resample the frames: cpu (the default),\n"
            "gpu (the GPU device marked with * by 'starbench-cli devices') or gpu:<index>. The\n"
            "results are the same, bit for bit, as on the CPU. The CPU resamples where the\n"
            "device cannot do it exactly (without fast 64-bit floating point), has too little\n"
            "memory or fails, with a note, and frames whose scale reduces them by 2 or more.\n"
            "Reading, measuring, matching and writing run on the CPU.",
            &run_register},
    Command{"defect-map",
            "defect-map <master-dark> <output> [--hot-sigma <number>] [--cold-sigma <number>] "
            "[--hot-share <number>] [--cold-share <number>] [--column-sigma <number>] "
            "[--neighbours automatic|adjacent|cfa] [--threads <count>] [--overwrite] [--quiet]",
            "Find the defective pixels of a master dark and save them as a defect map for\n"
            "'calibrate --defect-map': an image of the dark's size, 1 for hot pixels, 0.5 for\n"
            "cold ones and 0 elsewhere, FITS or XISF by the output's extension. Each pixel is\n"
            "compared with the median of its neighbours (as --neighbours says; see calibrate);\n"
            "the differences, freed of the patterns of rows and columns, are measured in units\n"
            "of the local noise (1.4826 x MAD in tiles of 64 x 64 pixels):\n"
            "  --hot-sigma     pixels more than this many units above their neighbours are hot\n"
            "                  (20; 0 leaves the test out);\n"
            "  --cold-sigma    pixels more than this many units below them are cold (20; 0 off);\n"
            "  --hot-share     in addition the worst share of the pixels above their neighbours,\n"
            "                  such as 0.001 for 0.1 % (0 by default);\n"
            "  --cold-share    the same below them;\n"
            "  --column-sigma  columns whose median difference lies more than this many robust\n"
            "                  standard deviations from that of all columns are defective in\n"
            "                  their whole height (5; 0 counts every column as pattern).\n"
            "The numbers found go to standard output; a map that marks more than 1 % of the\n"
            "pixels gets a warning. An existing output is replaced only with --overwrite.",
            &run_defect_map},
    Command{"superbias",
            "superbias <master-bias> <output> [--rows] [--no-columns] "
            "[--transform median|starlet] [--layers <count>] [--keep-large-scale-in-means] "
            "[--trim <share>] [--threads <count>] [--overwrite] [--quiet]",
            "Model the fixed pattern of a master bias without its random noise and save the\n"
            "model (a superbias) as 32-bit floating point, FITS or XISF by the output's\n"
            "extension, for calibrate --bias in place of the master. Per channel:\n"
            "  1. the large-scale structure: what remains of the master after the multiscale\n"
            "     transform (--transform: median, the default, robust to hot pixels; or\n"
            "     starlet) removes --layers (7; 1 to 10) layers of scales 1, 2, 4, ... pixels;\n"
            "  2. the pattern of the columns: the mean of each column of the master less the\n"
            "     large scale, trimmed by --trim (0.2; 0 to 0.4) at each end;\n"
            "  3. with --rows, the pattern of the rows of what remains, the same way;\n"
            "  4. the superbias: the large scale plus the patterns.\n"
            "--no-columns models the rows alone (with --rows). --keep-large-scale-in-means\n"
            "takes the means of the master as it is and leaves the large scale out of the\n"
            "model. The model keeps the master's keywords and gets BIASMODL = 'superbias',\n"
            "BIASSRC (the master's name) and HISTORY entries; the noise it leaves out goes to\n"
            "standard output. Fewer layers suit small sensors and masters of many frames. A\n"
            "column or row in which the superbias has no value is named in a warning.\n"
            "An existing output is replaced only with --overwrite.",
            &run_superbias},
    Command{"cosmetic-correction",
            "cosmetic-correction <output-folder> <frame>... [--list <file>] [--dark <master>] "
            "[--dark-hot-sigma <number>] [--dark-cold-sigma <number>] "
            "[--dark-hot-share <number>] [--dark-cold-share <number>] "
            "[--dark-hot-level <number>] [--dark-column-sigma <number>] [--defect-map <map>] "
            "[--defect-list <file>] [--no-detect] [--no-series] [--hot-sigma <number>] "
            "[--cold-sigma <number>] [--star-fwhm <pixels>|automatic] [--no-cfa-star-test] "
            "[--neighbours automatic|adjacent|cfa] [--line-pattern] "
            "[--line-pattern-lines both|rows|columns] [--line-pattern-no-partial] "
            "[--line-pattern-step-limit <number>] [--line-pattern-pieces <count>] "
            "[--line-pattern-object-limit <number>] [--line-pattern-scale <pixels>] "
            "[--line-pattern-not-per-colour] [--format fits|xisf] "
            "[--sample-format float32|uint16|uint32] [--suffix <text>] [--overwrite] "
            "[--stop-on-error] [--memory <MiB>] [--threads <count>] [--quiet]",
            "Replace the defective pixels of frames (hot, cold and dead pixels, defective\n"
            "columns and rows) by the median of their neighbours that are finite and not\n"
            "defective themselves, and write each result into the output folder (made if\n"
            "needed), named after its frame with the suffix (_cc unless --suffix says\n"
            "otherwise); --format, --sample-format, --overwrite, --stop-on-error, --memory and\n"
            "--threads work as for calibrate. Frames are given as for combine. Use it on\n"
            "calibrated frames, before debayer.\n"
            "\n"
            "The defects come from any of:\n"
            "  --dark          a master dark: pixels more than --dark-hot-sigma (20) noise units\n"
            "                  above the median of their neighbours are hot, more than\n"
            "                  --dark-cold-sigma (20) below it cold, and in addition the worst\n"
            "                  --dark-hot-share and --dark-cold-share of the pixels (such as\n"
            "                  0.001 for 0.1 %) and every sample above --dark-hot-level (in units\n"
            "                  of the samples, 0 to 1); columns that lie more than\n"
            "                  --dark-column-sigma (5) robust deviations from the others are\n"
            "                  defective in their whole height (see defect-map);\n"
            "  --defect-map    a defect map of the frames' size, as defect-map writes it;\n"
            "  --defect-list   a text file with one defect per line: 'pixel X Y', 'column X',\n"
            "                  'column X FIRST LAST' (rows FIRST to LAST), 'row Y' or\n"
            "                  'row Y FIRST LAST'; counted from 0 at the top left pixel, text\n"
            "                  after # ignored. Listed pixels are always replaced;\n"
            "  detection       in each frame itself, unless --no-detect: pixels more than\n"
            "                  --hot-sigma (5) noise units above the median of their neighbours\n"
            "                  and sharper than a star whose core is --star-fwhm pixels wide\n"
            "                  at half its height, and pixels more than --cold-sigma (5) units\n"
            "                  below it and below the darker quarter of the pixels around;\n"
            "  the series      the defects that recur in the frames, unless --no-series: each\n"
            "                  frame is read once more before, levelled and divided by its\n"
            "                  noise, and the average is judged as one frame is, with\n"
            "                  --hot-sigma, --cold-sigma, --star-fwhm and the test across the\n"
            "                  colours, in its own noise; a pixel found that stands above (or\n"
            "                  below) its neighbours in nine of ten of the frames with a value\n"
            "                  there is replaced in every frame. It finds hot pixels too faint\n"
            "                  for the test of a single frame (in raw colour data one brighter\n"
            "                  than --hot-sigma in a frame, or one the other colours may carry,\n"
            "                  is kept), and needs at least 8 frames: with fewer it finds\n"
            "                  nothing.\n"
            "--star-fwhm automatic (the default) measures the stars of each frame and takes\n"
            "0.8 x the median FWHM along their shortest axis, at most 2 pixels; 1 with fewer\n"
            "than 10 stars; for raw data of a colour filter array 2 where defects are found\n"
            "with the test across the colours, else 1. A value set by hand above the stars'\n"
            "width gets a warning.\n"
            "Hot pixels of the dark or map that lie in a star keep their value unless they are\n"
            "too sharp for it. --neighbours chooses the neighbours: the eight adjacent pixels,\n"
            "or those of the same colour two pixels away for raw data of a colour filter array;\n"
            "automatic (the default) chooses cfa for a single-channel frame whose header names\n"
            "a Bayer pattern (BAYERPAT). In raw colour data a pixel is also kept as part of a\n"
            "star when the pixels of the other colours next to it carry the star's light, on\n"
            "both axes, unless --no-cfa-star-test; a hot pixel lights none of them, a column\n"
            "only those above and below.\n"
            "\n"
            "--line-pattern then removes the line pattern of each frame (see 'describe\n"
            "line_pattern_removal'): an offset of each row and column, measured against the sky\n"
            "beside it, the banding of many cameras; stars, nebulae, galaxies and the gradient\n"
            "stay. Each --line-pattern-... option implies it: -lines (both), -no-partial (leaves\n"
            "lines whose offset changes part way alone), -step-limit (8), -pieces (1),\n"
            "-object-limit (3), -scale (64) and -not-per-colour (raw colour frames as one image)\n"
            "work as the process's lines, partial, partial_limit, pieces, protection,\n"
            "background_scale and per_colour. The noise keywords NOISEnn are measured again.\n"
            "\n"
            "What the series found and per frame the counts of hot and cold samples replaced go\n"
            "to standard output, and HISTORY entries record them; a line and entry name the "
            "sharpest stars kept and how\n"
            "they were chosen; with --line-pattern a further line and entry say what was found\n"
            "of the pattern. Exit code 3 means that some frames were not corrected.\n"
            "Progress goes to standard error unless --quiet; Ctrl-C stops the command, and the\n"
            "results written by then are complete.",
            &run_cosmetic_correction},
    Command{"debayer",
            "debayer <output-folder> <frame>... [--list <file>] "
            "[--method superpixel|bilinear|vng|rcd] [--pattern auto|RGGB|BGGR|GRBG|GBRG] "
            "[--output colour|channels|both] [--no-noise] [--format fits|xisf] "
            "[--sample-format float32|uint16|uint32] [--suffix <text>] [--overwrite] "
            "[--stop-on-error] [--memory <MiB>] [--threads <count>] [--quiet]",
            "Make the raw frames of a one-shot colour camera (one channel in which each pixel\n"
            "saw one colour of a Bayer pattern) into colour images, and write each result into\n"
            "the output folder (made if needed), named after its frame with the suffix\n"
            "(_debayered unless --suffix says otherwise); --format, --sample-format,\n"
            "--overwrite, --stop-on-error, --memory and --threads work as for calibrate. Frames\n"
            "are given as for combine. Use it on calibrated frames, after cosmetic-correction\n"
            "and before register.\n"
            "\n"
            "--method finds the missing colours of each pixel:\n"
            "  rcd         ratio corrected demosaicing (the default): sharp, with round stars\n"
            "              and the fewest colour fringes;\n"
            "  vng         variable number of gradients;\n"
            "  bilinear    the mean of the nearest pixels of each colour: soft, with colour\n"
            "              fringes at stars;\n"
            "  superpixel  each cell of 2 x 2 pixels becomes one pixel: half the width and\n"
            "              height, nothing interpolated; the astrometric solution is removed\n"
            "              and the pixel size doubled.\n"
            "--pattern is the pattern of the top left pixel; auto (the default) reads it from\n"
            "the frame: the colour filter array of an XISF file, else BAYERPAT moved by\n"
            "XBAYROFF and YBAYROFF and by the row order of a FITS file stored bottom up. X-Trans\n"
            "patterns are refused. --output writes the colour image, its red, green and blue\n"
            "channels as three files with _R, _G and _B after the suffix, or both. The noise of\n"
            "each colour, measured on its own samples before anything is interpolated, is\n"
            "written as NOISE00 to NOISE02, and the PSF signal of the colour image as PSFFLX00\n"
            "and the keywords beside it, unless --no-noise. A pixel whose sample is NaN is NaN in\n"
            "every channel; with superpixel a colour is NaN only where no sample of it in the\n"
            "cell has a value.\n"
            "\n"
            "Exit code 3 means that some frames were not debayered (such as a frame without a\n"
            "pattern, or one with several channels). Progress goes to standard error unless\n"
            "--quiet; Ctrl-C stops the command, and the results written by then are complete.",
            &run_debayer},
    // Channels: colour images from one-channel images and back.
    Command{
        "combine-channels",
        "combine-channels <output> [--red <file> --green <file> --blue <file>] "
        "[[<filter>=]<file>... --preset <preset> | --weights <weights> | --colours <colours>] "
        "[--space <space>] "
        "[--colour <file>] [--luminance <file>] [--strength <number>] [--threads <count>] "
        "[--overwrite]",
        "Make a colour image from one-channel images of the same size, such as the stacks of\n"
        "a monochrome camera, and save it as 32-bit floating point (FITS or XISF by the\n"
        "output's extension). The images must be registered onto each other; images of\n"
        "different sizes are refused.\n"
        "\n"
        "  --red, --green, --blue  one image each: every channel a copy of its image.\n"
        "  <file>... --weights     a mix: each channel the weighted sum of the images given,\n"
        "                          the weights of red, green and blue separated by ';', the\n"
        "                          weights of the images in their order by ',', such as\n"
        "                          \"0.5,0.5,0; 0,1,0; 0,0,1\" (not normalised).\n"
        "  <file>... --colours     a colour per image, in their order, separated by ',':\n"
        "                          hue[:strength[:saturation]], the hue in degrees (0 red,\n"
        "                          60 yellow, 120 green, 180 cyan, 240 blue, 300 magenta),\n"
        "                          the strength (1) the largest of its weights, the\n"
        "                          saturation (1) from 0 (white) to 1, such as\n"
        "                          \"0, 180:0.8\" for H-alpha red and O III cyan. The weights\n"
        "                          are strength x the pure colour of the hue: 30 gives\n"
        "                          1, 0.5, 0. Every preset is such a set of colours.\n"
        "  <file>... --preset      a common palette: rgb, sho (S II, H-alpha, O III to red,\n"
        "                          green, blue), hso, hoo (H-alpha to red, O III to green and\n"
        "                          blue), h_ho_o (green half H-alpha, half O III), hs_o_o (red\n"
        "                          half H-alpha, half S II). Each image's filter is the one\n"
        "                          given before '=' (ha=Ha.fits, oiii=..., sii=..., red=...),\n"
        "                          or else the FILTER keyword of its header.\n"
        "  <file>... --space       the images are the components of a colour space, in their\n"
        "                          order, each a sample from 0 to 1 as split-channels --space\n"
        "                          makes them: hsv (hue, saturation, value), hsi (hue,\n"
        "                          saturation, intensity), xyz (X, Y, Z relative to the white),\n"
        "                          lab (L*, a*, b*) or lch (L*, c*, h*); rgb, the default, is\n"
        "                          red, green and blue. In a space other than rgb, three images\n"
        "                          are given and each component takes its image with the weight\n"
        "                          1 (--weights, if given, must say so); --preset, --colours\n"
        "                          and --red, --green, --blue belong to rgb, and --luminance\n"
        "                          is refused in xyz, lab and lch, whose Y or L* is the\n"
        "                          lightness itself.\n"
        "  --luminance <file>      then replace the lightness (CIE L*a*b*: L* from this\n"
        "                          one-channel image, a* and b* kept) by --strength, 0 to 1\n"
        "                          (1). Meant for stretched images.\n"
        "  --colour <file>         replace the lightness of this colour image instead of\n"
        "                          combining channels; needs --luminance.\n"
        "The result has the header keywords on which the images that contribute agree\n"
        "(without FILTER and NCOMBINE) and HISTORY entries with the images and weights of\n"
        "every channel. An existing output is replaced only with --overwrite.",
        &run_combine_channels},
    Command{"lrgb",
            "lrgb <output> --red <file> --green <file> --blue <file> [--luminance <file>] "
            "[--<parameter> <value>]... [--threads <count>] [--overwrite]",
            "Combine three monochrome inputs as RGB and optionally use the\n"
            "lightness of a luminance image (LRGB Combination), and save it as 32-bit floating\n"
            "point (FITS or XISF by the output's extension). All are one-channel images of the\n"
            "same size, registered onto each other and cropped alike; the header keywords are\n"
            "those of the luminance image, or else of the red image. The other settings of the\n"
            "process are given as in 'apply' (such as --lightness 0.4 or --method\n"
            "luminance_ratio); 'starbench-cli describe lrgb_combination' lists them. To change a\n"
            "colour image instead, apply the process to it: 'starbench-cli apply\n"
            "lrgb_combination <colour> <output> --luminance <file>'. The CIE L*a*b* method (the\n"
            "default) is meant for stretched images; the luminance ratio method keeps the ratios\n"
            "of the channels and suits linear images. An existing output is replaced only with\n"
            "--overwrite.",
            &run_lrgb},
    Command{"match-fields",
            "match-fields <output-folder> <field>... [--gains true|false] "
            "[--background constant|plane|curved] [--reference <field>|mean|catalogue] "
            "[--local <folder>] [--cache <folder>] [--offline] [--bulk-limit <MB>] "
            "[--threads <count>] [--overwrite]",
            "Bring the fields of a mosaic to one brightness and background (Match Fields) and\n"
            "save each corrected field in the output folder under its own file name, as 32-bit\n"
            "floating point. The fields are images on one sky grid with the same number of\n"
            "channels (see join-fields). All fields are solved together from their overlaps:\n"
            "per channel a gain from the stars measured in both fields of an overlap (held at 1\n"
            "where they do not pin it to 2 %, or with --gains false), then per field a constant,\n"
            "a plane (the default) or a gently curved background from the differences in small\n"
            "cells. A slope that no overlap shows stays 0. --reference names the field that\n"
            "keeps its values (the one with the most overlaps by default), or mean for none,\n"
            "or catalogue: the stars of the star catalogue with a spectrum tie every field's\n"
            "gain, so that fields no overlap ties share one brightness (the mean gain stays\n"
            "1). That asks the catalogue as 'apply spectrophotometric_colour_calibration' does\n"
            "(--local, --cache, --offline and --bulk-limit as there); a field it cannot measure\n"
            "(offline without its stars stored, a narrowband filter, fewer than 10 stars) is\n"
            "refused, never matched otherwise.\n"
            "The report (every field's gain, background and what was held, every overlap's\n"
            "step in units of the noise before and after) goes to the error stream. Join the\n"
            "corrected fields with join-fields, then take a gradient common to all of them off\n"
            "the mosaic with 'apply gradient_removal'. An existing output is replaced only with\n"
            "--overwrite.",
            &run_match_fields},
    Command{"join-fields",
            "join-fields <output> <field>... [--seam mean|line] [--feather <pixels>] "
            "[--noise-weights true|false] [--maps] [--threads <count>] [--overwrite]",
            "Join the fields of a mosaic into one image (Join Fields) and save it as 32-bit\n"
            "floating point (FITS or XISF by the output's extension). The fields are images on\n"
            "one sky grid with the same number of channels: put each onto the grid first with\n"
            "'starbench-cli apply sky_grid_reprojection <field> <output> --fields <file>...',\n"
            "naming all fields every time, so that every run plans the same grid. Each pixel is\n"
            "the mean of the fields with data there, each weighted by a smooth step over\n"
            "--feather pixels from the edge of its data (200; 0 for none) and, unless\n"
            "--noise-weights false, by the inverse of its noise squared. --seam line instead\n"
            "takes each pixel of an overlap from one field, the lines between the fields run\n"
            "where they agree and around stars, mixed over a band of 8 pixels; the noise in an\n"
            "overlap is then that of one field, up to 1.41 times the mean's. Pixels no field\n"
            "covers have no value (NaN). For mono data make one mosaic per filter. --maps also\n"
            "saves the coverage map (fields per pixel) and the field index map (the field that\n"
            "counts most, 1 for the first) next to the output, named with _coverage and\n"
            "_fields. The report (every field's box, noise and weight, every overlap's step in\n"
            "units of the noise) goes to the error stream. An existing output is replaced only\n"
            "with --overwrite.",
            &run_join_fields},
    Command{"split-channels",
            "split-channels <input> <output-folder> [--space <space>] [--format fits|xisf] "
            "[--overwrite]",
            "Save the red, green and blue channels of a colour image as three one-channel\n"
            "images in the output folder (made if needed), named after the input with _R, _G\n"
            "and _B, as 32-bit floating point with the extension of --format (by default the\n"
            "input's if it is FITS or XISF, else FITS). Each is a copy of its channel, bit for\n"
            "bit, with the input's header keywords and a HISTORY entry. --space hsv, hsi, xyz,\n"
            "lab or lch saves the components of that colour space instead, each a sample from 0\n"
            "to 1 as combine-channels --space takes them, named with their suffixes: _H, _S, _V;\n"
            "_H, _S, _I; _X, _Y, _Z; _L, _a, _b; _L, _c, _h (rgb, the default, gives the\n"
            "channels). Existing files are replaced only with --overwrite.",
            &run_split_channels},
    Command{"extract-luminance",
            "extract-luminance <input> <output> [--kind lightness|luminance] [--threads <count>] "
            "[--overwrite]",
            "Save the brightness of a colour image as a one-channel image, 32-bit floating\n"
            "point:\n"
            "  lightness  (the default) the grey of the same CIE L* as each pixel, the samples\n"
            "             taken as stretched (sRGB-encoded) values: for stretched images, and\n"
            "             what combine-channels --luminance puts back;\n"
            "  luminance  0.2126 R + 0.7152 G + 0.0722 B of the samples as they are (ITU-R\n"
            "             BT.709): for linear images, where it is proportional to the light.\n"
            "An existing output is replaced only with --overwrite.",
            &run_extract_luminance},
    Command{"separate-dual-band",
            "separate-dual-band <input> <output-folder> [--<parameter> <value>]... "
            "[--format fits|xisf] [--threads <count>] [--overwrite]",
            "Separate H-alpha and O III in a linear colour image taken through a dual-band\n"
            "filter and save them as two one-channel images in the output folder (made if\n"
            "needed), named after the input with _Ha and _OIII, as 32-bit floating point with\n"
            "the extension of --format (by default the input's if it is FITS or XISF, else\n"
            "FITS). The parameters are those of the process dual_band_separation ('starbench-cli\n"
            "describe dual_band_separation' lists them): the curves of the camera and the\n"
            "filter's bands, or six coefficients. Each image has the input's header keywords and\n"
            "plate solution, its filter (FILTER Ha or OIII) and a HISTORY entry. The matrix, the\n"
            "measured backgrounds and noise, the solution and the noise it costs go to the error\n"
            "stream. Existing files are replaced only with --overwrite. 'starbench-cli apply\n"
            "dual_band_separation' gives the lines as one colour image instead, H-alpha in red\n"
            "and O III in green and blue.",
            &run_separate_dual_band},
    Command{
        "curves",
        "curves [--folder <folder>] [--search <text>] [--show <curve>] [--import <file> "
        "--kind <kind> [--response filter|colour_sensor] [--identifier <name>] "
        "[--name <text>] [--column <number>] "
        "[--replace]] [--remove <curve>] [--suggest <image>] "
        "[--spcc-status | --download-spcc --allow-download] "
        "[--temperature-status | --import-temperature <file> | --reset-temperature]",
        "List the curves over wavelength that the colour calibration uses: the transmission\n"
        "of filters (kind filter), the quantum efficiency of sensors (sensor) and the\n"
        "spectra that are to come out neutral (white_reference). Built-in curves come with\n"
        "Starbench; imported ones are kept in the folder of imported curves, by default the\n"
        "folder 'curves' in the user's data folder of Starbench (--folder chooses another).\n"
        "--temperature-status shows the current BP-RP temperature scale. Use\n"
        "--import-temperature <file> for a local dwarf sequence or a table with columns\n"
        "BP-RP and Teff (kelvin), from (-0.12, 10700) to (4.86, 2570). This replaces\n"
        "the user copy. --reset-temperature restores the formula. Neither uses the network.\n"
        "--spcc-status shows the local database status. --download-spcc --allow-download\n"
        "contacts gitlab.com/free-astro/siril-spcc-database once to install the optional\n"
        "collection for offline use (includes CC BY-NC-SA 4.0 data).\n"
        "No images or positions are sent.\n"
        "The installed collections follow the built-in curves, each with its\n"
        "maker, model, type, channel, quality and data source; a colour sensor gives a curve\n"
        "of kind filter for each of its channels. --search <text> lists only the curves\n"
        "whose identifier, name, maker or model contains the text (case is ignored).\n"
        "\n"
        "--import <file> reads a curve from a text file and keeps it: one point per line,\n"
        "wavelength and value, separated by a comma, semicolon, tab or spaces, with an\n"
        "optional header line and '#' comment lines. Wavelengths are in nm unless the\n"
        "header names A or um, or the numbers are at most 5 (um) or at least 1500 (A).\n"
        "Values of filters and sensors are fractions, or percent if the header says % or a\n"
        "value is above 1. --kind says what the curve is, --column which column holds the\n"
        "values (2 by default), --identifier and --name how it is listed (by default from\n"
        "the file name). For the kind filter --response says whose response the curve is:\n"
        "filter, the transmission of a filter, or colour_sensor, a channel of a colour sensor,\n"
        "which has the sensor's efficiency in it; without it Starbench does not know.\n"
        "An imported curve is replaced only with --replace.\n"
        "--show <curve> writes a curve as a stored curve file; --remove <curve> removes an\n"
        "imported one.\n"
        "\n"
        "--suggest <image> reads the image's header and says what it suggests for the\n"
        "camera of the colour calibration: the kind of camera (from the mosaic pattern,\n"
        "BAYERPAT or COLORTYP, or the camera), the sensor (from INSTRUME, through the\n"
        "camera table cameras.tsv of the Starbench collection and the user's own in the\n"
        "folder of imported curves), the filter in front of a colour camera (FILTER) and\n"
        "the filters of the channels of an image combined from mono channels (FILTER_R,\n"
        "FILTER_G, FILTER_B). One line per finding: its topic, 'suggested', 'ambiguous',\n"
        "'unknown' or 'unusable', and what it found; a suggestion follows with the\n"
        "parameters of 'starbench-cli apply spectrophotometric_colour_calibration' that\n"
        "take it. Nothing is applied.",
        &run_curves},
    Command{"catalogue", "catalogue query|download|build|coverage|clear-cache [<arguments>]",
            "  catalogue query --centre <ra>,<dec> --radius <degrees> [--limit <G>]\n"
            "      [--count <n>] [--epoch <year>] [--spectra] [--csv] [--local <folder>]\n"
            "      [--cache <folder>] [--offline] [--bulk-limit <MB>]\n"
            "  catalogue download (--whole-sky | --centre <ra>,<dec> --radius <degrees>)\n"
            "      --limit <G> [--spectra [--spectra-limit <G>] [--most-spectra <n>]] [--plan]\n"
            "      [--local <folder>] [--cache <folder>] [--bulk-limit <MB>]\n"
            "  catalogue build <folder> --centre <ra>,<dec> --radius <degrees> --limit <G>\n"
            "      [--spectra] [--spectra-limit <G>] [--cache <folder>]\n"
            "  catalogue coverage [<folder>] [--cache <folder>]\n"
            "  catalogue clear-cache [--cache <folder>]\n"
            "\n"
            "Stars of the Gaia DR3 catalogue (ESA/Gaia/DPAC, CC BY-NC 3.0 IGO), which the plate\n"
            "solver and the colour calibration use.\n"
            "\n"
            "query lists the stars in a cone, brightest first: source_id, position (ICRS, at\n"
            "epoch 2016.0, or at --epoch with the proper motions), G, BP and RP magnitudes,\n"
            "proper motion in mas/yr, distance from the centre in arcminutes and whether Gaia\n"
            "has a sampled BP/RP spectrum (336 to 1020 nm). --limit is the faintest G (default\n"
            "12), --count the most stars (default all). --spectra fetches the spectra too and\n"
            "--csv writes CSV with them, flux in W m^-2 nm^-1. --centre takes degrees\n"
            "(83.82,-5.39) or sexagesimal text with the right ascension in hours\n"
            "(05:35:17.3,-05:23:28).\n"
            "\n"
            "Stars come from the local catalogue (--local, by default the downloaded catalogue)\n"
            "where it covers the cone down to the limit, else from the cache, else from the\n"
            "Gaia archive of ESA (gea.esac.esa.int) over HTTPS with the curl program\n"
            "(STARBENCH_CURL names it if it is not on PATH); where the archive does not answer\n"
            "in time, from the files of Gaia DR3 that ESA publishes for bulk download\n"
            "(cdn.gea.esac.esa.int), then from VizieR at the CDS (vizier.cds.unistra.fr) or\n"
            "its mirrors in the USA, South Africa and India, in that order; a service that\n"
            "could not answer is left out for ten\n"
            "minutes. Each of those files covers a region of the sky: stars about 210 to 235 MB\n"
            "a file, spectra 13 to 77 MB, and a field needs one to a few of them, read once;\n"
            "the cache keeps what is used, in its own smaller form. A request that would read\n"
            "more than --bulk-limit megabytes of them (default 500, 0 for none) leaves them\n"
            "out. Sent are sky positions, the radius, the magnitude limit, ranges of Gaia\n"
            "source_id, single source_id for spectra, and names of the files of Gaia DR3; the\n"
            "services see your IP address and the version of Starbench. What comes back is kept\n"
            "in the cache (by default the cache folder of Starbench, which the program shares)\n"
            "so that a field is fetched once. With --offline nothing is sent. Ctrl-C stops a\n"
            "query.\n"
            "\n"
            "download fetches the stars of the whole sky (--whole-sky, down to G = 16 at most)\n"
            "or of a region down to --limit into the downloaded catalogue, which the program\n"
            "uses too and which is never trimmed (by default 'catalogue' in the user's data\n"
            "folder of Starbench; --local chooses another), for use without a network. --plan\n"
            "prints what that takes and sends nothing: the sky tiles stored already, the\n"
            "requests, the stars and the bytes, estimated from a model of the sky's density. A\n"
            "download asks for one group of sky tiles at a time, each expected to bring up to\n"
            "40000 of the 50000 rows the archive returns at most (a group whose answer reaches\n"
            "that is split and asked again, a single tile in parts), with a pause of a second\n"
            "after each answer;\n"
            "when no service could answer a request, for a fault of its own or in time, it\n"
            "waits a minute and asks again, and after three such failures in a row it stops.\n"
            "VizieR is asked for one sky tile per request. Every answer is stored at\n"
            "once: after Ctrl-C or a failure, the same command asks only for the rest.\n"
            "The Gaia data stay on this computer for your own use (CC BY-NC 3.0 IGO).\n"
            "--spectra (for a region only) adds the sampled spectra of the stars down to\n"
            "--spectra-limit (default 15), at most --most-spectra of them (default 20000), the\n"
            "brightest; they come first from the files of Gaia DR3 for bulk download, which\n"
            "hold every spectrum of their region (--plan estimates their size). Progress goes to "
            "stderr; the exit code is 0 when everything is stored,\n"
            "1 when the download failed or was stopped, 2 for wrong arguments.\n"
            "\n"
            "build fetches the stars of a cone down to --limit into a local catalogue folder\n"
            "for use without a network, or extends one; --spectra adds the spectra of the stars\n"
            "down to --spectra-limit (default 15). Tiles that the cache already holds are\n"
            "copied from it.\n"
            "\n"
            "coverage shows what a catalogue folder holds (the cache without <folder>), and\n"
            "clear-cache deletes the cached stars. It refuses to delete the downloaded\n"
            "catalogue in its standard folder.",
            &run_catalogue},
    Command{"objects",
            "objects status|sets|download|install <file>... [--set <names>] [--folder <folder>]",
            "  objects status [--set <names>] [--folder <folder>]\n"
            "  objects sets [--folder <folder>]\n"
            "  objects download [--set <names>] [--folder <folder>]\n"
            "  objects install <file>... [--folder <folder>]\n"
            "\n"
            "The object catalogue of Annotation (the process annotate): the galaxies, nebulae,\n"
            "clusters and named stars it marks. Starbench does not ship it; the program, the\n"
            "command line and Python share one copy in the folder that status names (next to\n"
            "the cache of the star catalogue; STARBENCH_OBJECT_CATALOGUE names another).\n"
            "\n"
            "status lists the catalogue's files and whether the folder holds each, unchanged.\n"
            "\n"
            "download fetches the files the folder lacks, about 4.5 MB in all, through the curl\n"
            "program, and nothing else is sent: NGC.csv and addendum.csv of OpenNGC (release\n"
            "v20260501, by Mattia Verga, CC BY-SA 4.0) from raw.githubusercontent.com,\n"
            "IAU-CSN.txt, the IAU Catalog of Star Names, from www.pas.rochester.edu, and\n"
            "ybsc5.gz, the Bright Star Catalogue, 5th Revised Ed. (VizieR V/50/catalog.gz)\n"
            "from vizier.cfa.harvard.edu (no licence stated). Each file is checked by length\n"
            "and SHA-256. A file that differs is refused and not kept.\n"
            "\n"
            "Further catalogues are optional sets, fetched only when named with --set (names\n"
            "separated by commas), each as tables of VizieR with their ReadMe from\n"
            "vizier.cfa.harvard.edu, pinned the same way; none of the ReadMes states a licence:\n"
            "sharpless (H II regions, Sharpless 1959), vdb (reflection nebulae, van den Bergh\n"
            "1966), barnard (dark nebulae, Barnard 1927), lbn and ldn (bright and dark nebulae,\n"
            "Lynds 1965 and 1962), sepn (planetary nebulae, Acker et al. 1992), arp (peculiar\n"
            "galaxies, Arp 1966), hickson (compact groups, Hickson 1982), ugc (galaxies, Nilson\n"
            "1973), abell (clusters of galaxies, Abell et al. 1989) and constellations (the\n"
            "boundaries of the constellations, VizieR VI/49), which the borders and names of\n"
            "annotate need. constellation_lines holds the figure lines of the constellations\n"
            "that annotate draws with constellation_lines (on in the style chart): the lines\n"
            "of the IAU's charts, made with Sky & Telescope (CC BY 4.0), in\n"
            "constellations.lines.json of d3-celestial (O. Frohn, release v0.7.32,\n"
            "BSD-3-Clause), with its data readme and licence, from raw.githubusercontent.com.\n"
            "sets lists them with their size and whether they are stored; annotate draws the\n"
            "objects of those its parameter catalogues names.\n"
            "\n"
            "install copies files of the catalogue or of a set got by other means into the\n"
            "folder, for a computer without network; each is recognised by its SHA-256, whatever\n"
            "its name.\n"
            "\n"
            "The exit code is 0 on success, 1 when a file could not be fetched or installed, 2\n"
            "for wrong arguments.",
            &run_objects},
    Command{"solve", "solve <input> [<output>] [<options>]",
            "  solve <input> [<output>] [--centre <ra>,<dec>] [--scale <arcsec/pixel>]\n"
            "      [--focal-length <mm> --pixel-size <um>] [--radius <degrees>] [--order <n>]\n"
            "      [--local <folder>] [--cache <folder>] [--offline] [--timeout <seconds>]\n"
            "      [--bulk-limit <MB>] [--blind when_needed|always|off]\n"
            "      [--skyshot-index <folder>] [--external-tool skyshot=<program>]\n"
            "\n"
            "Find the astrometric solution of an image: where on the sky it looks, from its\n"
            "stars and those of the Gaia DR3 catalogue around an approximate centre. The\n"
            "solution is printed as 'info' prints one, with the stars matched and the residual;\n"
            "with <output>, the image is written there with the solution in its header keywords\n"
            "(TAN with SIP distortion), which replaces an earlier solution. An existing output is\n"
            "replaced, but not a Starbench project, nor one that holds several images, or tables\n"
            "beside its image.\n"
            "\n"
            "The approximate centre and pixel scale come from an earlier solution of the image,\n"
            "else from its header (RA and DEC or OBJCTRA and OBJCTDEC; FOCALLEN and XPIXSZ, also\n"
            "tried times XBINNING), unless given:\n"
            "--centre in degrees (83.82,-5.39) or sexagesimal text with the right ascension in\n"
            "hours (05:35:17.3,-05:23:28), --scale in arcseconds per pixel, or --focal-length in\n"
            "millimetres with --pixel-size in micrometres. Without a scale, scales from 0.3 to\n"
            "30 arcsec/pixel are tried. --radius is how far from the centre the image may lie\n"
            "(degrees, default 2), --order the order of the SIP distortion (2 to 5, 0 for none,\n"
            "default 2), --timeout the most seconds the search may take (default 120, 0 for no\n"
            "limit).\n"
            "\n"
            "Stars come from the local catalogue, the cache and the online services as for\n"
            "'catalogue query' (--local, --cache, --offline, --bulk-limit). Ctrl-C stops the\n"
            "search.\n"
            "\n"
            "--blind says when Skyshot, a blind plate solver that runs as a separate program\n"
            "and is not part of Starbench, finds the rough position from the stars alone, around\n"
            "which the image is then solved: when_needed (the default: no centre, or no match\n"
            "around it), always (first), or off. It needs the program skyshot (found as the\n"
            "external tool 'skyshot', or set with --external-tool skyshot=<program>) and the\n"
            "folder of its index (--skyshot-index, or the environment variable\n"
            "STARBENCH_SKYSHOT_INDEX).",
            &run_solve},
    Command{"preprocess", starbench::cli::preprocess_synopsis,
            starbench::cli::preprocess_description, &run_preprocess},
};

void print_usage(std::ostream& out) {
    out << "Usage: starbench-cli [--help] [--version]\n"
           "       starbench-cli <command> [arguments]\n"
           "\n"
           "Command-line interface of Starbench Astro.\n"
           "\n"
           "Options:\n"
           "  --help     Show this help and exit.\n"
           "  --version  Show the version and exit.\n"
           "\n"
           "Commands:\n";
    for (const auto& command : commands) {
        out << "  " << command.synopsis << '\n';
    }
    out << "\nRun 'starbench-cli <command> --help' for the description of a command.\n";
}

void write_wrapped(std::ostream& out, std::string_view text, std::string_view first_prefix,
                   std::string_view prefix);

/// The credits of a command whose operation takes up another free program's method or code
/// (starbench/credit.h); none for the others. A process gives its own in describe.
std::vector<starbench::Credit> command_credits(std::string_view name) {
    if (name == "debayer") {
        return starbench::debayer_credits();
    }
    if (name == "cosmetic-correction" || name == "calibrate") {
        return starbench::cosmetic_correction_credits();
    }
    if (name == "integrate") {
        return starbench::common_area_credits();
    }
    if (name == "drizzle") {
        return starbench::drizzle_credits();
    }
    if (name == "aberration") {
        return starbench::star_field_credits();
    }
    if (name == "preprocess") {
        // Its runs correct defective pixels and debayer as those commands do.
        std::vector<starbench::Credit> credits = starbench::cosmetic_correction_credits();
        for (const starbench::Credit& credit : starbench::debayer_credits()) {
            credits.push_back(credit);
        }
        return credits;
    }
    return {};
}

/// Each credit as a paragraph of its own, with its licence and address.
void write_credits(std::ostream& out, const std::vector<starbench::Credit>& credits) {
    for (const starbench::Credit& credit : credits) {
        write_wrapped(out, starbench::credit_full_text(credit) + ".", "", "  ");
    }
}

void print_command_usage(std::ostream& out, const Command& command) {
    out << "Usage: starbench-cli " << command.synopsis << "\n\n" << command.description << '\n';
    if (const auto credits = command_credits(command.name); !credits.empty()) {
        out << '\n';
        write_credits(out, credits);
    }
}

const Command* find_command(std::string_view name) {
    const auto found = std::find_if(commands.begin(), commands.end(),
                                    [&](const Command& command) { return command.name == name; });
    return found == commands.end() ? nullptr : &*found;
}

// Command-line arguments are UTF-8 on Windows (see main below) and in the native encoding
// elsewhere.
std::filesystem::path path_from_argument(const std::string& argument) {
#ifdef _WIN32
    std::u8string text;
    text.reserve(argument.size());
    for (const char c : argument) {
        text.push_back(static_cast<char8_t>(c));
    }
    return std::filesystem::path(text);
#else
    return std::filesystem::path(argument);
#endif
}

// A path as text in the same encoding: UTF-8 on Windows, where path::string() would convert to
// the local code page and fail for names it cannot hold, and the native encoding elsewhere.
std::string path_text(const std::filesystem::path& path) {
#ifdef _WIN32
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
#else
    return path.string();
#endif
}

/// The image of a file that --image names (selector, by its index from 0 or its id), 0 without
/// it. Throws UsageError for an image the file does not hold.
std::size_t chosen_image(const std::filesystem::path& path,
                         const std::optional<std::string>& selector) {
    if (!selector) {
        return 0;
    }
    const std::vector<starbench::FileImage> images = starbench::list_images(path);
    if (const auto index = starbench::find_image(images, *selector)) {
        return *index;
    }
    std::string named;
    for (const starbench::FileImage& image : images) {
        named += (named.empty() ? "" : ", ") + std::to_string(image.index) +
                 (image.id.empty() ? std::string() : " (" + image.id + ")");
    }
    throw UsageError("--image names no image of " + path_text(path) + ": '" + *selector +
                     "'; it holds " + std::to_string(images.size()) +
                     (images.size() == 1 ? " image: " : " images: ") + named);
}

/// Reads an image file as the program opens one: floating-point samples stored as data numbers
/// are divided by 65535 to the range 0 to 1 (starbench/data_numbers.h), with a note on the error
/// stream, unless as_stored keeps them as the file has them; samples that cannot be what the file
/// declares (starbench::ImplausibleSamples) are said there as a warning. index is the image of
/// the file (LoadOptions::image).
starbench::Image open_image(const std::filesystem::path& path, bool as_stored,
                            std::size_t index = 0) {
    starbench::LoadOptions options;
    options.image = index;
    starbench::ExecutionContext reading;
    reading.cautions = [](std::string_view message) {
        std::cerr << "starbench-cli: warning: " << message << '\n';
    };
    starbench::Image image = starbench::load_image_with_pattern(path, options, reading);
    if (!as_stored) {
        const starbench::DataNumberScaling scaling = starbench::scale_data_numbers(image);
        if (scaling.scaled()) {
            std::cerr << "starbench-cli: note: "
                      << starbench::data_number_notice(path_text(path), scaling)
                      << " Give --as-stored to keep them as stored.\n";
        }
    }
    return image;
}

/// Arguments of a command, split into positional arguments, options with a value and options
/// without one (flags).
struct ParsedArguments {
    std::vector<std::string> positional;
    std::vector<std::pair<std::string, std::string>> options;
    std::vector<std::string> flags;
    bool help = false;

    [[nodiscard]] std::optional<std::string> option(std::string_view name) const {
        for (const auto& [key, value] : options) {
            if (key == name) {
                return value;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool flag(std::string_view name) const {
        return std::find(flags.begin(), flags.end(), name) != flags.end();
    }
};

ParsedArguments parse_arguments(Arguments arguments,
                                std::span<const std::string_view> value_options,
                                std::span<const std::string_view> flag_options = {}) {
    ParsedArguments parsed;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--help") {
            parsed.help = true;
        } else if (std::find(value_options.begin(), value_options.end(), argument) !=
                   value_options.end()) {
            if (i + 1 == arguments.size()) {
                throw UsageError("option '" + argument + "' needs a value");
            }
            parsed.options.emplace_back(argument, arguments[++i]);
        } else if (std::find(flag_options.begin(), flag_options.end(), argument) !=
                   flag_options.end()) {
            parsed.flags.push_back(argument);
        } else if (argument.size() > 1 && argument.front() == '-') {
            throw UsageError("unknown argument '" + argument + "'");
        } else {
            parsed.positional.push_back(argument);
        }
    }
    return parsed;
}

void expect_positional(const ParsedArguments& parsed, std::size_t count, const Command& command) {
    if (parsed.positional.size() != count) {
        throw UsageError(std::string(command.name) + " expects " + std::to_string(count) +
                         (count == 1 ? " argument" : " arguments") + ", got " +
                         std::to_string(parsed.positional.size()));
    }
}

/// A stored display function as the attributes of the file show it: each parameter with its
/// values for red (or grey), green, blue and lightness, at up to ten significant digits, then
/// the name, and whether it is the identity.
std::string display_function_text(const starbench::DisplayFunction& function) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(10);
    using Channel = starbench::DisplayFunctionChannel;
    constexpr std::array<std::pair<char, double Channel::*>, 5> parameters{{
        {'m', &Channel::midtones},
        {'s', &Channel::shadows},
        {'h', &Channel::highlights},
        {'l', &Channel::low},
        {'r', &Channel::high},
    }};
    for (const auto& [letter, member] : parameters) {
        stream << (letter == 'm' ? "" : " ") << letter << '=';
        for (std::size_t c = 0; c < function.channels.size(); ++c) {
            stream << (c == 0 ? "" : ":") << function.channels[c].*member;
        }
    }
    if (!function.name.empty()) {
        std::string name = function.name;
        // One line per entry: tabs and line ends of the name become spaces.
        std::replace_if(
            name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; },
            ' ');
        stream << " name=\"" << name << '"';
    }
    if (function.identity()) {
        stream << " (identity)";
    }
    return stream.str();
}

std::string fixed_text(double value, int decimals);

/// Right ascension in hours and declination in degrees as sexagesimal text, independently of the
/// locale: 05:35:17.30 -05:23:28.0.
std::string sexagesimal_text(const starbench::SkyPosition& position) {
    const auto split = [](double value, int decimals, int width) {
        const double scale = std::pow(10.0, decimals);
        // Rounded in the last unit first, so that 59.995 seconds become the next minute.
        const auto units = static_cast<std::int64_t>(std::llround(value * 3600.0 * scale));
        const std::int64_t per_minute = static_cast<std::int64_t>(60 * scale);
        const std::int64_t per_degree = per_minute * 60;
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::setfill('0') << std::setw(width) << units / per_degree << ':' << std::setw(2)
               << units % per_degree / per_minute << ':' << std::fixed
               << std::setprecision(decimals) << std::setw(3 + decimals)
               << static_cast<double>(units % per_minute) / scale;
        return stream.str();
    };
    const std::string ra = split(position.ra / 15.0, 2, 2);
    const std::string dec = split(std::abs(position.dec), 1, 2);
    return ra + ' ' + (position.dec < 0.0 ? '-' : '+') + dec;
}

/// The astrometric solution of an image, or why its keywords make none, and the pointing that
/// acquisition keywords give. file_note is ImageFileInfo::solution_note.
void print_astrometry(const starbench::ImageMetadata& metadata, std::size_t width,
                      std::size_t height, const std::string& file_note = {}) {
    const starbench::WorldCoordinatesReading reading = starbench::read_world_coordinates(metadata);
    if (reading.solution) {
        const starbench::WorldCoordinates& wcs = *reading.solution;
        const starbench::SkyPosition centre = wcs.field_centre(width, height);
        std::cout << "solution:  TAN" << (wcs.distortion.empty() ? "" : "-SIP") << '\n'
                  << "centre:    " << fixed_text(centre.ra, 6) << ' ' << fixed_text(centre.dec, 6)
                  << " (" << sexagesimal_text(centre) << ")\n"
                  << "scale:     " << fixed_text(wcs.pixel_scale(), 4) << " arcsec/pixel\n"
                  << "rotation:  " << fixed_text(wcs.rotation(), 2) << " degrees east of north"
                  << (wcs.mirrored() ? ", mirrored" : "") << '\n'
                  << "radius:    " << fixed_text(wcs.field_radius(width, height), 4)
                  << " degrees\n";
        if (!wcs.distortion.empty()) {
            std::cout << "sip order: " << wcs.distortion.a.order() << '\n';
        }
        if (const std::string& note = reading.note.empty() ? file_note : reading.note;
            !note.empty()) {
            std::cout << "note:      " << note << '\n';
        }
    } else if (!reading.problem.empty()) {
        std::cout << "solution:  none usable: " << reading.problem << '\n';
    }
    const starbench::ApproximatePointing pointing = starbench::approximate_pointing(metadata);
    if (!reading.solution && pointing.centre) {
        std::cout << "pointing:  " << fixed_text(pointing.centre->ra, 5) << ' '
                  << fixed_text(pointing.centre->dec, 5) << " (" << pointing.centre_keywords
                  << ")\n";
    }
    if (!reading.solution && pointing.pixel_scale) {
        std::cout << "scale:     about " << fixed_text(*pointing.pixel_scale, 3)
                  << " arcsec/pixel (" << pointing.scale_keywords << ")\n";
    }
    if (const auto epoch = starbench::observation_epoch(metadata)) {
        std::cout << "epoch:     " << fixed_text(*epoch, 4) << '\n';
    }
}

int run_info(Arguments arguments) {
    const Command& command = *find_command("info");
    constexpr std::array<std::string_view, 1> value_options{"--image"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    expect_positional(parsed, 1, command);

    const std::filesystem::path path = path_from_argument(parsed.positional[0]);
    const std::size_t index = chosen_image(path, parsed.option("--image"));
    const auto info = starbench::inspect_image(path, index);
    if (info.image_count > 1) {
        std::cout << "images:    " << info.image_count << '\n';
        for (const starbench::FileImage& image : starbench::list_images(path)) {
            std::cout << "  " << image.index << ": "
                      << (image.id.empty() ? std::string("(no id)") : "'" + image.id + "'");
            if (image.problem.empty()) {
                std::cout << ", " << image.width << " x " << image.height << " x " << image.channels
                          << ", " << starbench::sample_format_name(image.sample_format) << '\n';
            } else {
                std::cout << ", cannot be read: " << image.problem << '\n';
            }
        }
        std::cout << "image:     " << info.image_index
                  << (info.image_id.empty() ? std::string() : " '" + info.image_id + "'") << '\n';
    }
    if (info.project) {
        std::cout << "project:   Starbench project (XISF with layers); the values below are of "
                     "its picture, the composite\n";
    }
    std::cout << "format:    " << starbench::format_name(info.format) << '\n'
              << "width:     " << info.width << '\n'
              << "height:    " << info.height << '\n'
              << "channels:  " << info.channels << '\n'
              << "samples:   " << starbench::sample_format_name(info.sample_format) << '\n'
              << "keywords:  " << info.metadata.keywords.size() << '\n';
    if (!info.written.empty()) {
        std::cout << "written:   " << info.written << '\n';
    }
    if (const auto& function = info.metadata.display_function) {
        std::cout << "display:   " << display_function_text(*function) << '\n';
    }
    print_astrometry(info.metadata, info.width, info.height, info.solution_note);
    return EXIT_SUCCESS;
}

/// A statistic for the stats table: six significant digits, which keep the detail of values
/// around 0.001 in linear images; "-" for a channel without finite samples.
std::string statistic_text(double value) {
    if (std::isnan(value)) {
        return "-";
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// The protection against weights that overshoot, after the weights' method: ", overshoot
/// above 10 x the upper quartile: median"; empty without it.
std::string overshoot_text(const starbench::IntegrationOptions& options) {
    if (options.weight_overshoot == starbench::WeightOvershoot::none) {
        return {};
    }
    return ", overshoot above " + statistic_text(options.weight_overshoot_limit) +
           " x the upper quartile: " + std::string(starbench::identifier(options.weight_overshoot));
}

/// Name of a channel: "mono", "red", "green" and "blue", or its number from 1.
std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return "mono";
    }
    if (channels == 3) {
        constexpr std::array<std::string_view, 3> colours{"red", "green", "blue"};
        return std::string(colours[channel]);
    }
    return std::to_string(channel + 1);
}

/// A pixel as "x,y"; "-" for none.
std::string position_text(const std::optional<starbench::PixelIndex>& position) {
    return position ? std::to_string(position->x) + "," + std::to_string(position->y) : "-";
}

void check_repeated_options(const ParsedArguments& parsed);
std::array<std::size_t, 4> region_values(std::string_view option, const std::string& text);

/// The two numbers of "low,high".
starbench::StatisticsRange range_values(const std::string& text) {
    const std::size_t comma = text.find(',');
    std::array<double, 2> values{};
    bool read = comma != std::string::npos;
    for (std::size_t i = 0; read && i < 2; ++i) {
        std::istringstream stream(i == 0 ? text.substr(0, comma) : text.substr(comma + 1));
        stream.imbue(std::locale::classic());
        stream >> values[i];
        read = stream && stream.eof() && std::isfinite(values[i]);
    }
    if (!read || !(values[0] < values[1])) {
        throw UsageError("--range takes two numbers low,high with low below high, such as 0,1; "
                         "got '" +
                         text + "'");
    }
    return {values[0], values[1]};
}

int run_stats(Arguments arguments) {
    const Command& command = *find_command("stats");
    constexpr std::array<std::string_view, 4> value_options{"--with", "--range", "--region",
                                                            "--image"};
    constexpr std::array<std::string_view, 1> flag_options{"--luminance"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    expect_positional(parsed, 1, command);
    check_repeated_options(parsed);

    starbench::StatisticsOptions options;
    // The columns --with adds, in their order.
    constexpr std::array<std::string_view, 6> extras{
        "variance", "average_deviation", "biweight_midvariance",
        "noise",    "extreme_positions", "extreme_counts"};
    std::array<bool, extras.size()> with{};
    if (const auto list = parsed.option("--with")) {
        std::size_t start = 0;
        while (start <= list->size()) {
            const std::size_t end = std::min(list->find(',', start), list->size());
            const std::string_view name = std::string_view(*list).substr(start, end - start);
            const auto found = std::find(extras.begin(), extras.end(), name);
            if (name == "all") {
                with.fill(true);
            } else if (found != extras.end()) {
                with[static_cast<std::size_t>(found - extras.begin())] = true;
            } else {
                throw UsageError("--with takes a list of variance, average_deviation, "
                                 "biweight_midvariance, noise, extreme_positions, extreme_counts "
                                 "or all; got '" +
                                 std::string(name) + "'");
            }
            start = end + 1;
        }
    }
    options.compute.average_deviation = with[1];
    options.compute.biweight_midvariance = with[2];
    options.compute.noise = with[3];
    options.compute.extreme_positions = with[4];
    if (const auto range = parsed.option("--range")) {
        options.range = range_values(*range);
    }
    if (const auto region = parsed.option("--region")) {
        const auto values = region_values("--region", *region);
        options.region = starbench::PixelRectangle{values[0], values[1], values[2], values[3]};
    }

    const std::filesystem::path input = path_from_argument(parsed.positional[0]);
    starbench::LoadOptions load;
    load.image = chosen_image(input, parsed.option("--image"));
    const starbench::Image image = starbench::load_image(input, load);
    if (options.region && (options.region->width == 0 || options.region->height == 0 ||
                           options.region->x >= image.width() ||
                           options.region->width > image.width() - options.region->x ||
                           options.region->y >= image.height() ||
                           options.region->height > image.height() - options.region->y)) {
        throw UsageError("--region must lie within the image of " + std::to_string(image.width()) +
                         " x " + std::to_string(image.height()) + " pixels");
    }
    std::vector<std::pair<std::string, starbench::ChannelStatistics>> measured;
    const auto statistics = starbench::image_statistics(image, options);
    for (std::size_t c = 0; c < statistics.size(); ++c) {
        measured.emplace_back(channel_name(c, statistics.size()), statistics[c]);
    }
    if (parsed.flag("--luminance")) {
        measured.emplace_back("luminance", starbench::luminance_statistics(image, options));
    }

    // One row per channel, with a heading; every column as wide as its widest entry, the first
    // aligned left, the numbers aligned right.
    std::vector<std::string> heading{"channel", "finite", "non-finite"};
    if (options.range) {
        heading.emplace_back("out of range");
    }
    for (const char* name : {"minimum", "maximum", "mean", "std. dev.", "median", "MAD"}) {
        heading.emplace_back(name);
    }
    constexpr std::array<std::string_view, extras.size()> extra_headings{
        "variance", "avg. dev.", "biweight midvar.", "noise", "minimum at", "count at min."};
    for (std::size_t i = 0; i < extras.size(); ++i) {
        if (with[i]) {
            heading.emplace_back(extra_headings[i]);
        }
        if (with[i] && i == 4) {
            heading.emplace_back("maximum at");
        }
    }
    if (with[5]) {
        heading.emplace_back("count at max.");
    }
    std::vector<std::vector<std::string>> rows{heading};
    for (const auto& [name, channel] : measured) {
        std::vector<std::string> row{name, std::to_string(channel.finite_count),
                                     std::to_string(channel.non_finite_count)};
        if (options.range) {
            row.push_back(std::to_string(channel.out_of_range_count));
        }
        for (const double value : {channel.minimum, channel.maximum, channel.mean,
                                   channel.standard_deviation, channel.median, channel.mad}) {
            row.push_back(statistic_text(value));
        }
        const std::array<double, 4> values{channel.variance, channel.average_deviation,
                                           channel.biweight_midvariance, channel.noise};
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (with[i]) {
                row.push_back(statistic_text(values[i]));
            }
        }
        if (with[4]) {
            row.push_back(position_text(channel.minimum_position));
            row.push_back(position_text(channel.maximum_position));
        }
        if (with[5]) {
            row.push_back(std::to_string(channel.minimum_count));
            row.push_back(std::to_string(channel.maximum_count));
        }
        rows.push_back(std::move(row));
    }
    std::vector<std::size_t> widths(rows.front().size(), 0);
    for (const auto& row : rows) {
        for (std::size_t column = 0; column < row.size(); ++column) {
            widths[column] = std::max(widths[column], row[column].size());
        }
    }
    for (const auto& row : rows) {
        std::string line;
        for (std::size_t column = 0; column < row.size(); ++column) {
            const std::string& cell = row[column];
            const std::string padding(widths[column] - cell.size(), ' ');
            if (column == 0) {
                line += cell + padding;
            } else {
                line += "  " + padding + cell;
            }
        }
        std::cout << line << '\n';
    }
    return EXIT_SUCCESS;
}

starbench::SampleFormat parse_sample_format(std::string_view text) {
    using starbench::SampleFormat;
    for (const auto format :
         {SampleFormat::uint8, SampleFormat::uint16, SampleFormat::uint32, SampleFormat::float32}) {
        if (starbench::sample_format_name(format) == text) {
            return format;
        }
    }
    throw UsageError("unknown sample format '" + std::string(text) + "' (use u8, u16, u32 or f32)");
}

std::size_t count_option(const ParsedArguments& parsed, std::string_view name,
                         std::size_t fallback);

/// The context of a save or export: what integer samples limited in the file (samples outside
/// 0 to 1, starbench/sample_range.h) goes to the error stream as a warning line.
starbench::ExecutionContext saving_context() {
    starbench::ExecutionContext context;
    context.cautions = [](std::string_view message) {
        std::cerr << "starbench-cli: warning: " << message << '\n';
    };
    return context;
}

/// Saves an image a command made, and says on the error stream what the file does not hold
/// (starbench::saving_notes), each a warning line. The exit status stays that of the save.
void save_output(const starbench::Image& image, const std::filesystem::path& path,
                 const starbench::SaveOptions& options = {}) {
    const std::vector<std::string> notes = starbench::saving_notes(image, path, options);
    starbench::save_image(image, path, options, saving_context());
    for (const std::string& note : notes) {
        std::cerr << "starbench-cli: warning: " << note << '\n';
    }
}

/// Whether --checksums is given; a usage error for an output that is not XISF.
bool checksums_option(const ParsedArguments& parsed, const std::filesystem::path& output) {
    if (!parsed.flag("--checksums")) {
        return false;
    }
    if (starbench::format_from_extension(output) != starbench::FileFormat::xisf) {
        throw UsageError("--checksums is for XISF files only");
    }
    return true;
}

/// The options of convert for an export to PNG or JPEG (starbench/image_export.h).
starbench::ExportOptions export_options(const ParsedArguments& parsed,
                                        starbench::ExportFormat format) {
    starbench::ExportOptions options;
    options.format = format;
    if (const auto samples = parsed.option("--samples")) {
        const starbench::SampleFormat chosen = parse_sample_format(*samples);
        if (chosen == starbench::SampleFormat::uint16 && format == starbench::ExportFormat::png) {
            options.png_bits = 16;
        } else if (chosen != starbench::SampleFormat::uint8) {
            throw UsageError(format == starbench::ExportFormat::png
                                 ? "a PNG file holds u8 or u16 samples"
                                 : "a JPEG file holds u8 samples");
        }
    }
    if (parsed.option("--quality")) {
        if (format != starbench::ExportFormat::jpeg) {
            throw UsageError("--quality is for JPEG files only");
        }
        const std::size_t quality = count_option(parsed, "--quality", 0);
        if (quality < 1 || quality > 100) {
            throw UsageError("--quality takes a whole number from 1 to 100");
        }
        options.jpeg_quality = static_cast<int>(quality);
    }
    if (parsed.option("--longest-side")) {
        const std::size_t side = count_option(parsed, "--longest-side", 0);
        if (side < 1 || side > starbench::largest_export_side) {
            throw UsageError("--longest-side takes a whole number of pixels from 1 to " +
                             std::to_string(starbench::largest_export_side));
        }
        options.longest_side = side;
    }
    return options;
}

int run_convert(Arguments arguments) {
    const Command& command = *find_command("convert");
    constexpr std::array<std::string_view, 4> value_options{"--samples", "--quality",
                                                            "--longest-side", "--image"};
    constexpr std::array<std::string_view, 2> flag_options{"--as-stored", "--checksums"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    expect_positional(parsed, 2, command);

    const std::filesystem::path output = path_from_argument(parsed.positional[1]);
    const bool checksums = checksums_option(parsed, output);
    starbench::check_replaces_one_image(output);
    if (const auto format = starbench::export_format_from_extension(output)) {
        const starbench::ExportOptions options = export_options(parsed, *format);
        const std::filesystem::path input = path_from_argument(parsed.positional[0]);
        const starbench::Image image = open_image(input, parsed.flag("--as-stored"),
                                                  chosen_image(input, parsed.option("--image")));
        const starbench::ExportResult result =
            starbench::export_image(image, output, options, saving_context());
        // With --as-stored the export divides data numbers itself, as opening would have.
        if (result.data_numbers.scaled()) {
            std::cerr << "starbench-cli: note: "
                      << starbench::data_number_notice(path_text(input), result.data_numbers)
                      << "\n";
        }
        if (result.foreign_profile) {
            std::cerr << "starbench-cli: warning: "
                      << starbench::export_profile_warning(*result.foreign_profile) << '\n';
        }
        return EXIT_SUCCESS;
    }
    if (parsed.option("--quality") || parsed.option("--longest-side")) {
        throw UsageError("--quality and --longest-side are for PNG and JPEG files only");
    }
    starbench::SaveOptions options;
    options.checksum_xisf = checksums;
    if (const auto samples = parsed.option("--samples")) {
        options.sample_format = parse_sample_format(*samples);
    }
    const std::filesystem::path input = path_from_argument(parsed.positional[0]);
    const starbench::Image image = open_image(input, parsed.flag("--as-stored"),
                                              chosen_image(input, parsed.option("--image")));
    save_output(image, output, options);
    return EXIT_SUCCESS;
}

// --- Processes --------------------------------------------------------------------------------
//
// The commands below are generated from the process declarations. Nothing here knows about a
// particular process.

constexpr std::size_t text_width = 80;

/// Writes text wrapped at text_width columns. The first line starts with first_prefix, the
/// following lines with prefix. Paragraphs separated by an empty line stay separated.
void write_wrapped(std::ostream& out, std::string_view text, std::string_view first_prefix,
                   std::string_view prefix) {
    std::string line(first_prefix);
    bool line_has_words = false;
    const auto flush = [&] {
        out << line << '\n';
        line = prefix;
        line_has_words = false;
    };
    std::size_t position = 0;
    while (position < text.size()) {
        if (text.substr(position).starts_with("\n\n")) {
            flush();
            out << '\n';
            position += 2;
            continue;
        }
        if (text[position] == ' ' || text[position] == '\n') {
            ++position;
            continue;
        }
        const std::size_t end = std::min(text.find_first_of(" \n", position), text.size());
        const std::string_view word = text.substr(position, end - position);
        if (line_has_words && line.size() + 1 + word.size() > text_width) {
            flush();
        }
        if (line_has_words) {
            line += ' ';
        }
        line += word;
        line_has_words = true;
        position = end;
    }
    if (line_has_words || line.size() > prefix.size()) {
        out << line << '\n';
    }
}

/// Command-line option of a parameter: its identifier with '-' instead of '_'.
std::string option_name(const starbench::ParameterDeclaration& parameter) {
    std::string name = "--" + parameter.identifier;
    std::replace(name.begin(), name.end(), '_', '-');
    return name;
}

const starbench::Process& process_argument(std::string_view identifier) {
    const starbench::Process* process = starbench::find_process(identifier);
    if (process == nullptr) {
        throw UsageError("unknown process '" + std::string(identifier) +
                         "'; 'starbench-cli processes' lists them");
    }
    return *process;
}

int run_processes(Arguments arguments) {
    const Command& command = *find_command("processes");
    const ParsedArguments parsed = parse_arguments(arguments, {});
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    expect_positional(parsed, 0, command);

    // Each line starts with "* " for a process that can run on a GPU device, "+ " for one that
    // runs an external program, else two spaces.
    std::size_t column = 0;
    for (const starbench::Process* process : starbench::all_processes()) {
        column = std::max(column, process->declaration().identifier.size());
    }
    column += 4;
    for (const starbench::Process* process : starbench::all_processes()) {
        const auto& declaration = process->declaration();
        const char* mark = declaration.gpu                      ? "* "
                           : !declaration.external_tool.empty() ? "+ "
                                                                : "  ";
        std::string first = mark + declaration.identifier;
        first.resize(column, ' ');
        write_wrapped(std::cout, declaration.summary, first, std::string(column, ' '));
    }
    std::cout << "\n* can also run on a GPU device (apply --device gpu)\n"
                 "+ runs an external program that is not part of Starbench (see "
                 "'starbench-cli tools')\n";
    return EXIT_SUCCESS;
}

/// A tolerance for the describe text, such as "5e-07", independently of the locale.
std::string tolerance_text(double tolerance) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(3) << tolerance;
    return stream.str();
}

/// Type and allowed values of a parameter, such as "real number from 0 to 1, default 0".
std::string parameter_values_text(const starbench::ParameterDeclaration& parameter) {
    const std::string default_text =
        starbench::parameter_value_text(parameter, parameter.default_value());
    return std::visit(
        [&]([[maybe_unused]] const auto& kind) -> std::string {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, starbench::BooleanParameter>) {
                return "true or false, default " + default_text + ".";
            } else if constexpr (std::is_same_v<Kind, starbench::ChoiceParameter>) {
                return "One of the options below, default " + default_text + ".";
            } else if constexpr (std::is_same_v<Kind, starbench::PointListParameter>) {
                const auto text = [](double value) {
                    return starbench::parameter_value_text(starbench::ParameterValue(value));
                };
                return "List of " + std::to_string(kind.minimum_count) + " to " +
                       std::to_string(kind.maximum_count) +
                       " points, each written x,y, with ';' between the points; x from " +
                       text(kind.x_minimum) + " to " + text(kind.x_maximum) +
                       ", increasing from point to point, y from " + text(kind.y_minimum) + " to " +
                       text(kind.y_maximum) + ". Default " + default_text + ".";
            } else if constexpr (std::is_same_v<Kind, starbench::TextParameter>) {
                if (kind.names_images) {
                    return std::string("Image files, one per option: give the option once for "
                                       "each file. None by default.");
                }
                return "Text of at most " + std::to_string(kind.maximum_length) +
                       " bytes, default '" + default_text + "'.";
            } else {
                const std::string unit = kind.unit.empty() ? "" : " " + kind.unit;
                std::string type = "Real number";
                auto minimum = kind.minimum;
                if constexpr (std::is_same_v<Kind, starbench::IntegerParameter>) {
                    type = "Whole number";
                } else if (kind.minimum_positive > 0.0) {
                    type = "0 or a real number";
                    minimum = kind.minimum_positive;
                }
                return type + " from " + starbench::parameter_value_text(parameter, minimum) +
                       unit + " to " + starbench::parameter_value_text(parameter, kind.maximum) +
                       unit + ", default " + default_text + unit + ".";
            }
        },
        parameter.kind);
}

/// When a parameter is used, in words: "algorithm is gaussian or moffat, and refine is true". A
/// condition's own test and those of its any joined by "or", then all of its all
/// (ParameterCondition).
std::string condition_text(const starbench::ParameterCondition& condition) {
    std::string text = condition.parameter + " is ";
    if (condition.options.empty()) {
        text += condition.when_on ? "true" : "false";
    }
    for (std::size_t i = 0; i < condition.options.size(); ++i) {
        text += (i == 0                              ? ""
                 : i + 1 == condition.options.size() ? " or "
                                                     : ", ") +
                condition.options[i];
    }
    const auto part = [](const starbench::ParameterCondition& each) {
        const bool joined = !each.any.empty() || !each.all.empty();
        return joined ? "(" + condition_text(each) + ")" : condition_text(each);
    };
    for (const auto& each : condition.any) {
        text += ", or " + part(each);
    }
    if (!condition.any.empty() && !condition.all.empty()) {
        text = "(" + text + ")";
    }
    for (const auto& each : condition.all) {
        text += ", and " + part(each);
    }
    return text;
}

/// The parameters of a declaration with their values, defaults and help, under their groups:
/// each named by its option (--black-point) or by its identifier (black_point).
void write_parameter_list(std::ostream& out, const starbench::ProcessDeclaration& declaration,
                          bool as_options) {
    if (declaration.parameters.empty()) {
        out << "\nThis process has no parameters.\n";
        return;
    }
    out << "\nParameters:\n";
    // The groups as headings, as the program shows them in sections. Parameters without a group
    // after a group get a heading too, so that they do not read as part of it: "Fine tuning"
    // for advanced ones, as in the program.
    std::string heading;
    for (const auto& parameter : declaration.parameters) {
        std::string section = parameter.group;
        if (section.empty() && !heading.empty()) {
            section = parameter.advanced ? "Fine tuning" : "Other";
        }
        if (section != heading) {
            heading = section;
            out << "\n " << heading << ":\n";
        }
        out << '\n'
            << "  " << (as_options ? option_name(parameter) : parameter.identifier) << " <"
            << starbench::parameter_type_name(parameter.type()) << '>'
            << (parameter.advanced ? "  (advanced)" : "") << '\n';
        write_wrapped(out,
                      parameter.label + " (" + parameter.identifier + "). " +
                          parameter_values_text(parameter),
                      "      ", "      ");
        write_wrapped(out, parameter.help, "      ", "      ");
        if (parameter.used_when) {
            write_wrapped(out, "Used when " + condition_text(*parameter.used_when) + ".", "      ",
                          "      ");
        }
        if (const auto* choice = std::get_if<starbench::ChoiceParameter>(&parameter.kind)) {
            for (const auto& option : choice_options(*choice)) {
                if (!starbench::option_offered(option)) {
                    continue;
                }
                const std::string label =
                    option.group.empty() ? option.label : option.group + ": " + option.label;
                write_wrapped(out, label + ". " + option.help,
                              "        " + option.identifier + ": ", "          ");
            }
        }
        // Examples are written as the option takes them, without wrapping.
        if (const auto* points = std::get_if<starbench::PointListParameter>(&parameter.kind)) {
            for (const auto& example : points->examples) {
                out << "      example: " << starbench::parameter_value_text(example) << '\n';
            }
        }
        if (const auto* text = std::get_if<starbench::TextParameter>(&parameter.kind)) {
            for (const auto& example : text->examples) {
                out << "      example: " << example << '\n';
            }
        }
    }
}

/// The command line's name of a command of frame_command_declarations.
std::string frame_command_name(std::string_view identifier) {
    constexpr std::pair<std::string_view, std::string_view> names[] = {
        {"calibration", "calibrate"},
        {"cosmetic_correction", "cosmetic-correction"},
        {"debayer", "debayer"},
        {"star_alignment", "register"},
        {"local_normalisation", "normalise"},
        {"integration", "integrate"},
        {"drizzle_integration", "drizzle"},
        {"plate_solve", "solve"},
        {"masters", "combine"}};
    for (const auto& [declared, name] : names) {
        if (declared == identifier) {
            return std::string(name);
        }
    }
    return {};
}

int run_describe(Arguments arguments) {
    const Command& command = *find_command("describe");
    const ParsedArguments parsed = parse_arguments(arguments, {});
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    expect_positional(parsed, 1, command);
    for (const starbench::ProcessDeclaration* frames : starbench::frame_command_declarations()) {
        if (frames->identifier == parsed.positional[0]) {
            // No process: its declaration has settings only.
            std::cout << frames->label << " (" << frames->identifier << ")\n\n";
            const std::string name = "starbench-cli " + frame_command_name(frames->identifier);
            write_wrapped(std::cout,
                          "The settings of the command '" + name +
                              "', which works on files, as its window has them. The options of "
                              "the command can have other names and units: '" +
                              name + " --help' lists them.",
                          "", "");
            write_parameter_list(std::cout, *frames, false);
            return EXIT_SUCCESS;
        }
    }
    const auto& declaration = process_argument(parsed.positional[0]).declaration();

    std::cout << declaration.label << " (" << declaration.identifier << ")\n\n";
    write_wrapped(std::cout, declaration.summary, "", "");
    std::cout << '\n';
    write_wrapped(std::cout, declaration.description, "", "");
    if (!declaration.credits.empty()) {
        std::cout << '\n';
        write_credits(std::cout, declaration.credits);
    }
    std::cout << '\n'
              << (declaration.keeps_size ? "The image keeps its size.\n"
                                         : "The size of the image can change.\n");
    // Whether a run keeps linearity can depend on its settings (keeps_linearity_with).
    if (!declaration.keeps_linearity) {
        std::cout << "The result is not linear: it counts as a stretched image.\n";
    } else if (declaration.changes_linearity_with) {
        write_wrapped(std::cout,
                      "A linear image stays linear, except with the settings named above, with "
                      "which the result counts as a stretched image.",
                      "", "");
    } else {
        std::cout << "A linear image stays linear.\n";
    }
    if (declaration.makes_selection) {
        write_wrapped(std::cout,
                      "It makes a selection: the result is a single-channel image of weights "
                      "from 0 to 1, white where the image is selected and black where it is not.",
                      "", "");
    }
    if (declaration.gpu) {
        write_wrapped(std::cout,
                      declaration.gpu->tolerance == 0.0
                          ? std::string("It can run on a GPU device (apply --device gpu). There "
                                        "the result equals the CPU result bit for bit.")
                          : "It can run on a GPU device (apply --device gpu). There every sample "
                            "of the result differs from the CPU result by at most " +
                                tolerance_text(declaration.gpu->tolerance) +
                                "; samples without a value stay without a value.",
                      "", "");
    } else if (declaration.external_tool.empty()) {
        std::cout << "It runs on the CPU only.\n";
    }
    if (declaration.fast_gpu) {
        write_wrapped(std::cout,
                      "It has a fast variant for a GPU device (apply --device gpu --gpu-accuracy "
                      "fast), in 32-bit floating point: every sample of its result differs from "
                      "the CPU result by at most " +
                          tolerance_text(declaration.fast_gpu->tolerance) +
                          (declaration.fast_gpu->outlier_fraction > 0.0
                               ? std::string(", except for a few samples where it decides "
                                             "something at a threshold")
                               : std::string()) +
                          ".",
                      "", "");
    }
    if (!declaration.external_tool.empty()) {
        const starbench::ExternalToolDescription* tool =
            starbench::find_external_tool(declaration.external_tool);
        const std::string name = tool != nullptr ? tool->name : declaration.external_tool;
        const starbench::ExternalToolStatus status =
            starbench::external_tool_status(declaration.external_tool);
        write_wrapped(
            std::cout,
            "It runs " + name + ", a separate program that is not part of Starbench (" +
                (status.found ? "found: " + path_text(status.program) : std::string("not found")) +
                "). Its result can differ from run to run, so a document's history "
                "keeps it instead of running " +
                name + " again.",
            "", "");
        if (const auto reason =
                starbench::find_process(declaration.identifier)->unavailable_reason()) {
            write_wrapped(std::cout, *reason, "", "");
        }
    }
    write_parameter_list(std::cout, declaration, true);
    return EXIT_SUCCESS;
}

/// Synopsis of the apply command for one process, with its parameter options.
std::string apply_synopsis(const starbench::ProcessDeclaration& declaration) {
    std::string synopsis = "apply " + declaration.identifier + " <input> <output>";
    for (const auto& parameter : declaration.parameters) {
        synopsis += " [" + option_name(parameter) + " <" +
                    std::string(starbench::parameter_type_name(parameter.type())) + ">]";
    }
    synopsis += " [--samples u8|u16|u32|f32] [--checksums] [--device cpu|gpu|gpu:<index>]";
    if (declaration.fast_gpu) {
        synopsis += " [--gpu-accuracy reference|fast]";
    }
    synopsis += " [--as-stored]";
    if (declaration.identifier == "crop") {
        synopsis += " [--common-area]";
    }
    synopsis += " [--image <index or id>]";
    if (!declaration.external_tool.empty()) {
        synopsis += " [--external-tool " + declaration.external_tool +
                    "=<program>] [--external-time-limit <seconds>]";
        if (const auto* tool = starbench::find_external_tool(declaration.external_tool);
            tool != nullptr && tool->needs_licence_acceptance) {
            synopsis += " [--licence-file <file>]";
        }
    }
    if (declaration.uses_catalogue) {
        synopsis += " [--local <folder>] [--cache <folder>] [--offline] [--bulk-limit <MB>]";
    }
    return synopsis;
}

/// Arguments of the apply command: every option except --help and the flags named here takes a
/// value, because the options depend on the process.
ParsedArguments parse_apply_arguments(Arguments arguments) {
    ParsedArguments parsed;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--help") {
            parsed.help = true;
        } else if (argument == "--offline" || argument == "--as-stored" ||
                   argument == "--common-area" || argument == "--checksums") {
            parsed.flags.push_back(argument);
        } else if (argument.size() > 2 && argument.starts_with("--")) {
            if (i + 1 == arguments.size()) {
                throw UsageError("option '" + argument + "' needs a value");
            }
            parsed.options.emplace_back(argument, arguments[++i]);
        } else if (argument.size() > 1 && argument.front() == '-') {
            throw UsageError("unknown argument '" + argument + "'");
        } else {
            parsed.positional.push_back(argument);
        }
    }
    return parsed;
}

/// The options the apply command accepts for a process, for messages.
std::string allowed_options(const starbench::ProcessDeclaration& declaration) {
    std::string list;
    for (const auto& parameter : declaration.parameters) {
        list += option_name(parameter) + ", ";
    }
    // --gpu-accuracy is accepted for every process but matters for those with a fast variant.
    list += declaration.fast_gpu
                ? "--samples, --checksums, --device, --gpu-accuracy, --as-stored, --image"
                : "--samples, --checksums, --device, --as-stored, --image";
    // The options of external tools are accepted for every process but matter for bridges only.
    if (!declaration.external_tool.empty()) {
        list += ", --external-tool, --external-time-limit, --licence-file";
    }
    if (declaration.uses_catalogue) {
        list += ", --local, --cache, --offline, --bulk-limit";
    }
    return list;
}

std::unique_ptr<starbench::StarCatalogue> catalogue_of(const ParsedArguments& parsed);

/// Sets the program of a tool from "<tool>=<program>".
void set_tool_option(const std::string& value) {
    const auto equals = value.find('=');
    const std::string tool = value.substr(0, equals);
    if (equals == std::string::npos || equals + 1 == value.size() ||
        starbench::find_external_tool(tool) == nullptr) {
        std::string tools;
        for (const auto& each : starbench::external_tools()) {
            tools += (tools.empty() ? "" : ", ") + each.identifier;
        }
        throw UsageError("--external-tool takes <tool>=<program>, with the tool one of " + tools +
                         "; got '" + value + "'");
    }
    starbench::set_external_tool_path(tool, path_from_argument(value.substr(equals + 1)));
}

/// Keeps acceptances of licence agreements in the given file, or in the file the program and
/// Python share; the advice in messages names this command line.
void use_licence_file(const std::optional<std::string>& file) {
    const std::filesystem::path path =
        file ? path_from_argument(*file) : starbench::default_licence_acceptance_file();
    std::string how = "Read and accept it with 'starbench-cli tools accept {tool}";
    if (file) {
        how += " --licence-file " + *file;
    }
    how += "'.";
    starbench::set_licence_acceptance(
        {.store =
             path.empty() ? nullptr : std::make_shared<starbench::FileLicenceAcceptanceStore>(path),
         .how_to_accept = how});
}

/// Set by SIGINT and SIGTERM while a process runs; the process stops at its next check.
std::atomic<bool> interrupted{false};
static_assert(std::atomic<bool>::is_always_lock_free);

extern "C" void on_interrupt(int /*signal*/) { interrupted.store(true); }

/// Where the apply command runs a process.
struct DeviceChoice {
    bool gpu = false;
    /// The index of the GPU device; empty for the automatic choice.
    std::optional<std::size_t> index;
};

DeviceChoice parse_device(std::string_view text) {
    if (text == "cpu") {
        return {};
    }
    if (text == "gpu") {
        return {.gpu = true, .index = std::nullopt};
    }
    if (text.starts_with("gpu:")) {
        const std::string_view digits = text.substr(4);
        std::size_t index = 0;
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), index);
        if (!digits.empty() && error == std::errc() && end == digits.data() + digits.size()) {
            return {.gpu = true, .index = index};
        }
    }
    throw UsageError("unknown device '" + std::string(text) + "' (use cpu, gpu or gpu:<index>)");
}

/// Opens the GPU device of a choice. Throws std::runtime_error with the reason and a hint at the
/// devices command if there is no usable device or no device with the index.
starbench::GpuDevice open_device(const DeviceChoice& choice) {
    constexpr std::string_view hint =
        " Run 'starbench-cli devices' to see the GPU devices, or use --device cpu.";
    const starbench::GpuDeviceList list = starbench::list_gpu_devices();
    if (list.devices.empty()) {
        throw std::runtime_error("no GPU device can be used. " + list.problem + std::string(hint));
    }
    try {
        return choice.index ? starbench::open_gpu_device(*choice.index)
                            : starbench::open_gpu_device();
    } catch (const starbench::GpuError& error) {
        throw std::runtime_error(std::string(error.what()) + std::string(hint));
    }
}

/// Crop's parameters for the area all frames cover of the image (starbench/common_area.h): the
/// rectangle in pixels, with what it comes from said on the error stream. Throws for an image
/// whose border cannot be told from the picture.
starbench::ParameterSet common_area_crop(const starbench::Image& image,
                                         const starbench::ParameterSet& given) {
    const starbench::CropArea area = starbench::crop_area(image);
    if (!area.usable()) {
        throw std::runtime_error("crop --common-area: the image records no area all frames "
                                 "cover. " +
                                 area.refusal);
    }
    const starbench::PixelRectangle& r = area.rectangle;
    const std::string rectangle = std::to_string(r.width) + " x " + std::to_string(r.height) +
                                  " pixels from " + std::to_string(r.x) + ", " +
                                  std::to_string(r.y);
    if (area.record) {
        std::cerr << "crop: the area all frames cover, as the header records it (" +
                         std::to_string(area.record->required) + " of " +
                         std::to_string(area.record->frames) + " frames at every pixel): "
                  << rectangle << '\n';
    } else if (area.samples && area.samples->border == starbench::EmptyBorder::none) {
        std::cerr << "crop: the image records no area all frames cover and every pixel at its "
                     "edge holds a value; nothing is cut away\n";
    } else {
        std::cerr << "crop: the image records no area all frames cover; the largest rectangle "
                     "whose pixels hold values: "
                  << rectangle << '\n';
    }
    starbench::ParameterSet parameters = starbench::crop_parameters(r);
    // The fill and the interpolation as given; they do not act on a rectangle in pixels.
    for (const char* identifier : {"fill", "fill_red", "fill_green", "fill_blue"}) {
        parameters.set(identifier, given.value(identifier));
    }
    return parameters;
}

int run_apply(Arguments arguments) {
    const Command& command = *find_command("apply");
    const ParsedArguments parsed = parse_apply_arguments(arguments);
    if (parsed.help) {
        if (parsed.positional.empty()) {
            print_command_usage(std::cout, command);
        } else {
            const auto& declaration = process_argument(parsed.positional[0]).declaration();
            std::cout << "Usage: starbench-cli " << apply_synopsis(declaration) << "\n\n";
            write_wrapped(std::cout, declaration.summary, "", "");
            std::cout << "\nRun 'starbench-cli describe " << declaration.identifier
                      << "' for the parameters.\n";
        }
        return EXIT_SUCCESS;
    }
    expect_positional(parsed, 3, command);
    const starbench::Process& process = process_argument(parsed.positional[0]);
    const auto& declaration = process.declaration();

    // Everything given on the command line is checked before any file is read.
    starbench::ParameterSet parameters = process.default_parameters();
    starbench::SaveOptions save_options;
    DeviceChoice device_choice;
    bool fast = false;
    std::vector<std::string> seen;
    for (const auto& [option, value] : parsed.options) {
        // A list of images (the fields of a mosaic) takes one name per option.
        const auto list = std::find_if(
            declaration.parameters.begin(), declaration.parameters.end(),
            [&](const starbench::ParameterDeclaration& p) {
                const auto* text = std::get_if<starbench::TextParameter>(&p.kind);
                return text != nullptr && text->names_images && option_name(p) == option;
            });
        if (list != declaration.parameters.end() &&
            std::find(seen.begin(), seen.end(), option) != seen.end()) {
            try {
                parameters.set_from_text(list->identifier,
                                         parameters.text(list->identifier) + "\n" + value);
            } catch (const starbench::ParameterError& error) {
                throw UsageError(option + ": " + error.problem());
            }
            continue;
        }
        if (std::find(seen.begin(), seen.end(), option) != seen.end()) {
            throw UsageError("option '" + option + "' is given more than once");
        }
        if (option == "--external-tool") {
            // May be given once per tool.
            set_tool_option(value);
            continue;
        }
        seen.push_back(option);
        if (option == "--licence-file") {
            use_licence_file(value);
            continue;
        }
        if (option == "--external-time-limit") {
            std::istringstream stream(value);
            stream.imbue(std::locale::classic());
            double seconds = -1.0;
            stream >> seconds;
            if (!stream || !stream.eof() || !std::isfinite(seconds) || seconds < 0.0) {
                throw UsageError("--external-time-limit takes a number of seconds, 0 or more; "
                                 "got '" +
                                 value + "'");
            }
            starbench::set_external_time_limit(seconds);
            continue;
        }
        if (option == "--samples") {
            save_options.sample_format = parse_sample_format(value);
            continue;
        }
        if (option == "--image") {
            continue; // Read with the input.
        }
        if (option == "--device") {
            device_choice = parse_device(value);
            continue;
        }
        if (option == "--gpu-accuracy") {
            if (value != "reference" && value != "fast") {
                throw UsageError("--gpu-accuracy takes reference or fast; got '" + value + "'");
            }
            fast = value == "fast";
            continue;
        }
        if (declaration.uses_catalogue &&
            (option == "--local" || option == "--cache" || option == "--bulk-limit")) {
            continue; // Read by catalogue_of.
        }
        const auto parameter = std::find_if(
            declaration.parameters.begin(), declaration.parameters.end(),
            [&](const starbench::ParameterDeclaration& p) { return option_name(p) == option; });
        if (parameter == declaration.parameters.end()) {
            throw UsageError("unknown option '" + option + "' for " + declaration.identifier +
                             " (allowed: " + allowed_options(declaration) + ")");
        }
        try {
            parameters.set_from_text(parameter->identifier, value);
        } catch (const starbench::ParameterError& error) {
            throw UsageError(option + ": " + error.problem());
        }
    }
    if (parsed.flag("--offline") && !declaration.uses_catalogue) {
        throw UsageError("unknown option '--offline' for " + declaration.identifier +
                         " (allowed: " + allowed_options(declaration) + ")");
    }
    const bool common_area = parsed.flag("--common-area");
    if (common_area && declaration.identifier != "crop") {
        throw UsageError("--common-area is an option of crop only");
    }
    save_options.checksum_xisf = checksums_option(parsed, path_from_argument(parsed.positional[2]));
    if (const auto problem = process.check(parameters)) {
        throw UsageError(*problem);
    }
    // A process whose external program is missing fails here, before the input is read.
    if (const auto reason = process.unavailable_reason()) {
        throw std::runtime_error(*reason);
    }

    // The device is opened before the input is read, so that a missing device is reported at once.
    std::optional<starbench::GpuDevice> device;
    if (fast && !device_choice.gpu) {
        throw UsageError("--gpu-accuracy fast needs a GPU device (--device gpu)");
    }
    if (device_choice.gpu) {
        if (declaration.gpu || (fast && declaration.fast_gpu)) {
            device.emplace(open_device(device_choice));
        } else {
            std::cerr << "starbench-cli: note: " << declaration.identifier
                      << " has no GPU implementation; it runs on the CPU.\n";
        }
    }
    if (fast && !declaration.fast_gpu && device) {
        std::cerr << "starbench-cli: note: " << declaration.identifier
                  << " has no fast GPU variant; it runs with the reference.\n";
    }

    const bool as_stored = parsed.flag("--as-stored");
    const std::filesystem::path input = path_from_argument(parsed.positional[1]);
    starbench::check_replaces_one_image(path_from_argument(parsed.positional[2]));
    starbench::Image image =
        open_image(input, as_stored, chosen_image(input, parsed.option("--image")));
    if (common_area) {
        parameters = common_area_crop(image, parameters);
    }
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    // What a process finds on the way (the fitted factors, the stars it used) goes to the error
    // stream, as the progress of 'solve' does.
    context.messages = [](std::string_view message) { std::cerr << message << '\n'; };
    // What a user should not miss (a background model that may hold an object) is marked as a
    // warning, as in the other commands.
    context.cautions = [](std::string_view message) {
        std::cerr << "starbench-cli: warning: " << message << '\n';
    };
    std::unique_ptr<starbench::StarCatalogue> catalogue;
    if (process.needs_catalogue(parameters)) {
        catalogue = catalogue_of(parsed);
        context.catalogue = catalogue.get();
    }
    // A process that reads other images (the linear fit to a reference) reads the files its
    // parameters name.
    if (process.needs_images(parameters)) {
        context.images = [as_stored](std::string_view name) {
            return std::make_shared<const starbench::Image>(
                open_image(path_from_argument(std::string(name)), as_stored));
        };
        // The input as the other images name it: its path as given.
        context.target_name = parsed.positional[1];
    }
    // A flux calibration in the header goes with a process that does not keep what a sample unit
    // stands for; the error stream says so.
    const bool flux_calibrated = starbench::holds_flux_scale(image.metadata());
    const starbench::ImageMetadata header_before =
        declaration.header_only ? image.metadata() : starbench::ImageMetadata{};
    if (device) {
        context.gpu.device = &*device;
        context.gpu.accuracy =
            fast ? starbench::GpuAccuracy::fast : starbench::GpuAccuracy::reference;
        try {
            process.apply(image, parameters, context);
        } catch (const starbench::GpuError& error) {
            std::string reason = error.what();
            if (reason.ends_with('.')) {
                reason.pop_back();
            }
            throw std::runtime_error(declaration.label + " failed on the GPU device " +
                                     device->info().name + ": " + reason +
                                     ". No output was written; use --device cpu to run it on "
                                     "the CPU.");
        }
    } else {
        process.apply(image, parameters, context);
    }
    if (declaration.header_only) {
        starbench::report_flux_scale_edited(header_before, image.metadata(), declaration.label,
                                            context);
    } else {
        starbench::report_flux_scale_removed(flux_calibrated, image.metadata(), declaration.label,
                                             context);
    }
    if (!starbench::keeps_linearity_with(parameters)) {
        // A display function brightens a linear image for the screen; the stretched result
        // would be shown stretched twice. The program saves none for a stretched state either.
        image.metadata().display_function.reset();
    }
    save_output(image, path_from_argument(parsed.positional[2]), save_options);
    return EXIT_SUCCESS;
}

// --- GPU devices ------------------------------------------------------------------------------

/// Writes rows as a table: every column as wide as its widest entry, separated by two spaces,
/// aligned left.
void write_table(std::ostream& out, const std::vector<std::vector<std::string>>& rows) {
    std::vector<std::size_t> widths;
    for (const auto& row : rows) {
        widths.resize(std::max(widths.size(), row.size()), 0);
        for (std::size_t column = 0; column < row.size(); ++column) {
            widths[column] = std::max(widths[column], row[column].size());
        }
    }
    for (const auto& row : rows) {
        std::string line;
        for (std::size_t column = 0; column < row.size(); ++column) {
            if (column + 1 < row.size()) {
                line += row[column] + std::string(widths[column] - row[column].size() + 2, ' ');
            } else {
                line += row[column];
            }
        }
        out << line << '\n';
    }
}

/// Device memory in GiB with one decimal, independently of the locale.
std::string memory_text(std::uint64_t bytes) {
    constexpr std::uint64_t gib = std::uint64_t{1} << 30U;
    const std::uint64_t tenths = (bytes * 10 + gib / 2) / gib;
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " GiB";
}

int run_devices(Arguments arguments) {
    const Command& command = *find_command("devices");
    const ParsedArguments parsed = parse_arguments(arguments, {});
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    expect_positional(parsed, 0, command);

    const starbench::GpuDeviceList list = starbench::list_gpu_devices();
    if (list.devices.empty()) {
        std::cout << "No GPU device can be used. " << list.problem << '\n';
    } else {
        std::vector<std::vector<std::string>> rows{
            {"", "index", "name", "kind", "driver", "memory", "Vulkan", "64-bit"}};
        for (const auto& device : list.devices) {
            rows.push_back({list.automatic_choice == device.index ? "*" : "",
                            std::to_string(device.index), device.name,
                            std::string(starbench::gpu_device_kind_name(device.kind)),
                            device.driver_name + " " + device.driver_version,
                            memory_text(device.device_local_memory), device.api_version,
                            device.float64 ? "yes" : "no"});
        }
        write_table(std::cout, rows);
        std::cout << "\n* chosen when no device is given\n";
    }
    if (!list.unusable.empty()) {
        std::cout << "\nNot usable:\n";
        for (const auto& device : list.unusable) {
            std::cout << "  " << device << '\n';
        }
    }
    return EXIT_SUCCESS;
}

// --- External tools -----------------------------------------------------------------------------

std::string_view source_text(starbench::ExternalToolSource source) {
    switch (source) {
    case starbench::ExternalToolSource::setting:
        return "set with --external-tool";
    case starbench::ExternalToolSource::environment:
        return "from its environment variable";
    case starbench::ExternalToolSource::search_path:
        return "found on PATH";
    case starbench::ExternalToolSource::usual_location:
        return "found where its installer puts it";
    case starbench::ExternalToolSource::none:
        break;
    }
    return "";
}

/// The licence acceptance of a tool that needs one, as lines of the tools list.
void write_licence_state(const starbench::ExternalToolLicence& licence) {
    switch (licence.state) {
    case starbench::LicenceState::not_needed:
    case starbench::LicenceState::no_program:
        return;
    case starbench::LicenceState::accepted:
        std::cout << "  licence: accepted on " << licence.acceptance->date << ", terms as of "
                  << path_text(licence.agreement.file) << '\n';
        return;
    case starbench::LicenceState::not_accepted:
    case starbench::LicenceState::terms_changed:
        write_wrapped(std::cout, licence.problem, "  licence: ", "    ");
        return;
    }
}

/// Whether standard input is a terminal, where a person can type.
bool input_is_terminal() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(fileno(stdin)) != 0;
#endif
}

/// tools accept <tool>: shows the agreement and records the acceptance the user gives.
int accept_licence(const starbench::ExternalToolDescription& tool, bool path_only, bool stated,
                   const std::filesystem::path& selection) {
    if (!tool.needs_licence_acceptance) {
        throw UsageError(tool.name + " needs no acceptance of a licence agreement");
    }
    const starbench::ExternalToolAgreement agreement =
        starbench::external_tool_agreement(tool.identifier, selection);
    if (agreement.fingerprint.empty()) {
        throw std::runtime_error(agreement.problem);
    }
    const starbench::ExternalToolLicence licence =
        starbench::external_tool_licence(tool.identifier);
    if (selection.empty() && licence.state == starbench::LicenceState::accepted) {
        std::cout << "The licence agreement of " << tool.name << " was accepted on "
                  << licence.acceptance->date << "; it has not changed since.\n";
        return EXIT_SUCCESS;
    }
    // A script that repeats its command must not accept terms that nobody was shown.
    if (stated && path_only && licence.acceptance &&
        licence.acceptance->fingerprint != agreement.fingerprint) {
        throw std::runtime_error("the licence agreement of " + tool.name +
                                 " is not the one accepted on " + licence.acceptance->date +
                                 "; read it as it is now and accept it without --path-only");
    }
    if (path_only) {
        std::cout << path_text(agreement.file) << '\n';
    } else {
        std::cout << "The licence agreement of " << tool.name << ", " << path_text(agreement.file)
                  << " (official site: " << tool.website << "):\n\n"
                  << agreement.text << (agreement.text.ends_with('\n') ? "" : "\n") << '\n';
    }
    if (licence.state == starbench::LicenceState::terms_changed) {
        std::cout << "You accepted an earlier agreement of " << tool.name << " on "
                  << licence.acceptance->date << "; these terms differ from it.\n";
    }
    if (!stated) {
        if (!input_is_terminal()) {
            throw std::runtime_error(
                "the licence agreement of " + tool.name +
                " was not accepted: the word accept must be typed in a terminal, or a script "
                "states the acceptance with --i-accept-the-licence");
        }
        std::cout << "Starbench runs " << tool.name
                  << " only if you accept this agreement. Type accept to accept it, or "
                     "anything else to decline: "
                  << std::flush;
        std::string answer;
        std::getline(std::cin, answer);
        while (!answer.empty() && (answer.back() == '\r' || answer.back() == ' ')) {
            answer.pop_back();
        }
        if (answer != "accept") {
            std::cout << "Declined: " << tool.name << " does not run from Starbench.\n";
            return exit_file_error;
        }
    }
    starbench::accept_external_tool_licence(agreement);
    const starbench::ExternalToolLicence now = starbench::external_tool_licence(tool.identifier);
    const auto* store = dynamic_cast<const starbench::FileLicenceAcceptanceStore*>(
        starbench::licence_acceptance().store.get());
    std::cout << "Accepted the licence agreement of " << tool.name << " on " << now.acceptance->date
              << (store != nullptr ? ", recorded in " + path_text(store->file()) : std::string())
              << ".\n";
    return EXIT_SUCCESS;
}

int run_tools(Arguments arguments) {
    const Command& command = *find_command("tools");
    constexpr std::array<std::string_view, 3> value_options{"--external-tool", "--licence-file",
                                                            "--agreement"};
    constexpr std::array<std::string_view, 2> flag_options{"--path-only", "--i-accept-the-licence"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    std::filesystem::path selection;
    for (const auto& [option, value] : parsed.options) {
        if (option == "--licence-file") {
            use_licence_file(value);
        } else if (option == "--agreement") {
            if (parsed.positional.empty() || parsed.positional.front() != "accept" ||
                value.empty() || !selection.empty()) {
                throw UsageError("use --agreement <file> once with 'tools accept <tool>'");
            }
            selection = path_from_argument(value);
        } else {
            set_tool_option(value);
        }
    }
    if (!parsed.positional.empty()) {
        const std::string& action = parsed.positional.front();
        if (action != "accept" && action != "withdraw") {
            throw UsageError("unknown action '" + action + "' (use accept or withdraw)");
        }
        expect_positional(parsed, 2, command);
        const starbench::ExternalToolDescription* tool =
            starbench::find_external_tool(parsed.positional[1]);
        if (tool == nullptr) {
            throw UsageError("there is no external tool '" + parsed.positional[1] + "'");
        }
        if (action == "accept") {
            return accept_licence(*tool, parsed.flag("--path-only"),
                                  parsed.flag("--i-accept-the-licence"), selection);
        }
        if (!parsed.flags.empty()) {
            throw UsageError("withdraw takes no " + parsed.flags.front());
        }
        if (!tool->needs_licence_acceptance) {
            throw UsageError(tool->name + " needs no acceptance of a licence agreement");
        }
        starbench::withdraw_external_tool_licence(tool->identifier);
        std::cout << "The acceptance of the licence agreement of " << tool->name
                  << " is withdrawn; " << tool->name
                  << " does not run from Starbench until you accept it again.\n";
        return EXIT_SUCCESS;
    }
    if (!parsed.flags.empty()) {
        throw UsageError(parsed.flags.front() + " belongs to 'tools accept <tool>'");
    }
    bool first = true;
    for (const starbench::ExternalToolDescription& tool : starbench::external_tools()) {
        if (!first) {
            std::cout << '\n';
        }
        first = false;
        std::cout << tool.name << " (" << tool.identifier << ")\n";
        const starbench::ExternalToolLicence licence =
            starbench::external_tool_licence(tool.identifier);
        // The version is asked only of a program that may run.
        const bool may_run = licence.state == starbench::LicenceState::not_needed ||
                             licence.state == starbench::LicenceState::accepted;
        const starbench::ExternalToolStatus status =
            may_run ? starbench::probe_external_tool(tool.identifier)
                    : starbench::external_tool_status(tool.identifier);
        if (status.found) {
            std::cout << "  program: " << path_text(status.program) << " ("
                      << source_text(status.source) << ")\n"
                      << "  version: "
                      << status.version.value_or(may_run ? "unknown"
                                                         : "not asked before the licence "
                                                           "agreement is accepted")
                      << '\n';
            write_licence_state(licence);
            if (!status.probe_problem.empty()) {
                write_wrapped(std::cout, status.probe_problem, "  note: ", "        ");
            }
            for (const std::string& note : status.notes) {
                write_wrapped(std::cout, note, "  note: ", "        ");
            }
        } else {
            write_wrapped(std::cout, status.problem, "  not found: ", "    ");
        }
        write_wrapped(std::cout, tool.origin, "  ", "  ");
        std::cout << "  environment variable: " << tool.environment_variable << '\n';
    }
    return EXIT_SUCCESS;
}

// The notices of this build (starbench/notices.h), as Help › Licences of the graphical program
// shows them: the list, or the licence of one.
int run_licences(Arguments arguments) {
    const Command& command = *find_command("licences");
    const ParsedArguments parsed = parse_arguments(arguments, {});
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    if (parsed.positional.size() > 1) {
        expect_positional(parsed, 1, command);
    }
    if (parsed.positional.size() == 1) {
        const std::string& name = parsed.positional.front();
        const auto lower = [](char c) {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        };
        if (std::ranges::equal(name, std::string_view("starbench"), {}, lower)) {
            std::cout << starbench::program_licence();
            return EXIT_SUCCESS;
        }
        const starbench::ThirdPartyNotice* notice = starbench::find_third_party_notice(name);
        if (notice == nullptr) {
            throw UsageError("no component is named '" + name +
                             "'; 'starbench-cli licences' lists them");
        }
        std::cout << starbench::notice_text(*notice);
        return EXIT_SUCCESS;
    }

    std::cout << "Starbench " << starbench::version()
              << ": free software under GPL-3.0-or-later, WITHOUT ANY WARRANTY.\n"
              << starbench::program_copyright() << '\n';
    if (starbench::find_third_party_notice("libraw")) {
        std::cout << "LibRaw: " << starbench::libraw_copyright
                  << ". See 'starbench-cli licences libraw' for the GNU LGPL v2.1.\n";
    }
    std::cout << "\nStarbench and the software and data of other authors in this build:\n\n";
    std::size_t column = std::string_view("starbench").size();
    for (const starbench::ThirdPartyNotice& notice : starbench::third_party_notices()) {
        column = std::max(column, notice.identifier.size());
    }
    column += 2;
    // One line each, however long, so that the list can be searched line by line.
    const auto line = [column](std::string_view identifier, std::string_view name,
                               std::string_view version, std::string_view licence) {
        std::string text(identifier);
        text.resize(column, ' ');
        text += name;
        // The commit, where there is one, is in the entry.
        version = version.substr(0, version.find(" (commit"));
        if (!version.empty()) {
            text += ' ';
            text += version;
        }
        std::cout << text << " (" << licence << ")\n";
    };
    line("starbench", "Starbench", starbench::version(), "GPL-3.0-or-later");
    for (const starbench::ThirdPartyNotice& notice : starbench::third_party_notices()) {
        line(notice.identifier, notice.name, notice.version, notice.licence);
    }
    std::cout << "\nRun 'starbench-cli licences <name>' for the licence text of one of them.\n";
    return EXIT_SUCCESS;
}

// --- Frame lists: combining and calibrating ---------------------------------------------------

constexpr int exit_some_frames_failed = 3;

/// Whether standard error is a terminal, where progress is shown on one line that is rewritten.
bool error_stream_is_terminal() {
#ifdef _WIN32
    return _isatty(_fileno(stderr)) != 0;
#else
    return isatty(fileno(stderr)) != 0;
#endif
}

/// Shows the progress of a long command on standard error: on a terminal as one line that is
/// rewritten, otherwise as a line at every tenth.
class ProgressPrinter {
  public:
    ProgressPrinter(std::string label, bool quiet)
        : label_(std::move(label)), quiet_(quiet), terminal_(error_stream_is_terminal()) {}
    ProgressPrinter(const ProgressPrinter&) = delete;
    ProgressPrinter& operator=(const ProgressPrinter&) = delete;
    ProgressPrinter(ProgressPrinter&&) = delete;
    ProgressPrinter& operator=(ProgressPrinter&&) = delete;
    ~ProgressPrinter() { finish(); }

    void report(double fraction) {
        if (quiet_) {
            return;
        }
        const int percent = static_cast<int>(std::floor(std::clamp(fraction, 0.0, 1.0) * 100.0));
        if (terminal_) {
            if (percent != shown_) {
                std::cerr << '\r' << label_ << ": " << percent << '%' << std::flush;
                shown_ = percent;
                open_line_ = true;
            }
        } else if (percent >= 10 && percent / 10 > shown_ / 10) {
            shown_ = percent / 10 * 10;
            std::cerr << label_ << ": " << shown_ << "%\n";
        }
    }

    /// Ends the rewritten line, so that messages start on a line of their own.
    void finish() {
        if (open_line_) {
            std::cerr << '\n';
            open_line_ = false;
        }
    }

  private:
    std::string label_;
    bool quiet_;
    bool terminal_;
    int shown_ = 0;
    bool open_line_ = false;
};

/// The frames of a command: the positional arguments after the first, then the lines of the file
/// of --list (UTF-8; empty lines and lines that start with # are skipped, spaces around a name
/// are not part of it, and relative names are relative to the current folder).
std::vector<std::filesystem::path> frame_list(const ParsedArguments& parsed) {
    std::vector<std::filesystem::path> frames;
    for (std::size_t i = 1; i < parsed.positional.size(); ++i) {
        frames.push_back(path_from_argument(parsed.positional[i]));
    }
    if (const auto list = parsed.option("--list")) {
        const std::filesystem::path list_path = path_from_argument(*list);
        std::ifstream file(list_path, std::ios::in | std::ios::binary);
        if (!file) {
            throw std::runtime_error(path_text(list_path) + ": cannot read the list of frames");
        }
        std::string line;
        bool first_line = true;
        while (std::getline(file, line)) {
            if (first_line && line.starts_with("\xEF\xBB\xBF")) {
                line.erase(0, 3); // byte order mark
            }
            first_line = false;
            const auto begin = line.find_first_not_of(" \t\r");
            if (begin == std::string::npos || line[begin] == '#') {
                continue;
            }
            const auto end = line.find_last_not_of(" \t\r");
            frames.push_back(path_from_argument(line.substr(begin, end - begin + 1)));
        }
        if (file.bad()) {
            throw std::runtime_error(path_text(list_path) +
                                     ": error while reading the list of frames");
        }
    }
    if (frames.empty()) {
        throw UsageError("no frames are given");
    }
    return frames;
}

double real_option(const ParsedArguments& parsed, std::string_view name, double fallback) {
    const auto text = parsed.option(name);
    if (!text) {
        return fallback;
    }
    std::istringstream stream(*text);
    stream.imbue(std::locale::classic());
    double value = 0.0;
    stream >> value;
    if (!stream || !stream.eof() || !std::isfinite(value)) {
        throw UsageError(std::string(name) + " takes a number, such as 0.5; got '" + *text + "'");
    }
    return value;
}

/// --star-fwhm and the like: a FWHM in pixels, or "automatic" (or 0) for the width chosen for
/// each frame (starbench::choose_star_width).
double star_fwhm_option(const ParsedArguments& parsed, std::string_view name, double fallback) {
    const auto text = parsed.option(name);
    if (text && *text == "automatic") {
        return starbench::automatic_star_fwhm;
    }
    return real_option(parsed, name, fallback);
}

std::size_t count_option(const ParsedArguments& parsed, std::string_view name,
                         std::size_t fallback) {
    const auto text = parsed.option(name);
    if (!text) {
        return fallback;
    }
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text->data(), text->data() + text->size(), value);
    if (text->empty() || error != std::errc() || end != text->data() + text->size()) {
        throw UsageError(std::string(name) + " takes a whole number, 0 or more; got '" + *text +
                         "'");
    }
    return value;
}

/// The four whole numbers of a rectangle given as x,y,width,height.
std::array<std::size_t, 4> region_values(std::string_view option, const std::string& text) {
    std::array<std::size_t, 4> values{};
    std::size_t start = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t end = i < 3 ? text.find(',', start) : text.size();
        const char* first = text.data() + std::min(start, text.size());
        const char* last = text.data() + std::min(end, text.size());
        const auto [stop, error] = std::from_chars(first, last, values[i]);
        if (end == std::string::npos || first == last || error != std::errc() || stop != last) {
            throw UsageError(std::string(option) +
                             " takes x,y,width,height in pixels, such as 100,200,512,512; got '" +
                             text + "'");
        }
        start = end + 1;
    }
    return values;
}

/// Each value option at most once.
void check_repeated_options(const ParsedArguments& parsed) {
    for (std::size_t i = 0; i < parsed.options.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (parsed.options[i].first == parsed.options[j].first) {
                throw UsageError("option '" + parsed.options[i].first +
                                 "' is given more than once");
            }
        }
    }
}

/// --memory in MiB, as bytes; fallback bytes without it.
std::size_t memory_option(const ParsedArguments& parsed,
                          std::size_t fallback = starbench::default_frame_memory_budget()) {
    constexpr std::size_t mebibyte = std::size_t{1} << 20U;
    const std::size_t mebibytes =
        count_option(parsed, "--memory", std::max<std::size_t>(1, fallback / mebibyte));
    if (mebibytes == 0 || mebibytes > std::numeric_limits<std::size_t>::max() / mebibyte) {
        throw UsageError("--memory takes a number of MiB, 1 or more");
    }
    return mebibytes * mebibyte;
}

unsigned threads_option(const ParsedArguments& parsed) {
    const std::size_t threads = count_option(parsed, "--threads", 0);
    if (threads > std::numeric_limits<unsigned>::max()) {
        throw UsageError("--threads takes a number of threads, 0 for one per processor core");
    }
    return static_cast<unsigned>(threads);
}

template <typename Value, typename Parse>
Value choice_option(const ParsedArguments& parsed, std::string_view name, Value fallback,
                    Parse parse, std::string_view allowed) {
    const auto text = parsed.option(name);
    if (!text) {
        return fallback;
    }
    if (const auto value = parse(*text)) {
        return *value;
    }
    throw UsageError("unknown value '" + *text + "' of " + std::string(name) + " (use " +
                     std::string(allowed) + ")");
}

/// Whether two paths name the same file: the same file on disk if both exist, otherwise the same
/// absolute path.
bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    if (std::filesystem::exists(a, error) && std::filesystem::exists(b, error)) {
        const bool equivalent = std::filesystem::equivalent(a, b, error);
        if (!error) {
            return equivalent;
        }
    }
    return std::filesystem::absolute(a, error).lexically_normal() ==
           std::filesystem::absolute(b, error).lexically_normal();
}

std::string percent_text(std::uint64_t part, std::uint64_t whole) {
    if (whole == 0) {
        return "0%";
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(3) << 100.0 * static_cast<double>(part) / static_cast<double>(whole)
           << '%';
    return stream.str();
}

/// Values of a list, such as the medians of the channels, separated by commas.
std::string values_text(const std::vector<double>& values) {
    std::string text;
    for (const double value : values) {
        text += (text.empty() ? "" : ", ") + statistic_text(value);
    }
    return text;
}

void print_warnings(const std::vector<std::string>& warnings) {
    for (const std::string& warning : warnings) {
        std::cerr << "starbench-cli: warning: " << warning << '\n';
    }
}

/// Says as a warning what the integer samples of the files of a frame limited (SaveResult::
/// limited): files names them.
void print_limited(const std::vector<std::filesystem::path>& files, starbench::SampleFormat format,
                   const starbench::SampleRangeCount& limited) {
    if (limited.empty()) {
        return;
    }
    std::string names;
    for (const std::filesystem::path& file : files) {
        names += (names.empty() ? "" : ", ") + path_text(file.filename());
    }
    std::cerr << "starbench-cli: warning: "
              << starbench::stored_range_caution(names, starbench::sample_format_name(format),
                                                 limited)
              << '\n';
}

int run_combine(Arguments arguments) {
    const Command& command = *find_command("combine");
    constexpr std::array<std::string_view, 15> value_options{
        "--list",           "--overscan",         "--rejection",   "--normalisation",
        "--sigma-low",      "--sigma-high",       "--min-max-low", "--min-max-high",
        "--percentile-low", "--percentile-high",  "--subtract",    "--memory",
        "--threads",        "--temporary-folder", "--device"};
    constexpr std::array<std::string_view, 4> flag_options{"--overwrite", "--quiet",
                                                           "--no-cfa-sites", "--large-scale-flats"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("combine expects the output file and the frames");
    }

    starbench::FrameCombinationOptions options;
    if (const auto text = parsed.option("--overscan")) {
        options.overscan = *text;
    }
    options.cfa_sites = !parsed.flag("--no-cfa-sites");
    options.large_scale_flats = parsed.flag("--large-scale-flats");
    options.rejection = choice_option(parsed, "--rejection", options.rejection,
                                      &starbench::frame_rejection_from_identifier,
                                      "automatic, none, min_max, percentile_clipping, "
                                      "sigma_clipping, winsorised_sigma_clipping or "
                                      "robust_sigma_clipping");
    options.normalisation = choice_option(parsed, "--normalisation", options.normalisation,
                                          &starbench::frame_normalisation_from_identifier,
                                          "none, multiplicative, additive or "
                                          "additive_with_scaling");
    options.sigma_low = real_option(parsed, "--sigma-low", options.sigma_low);
    options.sigma_high = real_option(parsed, "--sigma-high", options.sigma_high);
    if (!(options.sigma_low > 0.0) || !(options.sigma_high > 0.0)) {
        throw UsageError("--sigma-low and --sigma-high take numbers above 0");
    }
    options.min_max_low = count_option(parsed, "--min-max-low", options.min_max_low);
    options.min_max_high = count_option(parsed, "--min-max-high", options.min_max_high);
    options.percentile_low = real_option(parsed, "--percentile-low", options.percentile_low);
    options.percentile_high = real_option(parsed, "--percentile-high", options.percentile_high);
    if (!(options.percentile_low >= 0.0) || !(options.percentile_high >= 0.0)) {
        throw UsageError("--percentile-low and --percentile-high take numbers of 0 or more");
    }
    if (const auto subtract = parsed.option("--subtract")) {
        options.subtract = path_from_argument(*subtract);
    }
    options.memory_budget = memory_option(parsed);
    if (const auto folder = parsed.option("--temporary-folder")) {
        options.temporary_directory = path_from_argument(*folder);
    }
    const unsigned threads = threads_option(parsed);
    const DeviceChoice device_choice =
        parse_device(parsed.option("--device").value_or(std::string("cpu")));
    const std::vector<std::filesystem::path> frames = frame_list(parsed);

    const std::filesystem::path output = path_from_argument(parsed.positional[0]);
    const auto output_format = starbench::format_from_extension(output);
    if (!output_format || !starbench::format_keeps_header(*output_format)) {
        throw UsageError("cannot tell the format of the output " + path_text(output) +
                         " from its name; use .fits, .fit, .fts or .xisf");
    }
    for (const auto& frame : frames) {
        if (same_file(output, frame)) {
            throw UsageError("the output " + path_text(output) + " is one of the frames");
        }
    }
    if (options.subtract && same_file(output, *options.subtract)) {
        throw UsageError("the output " + path_text(output) + " would be written over the input " +
                         path_text(*options.subtract) + " of --subtract");
    }
    std::error_code error;
    if (!parsed.flag("--overwrite") && std::filesystem::exists(output, error)) {
        throw std::runtime_error(path_text(output) +
                                 ": the file exists already; use --overwrite to replace it");
    }

    // The device is opened before the frames are read, so that a missing device is reported at
    // once.
    std::optional<starbench::GpuDevice> device;
    if (device_choice.gpu) {
        device.emplace(open_device(device_choice));
    }

    ProgressPrinter progress("combine", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    if (device) {
        context.gpu.device = &*device;
    }
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::FrameCombination combined;
    try {
        combined = starbench::combine_frames(frames, options, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    starbench::save_image(combined.image, output);
    progress.finish();

    const starbench::FrameCombinationReport& report = combined.report;
    if (!report.device_note.empty()) {
        std::cerr << "starbench-cli: note: " << report.device_note << '\n';
    }
    const std::size_t channels = report.rejected_low.size();
    const std::uint64_t samples_per_channel =
        static_cast<std::uint64_t>(combined.image.plane_size()) * report.frames.size();
    std::string rejection(starbench::frame_rejection_identifier(report.rejection));
    if (report.rejection == starbench::FrameRejection::sigma_clipping ||
        report.rejection == starbench::FrameRejection::winsorised_sigma_clipping ||
        report.rejection == starbench::FrameRejection::robust_sigma_clipping) {
        rejection += " (low " + statistic_text(options.sigma_low) + ", high " +
                     statistic_text(options.sigma_high) + ")";
    } else if (report.rejection == starbench::FrameRejection::min_max) {
        rejection += " (low " + std::to_string(options.min_max_low) + ", high " +
                     std::to_string(options.min_max_high) + ")";
    } else if (report.rejection == starbench::FrameRejection::percentile_clipping) {
        rejection += " (low " + statistic_text(options.percentile_low) + ", high " +
                     statistic_text(options.percentile_high) + ")";
    }
    std::cout << "frames:         " << report.frames.size() << '\n'
              << "rejection:      " << rejection << '\n'
              << "normalisation:  "
              << starbench::frame_normalisation_identifier(report.normalisation) << '\n'
              << "strips:         " << report.strip_count << " of up to " << report.rows_per_strip
              << " rows\n";
    if (!report.device.empty()) {
        std::cout << "device:         " << report.device << ", " << report.device_rows << " of "
                  << combined.image.height() << " rows (the others on the CPU)";
        if (report.device_cpu_pixels > 0) {
            std::cout << ", " << report.device_cpu_pixels << " pixels of them on the CPU";
        }
        std::cout << '\n';
    }
    for (std::size_t c = 0; c < channels; ++c) {
        std::cout << "rejected:       " << (channels == 1 ? "" : channel_name(c, channels) + ": ")
                  << "low " << report.rejected_low[c] << " ("
                  << percent_text(report.rejected_low[c], samples_per_channel) << "), high "
                  << report.rejected_high[c] << " ("
                  << percent_text(report.rejected_high[c], samples_per_channel) << ")\n";
    }
    if (report.non_finite_samples > 0) {
        std::cout << "not finite:     " << report.non_finite_samples << " samples left out\n";
    }
    if (report.decoded_frames > 0) {
        std::cout << "decoded:        " << report.decoded_frames
                  << " frames in temporary storage\n";
    }
    std::cout << '\n';
    std::vector<std::vector<std::string>> rows{
        {"frame", "median", "noise", "scale", "rejected low", "rejected high", "file"}};
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const auto& frame = report.frames[i];
        rows.push_back({std::to_string(i + 1), values_text(frame.median), values_text(frame.noise),
                        values_text(frame.scale), std::to_string(frame.rejected_low),
                        std::to_string(frame.rejected_high), path_text(frame.path)});
    }
    write_table(std::cout, rows);
    print_warnings(report.warnings);
    return EXIT_SUCCESS;
}

/// The line of a report with the gain and read noise that sensor noise clipping used (the options
/// of the report); nothing with another rejection.
void print_sensor_model(const starbench::IntegrationOptions& options) {
    if (options.rejection != starbench::IntegrationRejection::sensor_noise_clipping) {
        return;
    }
    std::cout << "sensor model:   gain " << statistic_text(options.sensor_gain) << " e-/DN"
              << (options.sensor_gain_from_header ? " (EGAIN)" : "") << ", read noise "
              << statistic_text(options.sensor_read_noise) << " e-\n";
}

/// The line of a report about the area all frames cover, the frames named by their numbers in
/// the table.
void print_common_area(const starbench::CommonArea& area, bool cropped) {
    if (!area.found()) {
        return;
    }
    const starbench::PixelRectangle& r = area.rectangle;
    std::cout << "common area:    " << r.width << " x " << r.height << " pixels from " << r.x
              << ", " << r.y << " (" << statistic_text(100.0 * area.kept_share())
              << " % of the stack), " << area.required << " of " << area.frames
              << " frames at every pixel; " << (cropped ? "cropped to it" : "in the header");
    for (std::size_t i = 0; i < area.limiting.size(); ++i) {
        const starbench::LimitingFrame& frame = area.limiting[i];
        std::string sides;
        for (const auto& [on, name] :
             {std::pair{frame.left, "left"}, std::pair{frame.top, "top"},
              std::pair{frame.right, "right"}, std::pair{frame.bottom, "bottom"}}) {
            if (on) {
                sides += (sides.empty() ? "" : ", ") + std::string(name);
            }
        }
        std::cout << (i == 0 ? "; limited most by frame " : ", frame ") << frame.frame + 1 << " ("
                  << sides << ")";
    }
    std::cout << '\n';
}

/// The gain of the sensor: a number, or header for EGAIN of the frames.
void gain_option(const ParsedArguments& parsed, starbench::IntegrationOptions& options) {
    if (const auto text = parsed.option("--gain"); text && *text == "header") {
        options.sensor_gain_from_header = true;
        return;
    }
    options.sensor_gain = real_option(parsed, "--gain", options.sensor_gain);
}

/// A limit of the range rejection: a number, or off.
std::optional<double> range_option(const ParsedArguments& parsed, std::string_view name,
                                   std::optional<double> fallback) {
    const auto text = parsed.option(name);
    if (!text) {
        return fallback;
    }
    if (*text == "off") {
        return std::nullopt;
    }
    return real_option(parsed, name, 0.0);
}

/// The path of a rejection map beside the output: its name with the suffix.
std::filesystem::path map_path(const std::filesystem::path& output, std::string_view suffix) {
    std::filesystem::path path = output;
    path.replace_filename(output.stem().u8string() + std::u8string(suffix.begin(), suffix.end()) +
                          output.extension().u8string());
    return path;
}

int run_integrate(Arguments arguments) {
    const Command& command = *find_command("integrate");
    constexpr std::array<std::string_view, 41> value_options{"--list",
                                                             "--weight-overshoot",
                                                             "--overshoot-limit",
                                                             "--common-area-share",
                                                             "--cutoff",
                                                             "--fit-low",
                                                             "--fit-high",
                                                             "--esd-outliers",
                                                             "--esd-significance",
                                                             "--esd-low-relaxation",
                                                             "--combination",
                                                             "--normalisation",
                                                             "--rejection-normalisation",
                                                             "--scale",
                                                             "--weights",
                                                             "--weight-keyword",
                                                             "--weight-formula",
                                                             "--minimum-weight",
                                                             "--reference",
                                                             "--rejection",
                                                             "--sigma-low",
                                                             "--sigma-high",
                                                             "--min-max-low",
                                                             "--min-max-high",
                                                             "--percentile-low",
                                                             "--percentile-high",
                                                             "--gain",
                                                             "--read-noise",
                                                             "--scale-noise",
                                                             "--full-scale",
                                                             "--range-low",
                                                             "--range-high",
                                                             "--region",
                                                             "--memory",
                                                             "--threads",
                                                             "--temporary-folder",
                                                             "--local-normalisation",
                                                             "--device",
                                                             "--large-scale",
                                                             "--large-scale-layers",
                                                             "--large-scale-growth"};
    constexpr std::array<std::string_view, 11> flag_options{"--no-clip-low",
                                                            "--no-clip-high",
                                                            "--maps",
                                                            "--no-range-in-maps",
                                                            "--no-noise",
                                                            "--overwrite",
                                                            "--quiet",
                                                            "--no-local-rejection",
                                                            "--no-local-output",
                                                            "--local-fallback",
                                                            "--crop-to-common-area"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("integrate expects the output file and the frames");
    }

    const auto join = [](const std::vector<std::string_view>& names) {
        std::string text;
        for (std::size_t i = 0; i < names.size(); ++i) {
            text += (i == 0 ? "" : (i + 1 == names.size() ? " or " : ", ")) + std::string(names[i]);
        }
        return text;
    };
    starbench::IntegrationOptions options;
    options.combination = choice_option(parsed, "--combination", options.combination,
                                        &starbench::integration_combination_from,
                                        join(starbench::integration_combination_identifiers()));
    options.output_normalisation =
        choice_option(parsed, "--normalisation", options.output_normalisation,
                      &starbench::integration_normalisation_from,
                      join(starbench::integration_normalisation_identifiers()));
    options.rejection_normalisation =
        choice_option(parsed, "--rejection-normalisation", options.rejection_normalisation,
                      &starbench::integration_normalisation_from,
                      join(starbench::integration_normalisation_identifiers()));
    options.scale_estimator =
        choice_option(parsed, "--scale", options.scale_estimator, &starbench::scale_estimator_from,
                      join(starbench::scale_estimator_identifiers()));
    options.weighting = choice_option(parsed, "--weights", options.weighting,
                                      &starbench::integration_weighting_from,
                                      join(starbench::integration_weighting_identifiers()));
    if (const auto keyword = parsed.option("--weight-keyword")) {
        options.weight_keyword = *keyword;
    }
    if (const auto formula = parsed.option("--weight-formula")) {
        options.weight_formula = *formula;
    }
    options.minimum_weight = real_option(parsed, "--minimum-weight", options.minimum_weight);
    options.weight_overshoot = choice_option(parsed, "--weight-overshoot", options.weight_overshoot,
                                             &starbench::weight_overshoot_from,
                                             join(starbench::weight_overshoot_identifiers()));
    options.weight_overshoot_limit =
        real_option(parsed, "--overshoot-limit", options.weight_overshoot_limit);
    if (const auto reference = parsed.option("--reference")) {
        if (*reference == "best") {
            options.reference_highest_weight = true;
        } else {
            const std::size_t number = count_option(parsed, "--reference", 1);
            if (number == 0) {
                throw UsageError("--reference takes the number of a frame, from 1, or best");
            }
            options.reference_frame = number - 1;
        }
    }
    options.rejection = choice_option(parsed, "--rejection", options.rejection,
                                      &starbench::integration_rejection_from,
                                      join(starbench::integration_rejection_identifiers()));
    options.sigma_low = real_option(parsed, "--sigma-low", options.sigma_low);
    options.sigma_high = real_option(parsed, "--sigma-high", options.sigma_high);
    options.min_max_low = count_option(parsed, "--min-max-low", options.min_max_low);
    options.min_max_high = count_option(parsed, "--min-max-high", options.min_max_high);
    options.percentile_low = real_option(parsed, "--percentile-low", options.percentile_low);
    options.percentile_high = real_option(parsed, "--percentile-high", options.percentile_high);
    options.clip_low = !parsed.flag("--no-clip-low");
    options.clip_high = !parsed.flag("--no-clip-high");
    gain_option(parsed, options);
    options.sensor_read_noise = real_option(parsed, "--read-noise", options.sensor_read_noise);
    options.sensor_scale_noise = real_option(parsed, "--scale-noise", options.sensor_scale_noise);
    options.sensor_full_scale = real_option(parsed, "--full-scale", options.sensor_full_scale);
    options.winsorisation_cutoff = real_option(parsed, "--cutoff", options.winsorisation_cutoff);
    options.linear_fit_low = real_option(parsed, "--fit-low", options.linear_fit_low);
    options.linear_fit_high = real_option(parsed, "--fit-high", options.linear_fit_high);
    options.esd_outliers = real_option(parsed, "--esd-outliers", options.esd_outliers);
    options.esd_significance = real_option(parsed, "--esd-significance", options.esd_significance);
    options.esd_low_relaxation =
        real_option(parsed, "--esd-low-relaxation", options.esd_low_relaxation);
    if (const auto sides = parsed.option("--large-scale")) {
        if (*sides != "low" && *sides != "high" && *sides != "both") {
            throw UsageError("--large-scale expects low, high or both, not " + *sides);
        }
        options.large_scale_low = *sides != "high";
        options.large_scale_high = *sides != "low";
    }
    // A pair low,high, or one number for both.
    const auto pair_option = [&](const char* name, std::size_t& low, std::size_t& high) {
        const auto text = parsed.option(name);
        if (!text) {
            return;
        }
        const std::size_t comma = text->find(',');
        const auto number = [&](const std::string& part) {
            std::size_t value = 0;
            const auto [end, error] =
                std::from_chars(part.data(), part.data() + part.size(), value);
            if (part.empty() || error != std::errc() || end != part.data() + part.size()) {
                throw UsageError(std::string(name) + " expects whole numbers, not " + *text);
            }
            return value;
        };
        low = number(text->substr(0, comma));
        high = comma == std::string::npos ? low : number(text->substr(comma + 1));
    };
    pair_option("--large-scale-layers", options.large_scale_low_layers,
                options.large_scale_high_layers);
    pair_option("--large-scale-growth", options.large_scale_low_growth,
                options.large_scale_high_growth);
    const auto range_low = range_option(parsed, "--range-low", options.range_low_limit);
    options.range_low = range_low.has_value();
    options.range_low_limit = range_low.value_or(options.range_low_limit);
    const auto range_high = range_option(parsed, "--range-high", std::nullopt);
    options.range_high = range_high.has_value();
    options.range_high_limit = range_high.value_or(options.range_high_limit);
    options.rejection_maps = parsed.flag("--maps");
    options.map_range_rejection = !parsed.flag("--no-range-in-maps");
    options.evaluate_noise = !parsed.flag("--no-noise");
    options.common_area_share =
        real_option(parsed, "--common-area-share", options.common_area_share);
    options.crop_to_common_area = parsed.flag("--crop-to-common-area");
    if (const auto region = parsed.option("--region")) {
        const auto values = region_values("--region", *region);
        options.region = starbench::IntegrationRegion{values[0], values[1], values[2], values[3]};
    }
    options.memory_budget = memory_option(parsed);
    if (const auto folder = parsed.option("--temporary-folder")) {
        options.temporary_directory = path_from_argument(*folder);
    }
    const unsigned threads = threads_option(parsed);
    const DeviceChoice device_choice =
        parse_device(parsed.option("--device").value_or(std::string("cpu")));
    const std::vector<std::filesystem::path> frames = frame_list(parsed);
    options.local_rejection = !parsed.flag("--no-local-rejection");
    options.local_output = !parsed.flag("--no-local-output");
    options.local_fallback = parsed.flag("--local-fallback");
    if (const auto folder = parsed.option("--local-normalisation")) {
        options.local_normalisation =
            starbench::find_local_normalisation(frames, path_from_argument(*folder));
    } else if (options.output_normalisation == starbench::IntegrationNormalisation::local ||
               options.rejection_normalisation == starbench::IntegrationNormalisation::local) {
        options.local_normalisation = starbench::find_local_normalisation(frames);
    }

    const std::filesystem::path output = path_from_argument(parsed.positional[0]);
    const auto output_format = starbench::format_from_extension(output);
    if (!output_format || !starbench::format_keeps_header(*output_format)) {
        throw UsageError("cannot tell the format of the output " + path_text(output) +
                         " from its name; use .fits, .fit, .fts or .xisf");
    }
    std::vector<std::filesystem::path> outputs{output};
    if (options.rejection_maps) {
        outputs.push_back(map_path(output, "_rejection_low"));
        outputs.push_back(map_path(output, "_rejection_high"));
    }
    for (const auto& written : outputs) {
        for (const auto& frame : frames) {
            if (same_file(written, frame)) {
                throw UsageError("the output " + path_text(written) + " is one of the frames");
            }
        }
        std::error_code error;
        if (!parsed.flag("--overwrite") && std::filesystem::exists(written, error)) {
            throw std::runtime_error(path_text(written) +
                                     ": the file exists already; use --overwrite to replace it");
        }
    }

    // The device is opened before the frames are read, so that a missing device is reported at
    // once.
    std::optional<starbench::GpuDevice> device;
    if (device_choice.gpu) {
        device.emplace(open_device(device_choice));
    }

    ProgressPrinter progress("integrate", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    if (device) {
        context.gpu.device = &*device;
    }
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    // A caution (such as noise measured on resampled frames) goes with the warnings.
    std::vector<std::string> cautions;
    context.cautions = [&cautions](std::string_view message) { cautions.emplace_back(message); };
    starbench::Integration integration;
    try {
        integration = starbench::integrate_frames(frames, options, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    starbench::save_image(integration.image, output);
    if (integration.low_rejection_map) {
        starbench::save_image(*integration.low_rejection_map, outputs[1]);
        starbench::save_image(*integration.high_rejection_map, outputs[2]);
    }
    progress.finish();

    for (std::string& caution : cautions) {
        integration.report.warnings.push_back(std::move(caution));
    }
    const starbench::IntegrationReport& report = integration.report;
    if (!report.device_note.empty()) {
        std::cerr << "starbench-cli: note: " << report.device_note << '\n';
    }
    const std::size_t channels = report.rejected_low.size();
    const std::uint64_t samples_per_channel =
        static_cast<std::uint64_t>(integration.image.plane_size()) * report.included;
    std::string weights(starbench::identifier(options.weighting));
    if (options.weighting == starbench::IntegrationWeighting::keyword) {
        weights += " (" + options.weight_keyword + ")";
    }
    weights += overshoot_text(options);
    std::string rejection(starbench::identifier(options.rejection));
    if (options.rejection == starbench::IntegrationRejection::min_max) {
        rejection += " (low " + std::to_string(options.min_max_low) + ", high " +
                     std::to_string(options.min_max_high) + ")";
    } else if (options.rejection == starbench::IntegrationRejection::percentile_clipping) {
        rejection += " (low " + statistic_text(options.percentile_low) + ", high " +
                     statistic_text(options.percentile_high) + ")";
    } else if (options.rejection != starbench::IntegrationRejection::none) {
        rejection += " (low " + statistic_text(options.sigma_low) + ", high " +
                     statistic_text(options.sigma_high) + ")";
    }
    std::cout << "frames:         " << report.included << " of " << report.frames.size()
              << " combined\n"
              << "reference:      " << report.reference + 1 << " ("
              << path_text(report.frames[report.reference].path.filename()) << ")\n"
              << "combination:    " << starbench::identifier(options.combination) << '\n'
              << "normalisation:  " << starbench::identifier(options.output_normalisation)
              << ", rejection " << starbench::identifier(options.rejection_normalisation)
              << ", scale " << starbench::identifier(options.scale_estimator) << '\n'
              << "weights:        " << weights << '\n'
              << "rejection:      " << rejection << '\n';
    if (report.local_rejection || report.local_output) {
        std::cout << "local:          "
                  << (report.local_rejection && report.local_output
                          ? "rejection and result"
                          : (report.local_rejection ? "rejection" : "result"))
                  << ", reference " << report.local_reference << '\n';
    }
    std::cout << "strips:         " << report.strip_count << " of up to " << report.rows_per_strip
              << " rows\n";
    if (!report.device.empty()) {
        std::cout << "device:         " << report.device << ", " << report.device_rows << " of "
                  << report.region.height << " rows (the others on the CPU)";
        if (report.device_cpu_pixels > 0) {
            std::cout << ", " << report.device_cpu_pixels << " pixels of them on the CPU";
        }
        std::cout << '\n';
    }
    for (std::size_t c = 0; c < channels; ++c) {
        std::cout << "rejected:       " << (channels == 1 ? "" : channel_name(c, channels) + ": ")
                  << "low " << report.rejected_low[c] << " ("
                  << percent_text(report.rejected_low[c], samples_per_channel) << "), high "
                  << report.rejected_high[c] << " ("
                  << percent_text(report.rejected_high[c], samples_per_channel) << "), range "
                  << report.range_low[c] + report.range_high[c] << ", all rejected "
                  << report.all_rejected_pixels[c] << " pixels\n";
    }
    for (std::size_t c = 0; c < report.noise.size(); ++c) {
        std::cout << "noise:          " << (channels == 1 ? "" : channel_name(c, channels) + ": ")
                  << statistic_text(report.noise[c]) << " (measured on the result "
                  << statistic_text(report.measured_noise[c]) << "), reduction "
                  << statistic_text(report.noise_reduction[c]) << " against the reference\n";
    }
    if (report.non_finite_samples > 0) {
        std::cout << "not finite:     " << report.non_finite_samples << " samples left out\n";
    }
    if (report.decoded_frames > 0) {
        std::cout << "decoded:        " << report.decoded_frames
                  << " frames, whose rows cannot be read directly\n";
    }
    print_sensor_model(report.options);
    print_common_area(report.common_area, report.cropped_to_common_area);
    std::cout << '\n';
    // The PSF signal weight and ratio where a frame has them (from its keywords, or measured).
    const bool psf = std::any_of(report.frames.begin(), report.frames.end(), [](const auto& frame) {
        return !frame.psf_signal_weight.empty();
    });
    std::vector<std::vector<std::string>> rows{
        {"frame", "location", "scale", "noise", "weight", "rejected low", "rejected high", "file"}};
    if (psf) {
        rows.front().insert(rows.front().begin() + 5, {"PSF signal", "PSF SNR"});
    }
    // Sensor noise clipping: the noise measured on each frame over the model's at its median.
    const bool excess = std::any_of(report.frames.begin(), report.frames.end(),
                                    [](const auto& frame) { return !frame.sensor_excess.empty(); });
    if (excess) {
        rows.front().insert(rows.front().end() - 3, "noise excess");
    }
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const auto& frame = report.frames[i];
        std::uint64_t low = 0;
        std::uint64_t high = 0;
        for (std::size_t c = 0; c < channels; ++c) {
            low += frame.rejected_low[c];
            high += frame.rejected_high[c];
        }
        rows.push_back({std::to_string(i + 1) + (i == report.reference ? "*" : "") +
                            (frame.included ? ""
                                            : (frame.invalid_local_normalisation ? " (invalid)"
                                                                                 : " (left out)")),
                        values_text(frame.location), values_text(frame.scale),
                        values_text(frame.noise), values_text(frame.weight), std::to_string(low),
                        std::to_string(high), path_text(frame.path)});
        if (psf) {
            const bool has = !frame.psf_signal_weight.empty();
            rows.back().insert(rows.back().begin() + 5,
                               {has ? values_text(frame.psf_signal_weight) : std::string("-"),
                                has ? values_text(frame.psf_snr) : std::string("-")});
        }
        if (excess) {
            rows.back().insert(rows.back().end() - 3, frame.sensor_excess.empty()
                                                          ? std::string("-")
                                                          : values_text(frame.sensor_excess));
        }
    }
    write_table(std::cout, rows);
    print_warnings(report.warnings);
    return EXIT_SUCCESS;
}

/// Where a GPU device combined rows of the integration within a command (the first result of
/// drizzle, the reference of normalise).
template <typename Report> std::string device_text(const Report& report) {
    std::string text = report.device + ", " + std::to_string(report.device_rows) + " of " +
                       std::to_string(report.reference_height) + " rows (the others on the CPU)";
    if (report.device_cpu_pixels > 0) {
        text += ", " + std::to_string(report.device_cpu_pixels) + " pixels of them on the CPU";
    }
    return text;
}

/// Notes why the device asked for did not do all of that integration; reason says why there is
/// none, where the command made none.
template <typename Report>
void print_device_note(const Report& report, bool integrated, std::string_view reason) {
    if (!integrated) {
        std::cerr << "starbench-cli: note: nothing ran on the GPU device: " << reason << '\n';
    } else if (!report.device_note.empty()) {
        std::cerr << "starbench-cli: note: " << report.device_note << '\n';
    }
}

int run_normalise(Arguments arguments) {
    const Command& command = *find_command("normalise");
    constexpr std::array<std::string_view, 25> value_options{"--list",
                                                             "--scale",
                                                             "--best-by",
                                                             "--samples-per-scale",
                                                             "--frame-threshold",
                                                             "--reference-threshold",
                                                             "--lowest",
                                                             "--highest",
                                                             "--hot-pixel-radius",
                                                             "--fill-spacing",
                                                             "--faintest-snr",
                                                             "--rejection-limit",
                                                             "--growth",
                                                             "--most-stars",
                                                             "--saturation",
                                                             "--least-stars",
                                                             "--unmeasured",
                                                             "--reference",
                                                             "--reference-frames",
                                                             "--write-reference",
                                                             "--suffix",
                                                             "--memory",
                                                             "--temporary-folder",
                                                             "--threads",
                                                             "--device"};
    constexpr std::array<std::string_view, 6> flag_options{
        "--no-brightness",     "--no-outlier-rejection",
        "--normalised-frames", "--no-truncate",
        "--overwrite",         "--quiet"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("normalise expects the output folder and the frames");
    }
    const auto join = [](const std::vector<std::string_view>& names) {
        std::string text;
        for (std::size_t i = 0; i < names.size(); ++i) {
            text += (i == 0 ? "" : (i + 1 == names.size() ? " or " : ", ")) + std::string(names[i]);
        }
        return text;
    };
    starbench::LocalNormalisationOptions options;
    options.scale = real_option(parsed, "--scale", options.scale);
    options.samples_per_scale =
        count_option(parsed, "--samples-per-scale", options.samples_per_scale);
    options.match_brightness = !parsed.flag("--no-brightness");
    options.outlier_rejection = !parsed.flag("--no-outlier-rejection");
    options.frame_threshold = real_option(parsed, "--frame-threshold", options.frame_threshold);
    options.reference_threshold =
        real_option(parsed, "--reference-threshold", options.reference_threshold);
    options.lowest_usable = real_option(parsed, "--lowest", options.lowest_usable);
    options.highest_usable = real_option(parsed, "--highest", options.highest_usable);
    options.hot_pixel_radius = count_option(parsed, "--hot-pixel-radius", options.hot_pixel_radius);
    options.fill_spacing = count_option(parsed, "--fill-spacing", options.fill_spacing);
    options.faintest_star_snr = real_option(parsed, "--faintest-snr", options.faintest_star_snr);
    options.rejection_limit = real_option(parsed, "--rejection-limit", options.rejection_limit);
    options.stars.growth = real_option(parsed, "--growth", options.stars.growth);
    options.stars.most_stars = count_option(parsed, "--most-stars", options.stars.most_stars);
    options.stars.saturation_level =
        real_option(parsed, "--saturation", options.stars.saturation_level);
    options.least_stars = count_option(parsed, "--least-stars", options.least_stars);
    options.unmeasured_scale = choice_option(parsed, "--unmeasured", options.unmeasured_scale,
                                             &starbench::unmeasured_scale_from,
                                             join(starbench::unmeasured_scale_identifiers()));
    if (const auto reference = parsed.option("--reference")) {
        const auto kind = starbench::normalisation_reference_from(*reference);
        if (kind && *kind != starbench::NormalisationReference::file) {
            options.reference = *kind;
        } else {
            options.reference = starbench::NormalisationReference::file;
            options.reference_file = path_from_argument(*reference);
        }
    }
    options.reference_frames = count_option(parsed, "--reference-frames", options.reference_frames);
    options.reference_criterion = choice_option(parsed, "--best-by", options.reference_criterion,
                                                &starbench::reference_criterion_from,
                                                join(starbench::reference_criterion_identifiers()));
    if (const auto written = parsed.option("--write-reference")) {
        options.reference_output = path_from_argument(*written);
        const auto format = starbench::format_from_extension(options.reference_output);
        if (!format || !starbench::format_keeps_header(*format)) {
            throw UsageError("cannot tell the format of " + path_text(options.reference_output) +
                             " from its name; use .fits, .fit, .fts or .xisf");
        }
    }
    options.write_normalised_frames = parsed.flag("--normalised-frames");
    if (const auto suffix = parsed.option("--suffix")) {
        options.normalised_suffix = *suffix;
    }
    options.truncate = !parsed.flag("--no-truncate");
    options.overwrite = parsed.flag("--overwrite");
    options.memory_budget =
        memory_option(parsed, starbench::default_local_normalisation_memory_budget());
    if (const auto folder = parsed.option("--temporary-folder")) {
        options.temporary_directory = path_from_argument(*folder);
    }
    const unsigned threads = threads_option(parsed);
    const DeviceChoice device_choice =
        parse_device(parsed.option("--device").value_or(std::string("cpu")));
    options.output_directory = path_from_argument(parsed.positional[0]);
    const std::vector<std::filesystem::path> frames = frame_list(parsed);

    // The device is opened before the frames are read, so that a missing device is reported at
    // once.
    std::optional<starbench::GpuDevice> device;
    if (device_choice.gpu) {
        device.emplace(open_device(device_choice));
    }

    ProgressPrinter progress("normalise", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    if (device) {
        context.gpu.device = &*device;
    }
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::LocalNormalisationReport report;
    try {
        report = starbench::compute_local_normalisation(frames, options, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    progress.finish();
    if (device) {
        print_device_note(report,
                          options.reference == starbench::NormalisationReference::best_frames,
                          "the reference is not combined from frames");
    }

    std::cout << "reference:  " << report.reference;
    if (!report.reference_file.empty()) {
        std::cout << " (" << path_text(report.reference_file) << ")";
    }
    std::cout << '\n';
    if (!report.device.empty()) {
        std::cout << "device:     " << device_text(report) << '\n';
    }
    std::cout << "scale:      " << report.scale << " pixels, " << report.columns << " x "
              << report.rows << " nodes\n";
    if (options.match_brightness) {
        std::cout << "stars:      " << report.reference_stars << " of the reference\n";
    }
    std::cout << '\n';
    std::vector<std::vector<std::string>> rows{
        {"frame", "weight", "scale", "across", "aperture", "stars", "offsets", "outliers", "file"}};
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const starbench::NormalisedFrame& frame = report.frames[i];
        if (frame.status == starbench::NormalisationStatus::failed) {
            continue;
        }
        std::string across;
        std::string aperture;
        std::string stars;
        std::string offsets;
        std::string outliers;
        for (std::size_t c = 0; c < frame.brightness.size(); ++c) {
            const std::string separator = c == 0 ? "" : ", ";
            across += separator + fixed_text(100.0 * frame.brightness_change[c], 2) + "%";
            // The aperture correction measured, and whether k holds it: "x" where it does.
            const bool measured =
                c < frame.aperture_correction.size() && std::isfinite(frame.aperture_correction[c]);
            aperture += separator + (!measured ? std::string("-")
                                               : (frame.aperture_corrected[c] ? "x " : "(") +
                                                     fixed_text(frame.aperture_correction[c], 4) +
                                                     (frame.aperture_corrected[c] ? "" : ")"));
            stars += separator + std::to_string(frame.stars[c]);
            offsets += separator + statistic_text(frame.offset_low[c]) + " to " +
                       statistic_text(frame.offset_high[c]);
            outliers += separator + fixed_text(100.0 * frame.outliers[c], 2) + "%";
        }
        const bool in_reference =
            std::find(report.reference_frames.begin(), report.reference_frames.end(), i) !=
            report.reference_frames.end();
        rows.push_back(
            {std::to_string(i + 1) + (in_reference ? " *" : "") +
                 (frame.status == starbench::NormalisationStatus::invalid ? " (invalid)" : ""),
             std::isnan(frame.weight) ? "-" : fixed_text(frame.weight, 3),
             values_text(frame.brightness), across, aperture, stars, offsets, outliers,
             path_text(frame.data_file)});
    }
    if (rows.size() > 1) {
        write_table(std::cout, rows);
    }
    for (const starbench::NormalisedFrame& frame : report.frames) {
        if (frame.status == starbench::NormalisationStatus::failed) {
            std::cout << "failed       " << path_text(frame.path) << ": " << frame.message << '\n';
        } else if (frame.status == starbench::NormalisationStatus::invalid) {
            std::cout << "invalid      " << path_text(frame.path) << ": " << frame.message << '\n';
        }
    }
    std::cout << report.normalised << " of " << report.frames.size() << " frames normalised\n";
    print_warnings(report.warnings);
    for (const starbench::NormalisedFrame& frame : report.frames) {
        print_warnings(frame.warnings);
    }
    if (report.normalised != report.frames.size()) {
        std::cerr << "starbench-cli: " << report.frames.size() - report.normalised << " of "
                  << report.frames.size() << " frames were not normalised\n";
        return exit_some_frames_failed;
    }
    return EXIT_SUCCESS;
}

int run_drizzle(Arguments arguments) {
    const Command& command = *find_command("drizzle");
    constexpr std::array<std::string_view, 38> value_options{"--scale",
                                                             "--drop-shrink",
                                                             "--kernel",
                                                             "--weight-overshoot",
                                                             "--overshoot-limit",
                                                             "--normalisation",
                                                             "--rejection-normalisation",
                                                             "--scale-estimator",
                                                             "--weights",
                                                             "--weight-keyword",
                                                             "--weight-formula",
                                                             "--minimum-weight",
                                                             "--rejection",
                                                             "--sigma-low",
                                                             "--sigma-high",
                                                             "--min-max-low",
                                                             "--min-max-high",
                                                             "--percentile-low",
                                                             "--percentile-high",
                                                             "--gain",
                                                             "--read-noise",
                                                             "--scale-noise",
                                                             "--full-scale",
                                                             "--range-low",
                                                             "--range-high",
                                                             "--tolerance",
                                                             "--memory",
                                                             "--threads",
                                                             "--temporary-folder",
                                                             "--common-area-share",
                                                             "--reference",
                                                             "--cutoff",
                                                             "--fit-low",
                                                             "--fit-high",
                                                             "--esd-outliers",
                                                             "--esd-significance",
                                                             "--esd-low-relaxation",
                                                             "--device"};
    constexpr std::array<std::string_view, 7> flag_options{
        "--no-clip-low", "--no-clip-high",       "--no-grow", "--no-weight-map", "--overwrite",
        "--quiet",       "--crop-to-common-area"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.size() != 2) {
        throw UsageError("drizzle expects the output file and the registration record");
    }

    const auto join = [](const std::vector<std::string_view>& names) {
        std::string text;
        for (std::size_t i = 0; i < names.size(); ++i) {
            text += (i == 0 ? "" : (i + 1 == names.size() ? " or " : ", ")) + std::string(names[i]);
        }
        return text;
    };
    starbench::DrizzleOptions options;
    options.scale = real_option(parsed, "--scale", options.scale);
    options.drop_shrink = real_option(parsed, "--drop-shrink", options.drop_shrink);
    options.kernel =
        choice_option(parsed, "--kernel", options.kernel, &starbench::drizzle_kernel_from,
                      join(starbench::drizzle_kernel_identifiers()));
    options.rejection_tolerance = real_option(parsed, "--tolerance", options.rejection_tolerance);
    options.grow_rejection = !parsed.flag("--no-grow");
    options.weight_map = !parsed.flag("--no-weight-map");
    options.integration.common_area_share =
        real_option(parsed, "--common-area-share", options.integration.common_area_share);
    options.integration.crop_to_common_area = parsed.flag("--crop-to-common-area");
    starbench::IntegrationOptions& integration = options.integration;
    integration.output_normalisation =
        choice_option(parsed, "--normalisation", integration.output_normalisation,
                      &starbench::integration_normalisation_from,
                      join(starbench::integration_normalisation_identifiers()));
    integration.rejection_normalisation =
        choice_option(parsed, "--rejection-normalisation", integration.rejection_normalisation,
                      &starbench::integration_normalisation_from,
                      join(starbench::integration_normalisation_identifiers()));
    integration.scale_estimator = choice_option(
        parsed, "--scale-estimator", integration.scale_estimator, &starbench::scale_estimator_from,
        join(starbench::scale_estimator_identifiers()));
    if (const auto reference = parsed.option("--reference")) {
        if (*reference != "record" && *reference != "best") {
            throw UsageError("unknown value '" + *reference +
                             "' of --reference (use record or best)");
        }
        integration.reference_highest_weight = *reference == "best";
    }
    integration.weighting = choice_option(parsed, "--weights", integration.weighting,
                                          &starbench::integration_weighting_from,
                                          join(starbench::integration_weighting_identifiers()));
    if (const auto keyword = parsed.option("--weight-keyword")) {
        integration.weight_keyword = *keyword;
    }
    if (const auto formula = parsed.option("--weight-formula")) {
        integration.weight_formula = *formula;
    }
    integration.minimum_weight =
        real_option(parsed, "--minimum-weight", integration.minimum_weight);
    integration.weight_overshoot = choice_option(
        parsed, "--weight-overshoot", integration.weight_overshoot,
        &starbench::weight_overshoot_from, join(starbench::weight_overshoot_identifiers()));
    integration.weight_overshoot_limit =
        real_option(parsed, "--overshoot-limit", integration.weight_overshoot_limit);
    integration.rejection = choice_option(parsed, "--rejection", integration.rejection,
                                          &starbench::integration_rejection_from,
                                          join(starbench::integration_rejection_identifiers()));
    integration.sigma_low = real_option(parsed, "--sigma-low", integration.sigma_low);
    integration.sigma_high = real_option(parsed, "--sigma-high", integration.sigma_high);
    integration.min_max_low = count_option(parsed, "--min-max-low", integration.min_max_low);
    integration.min_max_high = count_option(parsed, "--min-max-high", integration.min_max_high);
    integration.percentile_low =
        real_option(parsed, "--percentile-low", integration.percentile_low);
    integration.percentile_high =
        real_option(parsed, "--percentile-high", integration.percentile_high);
    integration.winsorisation_cutoff =
        real_option(parsed, "--cutoff", integration.winsorisation_cutoff);
    integration.linear_fit_low = real_option(parsed, "--fit-low", integration.linear_fit_low);
    integration.linear_fit_high = real_option(parsed, "--fit-high", integration.linear_fit_high);
    integration.esd_outliers = real_option(parsed, "--esd-outliers", integration.esd_outliers);
    integration.esd_significance =
        real_option(parsed, "--esd-significance", integration.esd_significance);
    integration.esd_low_relaxation =
        real_option(parsed, "--esd-low-relaxation", integration.esd_low_relaxation);
    integration.clip_low = !parsed.flag("--no-clip-low");
    integration.clip_high = !parsed.flag("--no-clip-high");
    gain_option(parsed, integration);
    integration.sensor_read_noise =
        real_option(parsed, "--read-noise", integration.sensor_read_noise);
    integration.sensor_scale_noise =
        real_option(parsed, "--scale-noise", integration.sensor_scale_noise);
    integration.sensor_full_scale =
        real_option(parsed, "--full-scale", integration.sensor_full_scale);
    const auto range_low = range_option(parsed, "--range-low", integration.range_low_limit);
    integration.range_low = range_low.has_value();
    integration.range_low_limit = range_low.value_or(integration.range_low_limit);
    const auto range_high = range_option(parsed, "--range-high", std::nullopt);
    integration.range_high = range_high.has_value();
    integration.range_high_limit = range_high.value_or(integration.range_high_limit);
    integration.memory_budget = memory_option(parsed);
    if (const auto folder = parsed.option("--temporary-folder")) {
        integration.temporary_directory = path_from_argument(*folder);
    }
    const unsigned threads = threads_option(parsed);
    const DeviceChoice device_choice =
        parse_device(parsed.option("--device").value_or(std::string("cpu")));

    const std::filesystem::path output = path_from_argument(parsed.positional[0]);
    const std::filesystem::path record_file = path_from_argument(parsed.positional[1]);
    const auto output_format = starbench::format_from_extension(output);
    if (!output_format || !starbench::format_keeps_header(*output_format)) {
        throw UsageError("cannot tell the format of the output " + path_text(output) +
                         " from its name; use .fits, .fit, .fts or .xisf");
    }
    std::vector<std::filesystem::path> outputs{output};
    if (options.weight_map) {
        outputs.push_back(map_path(output, "_weights"));
    }
    const starbench::RegistrationRecord record = starbench::read_registration_record(record_file);
    for (const auto& written : outputs) {
        if (same_file(written, record_file)) {
            throw UsageError("the output " + path_text(written) + " is the record");
        }
        for (const auto& frame : record.frames) {
            const auto path =
                starbench::find_recorded_frame(frame.input, record_file.parent_path());
            if (!path.empty() && same_file(written, path)) {
                throw UsageError("the output " + path_text(written) + " is one of the frames");
            }
        }
        std::error_code error;
        if (!parsed.flag("--overwrite") && std::filesystem::exists(written, error)) {
            throw std::runtime_error(path_text(written) +
                                     ": the file exists already; use --overwrite to replace it");
        }
    }

    // The device is opened before the frames are read, so that a missing device is reported at
    // once.
    std::optional<starbench::GpuDevice> device;
    if (device_choice.gpu) {
        device.emplace(open_device(device_choice));
    }

    ProgressPrinter progress("drizzle", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    if (device) {
        context.gpu.device = &*device;
    }
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::Drizzle drizzle;
    try {
        drizzle = starbench::drizzle_frames(record, record_file.parent_path(), options, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    starbench::save_image(drizzle.image, output);
    if (drizzle.weight_map) {
        starbench::save_image(*drizzle.weight_map, outputs[1]);
    }
    progress.finish();

    const starbench::DrizzleReport& report = drizzle.report;
    if (device) {
        print_device_note(report, report.first_pass, "no integration is made for the rejection");
    }
    const std::size_t channels = report.channels;
    std::uint64_t samples = 0;
    for (const auto& frame : report.frames) {
        samples += frame.included ? frame.dropped_samples : 0;
    }
    std::cout << "frames:         " << report.included << " of " << report.frames.size()
              << " drizzled" << (report.colour_mosaic ? " from colour mosaics" : "") << '\n'
              << "reference:      "
              << (report.reference_image.empty() ? path_text(report.reference_path)
                                                 : report.reference_image + " (open image)")
              << '\n'
              << "output:         " << report.width << " x " << report.height << " pixels, scale "
              << statistic_text(options.scale) << ", drop shrink "
              << statistic_text(options.drop_shrink) << ", kernel "
              << starbench::identifier(options.kernel) << '\n'
              << "normalisation:  " << starbench::identifier(integration.output_normalisation)
              << ", rejection " << starbench::identifier(integration.rejection_normalisation)
              << ", scale " << starbench::identifier(integration.scale_estimator) << '\n'
              << "weights:        " << starbench::identifier(integration.weighting)
              << overshoot_text(integration) << '\n'
              << "rejection:      " << starbench::identifier(integration.rejection)
              << (report.first_pass ? ", tolerance " + statistic_text(options.rejection_tolerance) +
                                          (std::isfinite(report.rejection_fwhm)
                                               ? ", stars of FWHM " +
                                                     statistic_text(report.rejection_fwhm) + " px"
                                               : std::string())
                                    : std::string(" (not applied)"))
              << '\n';
    if (report.first_pass) {
        print_sensor_model(report.options.integration);
    }
    if (!report.device.empty()) {
        std::cout << "device:         " << device_text(report) << '\n';
    }
    for (std::size_t c = 0; c < channels; ++c) {
        const std::string name = channels == 1 ? "" : channel_name(c, channels) + ": ";
        std::cout << "rejected:       " << name << "low " << report.rejected_low[c] << ", high "
                  << report.rejected_high[c] << '\n'
                  << "empty:          " << name << report.empty_pixels[c] << " pixels ("
                  << statistic_text(100.0 * report.empty_share[c]) << " %), median weight "
                  << statistic_text(report.median_weight[c]) << '\n';
    }
    std::cout << "samples:        " << samples << " dropped onto the grid\n";
    print_common_area(report.common_area, report.cropped_to_common_area);
    std::cout << '\n';
    std::vector<std::vector<std::string>> rows{
        {"frame", "location", "scale", "noise", "weight", "rejected low", "rejected high", "file"}};
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const auto& frame = report.frames[i];
        std::uint64_t low = 0;
        std::uint64_t high = 0;
        for (std::size_t c = 0; c < frame.rejected_low.size(); ++c) {
            low += frame.rejected_low[c];
            high += frame.rejected_high[c];
        }
        const std::string file = path_text(frame.path.empty() ? frame.recorded : frame.path) +
                                 (frame.included ? std::string() : ": " + frame.reason);
        rows.push_back({std::to_string(i + 1) + (frame.is_reference ? "*" : "") +
                            (frame.included ? "" : " (left out)"),
                        values_text(frame.location), values_text(frame.scale),
                        values_text(frame.noise), values_text(frame.weight), std::to_string(low),
                        std::to_string(high), file});
    }
    write_table(std::cout, rows);
    print_warnings(report.warnings);
    return EXIT_SUCCESS;
}

/// The cosmetic correction within a calibration from the --cosmetic... options; nothing without
/// any of them. dark is the master dark of --dark.
std::optional<starbench::CosmeticCorrectionOptions>
cosmetic_in_calibration(const ParsedArguments& parsed,
                        const std::optional<std::filesystem::path>& dark) {
    constexpr std::array<std::string_view, 12> values{
        "--cosmetic-dark-hot-sigma",  "--cosmetic-dark-cold-sigma", "--cosmetic-dark-hot-share",
        "--cosmetic-dark-cold-share", "--cosmetic-dark-hot-level",  "--cosmetic-dark-column-sigma",
        "--cosmetic-defect-map",      "--cosmetic-defect-list",     "--cosmetic-hot-sigma",
        "--cosmetic-cold-sigma",      "--cosmetic-star-fwhm",       "--cosmetic-neighbours"};
    const bool asked =
        parsed.flag("--cosmetic") || parsed.flag("--cosmetic-dark") ||
        parsed.flag("--cosmetic-no-detect") || parsed.flag("--cosmetic-no-cfa-star-test") ||
        parsed.flag("--cosmetic-no-series") ||
        std::any_of(values.begin(), values.end(),
                    [&](std::string_view name) { return parsed.option(name).has_value(); });
    if (!asked) {
        return std::nullopt;
    }
    starbench::CosmeticCorrectionOptions options;
    if (parsed.flag("--cosmetic-dark")) {
        if (!dark) {
            throw UsageError("--cosmetic-dark takes the defects of the master dark: give --dark");
        }
        options.master_dark = dark;
    }
    const bool dark_limits =
        std::any_of(values.begin(), values.begin() + 6,
                    [&](std::string_view name) { return parsed.option(name).has_value(); });
    if (dark_limits && !options.master_dark) {
        throw UsageError("the --cosmetic-dark-... limits need --cosmetic-dark");
    }
    auto& limits = options.dark;
    limits.hot_sigma = real_option(parsed, "--cosmetic-dark-hot-sigma", limits.hot_sigma);
    limits.cold_sigma = real_option(parsed, "--cosmetic-dark-cold-sigma", limits.cold_sigma);
    limits.hot_share = real_option(parsed, "--cosmetic-dark-hot-share", limits.hot_share);
    limits.cold_share = real_option(parsed, "--cosmetic-dark-cold-share", limits.cold_share);
    limits.column_sigma = real_option(parsed, "--cosmetic-dark-column-sigma", limits.column_sigma);
    if (parsed.option("--cosmetic-dark-hot-level")) {
        options.dark_hot_level = real_option(parsed, "--cosmetic-dark-hot-level", 0.0);
    }
    if (const auto map = parsed.option("--cosmetic-defect-map")) {
        options.defect_map = path_from_argument(*map);
    }
    if (const auto list = parsed.option("--cosmetic-defect-list")) {
        options.defect_list = path_from_argument(*list);
    }
    options.detect = !parsed.flag("--cosmetic-no-detect");
    options.series = !parsed.flag("--cosmetic-no-series");
    auto& detection = options.detection;
    detection.hot_sigma = real_option(parsed, "--cosmetic-hot-sigma", detection.hot_sigma);
    detection.cold_sigma = real_option(parsed, "--cosmetic-cold-sigma", detection.cold_sigma);
    detection.star_fwhm = star_fwhm_option(parsed, "--cosmetic-star-fwhm", detection.star_fwhm);
    detection.cfa_star_test = !parsed.flag("--cosmetic-no-cfa-star-test");
    if (!options.detect && !options.series &&
        (parsed.option("--cosmetic-hot-sigma") || parsed.option("--cosmetic-cold-sigma") ||
         parsed.flag("--cosmetic-no-cfa-star-test"))) {
        throw UsageError("--cosmetic-hot-sigma, --cosmetic-cold-sigma and "
                         "--cosmetic-no-cfa-star-test need detection or the series (without "
                         "both --cosmetic-no-detect and --cosmetic-no-series)");
    }
    options.neighbours =
        choice_option(parsed, "--cosmetic-neighbours", options.neighbours,
                      &starbench::defect_neighbours_from_identifier, "automatic, adjacent or cfa");
    return options;
}

int run_calibrate(Arguments arguments) {
    const Command& command = *find_command("calibrate");
    constexpr std::array<std::string_view, 40> value_options{"--list",
                                                             "--existing",
                                                             "--cosmetic-dark-hot-sigma",
                                                             "--cosmetic-dark-cold-sigma",
                                                             "--cosmetic-dark-hot-share",
                                                             "--cosmetic-dark-cold-share",
                                                             "--cosmetic-dark-hot-level",
                                                             "--cosmetic-dark-column-sigma",
                                                             "--cosmetic-defect-map",
                                                             "--cosmetic-defect-list",
                                                             "--cosmetic-hot-sigma",
                                                             "--cosmetic-cold-sigma",
                                                             "--cosmetic-star-fwhm",
                                                             "--cosmetic-neighbours",
                                                             "--dark-scaling",
                                                             "--optimisation-threshold",
                                                             "--optimisation-window",
                                                             "--overscan",
                                                             "--bias",
                                                             "--dark",
                                                             "--flat",
                                                             "--flat-dark",
                                                             "--flat-normalisation",
                                                             "--flat-trim",
                                                             "--minimum-flat",
                                                             "--input-pedestal",
                                                             "--input-pedestal-keyword",
                                                             "--input-pedestal-value",
                                                             "--pedestal",
                                                             "--pedestal-limit",
                                                             "--sample-format",
                                                             "--format",
                                                             "--suffix",
                                                             "--memory",
                                                             "--threads",
                                                             "--defect-map",
                                                             "--hot-sigma",
                                                             "--cold-sigma",
                                                             "--star-fwhm",
                                                             "--defect-neighbours"};
    constexpr std::array<std::string_view, 18> flag_options{"--dark-without-bias",
                                                            "--detect-dark-bias",
                                                            "--scale-dark",
                                                            "--clip",
                                                            "--no-clip",
                                                            "--overwrite",
                                                            "--stop-on-error",
                                                            "--quiet",
                                                            "--detect-defects",
                                                            "--keep-data-numbers",
                                                            "--keep-empty",
                                                            "--no-noise",
                                                            "--cosmetic",
                                                            "--cosmetic-dark",
                                                            "--cosmetic-no-detect",
                                                            "--cosmetic-no-cfa-star-test",
                                                            "--series-defects",
                                                            "--cosmetic-no-series"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("calibrate expects the output folder and the frames");
    }

    starbench::CalibrationOptions options;
    if (const auto bias = parsed.option("--bias")) {
        options.master_bias = path_from_argument(*bias);
    }
    if (const auto dark = parsed.option("--dark")) {
        options.master_dark = path_from_argument(*dark);
    }
    if (const auto flat = parsed.option("--flat")) {
        options.master_flat = path_from_argument(*flat);
    }
    if (const auto flat_dark = parsed.option("--flat-dark")) {
        options.master_flat_dark = path_from_argument(*flat_dark);
    }
    if (!options.master_bias && !options.master_dark && !options.master_flat &&
        !parsed.option("--overscan")) {
        throw UsageError("give at least one of --bias, --dark, --flat and --overscan");
    }
    options.dark_includes_bias = !parsed.flag("--dark-without-bias");
    options.detect_dark_bias = parsed.flag("--detect-dark-bias");
    if (options.detect_dark_bias && parsed.flag("--dark-without-bias")) {
        throw UsageError("give --dark-without-bias or --detect-dark-bias, not both");
    }
    if (parsed.flag("--scale-dark")) {
        if (parsed.option("--dark-scaling")) {
            throw UsageError("give --dark-scaling or --scale-dark, not both");
        }
        options.dark_scaling = starbench::DarkScaling::exposure_time;
    }
    options.dark_scaling = choice_option(parsed, "--dark-scaling", options.dark_scaling,
                                         &starbench::dark_scaling_from_identifier,
                                         "automatic, optimise, exposure_time or none");
    options.dark_optimisation_threshold =
        real_option(parsed, "--optimisation-threshold", options.dark_optimisation_threshold);
    options.dark_optimisation_window =
        count_option(parsed, "--optimisation-window", options.dark_optimisation_window);
    if ((parsed.option("--optimisation-threshold") || parsed.option("--optimisation-window")) &&
        options.dark_scaling != starbench::DarkScaling::optimise &&
        options.dark_scaling != starbench::DarkScaling::automatic) {
        throw UsageError("--optimisation-threshold and --optimisation-window need --dark-scaling "
                         "automatic or optimise");
    }
    if (const auto overscan = parsed.option("--overscan")) {
        try {
            options.overscan = starbench::parse_overscan(*overscan);
        } catch (const starbench::ParameterError& failure) {
            throw UsageError(failure.what());
        }
    }
    options.flat_normalisation =
        choice_option(parsed, "--flat-normalisation", options.flat_normalisation,
                      &starbench::flat_normalisation_from_identifier,
                      "automatic, per_channel, per_cfa_colour or per_cfa_site");
    options.flat_trim = real_option(parsed, "--flat-trim", options.flat_trim);
    options.minimum_flat = real_option(parsed, "--minimum-flat", options.minimum_flat);
    options.input_pedestal =
        choice_option(parsed, "--input-pedestal", options.input_pedestal,
                      &starbench::input_pedestal_from_identifier, "none, keyword or literal");
    if (const auto keyword = parsed.option("--input-pedestal-keyword")) {
        options.input_pedestal_keyword = *keyword;
    }
    options.input_pedestal_value =
        real_option(parsed, "--input-pedestal-value", options.input_pedestal_value);
    if (parsed.option("--input-pedestal-value") &&
        options.input_pedestal != starbench::InputPedestal::literal) {
        throw UsageError("--input-pedestal-value needs --input-pedestal literal");
    }
    if (parsed.option("--input-pedestal-keyword") &&
        options.input_pedestal != starbench::InputPedestal::keyword) {
        throw UsageError("--input-pedestal-keyword needs --input-pedestal keyword");
    }
    // Without --pedestal the results are limited to 0 to 1 unless --no-clip is given, and a
    // pedestal of 0 would then cut the lower half of the noise of a dark background: the
    // automatic pedestal is the default wherever values are cut.
    const auto pedestal = parsed.option("--pedestal");
    if (pedestal ? *pedestal == "automatic" : !parsed.flag("--no-clip")) {
        options.output_pedestal_mode = starbench::OutputPedestal::automatic;
    } else {
        options.output_pedestal = real_option(parsed, "--pedestal", options.output_pedestal);
    }
    options.automatic_pedestal_limit =
        real_option(parsed, "--pedestal-limit", options.automatic_pedestal_limit);
    if (parsed.option("--pedestal-limit") &&
        options.output_pedestal_mode != starbench::OutputPedestal::automatic) {
        throw UsageError("--pedestal-limit needs --pedestal automatic");
    }
    if (parsed.flag("--clip") && parsed.flag("--no-clip")) {
        throw UsageError("give --clip or --no-clip, not both");
    }
    options.clip = !parsed.flag("--no-clip");
    options.detect_data_numbers = !parsed.flag("--keep-data-numbers");
    options.skip_empty_frames = !parsed.flag("--keep-empty");
    options.measure_noise = !parsed.flag("--no-noise");
    if (const auto map = parsed.option("--defect-map")) {
        options.defect_map = path_from_argument(*map);
    }
    options.detect_defects = parsed.flag("--detect-defects");
    options.series_defects = parsed.flag("--series-defects");
    auto& detection = options.defect_detection;
    detection.hot_sigma = real_option(parsed, "--hot-sigma", detection.hot_sigma);
    detection.cold_sigma = real_option(parsed, "--cold-sigma", detection.cold_sigma);
    detection.star_fwhm = star_fwhm_option(parsed, "--star-fwhm", detection.star_fwhm);
    if (!options.detect_defects && !options.series_defects &&
        (parsed.option("--hot-sigma") || parsed.option("--cold-sigma"))) {
        throw UsageError("--hot-sigma and --cold-sigma need --detect-defects or --series-defects");
    }
    if (!options.detect_defects && !options.series_defects && !options.defect_map &&
        parsed.option("--star-fwhm")) {
        throw UsageError("--star-fwhm needs --detect-defects, --series-defects or --defect-map");
    }
    options.defect_neighbours =
        choice_option(parsed, "--defect-neighbours", options.defect_neighbours,
                      &starbench::defect_neighbours_from_identifier, "automatic, adjacent or cfa");
    options.cosmetic_correction = cosmetic_in_calibration(parsed, options.master_dark);
    if (options.cosmetic_correction &&
        (options.defect_map || options.detect_defects || options.series_defects)) {
        throw UsageError("--cosmetic takes the place of --defect-map, --detect-defects and "
                         "--series-defects; give the map as --cosmetic-defect-map");
    }

    starbench::CalibrationOutput output;
    output.directory = path_from_argument(parsed.positional[0]);
    if (const auto suffix = parsed.option("--suffix")) {
        output.suffix = *suffix;
    }
    if (const auto format = parsed.option("--format")) {
        if (*format == "fits") {
            output.format = starbench::FileFormat::fits;
        } else if (*format == "xisf") {
            output.format = starbench::FileFormat::xisf;
        } else {
            throw UsageError("unknown value '" + *format + "' of --format (use fits or xisf)");
        }
    }
    if (const auto sample_format = parsed.option("--sample-format")) {
        if (*sample_format == "float32") {
            output.sample_format = starbench::SampleFormat::float32;
        } else if (*sample_format == "uint16") {
            output.sample_format = starbench::SampleFormat::uint16;
        } else if (*sample_format == "uint32") {
            output.sample_format = starbench::SampleFormat::uint32;
        } else {
            throw UsageError("unknown value '" + *sample_format +
                             "' of --sample-format (use float32, uint16 or uint32)");
        }
    }
    if (parsed.flag("--overwrite")) {
        if (parsed.option("--existing")) {
            throw UsageError("give --existing or --overwrite, not both");
        }
        output.existing = starbench::ExistingResults::replace;
    }
    output.existing =
        choice_option(parsed, "--existing", output.existing,
                      &starbench::existing_results_from_identifier, "fail, replace or skip");
    output.stop_on_error = parsed.flag("--stop-on-error");
    output.memory_budget = memory_option(parsed, starbench::default_calibration_memory_budget());
    const unsigned threads = threads_option(parsed);
    const std::vector<std::filesystem::path> frames = frame_list(parsed);

    ProgressPrinter progress("calibrate", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::CalibrationReport report;
    try {
        report = starbench::calibrate_frames(frames, options, output, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    progress.finish();

    if (!report.flat_means.empty()) {
        std::cout << "flat normalisation: "
                  << starbench::flat_normalisation_identifier(report.flat_normalisation)
                  << ", dividing by the mean" << (report.flat_means.size() == 1 ? " " : "s ")
                  << values_text(report.flat_means) << '\n';
    }
    for (const auto& frame : report.frames) {
        switch (frame.status) {
        case starbench::CalibratedFrame::Status::calibrated:
            std::cout << "calibrated   " << path_text(frame.input) << " -> "
                      << path_text(frame.output);
            if (frame.calibration.dark_scaling != starbench::DarkScaling::none) {
                std::cout << " (dark scaled by " << statistic_text(frame.calibration.dark_scale);
                if (std::isfinite(frame.calibration.dark_scale_error)) {
                    std::cout << " +- " << statistic_text(frame.calibration.dark_scale_error);
                }
                std::cout << ')';
            }
            if (std::isfinite(frame.calibration.measured_dark_scale)) {
                std::cout << " (dark fits, not scaled; factor measured "
                          << statistic_text(frame.calibration.measured_dark_scale) << " +- "
                          << statistic_text(frame.calibration.measured_dark_scale_error) << ')';
            }
            if (frame.calibration.samples_without_flat > 0) {
                std::cout << " (" << frame.calibration.samples_without_flat
                          << " samples without a usable flat set to NaN)";
            }
            if (frame.calibration.input_pedestal != 0.0) {
                std::cout << " (input pedestal " << statistic_text(frame.calibration.input_pedestal)
                          << " DN)";
            }
            if (frame.calibration.output_pedestal != 0.0) {
                std::cout << " (pedestal " << statistic_text(frame.calibration.output_pedestal)
                          << " DN)";
            }
            if (!frame.calibration.noise.empty()) {
                std::cout << " (noise " << values_text(frame.calibration.noise) << ')';
            }
            if (options.defect_map || options.detect_defects || options.series_defects ||
                options.cosmetic_correction) {
                const auto& defects = frame.calibration.defects;
                const char* marked =
                    options.series_defects && !options.defect_map ? "series" : "map";
                std::cout << " (defects: " << defects.hot << " hot, " << defects.cold << " cold, "
                          << defects.from_map << " from the " << marked << ", " << defects.found
                          << " found, " << defects.replaced << " replaced, "
                          << defects.without_neighbours << " without neighbours, "
                          << defects.kept_in_stars << " of the " << marked << " kept in stars)";
                if (defects.star_width.source != starbench::StarWidthSource::none) {
                    std::cout << " (sharpest stars kept: "
                              << starbench::star_width_text(defects.star_width) << ')';
                }
            }
            std::cout << '\n';
            break;
        case starbench::CalibratedFrame::Status::failed:
            std::cout << "failed       " << path_text(frame.input) << ": " << frame.error << '\n';
            break;
        case starbench::CalibratedFrame::Status::skipped:
            std::cout << "skipped      " << path_text(frame.input) << ": " << frame.error << '\n';
            break;
        case starbench::CalibratedFrame::Status::kept:
            std::cout << "kept         " << path_text(frame.input) << " -> "
                      << path_text(frame.output) << " (exists)\n";
            break;
        case starbench::CalibratedFrame::Status::not_started:
            std::cout << "not started  " << path_text(frame.input) << '\n';
            break;
        }
    }
    std::cout << report.calibrated << " of " << report.frames.size() << " frames calibrated\n";
    if (options.detect_dark_bias && options.master_dark) {
        std::cout << "master dark: "
                  << (report.dark_includes_bias ? "contains the bias" : "holds no bias")
                  << ", decided by "
                  << (report.dark_bias_evidence == starbench::DarkBiasEvidence::header
                          ? "its header"
                      : report.dark_bias_evidence == starbench::DarkBiasEvidence::medians
                          ? "the medians of the dark and the bias"
                          : "nothing, as given")
                  << '\n';
    }
    if (report.cosmetic_sources &&
        (options.cosmetic_correction->master_dark || options.cosmetic_correction->defect_map ||
         options.cosmetic_correction->defect_list)) {
        const auto& sources = *report.cosmetic_sources;
        std::cout << "cosmetic sources: " << sources.dark_hot << " hot and " << sources.dark_cold
                  << " cold pixels and " << sources.dark_columns << " columns of the dark, "
                  << sources.from_map << " of the defect map, " << sources.listed << " listed\n";
    }
    if (report.series) {
        std::cout << "defects that recur: " << starbench::series_defects_text(*report.series)
                  << '\n';
    }
    print_warnings(report.warnings);
    for (const auto& frame : report.frames) {
        print_warnings(frame.calibration.warnings);
        print_limited({frame.output}, output.sample_format, frame.limited);
    }
    if (report.skipped > 0) {
        std::cout << report.skipped << " empty frames skipped\n";
    }
    if (report.kept > 0) {
        std::cout << report.kept << " existing results kept\n";
    }
    const std::size_t done = report.calibrated + report.skipped + report.kept;
    if (done != report.frames.size()) {
        std::cerr << "starbench-cli: " << report.frames.size() - done << " of "
                  << report.frames.size() << " frames were not calibrated\n";
        return exit_some_frames_failed;
    }
    return EXIT_SUCCESS;
}

// --- Line profile -----------------------------------------------------------------------------

std::vector<starbench::ProfilePoint> profile_points(const std::string& text) {
    // The point list spelling of apply, but x may decrease or stay the same at a bend.
    std::istringstream stream(text);
    stream.imbue(std::locale::classic());
    std::vector<starbench::ProfilePoint> points;
    while (true) {
        starbench::ProfilePoint point;
        char comma = 0;
        if (!(stream >> point.x >> comma >> point.y) || comma != ',' || !std::isfinite(point.x) ||
            !std::isfinite(point.y)) {
            throw UsageError("--points takes pairs of numbers, such as \"0.5,0.5; 12,5\"");
        }
        points.push_back(point);
        if (points.size() > starbench::profile_points_maximum) {
            throw UsageError("--points takes at most " +
                             std::to_string(starbench::profile_points_maximum) + " points");
        }
        stream >> std::ws;
        if (stream.eof()) {
            break;
        }
        if (stream.get() != ';') {
            throw UsageError("--points needs ';' between pairs of coordinates");
        }
    }
    if (points.size() < 2) {
        throw UsageError("--points takes at least two points");
    }
    return points;
}

void print_profile(const starbench::LineProfile& profile) {
    std::cout << "length: " << statistic_text(profile.length)
              << " px, spacing: " << statistic_text(profile.spacing)
              << " px, points across: " << profile.across << '\n';
    std::vector<std::vector<std::string>> rows{
        starbench::cli::profile_columns(profile.samples.front().values.size(), false)};
    for (const auto& sample : profile.samples) {
        auto& row = rows.emplace_back(std::initializer_list<std::string>{
            statistic_text(sample.distance), statistic_text(sample.point.x),
            statistic_text(sample.point.y), std::to_string(sample.count)});
        for (const double value : sample.values) {
            row.push_back(statistic_text(value));
        }
    }
    write_table(std::cout, rows);
}

int run_line_profile(Arguments arguments) {
    const Command& command = *find_command("line-profile");
    constexpr std::array<std::string_view, 9> value_options{
        "--points",       "--width", "--spacing",   "--most-samples", "--cross-at",
        "--cross-length", "--csv",   "--cross-csv", "--image"};
    constexpr std::array<std::string_view, 1> flag_options{"--overwrite"};
    const auto parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 1, command);
    for (const auto& [name, value] : parsed.options) {
        if (value.empty() || value.starts_with("--")) {
            throw UsageError("option '" + name + "' needs a value");
        }
    }
    const auto points_text = parsed.option("--points");
    if (!points_text) {
        throw UsageError("line-profile needs --points");
    }
    const auto path = profile_points(*points_text);
    starbench::ProfileRequest request;
    auto& options = request.options;
    options.width = real_option(parsed, "--width", options.width);
    options.spacing = real_option(parsed, "--spacing", options.spacing);
    options.most_samples = count_option(parsed, "--most-samples", options.most_samples);
    if (parsed.option("--cross-at")) {
        request.cross_at = real_option(parsed, "--cross-at", 0.0);
    }
    if (parsed.option("--cross-length")) {
        request.cross_length = real_option(parsed, "--cross-length", 0.0);
    }
    const auto csv = parsed.option("--csv");
    const auto cross_csv = parsed.option("--cross-csv");
    if (!request.cross_at && (request.cross_length || cross_csv)) {
        throw UsageError("--cross-length and --cross-csv need --cross-at");
    }

    const auto input = path_from_argument(parsed.positional.front());
    starbench::ProfileResult result;
    std::optional<double> scale;
    try {
        request.check();
        starbench::LoadOptions load;
        load.image = chosen_image(input, parsed.option("--image"));
        const auto image = starbench::load_image(input, load);
        result = request.read(image, path);
        if (csv || cross_csv) {
            if (const auto solution =
                    starbench::read_world_coordinates(image.metadata()).solution) {
                scale = solution->pixel_scale();
            }
        }
    } catch (const starbench::ParameterError& error) {
        std::string name = error.parameter();
        std::replace(name.begin(), name.end(), '_', '-');
        throw UsageError("--" + name + ": " + error.problem());
    }

    std::vector<starbench::cli::ProfileCsv> files;
    if (csv) {
        files.push_back({path_from_argument(*csv), path, result.along});
    }
    if (cross_csv) {
        files.push_back({path_from_argument(*cross_csv), result.cross_points, *result.cross});
    }
    if (!files.empty()) {
        starbench::cli::write_profile_csv(input, files, options.width, scale,
                                          parsed.flag("--overwrite"));
    }
    if (!csv) {
        print_profile(result.along);
    }
    if (result.cross && !cross_csv) {
        std::cout << "Cross profile at " << statistic_text(*request.cross_at) << " px\n";
        print_profile(*result.cross);
    }
    return EXIT_SUCCESS;
}

// --- Frame lists: measuring stars and registering ---------------------------------------------

/// A number with a fixed count of decimals, independently of the locale; "-" for NaN.
std::string fixed_text(double value, int decimals) {
    if (std::isnan(value)) {
        return "-";
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

/// --faintest and --largest of the commands that find stars.
starbench::StarDetectionOptions detection_options(const ParsedArguments& parsed) {
    starbench::StarDetectionOptions options;
    options.faintest = real_option(parsed, "--faintest", options.faintest);
    options.largest = real_option(parsed, "--largest", options.largest);
    return options;
}

/// --profile and --beta of the commands that measure stars for their sizes and shapes.
void add_profile_options(const ParsedArguments& parsed, starbench::StarDetectionOptions& options) {
    options.profile = choice_option(
        parsed, "--profile", starbench::StarProfile::gaussian,
        [](const std::string& text) -> std::optional<starbench::StarProfile> {
            if (text == "gaussian") {
                return starbench::StarProfile::gaussian;
            }
            if (text == "moffat") {
                return starbench::StarProfile::moffat;
            }
            return std::nullopt;
        },
        "gaussian or moffat");
    if (parsed.option("--beta") && options.profile != starbench::StarProfile::moffat) {
        throw UsageError("--beta needs --profile moffat");
    }
    options.moffat_beta = real_option(parsed, "--beta", 0.0);
}

/// A field of a CSV file: in quotes, its quotes doubled, if it holds a comma, a quote or a line
/// break.
std::string csv_field(const std::string& text) {
    if (text.find_first_of(",\"\n") == std::string::npos) {
        return text;
    }
    std::string quoted = "\"";
    for (const char c : text) {
        quoted += c == '"' ? std::string("\"\"") : std::string(1, c);
    }
    return quoted + "\"";
}

/// A scale in arcseconds per pixel of an image's header, if it has one.
std::optional<double> arcsec_scale(const starbench::Image& image) {
    const auto scale = starbench::find_pixel_scale(image.metadata());
    return scale ? std::optional<double>(scale->arcsec_per_pixel) : std::nullopt;
}

int run_stars(Arguments arguments) {
    const Command& command = *find_command("stars");
    constexpr std::array<std::string_view, 8> value_options{
        "--list",    "--faintest", "--largest", "--brightest",
        "--threads", "--profile",  "--beta",    "--csv"};
    constexpr std::array<std::string_view, 1> flag_options{"--quiet"};
    ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    // frame_list takes the frames after the first positional argument.
    parsed.positional.insert(parsed.positional.begin(), std::string());
    starbench::StarDetectionOptions options = detection_options(parsed);
    add_profile_options(parsed, options);
    const std::size_t brightest = count_option(parsed, "--brightest", 0);
    const unsigned threads = threads_option(parsed);
    const std::vector<std::filesystem::path> frames = frame_list(parsed);
    const std::optional<std::string> csv = parsed.option("--csv");

    ProgressPrinter progress("stars", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    std::vector<std::vector<std::string>> rows{{"frame", "stars", "rejected", "saturated", "FWHM",
                                                "arcsec", "elongation", "eccentricity",
                                                "background", "noise", "weight", "file"}};
    std::vector<std::pair<std::filesystem::path, starbench::StarMeasurement>> measured;
    std::vector<double> weights;
    std::vector<std::string> failures;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const double done = static_cast<double>(i) / static_cast<double>(frames.size());
        const double share = 1.0 / static_cast<double>(frames.size());
        context.progress = [&](double fraction) { progress.report(done + share * fraction); };
        try {
            const starbench::Image image = starbench::load_image(frames[i]);
            starbench::StarMeasurement measurement =
                starbench::measure_stars(image, options, context);
            const starbench::StarFieldSummary summary =
                starbench::summarise_star_field(measurement);
            const std::optional<double> scale = arcsec_scale(image);
            weights.push_back(starbench::frame_star_weight(measurement, summary));
            rows.push_back({std::to_string(i + 1), std::to_string(measurement.stars.size()),
                            std::to_string(measurement.rejected),
                            std::to_string(measurement.saturated),
                            fixed_text(measurement.median_fwhm, 2),
                            scale ? fixed_text(measurement.median_fwhm * *scale, 2) : "-",
                            fixed_text(measurement.median_elongation, 3),
                            fixed_text(measurement.median_eccentricity, 3),
                            statistic_text(measurement.background),
                            statistic_text(measurement.noise), "", path_text(frames[i])});
            if (brightest > 0) {
                measured.emplace_back(frames[i], std::move(measurement));
            }
        } catch (const starbench::ParameterError& failure) {
            throw UsageError(failure.what());
        } catch (const starbench::ImageIoError& failure) {
            failures.emplace_back(failure.what());
        }
    }
    progress.finish();
    // The weights relative to the best frame.
    double best = 0.0;
    for (const double weight : weights) {
        if (std::isfinite(weight)) {
            best = std::max(best, weight);
        }
    }
    for (std::size_t k = 0; k < weights.size(); ++k) {
        rows[k + 1][10] = best > 0.0 ? fixed_text(weights[k] / best, 3) : "-";
    }
    write_table(std::cout, rows);
    if (csv) {
        std::ofstream file(path_from_argument(*csv), std::ios::binary);
        for (const auto& row : rows) {
            std::string line;
            for (std::size_t column = 0; column < row.size(); ++column) {
                line += (column > 0 ? "," : "") + csv_field(row[column] == "-" ? "" : row[column]);
            }
            file << line << '\n';
        }
        if (!file) {
            std::cerr << "starbench-cli: " << *csv << " could not be written\n";
            return exit_file_error;
        }
    }
    for (const auto& [path, measurement] : measured) {
        std::cout << '\n' << path_text(path) << ":\n";
        std::vector<std::vector<std::string>> stars{
            {"x", "y", "flux", "FWHM", "elongation", "eccentricity", "angle", "S/N", "saturated"}};
        for (std::size_t k = 0; k < std::min(brightest, measurement.stars.size()); ++k) {
            const starbench::MeasuredStar& star = measurement.stars[k];
            stars.push_back({fixed_text(star.x, 3), fixed_text(star.y, 3),
                             statistic_text(star.flux), fixed_text(star.fwhm, 2),
                             fixed_text(star.elongation, 3), fixed_text(star.eccentricity, 3),
                             fixed_text(star.angle, 1), fixed_text(star.signal_to_noise, 1),
                             star.saturated ? "yes" : "no"});
        }
        write_table(std::cout, stars);
    }
    for (const std::string& failure : failures) {
        std::cerr << "starbench-cli: " << failure << '\n';
    }
    if (!failures.empty()) {
        std::cerr << "starbench-cli: " << failures.size() << " of " << frames.size()
                  << " frames were not measured\n";
        return exit_some_frames_failed;
    }
    return EXIT_SUCCESS;
}

/// A figure with its spread for the aberration report: median, mean, deviation, extremes, and
/// the median in arcseconds where the scale is known.
std::vector<std::string> spread_row(const std::string& name, const starbench::StarSpread& spread,
                                    int decimals, std::optional<double> scale) {
    return {name,
            fixed_text(spread.median, decimals),
            fixed_text(spread.mean, decimals),
            fixed_text(spread.deviation, decimals),
            fixed_text(spread.minimum, decimals),
            fixed_text(spread.maximum, decimals),
            scale ? fixed_text(spread.median * *scale, 2) : "-"};
}

int run_aberration(Arguments arguments) {
    const Command& command = *find_command("aberration");
    constexpr std::array<std::string_view, 11> value_options{
        "--faintest",  "--largest", "--profile", "--beta",    "--grid",      "--mosaic",
        "--crop-size", "--magnify", "--reduce",  "--threads", "--separation"};
    constexpr std::array<std::string_view, 2> flag_options{"--linear", "--quiet"};
    ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.size() != 1) {
        throw UsageError("aberration takes one image file");
    }
    starbench::StarFieldOptions options;
    options.detection = detection_options(parsed);
    add_profile_options(parsed, options.detection);
    options.grid = count_option(parsed, "--grid", 3);
    starbench::MosaicOptions mosaic_options;
    mosaic_options.grid = options.grid;
    mosaic_options.crop_size = count_option(parsed, "--crop-size", mosaic_options.crop_size);
    mosaic_options.magnify = count_option(parsed, "--magnify", 1);
    mosaic_options.reduce = count_option(parsed, "--reduce", 1);
    mosaic_options.separation = count_option(parsed, "--separation", mosaic_options.separation);
    const std::optional<std::string> mosaic_path = parsed.option("--mosaic");

    ProgressPrinter progress("aberration", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads_option(parsed);
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    const std::filesystem::path path = path_from_argument(parsed.positional[0]);
    if (mosaic_path) {
        starbench::check_replaces_one_image(path_from_argument(*mosaic_path));
    }
    const starbench::Image image = starbench::load_image(path);
    starbench::StarFieldReport report;
    std::optional<starbench::Mosaic> mosaic;
    try {
        report = starbench::inspect_star_field(image, options, context);
        if (mosaic_path) {
            std::vector<starbench::DisplayTransfer> transfers;
            if (!parsed.flag("--linear")) {
                transfers = starbench::suggest_display_transfers(
                    starbench::image_statistics(image, {}, context));
                transfers.resize(starbench::display_channel_count(image));
            }
            mosaic = starbench::make_mosaic(image, transfers, mosaic_options, context);
        }
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    progress.finish();

    const starbench::StarFieldSummary& summary = report.summary;
    const starbench::StarFieldEvaluation& evaluation = report.evaluation;
    const auto scale = starbench::find_pixel_scale(image.metadata());
    std::optional<double> arcsec;
    if (scale) {
        arcsec = scale->arcsec_per_pixel;
    }
    std::cout << "file:      " << path_text(path) << '\n'
              << "size:      " << image.width() << " x " << image.height() << '\n'
              << "scale:     "
              << (scale ? fixed_text(scale->arcsec_per_pixel, 3) + " arcsec/px (" + scale->source +
                              ")"
                        : std::string("unknown"))
              << '\n'
              << "stars:     " << summary.found << " found, " << summary.used << " used, "
              << summary.saturated << " saturated, " << summary.faint << " faint, "
              << summary.crowded << " crowded, " << summary.edge << " at the edge, "
              << summary.poor_fit << " poor fits, " << summary.rejected << " rejected\n"
              << "noise:     " << statistic_text(summary.noise) << ", background "
              << statistic_text(summary.background) << "\n\n";
    write_table(std::cout,
                {{"figure", "median", "mean", "deviation", "minimum", "maximum", "arcsec"},
                 spread_row("FWHM", summary.fwhm, 2, arcsec),
                 spread_row("FWHM_major", summary.fwhm_major, 2, arcsec),
                 spread_row("HFD", summary.hfd, 2, arcsec),
                 spread_row("eccentricity", summary.eccentricity, 3, std::nullopt),
                 spread_row("axis_ratio", summary.axis_ratio, 3, std::nullopt),
                 spread_row("beta", summary.beta, 2, std::nullopt)});
    std::cout << '\n';
    std::vector<std::vector<std::string>> zones{
        {"row", "column", "stars", "FWHM", "eccentricity", "HFD"}};
    for (std::size_t k = 0; k < report.zones.size(); ++k) {
        const starbench::ZoneFigures& zone = report.zones[k];
        zones.push_back({std::to_string(k / options.grid + 1), std::to_string(k % options.grid + 1),
                         std::to_string(zone.stars), fixed_text(zone.fwhm, 2),
                         fixed_text(zone.eccentricity, 3), fixed_text(zone.hfd, 2)});
    }
    write_table(std::cout, zones);
    std::cout << '\n';
    if (evaluation.judged) {
        const auto& corners = evaluation.corner_fwhm;
        std::cout << "fit:       " << evaluation.stars << " stars, centre "
                  << fixed_text(evaluation.centre_fwhm, 2) << " px, corners "
                  << fixed_text(corners[0], 2) << " " << fixed_text(corners[1], 2) << " / "
                  << fixed_text(corners[2], 2) << " " << fixed_text(corners[3], 2)
                  << " px, scatter " << fixed_text(evaluation.scatter, 2) << " px\n"
                  << "tilt:      " << fixed_text(evaluation.tilt, 2) << " +- "
                  << fixed_text(evaluation.tilt_error, 2) << " px towards "
                  << fixed_text(evaluation.tilt_direction, 0) << " degrees\n"
                  << "curvature: " << fixed_text(evaluation.curvature, 2) << " +- "
                  << fixed_text(evaluation.curvature_error, 2) << " px\n"
                  << "two sides: " << fixed_text(evaluation.two_sides, 2) << " +- "
                  << fixed_text(evaluation.two_sides_error, 2) << " px along "
                  << fixed_text(evaluation.two_sides_direction, 0) << " degrees\n"
                  << "shared:    " << fixed_text(evaluation.shared_elongation, 3) << " +- "
                  << fixed_text(evaluation.shared_error, 3) << " along "
                  << fixed_text(evaluation.shared_direction, 0) << " degrees\n"
                  << "radial:    " << fixed_text(evaluation.radial_elongation, 3) << " +- "
                  << fixed_text(evaluation.radial_error, 3) << '\n';
    }
    std::cout << "verdict:   " << evaluation.verdict << '\n';
    if (mosaic) {
        save_output(mosaic->image, path_from_argument(*mosaic_path));
        std::cout << "mosaic:    " << path_text(path_from_argument(*mosaic_path)) << '\n';
    }
    return EXIT_SUCCESS;
}

/// The figures of one part of an illumination report as a row of the table: its level alone where
/// the falloff cannot be judged.
std::vector<std::string> illumination_row(const starbench::IlluminationPart& part, bool judged) {
    const starbench::FalloffFit& fit = part.fit;
    const auto percent = [](double share) { return fixed_text(100.0 * share, 2); };
    if (!judged || !fit.fitted) {
        return {part.name, statistic_text(part.level),
                "-",       "-",
                "-",       "-",
                "-",       "-",
                "-",       "-",
                "-",       "-",
                "-",       "-",
                "-",       "-",
                "-"};
    }
    return {part.name,
            statistic_text(part.level),
            percent(fit.falloff),
            percent(fit.falloff_error),
            fixed_text(-2.5 * std::log10(std::max(1.0 - fit.falloff, 1e-6)), 3),
            percent(fit.corners[0]),
            percent(fit.corners[1]),
            percent(fit.corners[2]),
            percent(fit.corners[3]),
            percent(fit.tilt),
            fixed_text(fit.tilt_direction, 0),
            fixed_text(fit.centre_x, 0),
            fixed_text(fit.centre_x_error, 0),
            fixed_text(fit.centre_y, 0),
            fixed_text(fit.centre_y_error, 0),
            percent(fit.scatter),
            std::to_string(fit.cells_used) + "/" + std::to_string(fit.cells)};
}

int run_illumination(Arguments arguments) {
    const Command& command = *find_command("illumination");
    constexpr std::array<std::string_view, 9> value_options{
        "--situation", "--flat",       "--bias",      "--dark",   "--cells",
        "--tolerance", "--background", "--flattened", "--threads"};
    constexpr std::array<std::string_view, 4> flag_options{"--no-dust", "--no-cfa", "--as-stored",
                                                           "--quiet"};
    ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.size() != 1) {
        throw UsageError("illumination takes one image file");
    }
    starbench::IlluminationOptions options;
    if (const auto situation = parsed.option("--situation")) {
        options.situation = starbench::illumination_situation_from_identifier(*situation);
        if (!options.situation) {
            throw UsageError("unknown value '" + *situation +
                             "' of --situation: light, flat, corrected or stack");
        }
    }
    options.cells = count_option(parsed, "--cells", options.cells);
    options.tolerance = real_option(parsed, "--tolerance", options.tolerance);
    options.dust = !parsed.flag("--no-dust");
    options.cfa_places = !parsed.flag("--no-cfa");
    if (parsed.option("--bias") && parsed.option("--dark")) {
        throw UsageError("give --bias or --dark, not both");
    }
    const bool as_stored = parsed.flag("--as-stored");

    ProgressPrinter progress("illumination", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads_option(parsed);
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    const std::filesystem::path path = path_from_argument(parsed.positional[0]);
    for (const std::string_view name : {"--background", "--flattened"}) {
        if (const auto output = parsed.option(name)) {
            starbench::check_replaces_one_image(path_from_argument(*output));
        }
    }
    const starbench::Image image = open_image(path, as_stored);
    const starbench::IlluminationHeader header =
        starbench::read_illumination_header(image.metadata());
    const starbench::IlluminationSituation situation = options.situation.value_or(header.situation);

    std::optional<starbench::Image> offset;
    std::string offset_name;
    for (const char* name : {"--bias", "--dark"}) {
        if (const auto file = parsed.option(name)) {
            offset = open_image(path_from_argument(*file), as_stored);
            offset_name = path_text(path_from_argument(*file));
        }
    }
    std::optional<starbench::Image> flat;
    std::filesystem::path flat_path;
    std::optional<starbench::IlluminationFlatSearch> search;
    if (const auto file = parsed.option("--flat")) {
        flat_path = path_from_argument(*file);
        options.flat_source =
            starbench::IlluminationFlatSource{.origin = starbench::IlluminationFlatOrigin::chosen,
                                              .place = std::nullopt,
                                              .name = path_text(flat_path.filename())};
    } else if (starbench::illumination_flat_wanted(header, situation)) {
        search = starbench::find_illumination_flat(path, image.width(), image.height(),
                                                   image.channels(), image.metadata());
        if (search->taken) {
            const starbench::IlluminationFlatCandidate& taken = search->candidates[*search->taken];
            flat_path = taken.path;
            options.flat_source = starbench::IlluminationFlatSource{
                .origin = taken.named ? starbench::IlluminationFlatOrigin::named
                                      : starbench::IlluminationFlatOrigin::found,
                .place = taken.place,
                .name = path_text(taken.path.filename())};
        }
        options.flat_search = &*search;
    }
    if (!flat_path.empty()) {
        flat = open_image(flat_path, as_stored);
    }
    options.offset = offset ? &*offset : nullptr;
    options.flat = flat ? &*flat : nullptr;
    starbench::IlluminationReport report;
    try {
        report = starbench::inspect_illumination(image, image.metadata(), options, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    progress.finish();

    std::cout << "file:       " << path_text(path) << '\n'
              << "size:       " << image.width() << " x " << image.height() << ", " << report.layout
              << '\n'
              << "situation:  " << starbench::illumination_situation_identifier(report.situation)
              << (report.situation_from_header
                      ? (report.header.evidence.empty()
                             ? std::string(", as the header says nothing else")
                             : ", from the header: " + report.header.evidence)
                      : std::string(", given"))
              << '\n'
              << "offset:     "
              << (offset                ? "subtracted: " + offset_name
                  : report.offset_known ? std::string("taken out, as the header says")
                  : report.situation == starbench::IlluminationSituation::stack
                      ? std::string("the zero point of a stack is not known")
                      : std::string("unknown: the falloff is a lower bound"))
              << '\n';
    if (situation == starbench::IlluminationSituation::corrected ||
        situation == starbench::IlluminationSituation::stack) {
        std::cout << "flat:       "
                  << (flat ? path_text(flat_path) + " (" +
                                 starbench::illumination_flat_source_words(*options.flat_source,
                                                                           flat_path) +
                                 ")"
                      : header.flat_file.empty()
                          ? std::string("none")
                          : "none (the HISTORY names " + header.flat_file + ")")
                  << '\n';
    }
    if (search) {
        std::cout << "search:     " << search->folders.size() << " folders, "
                  << search->headers_read << " headers read"
                  << (search->bound_reached ? ", a bound reached" : "") << '\n';
        for (const std::filesystem::path& folder : search->unreadable) {
            std::cout << "  not readable: " << path_text(folder) << '\n';
        }
        if (!search->taken) {
            for (const starbench::IlluminationFlatCandidate& candidate : search->candidates) {
                std::cout << "  fits (give it with --flat): " << path_text(candidate.path) << '\n';
            }
        }
        for (const starbench::IlluminationFlatRefusal& refusal : search->refused) {
            std::cout << "  does not fit: " << path_text(refusal.path) << ": " << refusal.reason
                      << '\n';
        }
    }
    std::cout << "cells:      " << report.grid.columns << " x " << report.grid.rows << "\n\n";
    std::vector<std::vector<std::string>> parts{
        {"part", "level", "falloff%", "error%", "mag", "top_left%", "top_right%", "bottom_left%",
         "bottom_right%", "tilt%", "towards", "centre_x", "error", "centre_y", "error", "scatter%",
         "cells"}};
    parts.push_back(illumination_row(report.overall, report.judged));
    for (const starbench::IlluminationPart& part : report.parts) {
        parts.push_back(illumination_row(part, report.judged));
    }
    write_table(std::cout, parts);
    std::cout << "\ntiles (per cent of the centre tile):\n";
    const auto& tiles = report.overall.tiles;
    for (std::size_t row = 0; row < 3; ++row) {
        std::cout << "  " << fixed_text(100.0 * tiles[row * 3], 2) << "  "
                  << fixed_text(100.0 * tiles[row * 3 + 1], 2) << "  "
                  << fixed_text(100.0 * tiles[row * 3 + 2], 2) << '\n';
    }
    std::cout << '\n';
    std::vector<std::vector<std::string>> profile{
        {"radius", "radial%", "position", "diagonal_down%", "diagonal_up%"}};
    const starbench::IlluminationPart& all = report.overall;
    for (std::size_t k = 0; k < all.radial.positions.size(); ++k) {
        const bool diagonal = k < all.diagonal_down.positions.size();
        profile.push_back({fixed_text(all.radial.positions[k], 3),
                           fixed_text(100.0 * all.radial.values[k], 2),
                           diagonal ? fixed_text(all.diagonal_down.positions[k], 2) : "-",
                           diagonal ? fixed_text(100.0 * all.diagonal_down.values[k], 2) : "-",
                           diagonal ? fixed_text(100.0 * all.diagonal_up.values[k], 2) : "-"});
    }
    write_table(std::cout, profile);
    if (report.dust_searched) {
        std::cout << "\ndust:       " << report.dust.size() << " shadows (limit "
                  << fixed_text(100.0 * report.dust_limit, 2) << " %)\n";
        if (!report.dust.empty()) {
            std::vector<std::vector<std::string>> dust{{"x", "y", "diameter", "depth%"}};
            for (const starbench::DustShadow& shadow : report.dust) {
                dust.push_back({fixed_text(shadow.x, 0), fixed_text(shadow.y, 0),
                                fixed_text(shadow.diameter, 0),
                                fixed_text(100.0 * shadow.depth, 2)});
            }
            write_table(std::cout, dust);
        }
    }
    if (report.correction) {
        const starbench::CorrectionTest& test = *report.correction;
        std::cout << "\ncorrection: ";
        if (!test.tested) {
            std::cout << "not tested: " << test.problem << '\n';
        } else {
            std::cout << (test.judged ? "judged" : "not judged: " + test.problem) << '\n'
                      << "  flat lifts its dimmest part by "
                      << fixed_text(100.0 * test.flat_falloff, 2) << " %\n"
                      << "  error at the dimmest part " << fixed_text(100.0 * test.error, 2)
                      << " +- " << fixed_text(100.0 * test.error_error, 2) << " %\n"
                      << "  offset " << statistic_text(test.offset) << " +- "
                      << statistic_text(test.offset_error) << '\n'
                      << "  sky slope " << fixed_text(100.0 * test.sky_tilt, 2) << " % towards "
                      << fixed_text(test.sky_direction, 0) << " degrees, correlation "
                      << fixed_text(test.correlation, 3) << ", " << test.cells_used << " cells"
                      << (test.outer_only ? " (outer only)" : "") << '\n'
                      << "  dust of the flat: " << test.remaining_dust.size() << " remaining, "
                      << test.bright_dust.size() << " brighter\n";
        }
    }
    std::cout << '\n';
    std::vector<std::vector<std::string>> findings{{"finding", "size", "error"}};
    for (const starbench::IlluminationFinding& finding : report.findings) {
        findings.push_back({std::string(starbench::illumination_finding_identifier(finding.kind)),
                            fixed_text(finding.size, 4), fixed_text(finding.error, 4)});
    }
    write_table(std::cout, findings);
    std::cout << "\nverdict:    " << report.verdict << '\n';
    // Keep the measurements even if the centre prevents flattening.
    context.progress = {};
    std::optional<starbench::Image> background;
    std::optional<starbench::Image> flattened;
    if (parsed.option("--background")) {
        background = starbench::illumination_background(report, context);
    }
    if (parsed.option("--flattened")) {
        context.cautions = saving_context().cautions;
        flattened = starbench::illumination_flattened(image, report, options.offset, context);
    }
    if (background) {
        save_output(*background, path_from_argument(*parsed.option("--background")));
        std::cout << "background: " << path_text(path_from_argument(*parsed.option("--background")))
                  << '\n';
    }
    if (flattened) {
        save_output(*flattened, path_from_argument(*parsed.option("--flattened")));
        std::cout << "flattened:  " << path_text(path_from_argument(*parsed.option("--flattened")))
                  << '\n';
    }
    return EXIT_SUCCESS;
}

int run_register(Arguments arguments) {
    const Command& command = *find_command("register");
    constexpr std::array<std::string_view, 20> value_options{"--list",
                                                             "--reference",
                                                             "--model",
                                                             "--interpolation",
                                                             "--device",
                                                             "--faintest",
                                                             "--largest",
                                                             "--minimum-pairs",
                                                             "--match-radius",
                                                             "--scale-tolerance",
                                                             "--ringing-limit",
                                                             "--minimum-stars",
                                                             "--maximum-fwhm-ratio",
                                                             "--record",
                                                             "--maximum-elongation",
                                                             "--maximum-rms",
                                                             "--format",
                                                             "--suffix",
                                                             "--memory",
                                                             "--threads"};
    constexpr std::array<std::string_view, 7> flag_options{
        "--allow-mirrored", "--distortion",    "--align-channels", "--transforms-only",
        "--overwrite",      "--stop-on-error", "--quiet"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("register expects the output folder and the frames");
    }

    starbench::RegistrationOptions options;
    if (const auto reference = parsed.option("--reference")) {
        options.reference = path_from_argument(*reference);
    }
    options.matching.model = choice_option(parsed, "--model", options.matching.model,
                                           &starbench::transform_model_from_identifier,
                                           "similarity, affine or projective");
    options.interpolation =
        choice_option(parsed, "--interpolation", options.interpolation,
                      &starbench::find_interpolation, "lanczos3, bicubic, bilinear or nearest");
    options.detection = detection_options(parsed);
    options.matching.minimum_pairs =
        count_option(parsed, "--minimum-pairs", options.matching.minimum_pairs);
    options.matching.match_radius =
        real_option(parsed, "--match-radius", options.matching.match_radius);
    options.matching.scale_tolerance =
        real_option(parsed, "--scale-tolerance", options.matching.scale_tolerance);
    options.matching.allow_mirrored = parsed.flag("--allow-mirrored");
    options.matching.distortion = parsed.flag("--distortion");
    options.align_channels = parsed.flag("--align-channels");
    // 0.3 as in the Star Alignment window: shallow dark rings next to bright stars.
    options.ringing_limit = real_option(parsed, "--ringing-limit", 0.3);
    options.acceptance.minimum_stars =
        count_option(parsed, "--minimum-stars", options.acceptance.minimum_stars);
    options.acceptance.maximum_fwhm_ratio =
        real_option(parsed, "--maximum-fwhm-ratio", options.acceptance.maximum_fwhm_ratio);
    options.acceptance.maximum_elongation =
        real_option(parsed, "--maximum-elongation", options.acceptance.maximum_elongation);
    options.acceptance.maximum_rms_residual =
        real_option(parsed, "--maximum-rms", options.acceptance.maximum_rms_residual);

    starbench::RegistrationOutput output;
    output.directory = path_from_argument(parsed.positional[0]);
    if (const auto record = parsed.option("--record")) {
        output.record = path_from_argument(*record);
    }
    output.write_images = !parsed.flag("--transforms-only");
    if (const auto suffix = parsed.option("--suffix")) {
        output.suffix = *suffix;
    }
    if (const auto format = parsed.option("--format")) {
        if (*format == "fits") {
            output.format = starbench::FileFormat::fits;
        } else if (*format == "xisf") {
            output.format = starbench::FileFormat::xisf;
        } else {
            throw UsageError("unknown value '" + *format + "' of --format (use fits or xisf)");
        }
    }
    output.overwrite = parsed.flag("--overwrite");
    output.stop_on_error = parsed.flag("--stop-on-error");
    output.memory_budget = memory_option(parsed);
    const unsigned threads = threads_option(parsed);
    const DeviceChoice device_choice =
        parse_device(parsed.option("--device").value_or(std::string("cpu")));
    const std::vector<std::filesystem::path> frames = frame_list(parsed);

    // The device is opened before the frames are read, so that a missing device is reported at
    // once.
    std::optional<starbench::GpuDevice> device;
    if (device_choice.gpu) {
        device.emplace(open_device(device_choice));
    }

    ProgressPrinter progress("register", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    if (device) {
        context.gpu.device = &*device;
    }
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::RegistrationReport report;
    try {
        report = starbench::register_frames(frames, options, output, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    progress.finish();
    if (!report.device_note.empty()) {
        std::cerr << "starbench-cli: note: " << report.device_note << '\n';
    }

    if (!report.reference.empty()) {
        const starbench::StarMeasurement& stars = report.reference_stars;
        std::cout << "reference:  " << path_text(report.reference) << " ("
                  << report.reference_reason << ")\n"
                  << "            " << report.reference_star_count << " stars, FWHM "
                  << fixed_text(stars.median_fwhm, 2) << " px, elongation "
                  << fixed_text(stars.median_elongation, 3) << ", noise "
                  << statistic_text(stars.noise) << '\n'
                  << "model:      " << starbench::transform_model_identifier(options.matching.model)
                  << ", resampled with "
                  << starbench::interpolation_identifier(options.interpolation);
        if (options.ringing_limit < 1.0) {
            std::cout << ", ringing limit " << fixed_text(options.ringing_limit, 2);
        }
        if (!output.write_images) {
            std::cout << " (transformations only)";
        }
        std::cout << "\n\n";
    }
    std::vector<std::vector<std::string>> rows{{"frame", "stars", "FWHM", "elongation", "pairs",
                                                "model", "RMS", "max", "shift x", "shift y",
                                                "rotation", "scale", "file"}};
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const auto& frame = report.frames[i];
        if (frame.status != starbench::RegisteredFrame::Status::registered) {
            continue;
        }
        rows.push_back({std::to_string(i + 1) + (frame.is_reference ? " *" : ""),
                        std::to_string(frame.star_count), fixed_text(frame.stars.median_fwhm, 2),
                        fixed_text(frame.stars.median_elongation, 3),
                        frame.is_reference ? "-" : std::to_string(frame.pairs),
                        frame.is_reference ? "-"
                                           : std::string(starbench::transform_model_identifier(
                                                 frame.transform.model)) +
                                                 (frame.transform.distortion ? "+spline" : ""),
                        frame.is_reference ? "-" : fixed_text(frame.rms_residual, 3),
                        frame.is_reference ? "-" : fixed_text(frame.max_residual, 3),
                        fixed_text(frame.summary.shift_x, 2), fixed_text(frame.summary.shift_y, 2),
                        fixed_text(frame.summary.rotation, 3),
                        fixed_text(frame.summary.scale, 5) + (frame.summary.mirrored ? " m" : ""),
                        frame.output.empty() ? "-" : path_text(frame.output)});
    }
    if (rows.size() > 1) {
        write_table(std::cout, rows);
    }
    // The channels aligned each by itself: their shift and scale against the frame's
    // transformation.
    std::vector<std::vector<std::string>> channel_rows{
        {"frame", "channel", "fit", "stars", "pairs", "shift x", "shift y", "error", "scale"}};
    for (std::size_t i = 0; i < report.frames.size(); ++i) {
        const auto& frame = report.frames[i];
        for (std::size_t c = 0; c < frame.channels.size(); ++c) {
            const starbench::ChannelAlignment& channel = frame.channels[c];
            const bool fitted = channel.fit != starbench::ChannelAlignment::Fit::none;
            channel_rows.push_back({std::to_string(i + 1) + (frame.is_reference ? " *" : ""),
                                    c == 0 ? "red" : (c == 1 ? "green" : "blue"),
                                    std::string(starbench::channel_fit_identifier(channel.fit)),
                                    std::to_string(channel.stars), std::to_string(channel.pairs),
                                    fitted ? fixed_text(channel.shift_x, 3) : "-",
                                    fitted ? fixed_text(channel.shift_y, 3) : "-",
                                    fitted ? fixed_text(channel.shift_error, 3) : "-",
                                    channel.fit == starbench::ChannelAlignment::Fit::shift_and_scale
                                        ? fixed_text(channel.scale, 6)
                                        : "-"});
        }
    }
    if (channel_rows.size() > 1) {
        std::cout << '\n';
        write_table(std::cout, channel_rows);
    }
    for (const auto& frame : report.frames) {
        // The engine's reason starts with the frame's path, which the line gives already.
        const std::string named = path_text(frame.input) + ": ";
        const std::string reason =
            frame.error.starts_with(named) ? frame.error.substr(named.size()) : frame.error;
        if (frame.status == starbench::RegisteredFrame::Status::failed) {
            std::cout << "failed       " << path_text(frame.input) << ": " << reason << '\n';
        } else if (frame.status == starbench::RegisteredFrame::Status::rejected) {
            std::cout << "rejected     " << path_text(frame.input) << ": " << reason << '\n';
        } else if (frame.status == starbench::RegisteredFrame::Status::not_started) {
            std::cout << "not started  " << path_text(frame.input) << '\n';
        }
    }
    std::cout << report.registered << " of " << report.frames.size() << " frames registered";
    if (report.rejected > 0) {
        std::cout << ", " << report.rejected << " rejected";
    }
    std::cout << '\n';
    if (!report.device.empty()) {
        std::cout << "device:     " << report.device << ", " << report.device_frames
                  << " frames resampled\n";
    }
    if (!report.record.empty()) {
        std::cout << "record:     " << path_text(report.record) << '\n';
    }
    print_warnings(report.warnings);
    for (const auto& frame : report.frames) {
        print_warnings(frame.warnings);
    }
    if (report.registered != report.frames.size()) {
        std::cerr << "starbench-cli: " << report.frames.size() - report.registered << " of "
                  << report.frames.size() << " frames were not registered\n";
        return exit_some_frames_failed;
    }
    return EXIT_SUCCESS;
}

// --- Defect maps ---------------------------------------------------------------------------------

int run_superbias(Arguments arguments) {
    const Command& command = *find_command("superbias");
    constexpr std::array<std::string_view, 4> value_options{"--transform", "--layers", "--trim",
                                                            "--threads"};
    constexpr std::array<std::string_view, 5> flag_options{
        "--rows", "--no-columns", "--keep-large-scale-in-means", "--overwrite", "--quiet"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 2, command);

    starbench::SuperbiasOptions options;
    options.columns = !parsed.flag("--no-columns");
    options.rows = parsed.flag("--rows");
    options.transform =
        choice_option(parsed, "--transform", options.transform,
                      &starbench::superbias_transform_from_identifier, "median or starlet");
    options.layers = count_option(parsed, "--layers", options.layers);
    options.exclude_large_scale = !parsed.flag("--keep-large-scale-in-means");
    options.trim = real_option(parsed, "--trim", options.trim);
    try {
        starbench::check_superbias(options);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    const unsigned threads = threads_option(parsed);
    const std::filesystem::path bias_path = path_from_argument(parsed.positional[0]);
    const std::filesystem::path output = path_from_argument(parsed.positional[1]);
    const auto output_format = starbench::format_from_extension(output);
    if (!output_format || !starbench::format_keeps_header(*output_format)) {
        throw UsageError("cannot tell the format of the output " + path_text(output) +
                         " from its name; use .fits, .fit, .fts or .xisf");
    }
    if (same_file(output, bias_path)) {
        throw UsageError("the output " + path_text(output) + " is the master bias");
    }

    ProgressPrinter progress("superbias", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    const starbench::SuperbiasReport report =
        starbench::write_superbias(bias_path, output, options, parsed.flag("--overwrite"), context);
    progress.finish();
    std::cout << "noise left out:  " << values_text(report.residual_noise) << '\n';
    if (options.columns) {
        std::cout << "column pattern:  " << values_text(report.column_spread) << '\n';
    }
    if (options.rows) {
        std::cout << "row pattern:     " << values_text(report.row_spread) << '\n';
    }
    print_warnings(report.warnings);
    return EXIT_SUCCESS;
}

int run_defect_map(Arguments arguments) {
    const Command& command = *find_command("defect-map");
    constexpr std::array<std::string_view, 7> value_options{
        "--hot-sigma",    "--cold-sigma", "--hot-share", "--cold-share",
        "--column-sigma", "--neighbours", "--threads"};
    constexpr std::array<std::string_view, 2> flag_options{"--overwrite", "--quiet"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 2, command);

    starbench::DefectMapOptions options;
    options.hot_sigma = real_option(parsed, "--hot-sigma", options.hot_sigma);
    options.cold_sigma = real_option(parsed, "--cold-sigma", options.cold_sigma);
    options.hot_share = real_option(parsed, "--hot-share", options.hot_share);
    options.cold_share = real_option(parsed, "--cold-share", options.cold_share);
    options.column_sigma = real_option(parsed, "--column-sigma", options.column_sigma);
    options.neighbours =
        choice_option(parsed, "--neighbours", options.neighbours,
                      &starbench::defect_neighbours_from_identifier, "automatic, adjacent or cfa");
    const unsigned threads = threads_option(parsed);

    const std::filesystem::path dark_path = path_from_argument(parsed.positional[0]);
    const std::filesystem::path output = path_from_argument(parsed.positional[1]);
    const auto output_format = starbench::format_from_extension(output);
    if (!output_format || !starbench::format_keeps_header(*output_format)) {
        throw UsageError("cannot tell the format of the output " + path_text(output) +
                         " from its name; use .fits, .fit, .fts or .xisf");
    }
    if (same_file(output, dark_path)) {
        throw UsageError("the output " + path_text(output) + " is the master dark");
    }
    std::error_code error;
    if (!parsed.flag("--overwrite") && std::filesystem::exists(output, error)) {
        throw std::runtime_error(path_text(output) +
                                 ": the file exists already; use --overwrite to replace it");
    }

    const starbench::Image dark = starbench::load_image_with_pattern(dark_path);
    ProgressPrinter progress("defect-map", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::DefectMap map;
    try {
        map = starbench::make_defect_map(dark, options, path_text(dark_path.filename()), context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    save_output(map.image, output);
    progress.finish();

    const starbench::DefectMapReport& report = map.report;
    const std::size_t channels = report.hot.size();
    std::cout << "neighbours:  " << starbench::defect_neighbours_identifier(report.neighbours)
              << '\n'
              << "noise:       " << values_text(report.noise) << '\n';
    for (std::size_t c = 0; c < channels; ++c) {
        const std::string prefix = channels == 1 ? "" : channel_name(c, channels) + ": ";
        std::cout << "hot:         " << prefix << report.hot[c] << " pixels ("
                  << percent_text(report.hot[c], report.pixels) << "), " << report.hot_columns[c]
                  << " columns\n"
                  << "cold:        " << prefix << report.cold[c] << " pixels ("
                  << percent_text(report.cold[c], report.pixels) << "), " << report.cold_columns[c]
                  << " columns\n";
    }
    print_warnings(report.warnings);
    return EXIT_SUCCESS;
}

// --- Frame lists: cosmetic correction and debayering ------------------------------------------

std::optional<starbench::FileFormat> output_format_option(const ParsedArguments& parsed) {
    const auto format = parsed.option("--format");
    if (!format) {
        return std::nullopt;
    }
    if (*format == "fits") {
        return starbench::FileFormat::fits;
    }
    if (*format == "xisf") {
        return starbench::FileFormat::xisf;
    }
    throw UsageError("unknown value '" + *format + "' of --format (use fits or xisf)");
}

starbench::SampleFormat output_sample_format_option(const ParsedArguments& parsed) {
    const auto text = parsed.option("--sample-format");
    if (!text || *text == "float32") {
        return starbench::SampleFormat::float32;
    }
    if (*text == "uint16") {
        return starbench::SampleFormat::uint16;
    }
    if (*text == "uint32") {
        return starbench::SampleFormat::uint32;
    }
    throw UsageError("unknown value '" + *text +
                     "' of --sample-format (use float32, uint16 or uint32)");
}

/// The end of a batch: the count, and exit code 3 if some frames were not done.
int batch_result(std::size_t done, std::size_t frames, std::string_view verb) {
    std::cout << done << " of " << frames << " frames " << verb << '\n';
    if (done != frames) {
        std::cerr << "starbench-cli: " << frames - done << " of " << frames << " frames were not "
                  << verb << '\n';
        return exit_some_frames_failed;
    }
    return EXIT_SUCCESS;
}

int run_cosmetic_correction(Arguments arguments) {
    const Command& command = *find_command("cosmetic-correction");
    constexpr std::array<std::string_view, 24> value_options{"--list",
                                                             "--dark",
                                                             "--dark-hot-sigma",
                                                             "--dark-cold-sigma",
                                                             "--dark-hot-share",
                                                             "--dark-cold-share",
                                                             "--dark-hot-level",
                                                             "--dark-column-sigma",
                                                             "--defect-map",
                                                             "--defect-list",
                                                             "--hot-sigma",
                                                             "--cold-sigma",
                                                             "--star-fwhm",
                                                             "--neighbours",
                                                             "--line-pattern-lines",
                                                             "--line-pattern-step-limit",
                                                             "--line-pattern-pieces",
                                                             "--line-pattern-object-limit",
                                                             "--line-pattern-scale",
                                                             "--format",
                                                             "--sample-format",
                                                             "--suffix",
                                                             "--memory",
                                                             "--threads"};
    constexpr std::array<std::string_view, 9> flag_options{"--no-detect",
                                                           "--no-series",
                                                           "--no-cfa-star-test",
                                                           "--line-pattern",
                                                           "--line-pattern-no-partial",
                                                           "--line-pattern-not-per-colour",
                                                           "--overwrite",
                                                           "--stop-on-error",
                                                           "--quiet"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("cosmetic-correction expects the output folder and the frames");
    }

    starbench::CosmeticCorrectionOptions options;
    if (const auto dark = parsed.option("--dark")) {
        options.master_dark = path_from_argument(*dark);
    }
    for (const std::string_view name :
         {"--dark-hot-sigma", "--dark-cold-sigma", "--dark-hot-share", "--dark-cold-share",
          "--dark-hot-level", "--dark-column-sigma"}) {
        if (!options.master_dark && parsed.option(name)) {
            throw UsageError(std::string(name) + " needs --dark");
        }
    }
    options.dark.hot_sigma = real_option(parsed, "--dark-hot-sigma", options.dark.hot_sigma);
    options.dark.cold_sigma = real_option(parsed, "--dark-cold-sigma", options.dark.cold_sigma);
    options.dark.hot_share = real_option(parsed, "--dark-hot-share", options.dark.hot_share);
    options.dark.cold_share = real_option(parsed, "--dark-cold-share", options.dark.cold_share);
    options.dark.column_sigma =
        real_option(parsed, "--dark-column-sigma", options.dark.column_sigma);
    if (parsed.option("--dark-hot-level")) {
        options.dark_hot_level = real_option(parsed, "--dark-hot-level", 0.0);
    }
    if (const auto map = parsed.option("--defect-map")) {
        options.defect_map = path_from_argument(*map);
    }
    if (const auto list = parsed.option("--defect-list")) {
        options.defect_list = path_from_argument(*list);
    }
    options.detect = !parsed.flag("--no-detect");
    auto& detection = options.detection;
    detection.hot_sigma = real_option(parsed, "--hot-sigma", detection.hot_sigma);
    detection.cold_sigma = real_option(parsed, "--cold-sigma", detection.cold_sigma);
    detection.star_fwhm = star_fwhm_option(parsed, "--star-fwhm", detection.star_fwhm);
    detection.cfa_star_test = !parsed.flag("--no-cfa-star-test");
    options.series = !parsed.flag("--no-series");
    if (!options.detect && !options.series &&
        (parsed.option("--hot-sigma") || parsed.option("--cold-sigma"))) {
        throw UsageError("--hot-sigma and --cold-sigma need detection or the series; leave out "
                         "--no-detect or --no-series");
    }
    options.neighbours =
        choice_option(parsed, "--neighbours", options.neighbours,
                      &starbench::defect_neighbours_from_identifier, "automatic, adjacent or cfa");
    // The line pattern: --line-pattern or any of its options.
    bool lines_asked = parsed.flag("--line-pattern") || parsed.flag("--line-pattern-no-partial") ||
                       parsed.flag("--line-pattern-not-per-colour");
    for (const std::string_view name :
         {"--line-pattern-lines", "--line-pattern-step-limit", "--line-pattern-pieces",
          "--line-pattern-object-limit", "--line-pattern-scale"}) {
        lines_asked = lines_asked || parsed.option(name).has_value();
    }
    if (lines_asked) {
        starbench::LinePatternOptions lines;
        lines.lines =
            choice_option(parsed, "--line-pattern-lines", lines.lines,
                          &starbench::pattern_lines_from_identifier, "both, rows or columns");
        lines.partial = !parsed.flag("--line-pattern-no-partial");
        lines.partial_limit = real_option(parsed, "--line-pattern-step-limit", lines.partial_limit);
        lines.pieces = count_option(parsed, "--line-pattern-pieces", lines.pieces);
        lines.protection = real_option(parsed, "--line-pattern-object-limit", lines.protection);
        lines.background_scale =
            real_option(parsed, "--line-pattern-scale", lines.background_scale);
        lines.per_cfa_place = !parsed.flag("--line-pattern-not-per-colour");
        options.line_pattern = lines;
    }

    starbench::CosmeticOutput output;
    output.directory = path_from_argument(parsed.positional[0]);
    if (const auto suffix = parsed.option("--suffix")) {
        output.suffix = *suffix;
    }
    output.format = output_format_option(parsed);
    output.sample_format = output_sample_format_option(parsed);
    output.overwrite = parsed.flag("--overwrite");
    output.stop_on_error = parsed.flag("--stop-on-error");
    output.memory_budget = memory_option(parsed, starbench::default_calibration_memory_budget());
    const unsigned threads = threads_option(parsed);
    const std::vector<std::filesystem::path> frames = frame_list(parsed);

    ProgressPrinter progress("cosmetic-correction", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::CosmeticReport report;
    try {
        report = starbench::cosmetic_correct_frames(frames, options, output, context);
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    progress.finish();

    const starbench::CosmeticDefects& sources = report.sources;
    if (options.master_dark) {
        std::cout << "master dark: " << sources.dark_hot << " hot, " << sources.dark_cold
                  << " cold pixels, " << sources.dark_columns << " defective columns\n";
    }
    if (options.defect_map) {
        std::cout << "defect map:  " << sources.from_map << " pixels\n";
    }
    if (options.defect_list) {
        std::cout << "defect list: " << sources.listed << " pixels\n";
    }
    if (report.series) {
        std::cout << "series:      " << starbench::series_defects_text(*report.series) << '\n';
    }
    for (const auto& frame : report.frames) {
        switch (frame.status) {
        case starbench::CosmeticFrame::Status::corrected: {
            const auto& defects = frame.correction.defects;
            std::cout << "corrected    " << path_text(frame.input) << " -> "
                      << path_text(frame.output) << " (" << defects.replaced
                      << " replaced: " << defects.from_map << " from the sources, " << defects.found
                      << " found; " << defects.kept_in_stars << " kept in stars, "
                      << defects.without_neighbours << " without neighbours)\n";
            if (defects.star_width.source != starbench::StarWidthSource::none) {
                std::cout << "sharpest stars kept: "
                          << starbench::star_width_text(defects.star_width) << '\n';
            }
            if (!defects.star_width.warning.empty()) {
                print_warnings({path_text(frame.input) + ": " + defects.star_width.warning});
            }
            if (const auto& lines = frame.correction.line_pattern) {
                std::cout << "line pattern " << starbench::line_pattern_summary(*lines) << '\n';
            }
            print_limited({frame.output}, output.sample_format, frame.limited);
            break;
        }
        case starbench::CosmeticFrame::Status::failed:
            std::cout << "failed       " << path_text(frame.input) << ": " << frame.error << '\n';
            break;
        case starbench::CosmeticFrame::Status::not_started:
            std::cout << "not started  " << path_text(frame.input) << '\n';
            break;
        }
    }
    print_warnings(sources.warnings);
    return batch_result(report.corrected, report.frames.size(), "corrected");
}

int run_debayer(Arguments arguments) {
    const Command& command = *find_command("debayer");
    constexpr std::array<std::string_view, 9> value_options{
        "--list",   "--method", "--pattern", "--output",       "--format",
        "--suffix", "--memory", "--threads", "--sample-format"};
    constexpr std::array<std::string_view, 4> flag_options{"--no-noise", "--overwrite",
                                                           "--stop-on-error", "--quiet"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("debayer expects the output folder and the frames");
    }

    starbench::DebayerOptions options;
    options.method = choice_option(parsed, "--method", options.method,
                                   &starbench::debayer_method_from_identifier,
                                   "superpixel, bilinear, vng or rcd");
    if (const auto pattern = parsed.option("--pattern"); pattern && *pattern != "auto") {
        options.pattern = starbench::parse_cfa_pattern(*pattern);
        if (!options.pattern) {
            throw UsageError("unknown value '" + *pattern +
                             "' of --pattern (use auto, RGGB, BGGR, GRBG or GBRG)");
        }
    }
    options.measure_noise = !parsed.flag("--no-noise");

    starbench::DebayerOutput output;
    output.directory = path_from_argument(parsed.positional[0]);
    output.kind =
        choice_option(parsed, "--output", output.kind, &starbench::debayer_output_from_identifier,
                      "colour, channels or both");
    if (const auto suffix = parsed.option("--suffix")) {
        output.suffix = *suffix;
    }
    output.format = output_format_option(parsed);
    output.sample_format = output_sample_format_option(parsed);
    output.overwrite = parsed.flag("--overwrite");
    output.stop_on_error = parsed.flag("--stop-on-error");
    output.memory_budget = memory_option(parsed, starbench::default_calibration_memory_budget());
    const unsigned threads = threads_option(parsed);
    const std::vector<std::filesystem::path> frames = frame_list(parsed);

    ProgressPrinter progress("debayer", parsed.flag("--quiet"));
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    context.progress = [&](double fraction) { progress.report(fraction); };
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    const starbench::DebayerReport report =
        starbench::debayer_frames(frames, options, output, context);
    progress.finish();

    for (const auto& frame : report.frames) {
        switch (frame.status) {
        case starbench::DebayeredFrame::Status::debayered: {
            std::cout << "debayered    " << path_text(frame.input) << " ->";
            for (std::size_t i = 0; i < frame.outputs.size(); ++i) {
                std::cout << (i == 0 ? " " : ", ") << path_text(frame.outputs[i]);
            }
            const auto& debayering = frame.debayering;
            std::cout << " (" << starbench::debayer_method_identifier(debayering.method) << ", "
                      << debayering.pattern.text() << ' '
                      << (debayering.pattern_source == starbench::Debayering::PatternSource::given
                              ? "as given"
                              : "from the file")
                      << ')';
            if (!debayering.noise.empty()) {
                std::cout << " (noise " << values_text(debayering.noise) << ')';
            }
            if (debayering.non_finite > 0) {
                std::cout << " (" << debayering.non_finite << " samples without a value)";
            }
            std::cout << '\n';
            break;
        }
        case starbench::DebayeredFrame::Status::failed:
            std::cout << "failed       " << path_text(frame.input) << ": " << frame.error;
            // The files written before the one that failed stay.
            for (std::size_t i = 0; i < frame.outputs.size(); ++i) {
                std::cout << (i == 0 ? " (written: " : ", ") << path_text(frame.outputs[i]);
            }
            std::cout << (frame.outputs.empty() ? "" : ")") << '\n';
            break;
        case starbench::DebayeredFrame::Status::not_started:
            std::cout << "not started  " << path_text(frame.input) << '\n';
            break;
        }
    }
    for (const auto& frame : report.frames) {
        print_warnings(frame.debayering.warnings);
        print_limited(frame.outputs, output.sample_format, frame.limited);
    }
    return batch_result(report.debayered, report.frames.size(), "debayered");
}

// --- Channels: colour images from one-channel images and back ------------------------------------

/// The output of a command that writes one image: FITS or XISF by its extension, not one of the
/// inputs, and not existing unless overwrite.
void check_image_output(const std::filesystem::path& output,
                        std::span<const std::filesystem::path> inputs, bool overwrite) {
    const auto format = starbench::format_from_extension(output);
    if (!format || !starbench::format_keeps_header(*format)) {
        throw UsageError("cannot tell the format of the output " + path_text(output) +
                         " from its name; use .fits, .fit, .fts or .xisf");
    }
    for (const std::filesystem::path& input : inputs) {
        if (same_file(output, input)) {
            throw UsageError("the output " + path_text(output) + " is one of the inputs");
        }
    }
    std::error_code error;
    if (!overwrite && std::filesystem::exists(output, error)) {
        throw std::runtime_error(path_text(output) +
                                 ": the file exists already; use --overwrite to replace it");
    }
}

/// A list of numbers written as "a,b,c" in the C locale.
std::vector<double> number_list(std::string_view text, std::string_view channel) {
    std::vector<double> numbers;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(',', start), text.size());
        std::string item(text.substr(start, end - start));
        std::erase_if(item, [](char c) { return c == ' ' || c == '\t'; });
        std::istringstream stream(item);
        stream.imbue(std::locale::classic());
        double value = 0.0;
        stream >> value;
        if (item.empty() || !stream || !stream.eof() || !std::isfinite(value)) {
            throw UsageError("--weights: '" + item + "' for " + std::string(channel) +
                             " is not a number");
        }
        numbers.push_back(value);
        start = end + 1;
    }
    return numbers;
}

/// --weights: three lists separated by ';', for red, green and blue.
starbench::ChannelMix weights_option(const std::string& text) {
    const auto wrong_count = [] {
        return UsageError("--weights takes three lists of weights, for red, green and blue, "
                          "separated by ';'");
    };
    starbench::ChannelMix mix;
    std::size_t start = 0;
    std::size_t channel = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(';', start), text.size());
        if (channel == starbench::colour_channel_count) {
            throw wrong_count();
        }
        mix.weights[channel] = number_list(std::string_view(text).substr(start, end - start),
                                           starbench::colour_channel_name(channel));
        ++channel;
        start = end + 1;
    }
    if (channel != starbench::colour_channel_count) {
        throw wrong_count();
    }
    return mix;
}

/// --colours: hue[:strength[:saturation]] per image, separated by ','.
std::vector<starbench::ChannelColour> colours_option(const std::string& text) {
    std::vector<starbench::ChannelColour> colours;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(',', start), text.size());
        std::string item(text.substr(start, end - start));
        std::erase_if(item, [](char c) { return c == ' ' || c == '\t'; });
        std::array<double, 3> values{0.0, 1.0, 1.0};
        std::size_t part = 0;
        std::size_t from = 0;
        while (from <= item.size()) {
            const std::size_t to = std::min(item.find(':', from), item.size());
            if (part == values.size()) {
                throw UsageError("--colours: '" + item +
                                 "' has more than hue, strength and saturation");
            }
            const std::string number = item.substr(from, to - from);
            std::istringstream stream(number);
            stream.imbue(std::locale::classic());
            double value = 0.0;
            stream >> value;
            if (number.empty() || !stream || !stream.eof() || !std::isfinite(value)) {
                throw UsageError("--colours: '" + number + "' in '" + item +
                                 "' is not a number; give hue[:strength[:saturation]] per image");
            }
            values[part++] = value;
            from = to + 1;
        }
        colours.push_back({.hue = values[0], .strength = values[1], .saturation = values[2]});
        start = end + 1;
    }
    return colours;
}

/// A source given as [<filter>=]<file>: the filter if the text before the first '=' names one.
struct SourceArgument {
    std::filesystem::path path;
    std::optional<starbench::ChannelFilter> filter;
};

SourceArgument source_argument(const std::string& text) {
    if (const auto equals = text.find('='); equals != std::string::npos && equals > 0) {
        const std::string name = text.substr(0, equals);
        auto filter = starbench::channel_filter_from_identifier(name);
        if (!filter) {
            filter = starbench::recognise_channel_filter(name);
        }
        if (filter) {
            return {path_from_argument(text.substr(equals + 1)), filter};
        }
    }
    return {path_from_argument(text), std::nullopt};
}

starbench::ExecutionContext interruptible_context(unsigned threads) {
    starbench::ExecutionContext context;
    context.cancel = &interrupted;
    context.thread_limit = threads;
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    return context;
}

/// --space: the colour space by its identifier, as Python takes it; rgb by default.
starbench::ColourSpace space_option(const ParsedArguments& parsed) {
    std::string allowed;
    const auto spaces = starbench::colour_spaces();
    for (std::size_t i = 0; i < spaces.size(); ++i) {
        if (i > 0) {
            allowed += i + 1 == spaces.size() ? " or " : ", ";
        }
        allowed += spaces[i].identifier;
    }
    return choice_option(parsed, "--space", starbench::ColourSpace::rgb,
                         &starbench::colour_space_from_identifier, allowed);
}

/// The name of a channel or component followed by a colon, padded to the width, with at least
/// one space after it: "red:       ", "saturation: ".
std::string name_column(std::string_view name, std::size_t width) {
    std::string column = std::string(name) + ":";
    column.resize(std::max(width, column.size() + 1), ' ');
    return column;
}

/// The weights of one channel of a mix, as "0.5 x a.fits + 0.5 x b.fits".
std::string mix_text(const std::vector<double>& weights,
                     const std::vector<starbench::ChannelSource>& sources) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    bool first = true;
    for (std::size_t s = 0; s < sources.size(); ++s) {
        if (weights[s] != 0.0) {
            text << (first ? "" : " + ") << weights[s] << " x " << sources[s].name;
            first = false;
        }
    }
    return text.str();
}

int run_combine_channels(Arguments arguments) {
    const Command& command = *find_command("combine-channels");
    constexpr std::array<std::string_view, 11> value_options{
        "--red",    "--green",     "--blue",     "--preset",  "--weights", "--colours",
        "--colour", "--luminance", "--strength", "--threads", "--space"};
    constexpr std::array<std::string_view, 1> flag_options{"--overwrite"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("combine-channels expects the output and the images to combine");
    }
    const std::filesystem::path output = path_from_argument(parsed.positional[0]);
    std::vector<SourceArgument> sources;
    for (std::size_t i = 1; i < parsed.positional.size(); ++i) {
        sources.push_back(source_argument(parsed.positional[i]));
    }
    const bool plain =
        parsed.option("--red") || parsed.option("--green") || parsed.option("--blue");
    const auto preset_text = parsed.option("--preset");
    const auto weights_text = parsed.option("--weights");
    const auto colours_text = parsed.option("--colours");
    const auto colour_text = parsed.option("--colour");
    const auto luminance_text = parsed.option("--luminance");
    const double strength =
        real_option(parsed, "--strength", starbench::lightness_strength_default);
    const unsigned threads = threads_option(parsed);
    const starbench::ColourSpace space = space_option(parsed);
    const starbench::ColourSpaceInfo& space_info = starbench::colour_space_info(space);
    // In a space other than RGB the images are its components in their order, as Python takes
    // them: presets and --red, --green, --blue name red, green and blue.
    const bool components = space != starbench::ColourSpace::rgb;
    if (components) {
        const std::string name(space_info.identifier);
        if (plain || preset_text || colours_text) {
            throw UsageError(std::string(plain         ? "--red, --green and --blue"
                                         : preset_text ? "--preset"
                                                       : "--colours") +
                             " belong to --space rgb; in " + name +
                             " give the images of the three components in their order");
        }
        if (colour_text) {
            throw UsageError("--space belongs to combining channels, not to --colour");
        }
        if (luminance_text && space_info.lightness_component) {
            throw UsageError(
                "--luminance does not apply in " + name + ", whose " +
                std::string(space_info.components[*space_info.lightness_component].label) +
                " is the lightness itself: give the luminance image as that component");
        }
    }

    const int ways = static_cast<int>(plain) + static_cast<int>(preset_text.has_value()) +
                     static_cast<int>(weights_text.has_value()) +
                     static_cast<int>(colours_text.has_value()) +
                     static_cast<int>(colour_text.has_value());
    if (ways != 1 && !(components && ways == 0)) {
        throw UsageError("give the channels in one way: --red, --green and --blue; images with "
                         "--preset, --weights or --colours; or --colour with --luminance");
    }
    starbench::ChannelMix mix;
    if (plain) {
        if (!sources.empty()) {
            throw UsageError("with --red, --green and --blue no further images are given");
        }
        for (const char* option : {"--red", "--green", "--blue"}) {
            const auto file = parsed.option(option);
            if (!file) {
                throw UsageError(std::string("--red, --green and --blue go together; ") + option +
                                 " is missing");
            }
            sources.push_back({path_from_argument(*file), std::nullopt});
        }
        mix = starbench::plain_channel_mix();
    } else if (colour_text) {
        if (!sources.empty()) {
            throw UsageError("with --colour no further images are given");
        }
        if (!luminance_text) {
            throw UsageError("--colour needs --luminance, the image whose lightness it takes");
        }
    } else if (sources.empty()) {
        throw UsageError("no images to combine are given");
    }
    if (parsed.option("--strength") && !luminance_text) {
        throw UsageError("--strength belongs to --luminance");
    }
    const starbench::ChannelPreset* preset = nullptr;
    if (preset_text) {
        preset = starbench::find_channel_preset(*preset_text);
        if (preset == nullptr) {
            std::string allowed;
            for (const starbench::ChannelPreset& known : starbench::channel_presets()) {
                allowed += (allowed.empty() ? "" : ", ") + std::string(known.identifier);
            }
            throw UsageError("unknown value '" + *preset_text + "' of --preset (use " + allowed +
                             ")");
        }
    }
    if (weights_text) {
        mix = weights_option(*weights_text);
    } else if (colours_text) {
        const std::vector<starbench::ChannelColour> colours = colours_option(*colours_text);
        if (colours.size() != sources.size()) {
            throw UsageError("--colours gives " + std::to_string(colours.size()) +
                             (colours.size() == 1 ? " colour" : " colours") + " for " +
                             std::to_string(sources.size()) +
                             (sources.size() == 1 ? " image" : " images") +
                             ": give one per image, in their order");
        }
        for (std::size_t i = 0; i < colours.size(); ++i) {
            const std::string problem = starbench::channel_colour_problem(
                colours[i], path_text(sources[i].path.filename()));
            if (!problem.empty()) {
                throw UsageError("--colours: " + problem);
            }
        }
        mix = starbench::colour_channel_mix(colours);
    } else if (components) {
        if (sources.size() != starbench::colour_channel_count) {
            throw UsageError("--space " + std::string(space_info.identifier) +
                             " takes three images, one per component: " +
                             std::string(space_info.components[0].label) + ", " +
                             std::string(space_info.components[1].label) + " and " +
                             std::string(space_info.components[2].label));
        }
        mix = starbench::plain_channel_mix();
    }

    std::vector<std::filesystem::path> inputs;
    for (const SourceArgument& source : sources) {
        inputs.push_back(source.path);
    }
    if (colour_text) {
        inputs.push_back(path_from_argument(*colour_text));
    }
    if (luminance_text) {
        inputs.push_back(path_from_argument(*luminance_text));
    }
    check_image_output(output, inputs, parsed.flag("--overwrite"));

    starbench::ExecutionContext context = interruptible_context(threads);
    // Why the sources' astrometric solution was not carried over (result_metadata.h).
    context.messages = [](std::string_view note) {
        std::cerr << "starbench-cli: warning: " << note << '\n';
    };
    starbench::Image result;
    try {
        if (colour_text) {
            result = starbench::load_image_with_pattern(path_from_argument(*colour_text));
        } else {
            std::vector<starbench::Image> images;
            images.reserve(sources.size());
            for (const SourceArgument& source : sources) {
                images.push_back(starbench::load_image_with_pattern(source.path));
            }
            std::vector<starbench::ChannelSource> channel_sources;
            std::vector<starbench::ChannelFilter> filters;
            for (std::size_t i = 0; i < sources.size(); ++i) {
                std::optional<starbench::ChannelFilter> filter = sources[i].filter;
                if (!filter) {
                    filter = starbench::header_channel_filter(images[i].metadata());
                }
                channel_sources.push_back({&images[i], path_text(sources[i].path.filename()),
                                           filter.value_or(starbench::ChannelFilter::other)});
                filters.push_back(channel_sources.back().filter);
            }
            if (preset != nullptr) {
                mix = starbench::preset_channel_mix(*preset, filters);
            }
            result = starbench::combine_channels(channel_sources, mix, space, context);
            for (std::size_t c = 0; c < starbench::colour_channel_count; ++c) {
                std::cout << name_column(space_info.components[c].identifier, 11)
                          << mix_text(mix.weights[c], channel_sources) << '\n';
            }
        }
        if (luminance_text) {
            const std::filesystem::path luminance_path = path_from_argument(*luminance_text);
            const starbench::Image luminance = starbench::load_image_with_pattern(luminance_path);
            const std::string colour_name =
                colour_text ? path_text(path_from_argument(*colour_text).filename())
                            : std::string("the combined image");
            result = starbench::replace_lightness(result, colour_name, luminance,
                                                  path_text(luminance_path.filename()), strength,
                                                  context);
            std::cout << "lightness: " << path_text(luminance_path.filename()) << ", strength "
                      << strength << '\n';
        }
    } catch (const starbench::ParameterError& failure) {
        throw UsageError(failure.what());
    }
    save_output(result, output);
    std::cout << "size:      " << result.width() << " x " << result.height() << '\n';
    return EXIT_SUCCESS;
}

int run_lrgb(Arguments arguments) {
    const Command& command = *find_command("lrgb");
    const starbench::Process& process =
        *starbench::find_process(std::string(starbench::lrgb_process_identifier));
    const auto& declaration = process.declaration();
    ParsedArguments parsed;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--help") {
            parsed.help = true;
        } else if (argument == "--overwrite") {
            parsed.flags.push_back(argument);
        } else if (argument.size() > 2 && argument.starts_with("--")) {
            if (i + 1 == arguments.size()) {
                throw UsageError("option '" + argument + "' needs a value");
            }
            parsed.options.emplace_back(argument, arguments[++i]);
        } else if (argument.size() > 1 && argument.front() == '-') {
            throw UsageError("unknown argument '" + argument + "'");
        } else {
            parsed.positional.push_back(argument);
        }
    }
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 1, command);
    const std::filesystem::path output = path_from_argument(parsed.positional[0]);

    // Everything given on the command line is checked before any file is read. The images are
    // parameters of the process that name files (TextParameter::names_image).
    starbench::ParameterSet parameters = process.default_parameters();
    for (const auto& [option, value] : parsed.options) {
        if (option == "--threads") {
            continue;
        }
        const auto parameter = std::find_if(
            declaration.parameters.begin(), declaration.parameters.end(),
            [&](const starbench::ParameterDeclaration& p) { return option_name(p) == option; });
        if (parameter == declaration.parameters.end()) {
            std::string allowed = "--threads, --overwrite";
            for (const auto& known : declaration.parameters) {
                allowed += ", " + option_name(known);
            }
            throw UsageError("unknown option '" + option + "' for lrgb (allowed: " + allowed + ")");
        }
        try {
            parameters.set_from_text(parameter->identifier, value);
        } catch (const starbench::ParameterError& error) {
            throw UsageError(option + ": " + error.problem());
        }
    }
    if (const auto problem = process.check(parameters)) {
        throw UsageError(*problem);
    }
    if (const std::string problem = starbench::lrgb_new_image_problem(parameters, {});
        !problem.empty()) {
        throw UsageError(problem);
    }
    const unsigned threads = threads_option(parsed);
    std::vector<std::filesystem::path> paths;
    for (const std::string& name : process.images_read(parameters)) {
        paths.push_back(path_from_argument(name));
    }
    check_image_output(output, paths, parsed.flag("--overwrite"));

    starbench::ExecutionContext context = interruptible_context(threads);
    context.messages = [](std::string_view note) {
        std::cerr << "starbench-cli: warning: " << note << '\n';
    };
    context.images = [](std::string_view name) {
        return std::make_shared<const starbench::Image>(
            starbench::load_image_with_pattern(path_from_argument(std::string(name))));
    };
    const starbench::Image result = starbench::lrgb_combine(parameters, context);
    save_output(result, output);
    for (const std::string_view identifier :
         {starbench::lrgb_luminance_parameter, starbench::lrgb_red_parameter,
          starbench::lrgb_green_parameter, starbench::lrgb_blue_parameter}) {
        if (const std::string& name = parameters.text(identifier); !name.empty()) {
            std::cout << name_column(std::string(identifier), 11)
                      << path_text(path_from_argument(name).filename()) << '\n';
        }
    }
    std::cout << "size:      " << result.width() << " x " << result.height() << '\n';
    return EXIT_SUCCESS;
}

int run_match_fields(Arguments arguments) {
    const Command& command = *find_command("match-fields");
    ParsedArguments parsed;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--help") {
            parsed.help = true;
        } else if (argument == "--overwrite") {
            parsed.flags.push_back(argument);
        } else if (argument == "--offline") {
            parsed.flags.push_back(argument);
        } else if (argument == "--gains" || argument == "--background" ||
                   argument == "--reference" || argument == "--threads" || argument == "--local" ||
                   argument == "--cache" || argument == "--bulk-limit") {
            if (i + 1 == arguments.size()) {
                throw UsageError("option '" + argument + "' needs a value");
            }
            parsed.options.emplace_back(argument, arguments[++i]);
        } else if (argument.size() > 1 && argument.front() == '-') {
            throw UsageError("unknown argument '" + argument + "'");
        } else {
            parsed.positional.push_back(argument);
        }
    }
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.size() < 3) {
        throw UsageError("match-fields needs an output folder and at least two fields");
    }
    const std::filesystem::path folder = path_from_argument(parsed.positional[0]);

    // Everything given on the command line is checked before any file is read.
    const starbench::Process& process =
        *starbench::find_process(std::string(starbench::match_fields_identifier));
    starbench::ParameterSet parameters = process.default_parameters();
    const std::vector<std::string> names(parsed.positional.begin() + 1, parsed.positional.end());
    for (const auto& [option, value] : parsed.options) {
        try {
            if (option == "--gains") {
                parameters.set_from_text("gains", value);
            } else if (option == "--background") {
                parameters.set_from_text("background", value);
            } else if (option == "--reference" && (value == "mean" || value == "catalogue")) {
                parameters.set("reference", value);
            } else if (option == "--reference") {
                parameters.set("reference", std::string("field"));
                parameters.set("reference_field", value);
            }
        } catch (const starbench::ParameterError& error) {
            throw UsageError(option + ": " + error.problem());
        }
    }
    parameters.set(std::string(starbench::fields_parameter), starbench::field_names_text(names));
    if (const auto problem = process.check(parameters)) {
        throw UsageError(*problem);
    }
    starbench::MatchOptions options = starbench::match_options(parameters);
    if (parameters.choice("reference") != "catalogue") {
        for (const char* option : {"--local", "--cache", "--bulk-limit", "--offline"}) {
            if (parsed.option(option) || parsed.flag(option)) {
                throw UsageError(std::string(option) +
                                 " is for --reference catalogue, which asks the star catalogue");
            }
        }
    }
    const unsigned threads = threads_option(parsed);
    std::vector<std::filesystem::path> paths;
    std::vector<std::filesystem::path> outputs;
    for (const std::string& name : names) {
        paths.push_back(path_from_argument(name));
        const std::filesystem::path output = folder / paths.back().filename();
        if (std::find(outputs.begin(), outputs.end(), output) != outputs.end()) {
            throw UsageError("two fields have the file name " + path_text(output.filename()) +
                             ": their corrected fields would take the same file");
        }
        outputs.push_back(output);
    }
    for (const std::filesystem::path& output : outputs) {
        check_image_output(output, paths, parsed.flag("--overwrite"));
    }

    starbench::ExecutionContext context = interruptible_context(threads);
    context.messages = [](std::string_view note) { std::cerr << note << '\n'; };
    context.cautions = [](std::string_view note) {
        std::cerr << "starbench-cli: warning: " << note << '\n';
    };
    context.images = [](std::string_view name) {
        return std::make_shared<const starbench::Image>(
            starbench::load_image_with_pattern(path_from_argument(std::string(name))));
    };
    const std::vector<starbench::FieldImage> fields =
        starbench::named_field_images(parameters, context);
    double solved = 0.0;
    if (options.catalogue) {
        const auto catalogue = catalogue_of(parsed);
        starbench::CatalogueAnchors anchors =
            starbench::catalogue_anchors(fields, *catalogue, context.part(0.0, 0.4));
        if (anchors.refusal) {
            throw starbench::ProcessError(std::string(starbench::match_fields_label) + ": " +
                                          *anchors.refusal);
        }
        options.anchors = std::move(anchors.fields);
        solved = 0.4;
    }
    const starbench::FieldMatch match =
        starbench::match_fields(fields, options, context.part(solved, 0.8));
    for (const std::string& line : starbench::match_report_lines(match.report)) {
        context.report_message(line);
    }
    for (const std::string& caution : match.report.cautions) {
        context.report_caution(caution);
    }
    std::filesystem::create_directories(folder);
    for (std::size_t k = 0; k < fields.size(); ++k) {
        const double share = 0.2 / static_cast<double>(fields.size());
        const starbench::Image corrected =
            starbench::correct_field(*fields[k].image, match.solution,
                                     context.part(0.8 + share * static_cast<double>(k),
                                                  0.8 + share * static_cast<double>(k + 1)));
        save_output(corrected, outputs[k]);
        std::cout << path_text(outputs[k]) << '\n';
    }
    return EXIT_SUCCESS;
}

int run_join_fields(Arguments arguments) {
    const Command& command = *find_command("join-fields");
    ParsedArguments parsed;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--help") {
            parsed.help = true;
        } else if (argument == "--overwrite" || argument == "--maps") {
            parsed.flags.push_back(argument);
        } else if (argument == "--feather" || argument == "--noise-weights" ||
                   argument == "--seam" || argument == "--threads") {
            if (i + 1 == arguments.size()) {
                throw UsageError("option '" + argument + "' needs a value");
            }
            parsed.options.emplace_back(argument, arguments[++i]);
        } else if (argument.size() > 1 && argument.front() == '-') {
            throw UsageError("unknown argument '" + argument + "'");
        } else {
            parsed.positional.push_back(argument);
        }
    }
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.size() < 2) {
        throw UsageError("join-fields needs an output and at least one field");
    }
    const std::filesystem::path output = path_from_argument(parsed.positional[0]);

    // Everything given on the command line is checked before any file is read.
    const starbench::Process& process =
        *starbench::find_process(std::string(starbench::join_fields_identifier));
    starbench::ParameterSet parameters = process.default_parameters();
    std::vector<std::string> names(parsed.positional.begin() + 1, parsed.positional.end());
    for (const auto& [option, value] : parsed.options) {
        if (option == "--threads") {
            continue;
        }
        if (option == "--seam") {
            if (value != "mean" && value != "line") {
                throw UsageError("--seam: mean or line, not '" + value + "'");
            }
            parameters.set("seam", std::string(value == "line" ? "seam_line" : "mean"));
            continue;
        }
        const std::string identifier = option == "--feather" ? "feather" : "noise_weights";
        try {
            parameters.set_from_text(identifier, value);
        } catch (const starbench::ParameterError& error) {
            throw UsageError(option + ": " + error.problem());
        }
    }
    parameters.set(std::string(starbench::fields_parameter), starbench::field_names_text(names));
    parameters.set("maps", parsed.flag("--maps"));
    const unsigned threads = threads_option(parsed);
    std::vector<std::filesystem::path> paths;
    for (const std::string& name : names) {
        paths.push_back(path_from_argument(name));
    }
    const auto beside = [&output](std::string_view suffix) {
        std::filesystem::path path = output;
        path.replace_filename(output.stem().string() + std::string(suffix) +
                              output.extension().string());
        return path;
    };
    check_image_output(output, paths, parsed.flag("--overwrite"));
    if (parsed.flag("--maps")) {
        check_image_output(beside("_coverage"), paths, parsed.flag("--overwrite"));
        check_image_output(beside("_fields"), paths, parsed.flag("--overwrite"));
    }

    starbench::ExecutionContext context = interruptible_context(threads);
    context.messages = [](std::string_view note) { std::cerr << note << '\n'; };
    context.cautions = [](std::string_view note) {
        std::cerr << "starbench-cli: warning: " << note << '\n';
    };
    context.images = [](std::string_view name) {
        return std::make_shared<const starbench::Image>(
            starbench::load_image_with_pattern(path_from_argument(std::string(name))));
    };
    const starbench::JoinedFields joined = starbench::join_named_fields(parameters, context);
    save_output(joined.mosaic, output);
    if (parsed.flag("--maps")) {
        starbench::save_image(joined.coverage, beside("_coverage"));
        starbench::save_image(joined.field_index, beside("_fields"));
    }
    const starbench::GridBox& canvas = joined.report.canvas;
    std::cout << "fields:    " << joined.report.fields.size() << '\n';
    std::cout << "size:      " << canvas.width << " x " << canvas.height << '\n';
    std::cout << "box:       " << canvas.left << ", " << canvas.top << '\n';
    return EXIT_SUCCESS;
}

int run_split_channels(Arguments arguments) {
    const Command& command = *find_command("split-channels");
    constexpr std::array<std::string_view, 2> value_options{"--format", "--space"};
    constexpr std::array<std::string_view, 1> flag_options{"--overwrite"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 2, command);
    const std::filesystem::path input = path_from_argument(parsed.positional[0]);
    const std::filesystem::path folder = path_from_argument(parsed.positional[1]);
    const starbench::ColourSpace space = space_option(parsed);
    const starbench::ColourSpaceInfo& space_info = starbench::colour_space_info(space);
    std::string extension = ".fits";
    if (const auto format = parsed.option("--format")) {
        if (*format == "xisf") {
            extension = ".xisf";
        } else if (*format != "fits") {
            throw UsageError("unknown value '" + *format + "' of --format (use fits or xisf)");
        }
    } else if (const auto input_format = starbench::format_from_extension(input);
               input_format && starbench::format_keeps_header(*input_format)) {
        extension = path_text(input.extension());
    }
    std::vector<std::filesystem::path> outputs;
    for (std::size_t c = 0; c < starbench::colour_channel_count; ++c) {
        // The suffixes of RGB are those of colour_channel_suffix: _R, _G, _B.
        const std::string name = path_text(input.stem()) + "_" +
                                 std::string(space_info.components[c].suffix) + extension;
        outputs.push_back(folder / path_from_argument(name));
        check_image_output(outputs.back(), std::span(&input, 1), parsed.flag("--overwrite"));
    }
    const starbench::Image colour = starbench::load_image(input);
    const std::vector<starbench::Image> channels =
        starbench::split_channels(colour, path_text(input.filename()), space);
    std::filesystem::create_directories(folder);
    for (std::size_t c = 0; c < channels.size(); ++c) {
        save_output(channels[c], outputs[c]);
        std::cout << name_column(space_info.components[c].identifier, 7) << path_text(outputs[c])
                  << '\n';
    }
    return EXIT_SUCCESS;
}

int run_extract_luminance(Arguments arguments) {
    const Command& command = *find_command("extract-luminance");
    constexpr std::array<std::string_view, 2> value_options{"--kind", "--threads"};
    constexpr std::array<std::string_view, 1> flag_options{"--overwrite"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 2, command);
    const auto kind =
        choice_option(parsed, "--kind", starbench::LuminanceKind::lightness,
                      &starbench::luminance_kind_from_identifier, "lightness or luminance");
    const unsigned threads = threads_option(parsed);
    const std::filesystem::path input = path_from_argument(parsed.positional[0]);
    const std::filesystem::path output = path_from_argument(parsed.positional[1]);
    check_image_output(output, std::span(&input, 1), parsed.flag("--overwrite"));
    const starbench::Image colour = starbench::load_image(input);
    const starbench::Image result = starbench::extract_luminance(
        colour, path_text(input.filename()), kind, interruptible_context(threads));
    save_output(result, output);
    return EXIT_SUCCESS;
}

int run_separate_dual_band(Arguments arguments) {
    const Command& command = *find_command("separate-dual-band");
    const starbench::Process& process = *starbench::find_process(starbench::dual_band_identifier);
    const starbench::ProcessDeclaration& declaration = process.declaration();
    ParsedArguments parsed;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--help") {
            parsed.help = true;
        } else if (argument == "--overwrite") {
            parsed.flags.push_back(argument);
        } else if (argument.size() > 2 && argument.starts_with("--")) {
            if (i + 1 == arguments.size()) {
                throw UsageError("option '" + argument + "' needs a value");
            }
            parsed.options.emplace_back(argument, arguments[++i]);
        } else if (argument.size() > 1 && argument.front() == '-') {
            throw UsageError("unknown argument '" + argument + "'");
        } else {
            parsed.positional.push_back(argument);
        }
    }
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 2, command);
    starbench::ParameterSet parameters = process.default_parameters();
    for (const auto& [option, value] : parsed.options) {
        if (option == "--format" || option == "--threads") {
            continue;
        }
        const auto parameter = std::find_if(
            declaration.parameters.begin(), declaration.parameters.end(),
            [&](const starbench::ParameterDeclaration& p) { return option_name(p) == option; });
        if (parameter == declaration.parameters.end()) {
            std::string allowed;
            for (const auto& p : declaration.parameters) {
                allowed += option_name(p) + ", ";
            }
            throw UsageError("unknown option '" + option + "' (allowed: " + allowed +
                             "--format, --threads, --overwrite)");
        }
        try {
            parameters.set_from_text(parameter->identifier, value);
        } catch (const starbench::ParameterError& error) {
            throw UsageError(option + ": " + error.problem());
        }
    }
    if (const auto problem = process.check(parameters)) {
        throw UsageError(*problem);
    }
    const unsigned threads = threads_option(parsed);
    const std::filesystem::path input = path_from_argument(parsed.positional[0]);
    const std::filesystem::path folder = path_from_argument(parsed.positional[1]);
    std::string extension = ".fits";
    if (const auto format = parsed.option("--format")) {
        if (*format == "xisf") {
            extension = ".xisf";
        } else if (*format != "fits") {
            throw UsageError("unknown value '" + *format + "' of --format (use fits or xisf)");
        }
    } else if (const auto input_format = starbench::format_from_extension(input);
               input_format && starbench::format_keeps_header(*input_format)) {
        extension = path_text(input.extension());
    }
    const std::array<std::filesystem::path, 2> outputs{
        folder / path_from_argument(path_text(input.stem()) + "_Ha" + extension),
        folder / path_from_argument(path_text(input.stem()) + "_OIII" + extension)};
    for (const auto& output : outputs) {
        check_image_output(output, std::span(&input, 1), parsed.flag("--overwrite"));
    }
    const starbench::Image colour = starbench::load_image(input);
    starbench::ExecutionContext context = interruptible_context(threads);
    const starbench::DualBandSeparation separated =
        starbench::separate_dual_band(colour, path_text(input.filename()), parameters, context);
    for (const std::string& sentence : starbench::dual_band_report(separated.solution)) {
        std::cerr << sentence << '\n';
    }
    std::filesystem::create_directories(folder);
    save_output(separated.h_alpha, outputs[0]);
    std::cout << name_column("ha", 7) << path_text(outputs[0]) << '\n';
    save_output(separated.oiii, outputs[1]);
    std::cout << name_column("oiii", 7) << path_text(outputs[1]) << '\n';
    return EXIT_SUCCESS;
}

// --- Header -------------------------------------------------------------------------------------

/// Text as a JSON string (RFC 8259, section 7): quotes, backslashes and control characters
/// escaped; header text is ASCII.
std::string json_string(std::string_view text) {
    std::string result = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            result += '\\';
            result += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            constexpr std::string_view digits = "0123456789abcdef";
            result += "\\u00";
            result += digits[static_cast<unsigned char>(c) >> 4U];
            result += digits[static_cast<unsigned char>(c) & 0xFU];
        } else {
            result += c;
        }
    }
    return result + "\"";
}

/// The type of a header value and the value as JSON.
std::pair<std::string_view, std::string> json_value(const starbench::HeaderValue& value) {
    return std::visit(
        [](const auto& v) -> std::pair<std::string_view, std::string> {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return {"undefined", "null"};
            } else if constexpr (std::is_same_v<T, bool>) {
                return {"logical", v ? "true" : "false"};
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return {"integer", std::to_string(v)};
            } else if constexpr (std::is_same_v<T, double>) {
                if (!std::isfinite(v)) {
                    return {"real", "null"};
                }
                std::array<char, 32> buffer{};
                const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), v);
                return {"real", std::string(buffer.data(), end.ptr)};
            } else {
                return {"string", json_string(v)};
            }
        },
        value);
}

/// A record as a line of a FITS header: the name in eight columns, then "= " with the value and
/// the comment, or the text of a commentary record.
std::string record_line(const starbench::HeaderKeyword& keyword) {
    std::string name = keyword.name;
    name.resize(std::max<std::size_t>(name.size(), 8), ' ');
    if (starbench::is_text_record_name(keyword.name)) {
        return name + keyword.comment;
    }
    std::string line = name + "= " + starbench::header_value_text(keyword.value);
    if (!keyword.comment.empty()) {
        line += " / " + keyword.comment;
    }
    return line;
}

void print_header_text(const starbench::ImageFileInfo& info, bool properties) {
    for (const auto& keyword : info.metadata.keywords) {
        std::cout << record_line(keyword) << '\n';
    }
    if (properties) {
        std::cout << "\nproperties:\n";
        for (const auto& property :
             starbench::image_properties(info.metadata, info.width, info.height, info.channels)) {
            std::cout << "  " << property.identifier << " (" << property.type
                      << (property.size.empty() ? "" : " " + property.size)
                      << "): " << property.value << '\n';
        }
    }
}

void print_header_json(const starbench::ImageFileInfo& info, bool properties) {
    std::cout << "{\n  \"records\": [";
    const auto& keywords = info.metadata.keywords;
    for (std::size_t i = 0; i < keywords.size(); ++i) {
        const auto& keyword = keywords[i];
        std::cout << (i == 0 ? "\n" : ",\n") << "    {\"name\": " << json_string(keyword.name);
        if (starbench::is_text_record_name(keyword.name)) {
            std::cout << ", \"type\": \"text\", \"text\": " << json_string(keyword.comment);
        } else {
            const auto [type, value] = json_value(keyword.value);
            std::cout << ", \"type\": \"" << type << "\", \"value\": " << value
                      << ", \"comment\": " << json_string(keyword.comment);
        }
        const auto uses = starbench::keyword_uses(keyword.name);
        if (!uses.empty()) {
            std::cout << ", \"read_by\": [";
            for (std::size_t u = 0; u < uses.size(); ++u) {
                std::cout << (u == 0 ? "" : ", ") << "{\"reader\": " << json_string(uses[u].reader)
                          << ", \"purpose\": " << json_string(uses[u].purpose) << '}';
            }
            std::cout << ']';
        }
        if (starbench::holds_solution(info.metadata, keyword.name)) {
            std::cout << ", \"solution\": true";
        }
        std::cout << '}';
    }
    std::cout << (keywords.empty() ? "]" : "\n  ]");
    if (properties) {
        std::cout << ",\n  \"properties\": [";
        const auto list =
            starbench::image_properties(info.metadata, info.width, info.height, info.channels);
        for (std::size_t i = 0; i < list.size(); ++i) {
            std::cout << (i == 0 ? "\n" : ",\n")
                      << "    {\"identifier\": " << json_string(list[i].identifier)
                      << ", \"type\": " << json_string(list[i].type)
                      << ", \"size\": " << json_string(list[i].size)
                      << ", \"value\": " << json_string(list[i].value)
                      << ", \"description\": " << json_string(list[i].description) << '}';
        }
        std::cout << (list.empty() ? "]" : "\n  ]");
    }
    std::cout << "\n}\n";
}

/// The edits of --edits (a file, one per line) and of every --edit, in that order.
std::string header_edits_of(const ParsedArguments& parsed) {
    std::string edits;
    if (const auto file_name = parsed.option("--edits")) {
        const std::filesystem::path path = path_from_argument(*file_name);
        std::ifstream file(path, std::ios::in | std::ios::binary);
        if (!file) {
            throw std::runtime_error(path_text(path) + ": cannot read the edits");
        }
        std::ostringstream text;
        text << file.rdbuf();
        edits = text.str();
        if (edits.starts_with("\xEF\xBB\xBF")) {
            edits.erase(0, 3); // byte order mark
        }
        if (!edits.empty() && edits.back() != '\n') {
            edits += '\n';
        }
    }
    for (const auto& [option, value] : parsed.options) {
        if (option == "--edit") {
            edits += value + '\n';
        }
    }
    return edits;
}

int run_header(Arguments arguments) {
    const Command& command = *find_command("header");
    constexpr std::array<std::string_view, 3> value_options{"--edit", "--edits", "--samples"};
    constexpr std::array<std::string_view, 3> flag_options{"--json", "--properties", "--overwrite"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    for (std::size_t i = 0; i < parsed.options.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (parsed.options[i].first != "--edit" &&
                parsed.options[i].first == parsed.options[j].first) {
                throw UsageError("option '" + parsed.options[i].first +
                                 "' is given more than once");
            }
        }
    }
    const bool editing = parsed.option("--edit") || parsed.option("--edits");
    if (!editing) {
        if (parsed.option("--samples") || parsed.flag("--overwrite")) {
            throw UsageError("--samples and --overwrite belong to editing: header <input> "
                             "<output> --edit <edit>");
        }
        expect_positional(parsed, 1, command);
        const auto info = starbench::inspect_image(path_from_argument(parsed.positional[0]));
        if (parsed.flag("--json")) {
            print_header_json(info, parsed.flag("--properties"));
        } else {
            print_header_text(info, parsed.flag("--properties"));
        }
        return EXIT_SUCCESS;
    }
    if (parsed.flag("--json") || parsed.flag("--properties")) {
        throw UsageError("--json and --properties belong to showing a header: header <file>");
    }
    if (parsed.positional.size() != 2) {
        throw UsageError("header with --edit or --edits expects 2 arguments, <input> and "
                         "<output>, got " +
                         std::to_string(parsed.positional.size()));
    }
    const std::filesystem::path input = path_from_argument(parsed.positional[0]);
    const std::filesystem::path output = path_from_argument(parsed.positional[1]);
    check_image_output(output, std::span(&input, 1), parsed.flag("--overwrite"));

    const starbench::Process& process = *starbench::find_process("image_header");
    starbench::ParameterSet parameters = process.default_parameters();
    parameters.set("edits", header_edits_of(parsed));
    if (const auto problem = process.check(parameters)) {
        throw UsageError(*problem);
    }
    starbench::SaveOptions options;
    if (const auto samples = parsed.option("--samples")) {
        options.sample_format = parse_sample_format(*samples);
    } else {
        // The samples as the input stores them, where the output can store them so.
        using starbench::SampleFormat;
        const SampleFormat stored = starbench::inspect_image(input).sample_format;
        if (stored == SampleFormat::uint8 || stored == SampleFormat::uint16 ||
            stored == SampleFormat::uint32) {
            options.sample_format = stored;
        }
    }
    starbench::Image image = starbench::load_image_with_pattern(input);
    const starbench::ImageMetadata before = image.metadata();
    process.apply(image, parameters);
    if (const std::string text = starbench::flux_scale_edited_message(before, image.metadata(),
                                                                      process.declaration().label);
        !text.empty()) {
        std::cerr << "starbench-cli: warning: " << text << '\n';
    }
    save_output(image, output, options);
    return EXIT_SUCCESS;
}

// --- Curves -----------------------------------------------------------------------------------

/// A wavelength in nm as text: up to six significant digits, independently of the locale.
std::string wavelength_text(double nanometres) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << nanometres;
    return stream.str();
}

std::string curve_range_text(const starbench::Curve& curve) {
    return wavelength_text(curve.first_wavelength()) + "-" +
           wavelength_text(curve.last_wavelength()) + " nm";
}

/// ASCII letters in lower case, other bytes as they are.
std::string lower_case(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

/// What the header of the image file suggests for the camera of the colour calibration, one line
/// per finding, each suggestion followed by the parameters of apply that take it.
void print_camera_suggestions(const std::filesystem::path& file,
                              const std::filesystem::path& folder) {
    const starbench::ImageFileInfo info = starbench::inspect_image_header(file);
    std::vector<std::string> problems;
    const std::vector<starbench::CameraTableEntry> table =
        starbench::camera_table(&problems, folder);
    for (const std::string& problem : problems) {
        std::cerr << "warning: " << problem << '\n';
    }
    const std::vector<starbench::Curve> curves = starbench::available_curves(folder);
    const starbench::CameraSuggestions suggestions =
        starbench::suggest_camera(info.metadata, info.channels, curves, table, info.cfa_pattern);
    const starbench::ProcessDeclaration& declaration =
        starbench::find_process(starbench::colour_calibration_identifier)->declaration();
    constexpr std::array<std::string_view, 4> topics{"camera", "sensor", "front filter",
                                                     "channel filters"};
    constexpr std::array<std::string_view, 4> states{"suggested", "ambiguous", "unknown",
                                                     "unusable"};
    for (const starbench::CameraSuggestion& finding : suggestions.findings) {
        std::cout << topics[static_cast<std::size_t>(finding.topic)] << ": "
                  << states[static_cast<std::size_t>(finding.status)]
                  << (finding.certain ? " (certain)" : "") << ": " << finding.text << '\n';
        if (finding.settings.empty()) {
            continue;
        }
        std::cout << "  take with:";
        for (const auto& [identifier, value] : finding.settings) {
            const starbench::ParameterDeclaration* parameter =
                declaration.find_parameter(identifier);
            std::string option = identifier;
            std::replace(option.begin(), option.end(), '_', '-');
            std::cout << " --" << option << ' '
                      << (parameter != nullptr ? starbench::parameter_value_text(*parameter, value)
                                               : std::string("?"));
        }
        std::cout << '\n';
    }
    if (suggestions.findings.empty()) {
        std::cout << "The header suggests nothing for the camera.\n";
    }
}

int run_curves(Arguments arguments) {
    const Command& command = *find_command("curves");
    constexpr std::array<std::string_view, 12> value_options{
        "--folder", "--show",   "--import", "--kind",    "--identifier",         "--name",
        "--column", "--remove", "--search", "--suggest", "--import-temperature", "--response"};
    constexpr std::array<std::string_view, 6> flag_options{
        "--replace",        "--spcc-status",        "--download-spcc",
        "--allow-download", "--temperature-status", "--reset-temperature"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    expect_positional(parsed, 0, command);
    const auto table = parsed.option("--import-temperature");
    if (table || parsed.flag("--temperature-status") || parsed.flag("--reset-temperature")) {
        if (parsed.options.size() + parsed.flags.size() != 1) {
            throw UsageError("use the colour-temperature commands separately");
        }
        if (table) {
            starbench::import_temperature_table(path_from_argument(*table));
        } else if (parsed.flag("--reset-temperature")) {
            starbench::reset_temperature_table();
        }
        std::string problem;
        const auto scale = starbench::temperature_scale(&problem);
        if (!problem.empty()) {
            std::cerr << "Ignoring invalid local table: " << problem << '\n';
        }
        if (scale->size() == 0) {
            std::cout << "BP-RP: Montalto formula with Starbench extensions\n";
        } else {
            std::cout << "BP-RP: local table (" << scale->size() << " rows)\n";
        }
        return EXIT_SUCCESS;
    }
    const bool download = parsed.flag("--download-spcc");
    if (download != parsed.flag("--allow-download")) {
        throw UsageError("use --download-spcc with --allow-download to consent to contacting "
                         "gitlab.com for the Siril SPCC database");
    }
    if (download || parsed.flag("--spcc-status")) {
        if (parsed.options.size() + parsed.flags.size() != (download ? 2U : 1U)) {
            throw UsageError("use the SPCC database commands separately");
        }
        if (download) {
            starbench::download_spcc_database(*starbench::curl_transport(), true);
        }
        std::cout << "Siril SPCC " << starbench::spcc_revision
                  << (starbench::spcc_database_installed() ? " installed" : " unavailable") << '\n'
                  << path_text(starbench::spcc_database_file()) << '\n';
        return EXIT_SUCCESS;
    }
    const std::filesystem::path folder = parsed.option("--folder")
                                             ? path_from_argument(*parsed.option("--folder"))
                                             : std::filesystem::path();
    const bool importing = parsed.option("--import").has_value();
    for (const std::string_view option :
         {"--kind", "--response", "--identifier", "--name", "--column"}) {
        if (!importing && parsed.option(option)) {
            throw UsageError(std::string(option) + " goes with --import");
        }
    }
    if (!importing && parsed.flag("--replace")) {
        throw UsageError("--replace goes with --import");
    }
    if (parsed.option("--search") &&
        (importing || parsed.option("--show") || parsed.option("--remove"))) {
        throw UsageError("--search goes with the listing, not with --import, --show or --remove");
    }
    if (static_cast<int>(importing) + static_cast<int>(parsed.option("--show").has_value()) +
            static_cast<int>(parsed.option("--remove").has_value()) +
            static_cast<int>(parsed.option("--suggest").has_value()) >
        1) {
        throw UsageError("give one of --import, --show, --remove and --suggest");
    }
    if (parsed.option("--search") && parsed.option("--suggest")) {
        throw UsageError("--search goes with the listing, not with --suggest");
    }
    if (const auto image = parsed.option("--suggest")) {
        print_camera_suggestions(path_from_argument(*image), folder);
        return EXIT_SUCCESS;
    }

    if (importing) {
        const auto kind_text = parsed.option("--kind");
        if (!kind_text) {
            throw UsageError("--import needs --kind (filter, sensor or white_reference)");
        }
        const std::optional<starbench::CurveKind> kind =
            starbench::curve_kind_from_identifier(*kind_text);
        if (!kind) {
            throw UsageError("unknown value '" + *kind_text +
                             "' of --kind (use filter, sensor or white_reference)");
        }
        starbench::CurveImportOptions options;
        options.kind = *kind;
        if (const auto response = parsed.option("--response")) {
            options.response = starbench::curve_response_from_identifier(*response);
            if (!options.response) {
                throw UsageError("unknown value '" + *response +
                                 "' of --response (use filter or colour_sensor)");
            }
            if (*kind != starbench::CurveKind::filter) {
                throw UsageError("--response goes with --kind filter");
            }
        }
        options.identifier = parsed.option("--identifier").value_or("");
        options.name = parsed.option("--name").value_or("");
        options.column = count_option(parsed, "--column", 2);
        if (options.column < 2) {
            throw UsageError("--column must be 2 or more (column 1 holds the wavelengths)");
        }
        const std::filesystem::path file = path_from_argument(*parsed.option("--import"));
        try {
            const starbench::Curve curve =
                starbench::import_curve_file(file, options, parsed.flag("--replace"), folder);
            std::cout << "imported " << curve.identifier() << " ("
                      << starbench::curve_kind_identifier(curve.kind()) << ", "
                      << curve.points().size() << " points, " << curve_range_text(curve)
                      << "): " << curve.name() << '\n';
        } catch (const starbench::CurveError& error) {
            throw std::runtime_error(path_text(file) + ": " + error.what());
        }
        return EXIT_SUCCESS;
    }
    if (const auto identifier = parsed.option("--show")) {
        const std::optional<starbench::Curve> curve = starbench::find_curve(*identifier, folder);
        if (!curve) {
            throw std::runtime_error("there is no curve '" + *identifier + "'");
        }
        std::cout << starbench::curve_text(*curve);
        return EXIT_SUCCESS;
    }
    if (const auto identifier = parsed.option("--remove")) {
        if (!starbench::remove_imported_curve(*identifier, folder)) {
            throw std::runtime_error("there is no imported curve '" + *identifier + "'");
        }
        std::cout << "removed " << *identifier << '\n';
        return EXIT_SUCCESS;
    }

    // The built-in and imported curves in a table, then the collections' curves, each with its
    // description.
    const std::string search = lower_case(parsed.option("--search").value_or(""));
    const auto wanted = [&search](const starbench::Curve& curve) {
        if (search.empty()) {
            return true;
        }
        std::string text = curve.identifier() + '\n' + curve.name();
        if (const auto& entry = curve.info().collection) {
            text += '\n' + entry->maker + '\n' + entry->model;
        }
        return lower_case(text).find(search) != std::string::npos;
    };
    std::vector<std::string> problems;
    const std::vector<starbench::Curve>& builtin = starbench::builtin_curves();
    std::vector<std::vector<std::string>> rows{{"identifier", "kind", "range", "origin", "name"}};
    std::vector<const starbench::Curve*> collected;
    starbench::for_each_available_curve(
        [&](const starbench::Curve& curve) {
            if (!wanted(curve)) {
                return;
            }
            if (curve.info().collection) {
                // The collections' curves are kept for the lifetime of the program.
                collected.push_back(&curve);
                return;
            }
            const bool built_in = std::any_of(builtin.begin(), builtin.end(), [&](const auto& b) {
                return b.identifier() == curve.identifier();
            });
            rows.push_back({curve.identifier(),
                            std::string(starbench::curve_kind_identifier(curve.kind())),
                            curve_range_text(curve),
                            built_in                                  ? "built-in"
                            : starbench::colour_sensor_channel(curve) ? "imported, colour sensor"
                            : curve.info().response                   ? "imported, filter"
                                                                      : "imported",
                            curve.name()});
        },
        folder, &problems);
    // A search that finds no built-in or imported curve shows no empty table.
    if (search.empty() || rows.size() > 1) {
        write_table(std::cout, rows);
        std::cout << '\n';
    }
    const std::filesystem::path shown = folder.empty() ? starbench::curve_folder() : folder;
    std::cout << "imported curves: " << (shown.empty() ? "(no folder)" : path_text(shown)) << '\n';
    const std::filesystem::path shipped = starbench::shipped_curve_folder();
    std::cout << "curves of cameras and filters: "
              << (shipped.empty() ? "(not found)" : path_text(shipped)) << '\n';
    for (const starbench::Curve* curve : collected) {
        const starbench::CollectionEntry& entry = *curve->info().collection;
        std::cout << '\n'
                  << curve->identifier() << "  " << starbench::curve_kind_identifier(curve->kind())
                  << "  " << curve_range_text(*curve) << "  " << curve->name() << '\n'
                  << "    maker " << entry.maker << ", model " << entry.model << ", "
                  << starbench::collection_curve_type_text(entry.type);
        if (!entry.channel.empty()) {
            std::cout << ", channel " << entry.channel;
        }
        std::cout << '\n'
                  << "    quality " << entry.quality << ": "
                  << starbench::curve_quality_text(entry.quality) << '\n'
                  << "    data source: " << entry.data_source << '\n'
                  << "    from the " << entry.collection << " (" << entry.file << ")\n";
    }
    if (!search.empty() && rows.size() == 1 && collected.empty()) {
        std::cout << "\nno curve's identifier, name, maker or model contains \"" << search
                  << "\"\n";
    }
    for (const std::string& problem : problems) {
        std::cerr << "starbench-cli: " << problem << '\n';
    }
    return EXIT_SUCCESS;
}

// --- The star catalogue ------------------------------------------------------------------------

/// --centre: right ascension and declination separated by a comma, in degrees, or as sexagesimal
/// text with the right ascension in hours.
starbench::SkyPosition centre_option(const ParsedArguments& parsed) {
    const auto text = parsed.option("--centre");
    if (!text) {
        throw UsageError("--centre is needed: the right ascension and declination of the centre");
    }
    const auto comma = text->find(',');
    const std::string ra_text = text->substr(0, comma);
    const auto ra =
        comma == std::string::npos ? std::nullopt : starbench::parse_sexagesimal(ra_text);
    const auto dec = comma == std::string::npos
                         ? std::nullopt
                         : starbench::parse_sexagesimal(text->substr(comma + 1));
    // Right ascension in sexagesimal form is in hours.
    const bool hours = ra_text.find_first_of(":hm ") != std::string::npos;
    const double degrees = ra ? (hours ? *ra * 15.0 : *ra) : 0.0;
    if (!ra || !dec || degrees < 0.0 || degrees >= 360.0 || std::abs(*dec) > 90.0) {
        throw UsageError("--centre takes the right ascension and declination, such as 83.82,-5.39 "
                         "(degrees) or 05:35:17.3,-05:23:28 (hours and degrees); got '" +
                         *text + "'");
    }
    return {degrees, *dec};
}

/// --radius in degrees, needed.
double radius_option(const ParsedArguments& parsed) {
    const double radius = real_option(parsed, "--radius", 0.0);
    if (!parsed.option("--radius") || radius <= 0.0 || radius > 90.0) {
        throw UsageError("--radius takes the radius of the cone in degrees, more than 0 and up "
                         "to 90");
    }
    return radius;
}

/// A G magnitude option within the range the catalogue takes.
double magnitude_option(const ParsedArguments& parsed, std::string_view name, double fallback) {
    const double value = real_option(parsed, name, fallback);
    if (value < -2.0 || value > 22.0) {
        throw UsageError(std::string(name) + " takes a G magnitude from -2 to 22");
    }
    return value;
}

/// --cache, or the standard cache folder that the program uses too.
std::filesystem::path cache_option(const ParsedArguments& parsed) {
    if (const auto folder = parsed.option("--cache")) {
        return path_from_argument(*folder);
    }
    std::filesystem::path folder = starbench::standard_catalogue_cache_folder();
    if (folder.empty()) {
        throw std::runtime_error("cannot tell where the cache folder is; give one with --cache");
    }
    return folder;
}

/// Whether clear_catalogue on the folder would delete the downloaded catalogue at its standard
/// place: it deletes the files below the subfolder "tiles". The folders are compared as they lie
/// on the disk, so that a link, a trailing slash or a relative path names the same one, and a
/// folder whose tiles hold the catalogue's folder counts too.
bool clears_local_catalogue(const std::filesystem::path& folder) {
    const std::filesystem::path local = starbench::standard_local_catalogue_folder();
    if (local.empty()) {
        return false;
    }
    const auto resolved = [](const std::filesystem::path& path) {
        return std::filesystem::weakly_canonical(std::filesystem::absolute(path));
    };
    const std::filesystem::path cleared = resolved(folder / "tiles");
    const std::filesystem::path kept = resolved(local / "tiles");
    std::error_code error;
    if (resolved(folder) == resolved(local) || std::filesystem::equivalent(cleared, kept, error)) {
        return true;
    }
    return std::mismatch(cleared.begin(), cleared.end(), kept.begin(), kept.end()).first ==
           cleared.end();
}

/// --bulk-limit in megabytes, as bytes: the most a request may read of the files of Gaia DR3 for
/// bulk download.
std::uint64_t bulk_limit_option(const ParsedArguments& parsed) {
    const double megabytes = real_option(
        parsed, "--bulk-limit", static_cast<double>(starbench::default_bulk_ask_above) / 1e6);
    if (!(megabytes >= 0.0) || megabytes > 1e7) {
        throw UsageError("--bulk-limit takes megabytes from 0 to 10000000");
    }
    return static_cast<std::uint64_t>(std::llround(megabytes * 1e6));
}

/// A transport for when curl was not found. Queries that the local catalogue or the cache answer
/// do not need curl; one that needs the archive fails with the error that says what to do.
class MissingCurl final : public starbench::HttpTransport {
  public:
    starbench::HttpResponse post(const starbench::HttpRequest& /*request*/,
                                 const std::atomic<bool>* /*cancel*/) override {
        (void)starbench::curl_transport();
        throw starbench::CatalogueError("curl was not found");
    }
};

std::shared_ptr<starbench::HttpTransport> command_line_transport() {
    if (const auto program = starbench::find_curl_program()) {
        return starbench::curl_transport(*program);
    }
    return std::make_shared<MissingCurl>();
}

/// A number with up to the given count of significant digits, independently of the locale.
std::string short_number(double value, int digits) {
    if (std::isnan(value)) {
        return "-";
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(digits) << value;
    return stream.str();
}

/// Bytes in MiB with one decimal.
std::string mebibyte_text(std::uint64_t bytes) {
    constexpr std::uint64_t mib = std::uint64_t{1} << 20U;
    const std::uint64_t tenths = (bytes * 10 + mib / 2) / mib;
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " MiB";
}

/// Ctrl-C cancels; progress goes to the error stream, so that stdout stays the result.
starbench::QueryControl catalogue_control() {
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    starbench::QueryControl control;
    control.cancel = &interrupted;
    control.progress = [](std::string_view message) { std::cerr << message << '\n'; };
    return control;
}

/// --local, or the standard folder of the downloaded catalogue, which the program uses too
/// (empty when it cannot be found).
std::filesystem::path local_option(const ParsedArguments& parsed) {
    if (const auto folder = parsed.option("--local")) {
        return path_from_argument(*folder);
    }
    return starbench::standard_local_catalogue_folder();
}

/// The catalogue of 'catalogue query' and 'solve': the local folder (by default the downloaded
/// catalogue), the cache and, unless --offline, the online services through curl.
std::unique_ptr<starbench::StarCatalogue> catalogue_of(const ParsedArguments& parsed) {
    starbench::CatalogueSettings settings;
    settings.local_folder = local_option(parsed);
    settings.cache_folder = cache_option(parsed);
    if (!parsed.flag("--offline")) {
        settings.transport = command_line_transport();
        // Running the command is the request to ask the services; this says what is sent.
        settings.bulk_files.ask_above = bulk_limit_option(parsed);
        settings.permit_online = [](const starbench::OnlineQueryNotice& notice) {
            if (!notice.survey.empty()) {
                std::cerr << "Asking hips2fits at the CDS (" << notice.host << ") for "
                          << notice.survey << " of the field around RA "
                          << short_number(notice.centre.ra, 8) << ", Dec "
                          << short_number(notice.centre.dec, 8) << " ("
                          << short_number(notice.width, 4) << " x "
                          << short_number(notice.height, 4)
                          << " degrees): only the field's centre, size and orientation are sent\n";
                return true;
            }
            std::cerr << "Asking the Gaia archive (" << notice.host
                      << (notice.bulk_host.empty()
                              ? std::string()
                              : ", or the files of Gaia DR3 at " + notice.bulk_host)
                      << ", or VizieR where it does not answer) for the stars of " << notice.tiles
                      << (notice.tiles == 1 ? " sky tile" : " sky tiles") << " around RA "
                      << short_number(notice.centre.ra, 8) << ", Dec "
                      << short_number(notice.centre.dec, 8) << '\n';
            return true;
        };
    }
    return starbench::open_star_catalogue(settings);
}

void write_catalogue_csv(const starbench::ConeResult& result, bool spectra) {
    std::cout << "source_id,ra,dec,g,bp,rp,pmra,pmdec,distance,has_xp_sampled";
    if (spectra) {
        for (std::size_t i = 0; i < starbench::SampledSpectrum::samples; ++i) {
            std::cout << ",flux_" << static_cast<int>(starbench::SampledSpectrum::wavelength(i));
        }
    }
    std::cout << '\n';
    // Nulls are empty, as in the archive's CSV.
    const auto value = [](double number) {
        return std::isnan(number) ? std::string() : short_number(number, 9);
    };
    for (const auto& star : result.stars) {
        const auto& source = star.source;
        std::cout << source.source_id << ',' << short_number(star.position.ra, 15) << ','
                  << short_number(star.position.dec, 15) << ',' << value(source.g) << ','
                  << value(source.bp) << ',' << value(source.rp) << ',' << value(source.pm_ra)
                  << ',' << value(source.pm_dec) << ',' << short_number(star.distance * 60.0, 9)
                  << ',' << (source.has_spectrum ? "true" : "false");
        if (spectra) {
            for (std::size_t i = 0; i < starbench::SampledSpectrum::samples; ++i) {
                std::cout << ',' << (star.spectrum ? value(star.spectrum->flux[i]) : "");
            }
        }
        std::cout << '\n';
    }
}

int run_catalogue_query(const ParsedArguments& parsed) {
    starbench::ConeQuery query;
    query.centre = centre_option(parsed);
    query.radius = radius_option(parsed);
    query.magnitude_limit = magnitude_option(parsed, "--limit", 12.0);
    query.max_sources = count_option(parsed, "--count", 0);
    if (parsed.option("--epoch")) {
        query.epoch = real_option(parsed, "--epoch", starbench::gaia_dr3_epoch);
    }
    query.spectra = parsed.flag("--spectra");

    const auto catalogue = catalogue_of(parsed);
    const starbench::ConeResult result = catalogue->query(query, catalogue_control());

    const bool csv = parsed.flag("--csv");
    if (csv) {
        write_catalogue_csv(result, query.spectra);
    } else {
        std::vector<std::vector<std::string>> rows{
            {"source_id", "ra", "dec", "G", "BP", "RP", "pmra", "pmdec", "distance'", "spectrum"}};
        for (const auto& star : result.stars) {
            const auto& source = star.source;
            std::string spectrum = "-";
            if (source.has_spectrum) {
                spectrum = star.spectrum ? "fetched" : "yes";
            }
            rows.push_back({std::to_string(source.source_id), fixed_text(star.position.ra, 6),
                            fixed_text(star.position.dec, 6), fixed_text(source.g, 3),
                            fixed_text(source.bp, 3), fixed_text(source.rp, 3),
                            fixed_text(source.pm_ra, 2), fixed_text(source.pm_dec, 2),
                            fixed_text(star.distance * 60.0, 2), spectrum});
        }
        write_table(std::cout, rows);
    }
    std::ostream& summary = csv ? std::cerr : std::cout;
    summary << "stars:     " << result.stars.size() << " (complete through G "
            << short_number(result.complete_through, 6) << ")\n"
            << "tiles:     " << result.local_tiles << " local, " << result.cached_tiles
            << " cached, " << result.fetched_tiles << " fetched in " << result.requests
            << (result.requests == 1 ? " request" : " requests") << '\n';
    return EXIT_SUCCESS;
}

int run_catalogue_build(const ParsedArguments& parsed) {
    if (parsed.positional.size() != 2) {
        throw UsageError("catalogue build expects the catalogue folder");
    }
    starbench::CatalogueBuildRequest request;
    request.centre = centre_option(parsed);
    request.radius = radius_option(parsed);
    if (!parsed.option("--limit")) {
        throw UsageError("--limit is needed: the faintest G magnitude to keep");
    }
    request.magnitude_limit = magnitude_option(parsed, "--limit", 0.0);
    request.spectra = parsed.flag("--spectra");
    request.spectra_limit = magnitude_option(parsed, "--spectra-limit", request.spectra_limit);
    const std::filesystem::path folder = path_from_argument(parsed.positional[1]);
    const std::filesystem::path cache = cache_option(parsed);
    const auto transport = command_line_transport();
    const auto report =
        starbench::build_local_catalogue(folder, request, *transport, cache, catalogue_control());
    std::cout << "folder:    " << path_text(folder) << '\n'
              << "tiles:     " << report.tiles << " (" << report.kept_tiles << " kept, "
              << report.copied_tiles << " copied from the cache, " << report.fetched_tiles
              << " fetched)\n"
              << "complete:  G <= " << short_number(report.complete_through, 6) << '\n'
              << "spectra:   " << report.spectra << '\n'
              << "requests:  " << report.requests << '\n';
    return EXIT_SUCCESS;
}

/// The download that the options of 'catalogue download' ask for.
starbench::CatalogueDownloadRequest download_request(const ParsedArguments& parsed) {
    starbench::CatalogueDownloadRequest request;
    request.whole_sky = parsed.flag("--whole-sky");
    if (request.whole_sky) {
        if (parsed.option("--centre") || parsed.option("--radius")) {
            throw UsageError("--whole-sky takes no --centre or --radius");
        }
    } else {
        if (!parsed.option("--centre")) {
            throw UsageError("catalogue download needs --whole-sky, or --centre and --radius for "
                             "a region");
        }
        request.centre = centre_option(parsed);
        request.radius = radius_option(parsed);
    }
    if (!parsed.option("--limit")) {
        throw UsageError("--limit is needed: the faintest G magnitude to download");
    }
    request.magnitude_limit = magnitude_option(parsed, "--limit", 0.0);
    request.spectra = parsed.flag("--spectra");
    request.spectra_limit = magnitude_option(parsed, "--spectra-limit", request.spectra_limit);
    request.most_spectra = count_option(parsed, "--most-spectra", request.most_spectra);
    if ((parsed.option("--spectra-limit") || parsed.option("--most-spectra")) && !request.spectra) {
        throw UsageError("--spectra-limit and --most-spectra go with --spectra");
    }
    return request;
}

/// A number of seconds as hours and minutes: "13 h 39 min", "51 min", "12 s".
std::string duration_text(double seconds) {
    const auto whole = static_cast<long long>(std::llround(seconds));
    if (whole < 60) {
        return std::to_string(whole) + " s";
    }
    const long long minutes = (whole + 30) / 60;
    if (minutes < 60) {
        return std::to_string(minutes) + " min";
    }
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}

/// A rough count: two significant digits, "2500000".
std::string rough_text(double count) {
    if (count < 100.0) {
        return std::to_string(std::llround(count));
    }
    const double step = std::pow(10.0, std::floor(std::log10(count)) - 1.0);
    return std::to_string(std::llround(std::round(count / step) * step));
}

void print_download_plan(std::ostream& out, const std::filesystem::path& folder,
                         const starbench::CatalogueDownloadRequest& request,
                         const starbench::CatalogueDownloadPlan& plan) {
    out << "folder:    " << path_text(folder) << " (" << mebibyte_text(plan.folder_bytes)
        << " now)\n";
    out << "region:    ";
    if (request.whole_sky) {
        out << "the whole sky";
    } else {
        out << "RA " << short_number(request.centre.ra, 8) << ", Dec "
            << short_number(request.centre.dec, 8) << ", radius " << short_number(request.radius, 6)
            << " degrees";
    }
    out << ", " << plan.tiles
        << " sky tiles, down to G = " << short_number(request.magnitude_limit, 4) << " (about "
        << rough_text(plan.region_stars) << " stars)\n";
    out << "stored:    " << plan.stored_tiles << " sky tiles";
    if (plan.cached_tiles > 0) {
        out << ", and " << plan.cached_tiles << " in the cache (copied)";
    }
    out << '\n';
    out << "to fetch:  " << plan.missing_tiles << " sky tiles in "
        << (plan.requests > 0 ? "at least " : "") << plan.requests
        << (plan.requests == 1 ? " request" : " requests") << ", about "
        << rough_text(plan.missing_stars) << " stars, about " << mebibyte_text(plan.missing_bytes)
        << '\n';
    if (request.spectra) {
        out << "spectra:   " << (plan.spectra_estimated ? "about " : "") << plan.spectra
            << " down to G = " << short_number(plan.spectra_through, 4) << " ("
            << plan.stored_spectra << " stored); " << plan.missing_spectra << " to fetch in "
            << plan.spectrum_requests << (plan.spectrum_requests == 1 ? " request" : " requests")
            << ", about " << mebibyte_text(plan.spectra_bytes) << '\n';
        if (plan.spectrum_files > 0) {
            out << "           first from about " << plan.spectrum_files
                << (plan.spectrum_files == 1 ? " file" : " files")
                << " of Gaia DR3 for bulk download, about "
                << mebibyte_text(plan.spectrum_file_bytes) << '\n';
        }
    }
    if (plan.pause_seconds > 0.0) {
        out << "pauses:    " << duration_text(plan.pause_seconds)
            << " at least, between the requests\n";
    }
}

int run_catalogue_download(const ParsedArguments& parsed) {
    if (parsed.positional.size() != 1) {
        throw UsageError("catalogue download takes no folder; give it with --local");
    }
    const starbench::CatalogueDownloadRequest request = download_request(parsed);
    const std::filesystem::path folder = local_option(parsed);
    if (folder.empty()) {
        throw std::runtime_error("cannot tell where the downloaded catalogue goes; give a folder "
                                 "with --local");
    }
    const std::filesystem::path cache = cache_option(parsed);
    starbench::CatalogueDownloadPlan plan;
    try {
        plan = starbench::plan_catalogue_download(folder, request, cache);
    } catch (const std::invalid_argument& error) {
        // The whole sky fainter than it can be fetched, or with spectra.
        throw UsageError(error.what());
    }
    if (parsed.flag("--plan")) {
        print_download_plan(std::cout, folder, request, plan);
        return EXIT_SUCCESS;
    }
    // The plan first, on the error stream with the progress, so that stdout stays the result.
    print_download_plan(std::cerr, folder, request, plan);
    starbench::CatalogueDownloadControl control;
    static_cast<starbench::QueryControl&>(control) = catalogue_control();
    control.bulk_files.ask_above = bulk_limit_option(parsed);
    // Every tenth request, how long the download took so far and, once that says something,
    // how long the rest takes.
    std::size_t timed = 0;
    control.figures = [&timed](const starbench::CatalogueProgress& figures) {
        if (figures.step == starbench::CatalogueProgress::Step::answered ||
            figures.requests_sent == timed || figures.requests_sent % 10 != 0) {
            return;
        }
        timed = figures.requests_sent;
        std::cerr << figures.requests_sent << " requests answered, " << mebibyte_text(figures.bytes)
                  << " received, " << duration_text(figures.elapsed) << " so far";
        if (figures.remaining) {
            std::cerr << ", about " << duration_text(*figures.remaining)
                      << (figures.step == starbench::CatalogueProgress::Step::spectra
                              ? " more for the spectra"
                              : " more for the stars");
        }
        std::cerr << '\n';
    };
    const auto transport = command_line_transport();
    starbench::CatalogueDownloadReport report;
    try {
        report = starbench::download_catalogue(folder, request, *transport, cache, control);
    } catch (const starbench::CatalogueCancelled&) {
        throw std::runtime_error("the download was stopped; what was stored stays in " +
                                 path_text(folder) +
                                 ", and the same command asks only for the rest");
    }
    std::cout << "folder:    " << path_text(folder) << '\n'
              << "tiles:     " << report.tiles << " (" << report.stored_tiles << " stored, "
              << report.copied_tiles << " copied from the cache, " << report.fetched_tiles
              << " fetched)\n"
              << "complete:  G <= " << short_number(report.complete_through, 6) << '\n';
    if (request.spectra) {
        std::cout << "spectra:   " << report.spectra << " fetched, " << report.copied_spectra
                  << " copied from the cache\n";
    }
    std::cout << "requests:  " << report.requests << " (" << mebibyte_text(report.bytes)
              << " received";
    if (report.service_errors > 0) {
        std::cout << ", " << report.service_errors
                  << " sent again after no online service could answer";
    }
    std::cout << ")\n"
              << "size:      " << mebibyte_text(starbench::catalogue_size(folder)) << '\n';
    return EXIT_SUCCESS;
}

int run_catalogue_coverage(const ParsedArguments& parsed) {
    if (parsed.positional.size() > 2) {
        throw UsageError("catalogue coverage expects at most one folder");
    }
    const std::filesystem::path folder = parsed.positional.size() == 2
                                             ? path_from_argument(parsed.positional[1])
                                             : cache_option(parsed);
    const starbench::CatalogueCoverage coverage = starbench::describe_catalogue(folder);
    std::cout << "folder:    " << path_text(folder) << '\n'
              << "tiles:     " << coverage.tiles << " (HEALPix order " << coverage.order << ", "
              << short_number(coverage.area, 6) << " square degrees)\n";
    if (coverage.tiles > 0) {
        std::cout << "complete:  G <= " << short_number(coverage.faintest_common, 6)
                  << " in every tile, G <= " << short_number(coverage.faintest, 6)
                  << " in the deepest\n";
    }
    std::cout << "stars:     " << coverage.sources << '\n'
              << "spectra:   " << coverage.spectra << '\n'
              << "size:      " << mebibyte_text(coverage.bytes) << '\n';
    return EXIT_SUCCESS;
}

int run_catalogue(Arguments arguments) {
    const Command& command = *find_command("catalogue");
    constexpr std::array<std::string_view, 10> value_options{
        "--centre", "--radius", "--limit",         "--count",        "--epoch",
        "--local",  "--cache",  "--spectra-limit", "--most-spectra", "--bulk-limit"};
    constexpr std::array<std::string_view, 5> flag_options{"--spectra", "--csv", "--offline",
                                                           "--whole-sky", "--plan"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("catalogue expects query, download, build, coverage or clear-cache");
    }
    const std::string& action = parsed.positional[0];
    // Each action takes only its own options.
    const auto allow = [&](std::initializer_list<std::string_view> allowed) {
        std::vector<std::string> given = parsed.flags;
        for (const auto& option : parsed.options) {
            given.push_back(option.first);
        }
        for (const std::string& name : given) {
            if (std::find(allowed.begin(), allowed.end(), name) == allowed.end()) {
                throw UsageError("catalogue " + action + " does not take " + name);
            }
        }
    };
    try {
        if (action == "query") {
            allow({"--centre", "--radius", "--limit", "--count", "--epoch", "--local", "--cache",
                   "--spectra", "--csv", "--offline", "--bulk-limit"});
            if (parsed.positional.size() != 1) {
                throw UsageError("catalogue query takes no further arguments");
            }
            return run_catalogue_query(parsed);
        }
        if (action == "download") {
            allow({"--whole-sky", "--centre", "--radius", "--limit", "--spectra", "--spectra-limit",
                   "--most-spectra", "--plan", "--local", "--cache", "--bulk-limit"});
            return run_catalogue_download(parsed);
        }
        if (action == "build") {
            allow({"--centre", "--radius", "--limit", "--spectra", "--spectra-limit", "--cache"});
            return run_catalogue_build(parsed);
        }
        if (action == "coverage") {
            allow({"--cache"});
            return run_catalogue_coverage(parsed);
        }
        if (action == "clear-cache") {
            allow({"--cache"});
            if (parsed.positional.size() != 1) {
                throw UsageError("catalogue clear-cache takes no folder; give it with --cache");
            }
            const std::filesystem::path folder = cache_option(parsed);
            if (clears_local_catalogue(folder)) {
                throw std::runtime_error("clearing " + path_text(folder) +
                                         " would delete the downloaded catalogue in its "
                                         "standard folder; to remove that catalogue, "
                                         "delete its folder yourself: " +
                                         path_text(starbench::standard_local_catalogue_folder()));
            }
            const std::uint64_t bytes = starbench::catalogue_size(folder);
            starbench::clear_catalogue(folder);
            std::cout << "cleared:   " << path_text(folder) << " (" << mebibyte_text(bytes)
                      << ")\n";
            return EXIT_SUCCESS;
        }
    } catch (const std::invalid_argument& error) {
        throw UsageError(error.what());
    }
    throw UsageError("unknown action '" + action +
                     "' of catalogue (use query, download, build, coverage or clear-cache)");
}

// --- The object catalogue of Annotation --------------------------------------------------------

void print_object_catalogue(
    const std::filesystem::path& folder,
    std::span<const starbench::ObjectCatalogueFile> files = starbench::object_catalogue_files()) {
    const starbench::ObjectCatalogueState state = starbench::object_catalogue_state(folder, files);
    std::cout << "folder:    " << path_text(folder) << '\n';
    for (std::size_t i = 0; i < files.size(); ++i) {
        std::cout << (state.present[i] ? "present:   " : "missing:   ") << files[i].name << " ("
                  << files[i].bytes << " bytes, " << files[i].title << ")\n"
                  << "           " << files[i].url << "\n"
                  << "           " << files[i].licence << '\n';
    }
    std::cout << "complete:  " << (state.complete() ? "yes" : "no") << '\n';
}

/// The files of the sets that --set names (separated by commas); the object catalogue's
/// without it.
std::vector<starbench::ObjectCatalogueFile> object_files(const ParsedArguments& parsed) {
    const auto base = starbench::object_catalogue_files();
    if (!parsed.option("--set")) {
        return {base.begin(), base.end()};
    }
    std::vector<starbench::ObjectCatalogueFile> files;
    std::string current;
    const std::string text = *parsed.option("--set") + ",";
    for (const char c : text) {
        if (c != ',') {
            current += c;
            continue;
        }
        if (current.empty()) {
            continue;
        }
        const starbench::ObjectCatalogueSet* set = starbench::find_object_catalogue_set(current);
        if (set == nullptr) {
            throw UsageError("there is no set '" + current +
                             "' of the object catalogue (objects sets lists them)");
        }
        files.insert(files.end(), set->files.begin(), set->files.end());
        current.clear();
    }
    if (files.empty()) {
        throw UsageError("--set expects the names of sets, separated by commas");
    }
    return files;
}

void print_object_sets(const std::filesystem::path& folder) {
    std::cout << "folder:    " << path_text(folder) << '\n';
    for (const starbench::ObjectCatalogueSet& set : starbench::object_catalogue_sets()) {
        std::uint64_t bytes = 0;
        for (const starbench::ObjectCatalogueFile& file : set.files) {
            bytes += file.bytes;
        }
        const bool stored = starbench::object_catalogue_state(folder, set.files).complete();
        std::cout << (stored ? "present:   " : "missing:   ") << set.identifier << " (" << set.title
                  << ", " << bytes << " bytes)\n"
                  << "           " << set.source << '\n';
    }
}

int run_objects(Arguments arguments) {
    const Command& command = *find_command("objects");
    constexpr std::array<std::string_view, 2> value_options{"--folder", "--set"};
    constexpr std::array<std::string_view, 0> flag_options{};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty()) {
        throw UsageError("objects expects status, sets, download or install");
    }
    const std::vector<starbench::ObjectCatalogueFile> files = object_files(parsed);
    const std::string& action = parsed.positional[0];
    const std::filesystem::path folder = parsed.option("--folder")
                                             ? path_from_argument(*parsed.option("--folder"))
                                             : starbench::standard_object_catalogue_folder();
    if (folder.empty()) {
        throw std::runtime_error("cannot tell where the object catalogue goes; give a folder "
                                 "with --folder");
    }
    if (action == "status") {
        if (parsed.positional.size() != 1) {
            throw UsageError("objects status takes no further arguments");
        }
        print_object_catalogue(folder, files);
        return EXIT_SUCCESS;
    }
    if (action == "sets") {
        if (parsed.positional.size() != 1 || parsed.option("--set")) {
            throw UsageError("objects sets takes no further arguments");
        }
        print_object_sets(folder);
        return EXIT_SUCCESS;
    }
    if (action == "download") {
        if (parsed.positional.size() != 1) {
            throw UsageError("objects download takes no files; to install files, use objects "
                             "install");
        }
        std::signal(SIGINT, &on_interrupt);
        std::signal(SIGTERM, &on_interrupt);
        starbench::ObjectCatalogueControl control;
        control.cancel = &interrupted;
        control.messages = [](std::string_view message) { std::cerr << message << '\n'; };
        const auto transport = command_line_transport();
        try {
            starbench::download_object_catalogue(folder, *transport, control, files);
        } catch (const starbench::CatalogueCancelled&) {
            throw std::runtime_error("the download was stopped; the files fetched completely "
                                     "stay in " +
                                     path_text(folder));
        }
        print_object_catalogue(folder, files);
        return EXIT_SUCCESS;
    }
    if (action == "install") {
        if (parsed.positional.size() < 2) {
            throw UsageError("objects install expects the files to install");
        }
        std::vector<std::filesystem::path> given;
        for (std::size_t i = 1; i < parsed.positional.size(); ++i) {
            given.push_back(path_from_argument(parsed.positional[i]));
        }
        for (const std::string& name : starbench::install_object_catalogue_files(folder, given)) {
            std::cout << "installed: " << name << '\n';
        }
        print_object_catalogue(folder);
        return EXIT_SUCCESS;
    }
    throw UsageError("unknown action '" + action +
                     "' of objects (use status, sets, download or install)");
}

// --- The plate solver ----------------------------------------------------------------------------

int run_solve(Arguments arguments) {
    const Command& command = *find_command("solve");
    constexpr std::array<std::string_view, 13> value_options{
        "--centre", "--scale",         "--focal-length", "--pixel-size", "--radius",
        "--order",  "--local",         "--cache",        "--timeout",    "--bulk-limit",
        "--blind",  "--skyshot-index", "--external-tool"};
    constexpr std::array<std::string_view, 1> flag_options{"--offline"};
    const ParsedArguments parsed = parse_arguments(arguments, value_options, flag_options);
    if (parsed.help) {
        print_command_usage(std::cout, command);
        return EXIT_SUCCESS;
    }
    check_repeated_options(parsed);
    if (parsed.positional.empty() || parsed.positional.size() > 2) {
        throw UsageError("solve expects the input image and optionally the output file");
    }
    starbench::BlindSolveMode blind = starbench::BlindSolveMode::when_needed;
    if (const auto value = parsed.option("--blind")) {
        const auto mode = starbench::blind_solve_mode_from(*value);
        if (!mode) {
            throw UsageError("--blind takes when_needed, always or off");
        }
        blind = *mode;
    }
    if (const auto value = parsed.option("--skyshot-index")) {
        starbench::set_skyshot_index(path_from_argument(*value));
    }
    if (const auto value = parsed.option("--external-tool")) {
        set_tool_option(*value);
    }

    if (parsed.positional.size() == 2) {
        starbench::check_replaces_one_image(path_from_argument(parsed.positional[1]));
    }
    // The hint: that of an earlier solution, else the header's, with what the options give instead.
    starbench::Image image =
        starbench::load_image_with_pattern(path_from_argument(parsed.positional[0]));
    starbench::PlateSolveHint hint = starbench::hint_from_metadata(image.metadata());
    if (const auto earlier = starbench::read_world_coordinates(image.metadata()).solution) {
        hint.centre = earlier->field_centre(image.width(), image.height());
        hint.pixel_scale = earlier->pixel_scale();
        hint.scale_factors.clear();
    }
    if (parsed.option("--centre")) {
        hint.centre = centre_option(parsed);
    }
    const bool focal_length = parsed.option("--focal-length").has_value();
    const bool pixel_size = parsed.option("--pixel-size").has_value();
    if (parsed.option("--scale") && (focal_length || pixel_size)) {
        throw UsageError("give either --scale or --focal-length with --pixel-size");
    }
    if (focal_length != pixel_size) {
        throw UsageError("--focal-length and --pixel-size go together");
    }
    if (parsed.option("--scale")) {
        const double scale = real_option(parsed, "--scale", 0.0);
        if (!(scale >= 0.01 && scale <= 3600.0)) {
            throw UsageError("--scale takes arcseconds per pixel, from 0.01 to 3600");
        }
        hint.pixel_scale = scale;
        hint.scale_factors.clear();
    } else if (focal_length) {
        const double length = real_option(parsed, "--focal-length", 0.0);
        const double size = real_option(parsed, "--pixel-size", 0.0);
        if (!(length > 0.0) || !(size > 0.0)) {
            throw UsageError("--focal-length (mm) and --pixel-size (um) take positive numbers");
        }
        hint.pixel_scale = starbench::pixel_scale_of(length, size);
        hint.scale_factors.clear();
        if (!(*hint.pixel_scale >= 0.01 && *hint.pixel_scale <= 3600.0)) {
            throw UsageError("--focal-length and --pixel-size give a scale outside 0.01 to 3600 "
                             "arcsec/pixel");
        }
    }
    if (!hint.centre && blind == starbench::BlindSolveMode::off) {
        throw UsageError("the image's header gives no centre (RA and DEC or OBJCTRA and "
                         "OBJCTDEC); give one with --centre, or do not give --blind off");
    }

    starbench::PlateSolveLimits limits;
    limits.blind = blind;
    limits.search_radius = real_option(parsed, "--radius", limits.search_radius);
    if (!(limits.search_radius >= 0.0 && limits.search_radius <= 90.0)) {
        throw UsageError("--radius takes degrees from 0 to 90");
    }
    const double timeout = real_option(parsed, "--timeout", 120.0);
    if (!(timeout >= 0.0 && timeout <= 1e6)) {
        throw UsageError("--timeout takes seconds, 0 for no limit");
    }
    limits.time_budget = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(timeout));
    starbench::PlateSolveOptions options;
    const std::size_t order = count_option(parsed, "--order", 2);
    if (order == 1 || order > 5) {
        throw UsageError("--order takes the order of the distortion, 2 to 5, or 0 for none");
    }
    options.distortion_order = static_cast<int>(order);

    const auto catalogue = catalogue_of(parsed);
    const starbench::QueryControl control = catalogue_control();
    limits.cancel = control.cancel;
    limits.progress = control.progress;
    const starbench::PlateSolveResult result =
        starbench::solve_plate(image, hint, *catalogue, limits, options);
    if (!result.solution) {
        throw std::runtime_error("no solution: " + result.message);
    }
    const starbench::PlateSolution& solution = *result.solution;
    starbench::apply_plate_solution(image.metadata(), solution);
    print_astrometry(image.metadata(), image.width(), image.height());
    const starbench::PlateFitStars& fitted = solution.fit_stars;
    std::cout << "matched:   " << solution.matches.size() << " stars of " << result.detected_stars
              << " found\n"
              << "catalogue: down to G " << fixed_text(fitted.depth, 1) << " from "
              << starbench::plate_fit_source_text(fitted);
    if (fitted.deepened) {
        std::cout << " (the search went to G " << fixed_text(fitted.search_depth, 1) << ")";
    }
    std::cout << '\n'
              << "residual:  " << fixed_text(solution.rms_arcsec, 3) << " arcsec RMS ("
              << fixed_text(solution.rms_pixels, 3) << " pixels)\n"
              << "hint off:  ";
    if (std::isfinite(solution.hint_offset)) {
        std::cout << fixed_text(solution.hint_offset, 4) << " degrees";
    } else {
        std::cout << "no centre given";
    }
    if (std::isfinite(solution.hint_scale_ratio)) {
        std::cout << ", scale x " << fixed_text(solution.hint_scale_ratio, 4);
    }
    std::cout << '\n';
    if (result.blind) {
        std::cout << "blind:     position from " << result.blind->solver << '\n';
    }
    if (parsed.positional.size() == 2) {
        save_output(image, path_from_argument(parsed.positional[1]));
    }
    return EXIT_SUCCESS;
}

int run_command(const Command& command, Arguments arguments) {
    try {
        return command.run(arguments);
    } catch (const UsageError& error) {
        std::cerr << "starbench-cli: " << error.what() << "\n\n";
        print_command_usage(std::cerr, command);
        return exit_usage_error;
    } catch (const std::exception& error) {
        // Image file errors name the file and the problem on one line.
        std::cerr << "starbench-cli: " << error.what() << '\n';
        return exit_file_error;
    }
}

int run(const std::vector<std::string>& arguments) {
    // Acceptances of licence agreements of external tools, as the program and Python keep them.
    use_licence_file(std::nullopt);
    if (!arguments.empty() && !arguments.front().starts_with('-')) {
        const Command* command = find_command(arguments.front());
        if (command == nullptr) {
            std::cerr << "starbench-cli: unknown command '" << arguments.front() << "'\n\n";
            print_usage(std::cerr);
            return exit_usage_error;
        }
        return run_command(*command, Arguments(arguments).subspan(1));
    }

    bool show_help = false;
    bool show_version = false;
    for (const std::string& argument : arguments) {
        if (argument == "--help") {
            show_help = true;
        } else if (argument == "--version") {
            show_version = true;
        } else {
            std::cerr << "starbench-cli: unknown argument '" << argument << "'\n\n";
            print_usage(std::cerr);
            return exit_usage_error;
        }
    }

    if (show_version && !show_help) {
        std::cout << "starbench-cli " << starbench::version() << '\n';
        return EXIT_SUCCESS;
    }

    print_usage(std::cout);
    return EXIT_SUCCESS;
}

} // namespace

namespace starbench::cli {

void print_command_usage(std::ostream& out, std::string_view command) {
    if (const Command* found = find_command(command)) {
        ::print_command_usage(out, *found);
    }
}

std::filesystem::path path_from_argument(const std::string& argument) {
    return ::path_from_argument(argument);
}

std::string path_text(const std::filesystem::path& path) { return ::path_text(path); }

std::optional<GpuDevice> device_option(std::string_view text) {
    const DeviceChoice choice = parse_device(text);
    if (!choice.gpu) {
        return std::nullopt;
    }
    return open_device(choice);
}

const std::atomic<bool>* interruption_flag() {
    std::signal(SIGINT, &on_interrupt);
    std::signal(SIGTERM, &on_interrupt);
    return &interrupted;
}

bool error_stream_is_terminal() { return ::error_stream_is_terminal(); }

void write_parameters(std::ostream& out, const ProcessDeclaration& declaration) {
    ::write_parameter_list(out, declaration, false);
}

std::unique_ptr<StarCatalogue>
command_line_catalogue(const std::optional<std::string>& local,
                       const std::optional<std::string>& cache, bool offline,
                       const std::optional<std::string>& bulk_limit) {
    ParsedArguments parsed;
    if (local) {
        parsed.options.emplace_back("--local", *local);
    }
    if (cache) {
        parsed.options.emplace_back("--cache", *cache);
    }
    if (bulk_limit) {
        parsed.options.emplace_back("--bulk-limit", *bulk_limit);
    }
    if (offline) {
        parsed.flags.emplace_back("--offline");
    }
    return catalogue_of(parsed);
}

} // namespace starbench::cli

#ifdef _WIN32
// On Windows the narrow command line is in the local code page, which cannot hold every file
// name. Take the wide command line and pass it on as UTF-8.
int wmain(int argc, wchar_t* argv[]) {
    starbench::configure_memory_allocator();
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i) {
        const std::u8string text = std::filesystem::path(argv[i]).u8string();
        std::string argument;
        argument.reserve(text.size());
        for (const char8_t c : text) {
            argument.push_back(static_cast<char>(c));
        }
        arguments.push_back(std::move(argument));
    }
    return run(arguments);
}
#else
int main(int argc, char* argv[]) {
    // Before any thread allocates: freed working memory goes back to the system rather than
    // staying with the arenas of the worker threads over a long run.
    starbench::configure_memory_allocator();
    std::vector<std::string> arguments;
    for (int i = 1; i < argc; ++i) {
        arguments.emplace_back(argv[i]);
    }
    return run(arguments);
}
#endif
