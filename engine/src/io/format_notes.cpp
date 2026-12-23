// SPDX-License-Identifier: GPL-3.0-or-later

// What a save loses: the parts of an image its file format does not hold, and the parts of a
// replaced file that were never read (starbench/image_io.h).

#include "io/fits_format.h"
#include "io/format.h"
#include "io/header_text.h"

#include <starbench/frame_weight.h>
#include <starbench/image_io.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace starbench {

namespace {

using detail::sanitize_text;
using detail::trim;

std::string without_spaces(std::string_view text) {
    std::string result(text);
    std::erase(result, ' ');
    return result;
}

const std::string* text_value(const HeaderKeyword& keyword) {
    return std::get_if<std::string>(&keyword.value);
}

/// What the records of a FITS header cut from a keyword with a valid name.
struct Cut {
    bool value = false;
    bool comment = false;
};

// Writes the records as the FITS writer does and reads them back. A comment that is continued
// over several records can come back with other spaces, which is no loss worth a note.
Cut cut_by_fits(const HeaderKeyword& keyword) {
    const std::vector<HeaderKeyword> back =
        detail::read_fits_keyword_records(detail::fits_keyword_records(keyword));
    if (detail::is_commentary_name(*detail::valid_name(keyword.name))) {
        return {}; // long texts go on in further records of the name
    }
    if (back.empty()) {
        return {.value = true}; // a HIERARCH record without room for its text
    }
    Cut cut;
    if (const std::string* text = text_value(keyword)) {
        const std::string* read = text_value(back.front());
        cut.value = read == nullptr ||
                    detail::trim_right(*read) != detail::trim_right(sanitize_text(*text));
    }
    cut.comment =
        without_spaces(back.front().comment) != without_spaces(sanitize_text(keyword.comment));
    return cut;
}

std::string counted(std::size_t count, std::string_view one, std::string_view several) {
    return std::to_string(count) + " " + std::string(count == 1 ? one : several);
}

/// "a", "a and b", "a, b and c".
std::string joined(const std::vector<std::string>& items, std::string_view last) {
    std::string text;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            text += i + 1 == items.size() ? " " + std::string(last) + " " : ", ";
        }
        text += items[i];
    }
    return text;
}

/// The first names of the keywords for a sentence, such as " (GAIN, OFFSET and 3 more)".
std::string shown_names(const std::vector<std::string>& names) {
    constexpr std::size_t most = 3;
    constexpr std::size_t longest = 30;
    std::vector<std::string> shown;
    for (std::size_t i = 0; i < std::min(most, names.size()); ++i) {
        const std::string name = sanitize_text(names[i]);
        shown.push_back(name.size() > longest ? name.substr(0, longest) + "..." : name);
    }
    if (names.size() > most) {
        shown.push_back(std::to_string(names.size() - most) + " more");
    }
    return shown.empty() ? std::string() : " (" + joined(shown, "and") + ")";
}

std::string format_list(const std::vector<FileFormat>& formats, std::string_view last) {
    std::vector<std::string> names;
    for (const FileFormat format : formats) {
        names.emplace_back(format_name(format));
    }
    return joined(names, last);
}

std::string file_name_text(const std::filesystem::path& path) {
    const std::u8string name = path.filename().u8string();
    return {name.begin(), name.end()};
}

} // namespace

std::vector<FormatLoss> format_losses(const Image& image, FileFormat format) {
    const ImageMetadata& metadata = image.metadata();
    const auto kept_by = [&](std::initializer_list<FileFormat> formats) {
        std::vector<FileFormat> kept;
        for (const FileFormat other : formats) {
            // TIFF files are written with one or three channels only.
            const bool written =
                other != FileFormat::tiff || image.channels() == 1 || image.channels() == 3;
            if (other != format && written && format_available(other)) {
                kept.push_back(other);
            }
        }
        return kept;
    };
    std::vector<FormatLoss> losses;
    const auto whole = [&](LostPart part, std::size_t count,
                           std::initializer_list<FileFormat> formats) {
        if (count > 0) {
            losses.push_back({part, count, {}, kept_by(formats)});
        }
    };
    if (!format_keeps_header(format)) {
        const auto count = std::count_if(metadata.keywords.begin(), metadata.keywords.end(),
                                         [](const HeaderKeyword& keyword) {
                                             const auto name = detail::valid_name(keyword.name);
                                             return name && !detail::is_structural_name(*name);
                                         });
        whole(LostPart::keywords, static_cast<std::size_t>(count),
              {FileFormat::fits, FileFormat::xisf});
        whole(LostPart::solution, read_world_coordinates(metadata).solution ? 1 : 0,
              {FileFormat::fits, FileFormat::xisf});
        whole(LostPart::weights, image_weights(metadata, image.channels(), false).empty() ? 0 : 1,
              {FileFormat::fits, FileFormat::xisf});
    }
    if (format != FileFormat::xisf) {
        const bool shown = metadata.display_function && !metadata.display_function->identity();
        whole(LostPart::display_function, shown ? 1 : 0, {FileFormat::xisf});
    }
    if (format == FileFormat::fits) {
        whole(LostPart::icc_profile, metadata.icc_profile.empty() ? 0 : 1,
              {FileFormat::xisf, FileFormat::tiff});
    }
    if (!format_keeps_header(format)) {
        return losses;
    }

    std::map<LostPart, std::vector<std::string>> named;
    for (const HeaderKeyword& keyword : metadata.keywords) {
        const bool blank = trim(keyword.name).empty();
        const auto name = detail::valid_name(keyword.name);
        if (!blank && !name) {
            named[LostPart::invalid_names].emplace_back(trim(keyword.name));
            continue;
        }
        if (name && detail::is_structural_name(*name)) {
            continue; // the writer sets it anew
        }
        const std::string shown = blank ? std::string("a record without a name") : *name;
        if (const auto* number = std::get_if<double>(&keyword.value);
            number != nullptr && !std::isfinite(*number)) {
            named[LostPart::numbers].push_back(shown);
        }
        const std::string* text = text_value(keyword);
        if (sanitize_text(keyword.comment) != keyword.comment ||
            (text != nullptr && sanitize_text(*text) != *text)) {
            named[LostPart::characters].push_back(shown);
        }
        if (format == FileFormat::fits && !blank) {
            const Cut cut = cut_by_fits(keyword);
            if (cut.value) {
                named[LostPart::cut_values].push_back(shown);
            }
            if (cut.comment) {
                named[LostPart::cut_comments].push_back(shown);
            }
        }
    }
    for (auto& [part, names] : named) {
        const bool cut = part == LostPart::cut_values || part == LostPart::cut_comments;
        const std::size_t count = names.size();
        losses.push_back({part, count, std::move(names),
                          cut ? kept_by({FileFormat::xisf}) : std::vector<FileFormat>{}});
    }
    return losses;
}

std::vector<std::string> format_loss_notes(FileFormat format, std::span<const FormatLoss> losses) {
    const std::string name(format_name(format));
    std::vector<std::string> notes;
    // The parts that are left out whole: one sentence for those the same formats hold.
    std::vector<std::pair<std::vector<FileFormat>, std::vector<std::string>>> groups;
    const auto whole = [&](const FormatLoss& loss, std::string text) {
        const auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& candidate) {
            return candidate.first == loss.kept_by;
        });
        if (group != groups.end()) {
            group->second.push_back(std::move(text));
        } else {
            groups.push_back({loss.kept_by, {std::move(text)}});
        }
    };
    for (const FormatLoss& loss : losses) {
        const std::string keywords =
            counted(loss.count, "header keyword", "header keywords") + shown_names(loss.names);
        switch (loss.part) {
        case LostPart::keywords:
            whole(loss, counted(loss.count, "header keyword", "header keywords"));
            break;
        case LostPart::solution:
            whole(loss, "the astrometric solution");
            break;
        case LostPart::weights:
            whole(loss, "the image weights");
            break;
        case LostPart::display_function:
            whole(loss, "the display function");
            break;
        case LostPart::icc_profile:
            whole(loss, "the ICC profile");
            break;
        case LostPart::cut_values:
        case LostPart::cut_comments:
            notes.push_back(name + " has no room for the whole " +
                            (loss.part == LostPart::cut_values ? "text" : "comment") + " of " +
                            keywords + ", which is cut" +
                            (loss.kept_by.empty() ? "."
                                                  : "; save as " + format_list(loss.kept_by, "or") +
                                                        " to keep it whole."));
            break;
        case LostPart::invalid_names:
            notes.push_back(keywords + (loss.count == 1 ? " is" : " are") +
                            " not written: a name has at most 8 characters, only the letters A to "
                            "Z, digits, - and _. Rename the keyword to keep it.");
            break;
        case LostPart::numbers:
            notes.push_back(keywords + (loss.count == 1 ? " is" : " are") +
                            " written without a value: a header holds no infinite or undefined "
                            "numbers.");
            break;
        case LostPart::characters:
            notes.push_back("In " + keywords +
                            ", characters other than plain ASCII are written as '?', since a "
                            "header holds no others.");
            break;
        }
    }
    std::vector<std::string> first;
    for (const auto& [formats, parts] : groups) {
        first.push_back(
            name + " does not hold " + joined(parts, "and") +
            (formats.empty()
                 ? "."
                 : "; save as " + format_list(formats, "or") + " to keep " +
                       (parts.size() > 1 || parts.front().ends_with('s') ? "them." : "it.")));
    }
    notes.insert(notes.begin(), first.begin(), first.end());
    return notes;
}

std::vector<LeftOut> held_beside_image(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        return {};
    }
    std::size_t images = 0;
    try {
        images = list_images(path).size();
        return inspect_image_header(path).left_out;
    } catch (const std::exception&) {
        // An XISF file whose first image cannot be read still has the others.
        return images > 1 ? std::vector<LeftOut>{{LeftOutKind::images, images - 1}}
                          : std::vector<LeftOut>{};
    }
}

std::string left_out_list(std::span<const LeftOut> parts) {
    std::vector<std::string> items;
    for (const LeftOut& part : parts) {
        const std::size_t n = part.count;
        switch (part.kind) {
        case LeftOutKind::images:
            items.push_back(counted(n, "further image", "further images"));
            break;
        case LeftOutKind::tables:
            items.push_back(counted(n, "table", "tables"));
            break;
        case LeftOutKind::extensions:
            items.push_back(counted(n, "other extension", "other extensions"));
            break;
        case LeftOutKind::primary_keywords:
            items.push_back(
                counted(n, "keyword of the primary header", "keywords of the primary header"));
            break;
        case LeftOutKind::solution:
            items.emplace_back("an astrometric solution that cannot be read");
            break;
        case LeftOutKind::layers:
            items.emplace_back("the layers of a Starbench project");
            break;
        case LeftOutKind::previews:
            items.push_back(counted(n, "reduced copy", "reduced copies"));
            break;
        case LeftOutKind::channels:
            items.push_back(counted(n, "extra channel", "extra channels"));
            break;
        case LeftOutKind::properties:
            items.push_back(counted(n, "property", "properties"));
            break;
        case LeftOutKind::id:
            items.emplace_back("the id of the image");
            break;
        case LeftOutKind::resolution:
            items.emplace_back("the resolution");
            break;
        case LeftOutKind::orientation:
            items.emplace_back("the orientation");
            break;
        case LeftOutKind::bounds:
            items.emplace_back("the bounds of the samples");
            break;
        }
    }
    return joined(items, "and");
}

std::vector<std::string> saving_notes(const Image& image, const std::filesystem::path& path,
                                      const SaveOptions& options) {
    const std::optional<FileFormat> format =
        options.format ? options.format : format_from_extension(path);
    if (!format || !format_writable(*format)) {
        return {}; // save_image refuses it
    }
    std::vector<std::string> notes = format_loss_notes(*format, format_losses(image, *format));
    const std::vector<LeftOut> held = held_beside_image(path);
    if (!held.empty()) {
        notes.push_back("the file that was replaced also held " + left_out_list(held) +
                        ", now lost. Save under another name to keep such a file.");
    }
    for (std::string& note : notes) {
        note.insert(0, file_name_text(path) + ": ");
    }
    return notes;
}

void check_replaces_one_image(const std::filesystem::path& path, bool projects) {
    std::size_t images = 1;
    std::size_t tables = 0;
    for (const LeftOut& part : detail::replacement_contents(path)) {
        if (projects && part.kind == LeftOutKind::layers) {
            throw ImageIoError(path,
                               "the file is a Starbench project, and saving would replace its "
                               "layers with one image; choose another file name");
        }
        if (part.kind == LeftOutKind::images) {
            images += part.count;
        } else if (part.kind == LeftOutKind::tables) {
            tables += part.count;
        }
    }
    if (images == 1 && tables == 0) {
        return;
    }
    throw ImageIoError(path, "the file holds " + counted(images, "image", "images") +
                                 (tables > 0 ? " and " + counted(tables, "table", "tables") : "") +
                                 ", and saving would replace everything in it with one image; "
                                 "choose another file name");
}

} // namespace starbench
