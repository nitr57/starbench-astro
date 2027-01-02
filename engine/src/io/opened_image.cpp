// SPDX-License-Identifier: GPL-3.0-or-later

// The colour pattern of an image that leaves its file: what name_cfa_pattern_as_loaded and
// load_image_with_pattern of starbench/image_io.h do.

#include <starbench/colour_filter_array.h>
#include <starbench/image_io.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <variant>

namespace starbench {

bool name_cfa_pattern_as_loaded(Image& image, const ImageFileInfo& file) {
    return name_cfa_pattern_as_loaded(image.metadata(), image.channels(), image.height(), file);
}

bool name_cfa_pattern_as_loaded(ImageMetadata& metadata, std::size_t channels, std::size_t height,
                                const ImageFileInfo& file, std::size_t x, std::size_t y) {
    CfaReading loaded = read_cfa_pattern(metadata, channels, height, &file);
    if (loaded.pattern) {
        loaded.pattern = loaded.pattern->shifted(x, y);
    }
    const CfaReading alone = read_cfa_pattern(metadata, channels, height);
    // What the reader found: the pattern of the pixels, or the element's pattern that no
    // debayering knows, which a BAYERPAT of another pattern must not stand in for.
    std::string found;
    if (loaded.pattern) {
        if (alone.pattern == loaded.pattern) {
            return false;
        }
        found = loaded.pattern->text();
    } else if (loaded.unrecognised && !file.cfa_pattern.empty()) {
        // The element's pattern, whether the header has a BAYERPAT or not, known or not; left
        // alone where the header names it already, without offsets.
        found = file.cfa_pattern;
        const auto named = [&metadata](const char* name) {
            return std::find_if(
                metadata.keywords.begin(), metadata.keywords.end(),
                [name](const HeaderKeyword& keyword) { return keyword.name == name; });
        };
        const auto present = named("BAYERPAT");
        const auto* text = present != metadata.keywords.end()
                               ? std::get_if<std::string>(&present->value)
                               : nullptr;
        if (text != nullptr && *text == found && named("XBAYROFF") == metadata.keywords.end() &&
            named("YBAYROFF") == metadata.keywords.end()) {
            return false;
        }
    } else {
        return false;
    }
    std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
        return keyword.name == "XBAYROFF" || keyword.name == "YBAYROFF";
    });
    const auto bayer =
        std::find_if(metadata.keywords.begin(), metadata.keywords.end(),
                     [](const HeaderKeyword& keyword) { return keyword.name == "BAYERPAT"; });
    if (bayer != metadata.keywords.end()) {
        bayer->value = found;
    } else {
        metadata.keywords.push_back(
            {"BAYERPAT", found, "colour filter array pattern of the pixels"});
    }
    return true;
}

Image load_image_with_pattern(const std::filesystem::path& path, const LoadOptions& options,
                              const ExecutionContext& context) {
    Image image = load_image(path, options, context);
    if (image.channels() == 1) {
        ImageFileInfo file = inspect_image_header(path, options.image);
        if (!file.row_order && file.format == FileFormat::fits) {
            file.row_order = options.default_row_order;
        }
        name_cfa_pattern_as_loaded(image, file);
    }
    return image;
}

} // namespace starbench
