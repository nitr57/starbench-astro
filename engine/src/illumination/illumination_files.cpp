// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination (starbench/illumination.h): where the master flat of an image is looked for.
//
// The search is bounded and predictable: the image's folder, its subfolders with the usual names
// of masters and calibration files (illumination_flat_folders), the folder above and its
// subfolders so named; one level, no symbolic link followed, a folder with more entries than
// illumination_flat_most_entries passed over whole (so that what is found does not depend on the
// order a file system lists its entries in), and at most illumination_flat_most_headers headers
// read. A candidate must fit the image; of several that fit, none is taken.
//
// Sources, for the comparison of how other programs find masters (docs/architecture.md, "Field
// Illumination"): Siril (the Free-Astro team, GPL-3.0-or-later, https://gitlab.com/free-astro/
// siril), path parsing of master files (siril.readthedocs.io, Pathparsing.html) and its
// preprocessing scripts (scripts/*.ssf: folders biases, flats, darks, lights, process, masters);
// Seti Astro Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro),
// stacking_suite.py (the folder Master_Calibration_Files). Nothing of their code is used.

#include <starbench/illumination.h>

#include "frames/acquisition.h"

#include <starbench/image_io.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <system_error>
#include <utility>
#include <variant>

namespace starbench {

namespace {

namespace fs = std::filesystem;

std::string lower(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::string text_of(const fs::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::string name_of(const fs::path& path) { return text_of(path.filename()); }

/// A keyword's text without the blanks around it; none when missing or empty.
std::optional<std::string> text_keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name != name) {
            continue;
        }
        const auto* text = std::get_if<std::string>(&keyword.value);
        if (text == nullptr) {
            return std::nullopt;
        }
        const auto begin = text->find_first_not_of(' ');
        if (begin == std::string::npos) {
            return std::nullopt;
        }
        return text->substr(begin, text->find_last_not_of(' ') - begin + 1);
    }
    return std::nullopt;
}

/// What one folder holds: its files and folders in name order, without symbolic links.
struct Listing {
    fs::path folder;
    IlluminationFlatPlace place = IlluminationFlatPlace::beside;
    std::vector<fs::path> files;
    std::vector<fs::path> folders;
};

/// Lists a folder; none when it cannot be read or holds too many entries (both recorded).
std::optional<Listing> list_folder(const fs::path& folder, IlluminationFlatPlace place,
                                   IlluminationFlatSearch& search) {
    search.folders.push_back(folder);
    std::error_code error;
    fs::directory_iterator entries(folder, error);
    if (error) {
        search.unreadable.push_back(folder);
        return std::nullopt;
    }
    Listing listing;
    listing.folder = folder;
    listing.place = place;
    std::size_t count = 0;
    for (; entries != fs::directory_iterator(); entries.increment(error)) {
        if (error) {
            search.unreadable.push_back(folder);
            return std::nullopt;
        }
        if (++count > illumination_flat_most_entries) {
            search.bound_reached = true;
            search.refused.push_back({folder, "more than " +
                                                  std::to_string(illumination_flat_most_entries) +
                                                  " entries: not looked through"});
            return std::nullopt;
        }
        std::error_code status_error;
        const fs::file_status status = entries->symlink_status(status_error);
        if (status_error || fs::is_symlink(status)) {
            continue;
        }
        if (fs::is_directory(status)) {
            listing.folders.push_back(entries->path());
        } else if (fs::is_regular_file(status)) {
            listing.files.push_back(entries->path());
        }
    }
    const auto by_name = [](const fs::path& a, const fs::path& b) {
        return a.filename() < b.filename();
    };
    std::sort(listing.files.begin(), listing.files.end(), by_name);
    std::sort(listing.folders.begin(), listing.folders.end(), by_name);
    return listing;
}

bool flat_folder_name(const fs::path& folder) {
    const std::string name = lower(name_of(folder));
    return std::any_of(illumination_flat_folders.begin(), illumination_flat_folders.end(),
                       [&name](std::string_view usual) { return name == usual; });
}

bool same_file(const fs::path& a, const fs::path& b) {
    std::error_code error;
    const bool same = fs::equivalent(a, b, error);
    return !error && same;
}

/// Why a file does not fit the image; none when it fits.
std::optional<std::string> misfit(const ImageFileInfo& info, const fs::path& path,
                                  std::size_t width, std::size_t height, std::size_t channels,
                                  const ImageMetadata& image, bool master) {
    if (info.width != width || info.height != height || info.channels != channels) {
        const auto size = [](std::size_t w, std::size_t h, std::size_t c) {
            return std::to_string(w) + " x " + std::to_string(h) + " in " + std::to_string(c) +
                   (c == 1 ? " channel" : " channels");
        };
        return "another size: " + size(info.width, info.height, info.channels) + ", the image " +
               size(width, height, channels);
    }
    for (const char* axis : {"XBINNING", "YBINNING"}) {
        const auto mine = detail::numeric_keyword(image, axis);
        const auto its = detail::numeric_keyword(info.metadata, axis);
        if (mine && its && *mine != *its) {
            return std::string("another binning: ") + axis + " " + detail::number_text(*its) +
                   ", the image's " + detail::number_text(*mine);
        }
    }
    for (const auto& [keyword, what] : {std::pair<const char*, const char*>{"INSTRUME", "camera"},
                                        std::pair<const char*, const char*>{"FILTER", "filter"}}) {
        const auto mine = text_keyword(image, keyword);
        const auto its = text_keyword(info.metadata, keyword);
        if (mine && its && lower(*mine) != lower(*its)) {
            return std::string("another ") + what + ": " + keyword + " '" + *its +
                   "', the image's '" + *mine + "'";
        }
    }
    const auto type = text_keyword(info.metadata, "IMAGETYP");
    if (type && read_illumination_header(info.metadata).situation != IlluminationSituation::flat) {
        return "IMAGETYP '" + *type + "' names no flat";
    }
    if (master) {
        const std::string name = lower(name_of(path));
        const bool says = (type && lower(*type).find("master") != std::string::npos) ||
                          read_illumination_header(info.metadata).stack ||
                          name.find("master") != std::string::npos ||
                          name.find("stacked") != std::string::npos;
        if (!says) {
            return std::string("a single flat frame, not a master");
        }
    }
    return std::nullopt;
}

std::string place_words(IlluminationFlatPlace place, const fs::path& path) {
    const std::string folder = path.empty() ? std::string() : name_of(path.parent_path());
    switch (place) {
    case IlluminationFlatPlace::beside:
        return "beside the image";
    case IlluminationFlatPlace::beside_folder:
        return "in the subfolder " + folder + " beside the image";
    case IlluminationFlatPlace::above:
        return "in the folder above the image's";
    case IlluminationFlatPlace::above_folder:
        break;
    }
    return "in the subfolder " + folder + " of the folder above the image's";
}

} // namespace

std::string_view illumination_flat_place_identifier(IlluminationFlatPlace place) {
    switch (place) {
    case IlluminationFlatPlace::beside:
        return "beside";
    case IlluminationFlatPlace::beside_folder:
        return "beside_folder";
    case IlluminationFlatPlace::above:
        return "above";
    case IlluminationFlatPlace::above_folder:
        break;
    }
    return "above_folder";
}

std::string_view illumination_flat_origin_identifier(IlluminationFlatOrigin origin) {
    switch (origin) {
    case IlluminationFlatOrigin::chosen:
        return "chosen";
    case IlluminationFlatOrigin::named:
        return "named";
    case IlluminationFlatOrigin::found:
        break;
    }
    return "found";
}

std::string illumination_flat_source_words(const IlluminationFlatSource& source,
                                           const fs::path& path) {
    switch (source.origin) {
    case IlluminationFlatOrigin::chosen:
        return source.place ? "chosen among those found, " + place_words(*source.place, path)
                            : std::string("chosen");
    case IlluminationFlatOrigin::named:
        return "named by the image's HISTORY, found " +
               place_words(source.place.value_or(IlluminationFlatPlace::beside), path);
    case IlluminationFlatOrigin::found:
        break;
    }
    return "found " + place_words(source.place.value_or(IlluminationFlatPlace::beside), path) +
           ", the only master flat there that fits (the HISTORY names none)";
}

bool illumination_flat_wanted(const IlluminationHeader& header, IlluminationSituation situation) {
    if (situation == IlluminationSituation::corrected) {
        return true;
    }
    return situation == IlluminationSituation::stack && !header.mosaic &&
           (header.flat_divided || !header.flat_file.empty());
}

IlluminationFlatSearch find_illumination_flat(const fs::path& image_file, std::size_t width,
                                              std::size_t height, std::size_t channels,
                                              const ImageMetadata& header) {
    IlluminationFlatSearch search;
    // Only the name: folders in the HISTORY are not followed.
    const std::string history = read_illumination_header(header).flat_file;
    search.named = history.substr(
        history.find_last_of("/\\") == std::string::npos ? 0 : history.find_last_of("/\\") + 1);
    if (image_file.empty()) {
        return search;
    }
    std::error_code error;
    const fs::path image = fs::absolute(image_file, error);
    if (error) {
        return search;
    }
    // The folders, in order.
    std::vector<Listing> listings;
    const fs::path beside = image.parent_path();
    const auto add_with_subfolders = [&](const fs::path& folder, IlluminationFlatPlace place,
                                         IlluminationFlatPlace sub_place, const fs::path& skipped) {
        std::optional<Listing> listing = list_folder(folder, place, search);
        if (!listing) {
            return;
        }
        listings.push_back(*listing);
        for (const fs::path& sub : listing->folders) {
            if (flat_folder_name(sub) && (skipped.empty() || !same_file(sub, skipped))) {
                if (std::optional<Listing> inner = list_folder(sub, sub_place, search)) {
                    listings.push_back(std::move(*inner));
                }
            }
        }
    };
    add_with_subfolders(beside, IlluminationFlatPlace::beside, IlluminationFlatPlace::beside_folder,
                        {});
    const fs::path above = beside.parent_path();
    if (!above.empty() && above != beside) {
        add_with_subfolders(above, IlluminationFlatPlace::above,
                            IlluminationFlatPlace::above_folder, beside);
    }

    std::vector<fs::path> looked_at;
    // Whether headers were left unread: then one that fits may not be the only one.
    bool headers_full = false;
    const auto look_at = [&](const Listing& listing, const fs::path& file, bool named) {
        if (same_file(file, image) ||
            std::any_of(looked_at.begin(), looked_at.end(),
                        [&file](const fs::path& seen) { return seen == file; })) {
            return;
        }
        if (search.headers_read >= illumination_flat_most_headers) {
            search.bound_reached = true;
            headers_full = true;
            return;
        }
        looked_at.push_back(file);
        ++search.headers_read;
        try {
            const ImageFileInfo info = inspect_image_header(file);
            if (auto why = misfit(info, file, width, height, channels, header, !named)) {
                search.refused.push_back({file, std::move(*why)});
                return;
            }
            search.candidates.push_back({.path = file, .place = listing.place, .named = named});
        } catch (const std::exception& failure) {
            search.refused.push_back({file, std::string("could not be read: ") + failure.what()});
        }
    };
    // The file the HISTORY names.
    if (!search.named.empty()) {
        const std::string wanted = lower(search.named);
        for (const Listing& listing : listings) {
            for (const fs::path& file : listing.files) {
                if (lower(name_of(file)) == wanted) {
                    look_at(listing, file, true);
                }
            }
        }
        if (search.candidates.size() == 1 && !headers_full) {
            search.taken = 0;
        }
        if (!search.candidates.empty()) {
            return search;
        }
    }
    // Else the masters of flats.
    for (const Listing& listing : listings) {
        for (const fs::path& file : listing.files) {
            if (lower(name_of(file)).find("flat") != std::string::npos &&
                format_from_extension(file)) {
                look_at(listing, file, false);
            }
        }
    }
    if (search.named.empty() && search.candidates.size() == 1 && !headers_full) {
        search.taken = 0;
    }
    return search;
}

} // namespace starbench
