// SPDX-License-Identifier: GPL-3.0-or-later

// Writes a synthetic star field (plate_test_support.h) for the tests of 'starbench-cli solve' and
// of starbench.solve in Python: the image as a FITS file with the header keywords a capture
// program writes (OBJCTRA and OBJCTDEC a little off the true centre, FOCALLEN and XPIXSZ for
// the scale, DATE-OBS), and a local catalogue of the field's sky in a folder, built through the
// fake archive (catalogue_test_support.h) as 'catalogue build' builds one. Nothing goes to the
// network. The field is centred at RA 150, Dec +30, 2 arcsec/pixel, turned by 30 degrees.
//
// Usage: make_plate_field <image.fits> <catalogue folder>

#include "catalogue_test_support.h"
#include "plate_test_support.h"

#include <starbench/image_io.h>

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    if (argc != 3) {
        std::cerr << "usage: make_plate_field <image.fits> <catalogue folder>\n";
        return EXIT_FAILURE;
    }
    try {
        starbench::test::FieldSpec spec;
        spec.rotation = 30.0;
        spec.seed = 7;
        starbench::test::SyntheticField field = starbench::test::make_field(spec);
        // 10h 00m 20s, +30 05': 0.1 degrees off the true centre. FOCALLEN and XPIXSZ give
        // 2.06 arcsec/pixel, 3 % off.
        field.image.metadata().keywords = {{"OBJCTRA", std::string("10 00 20"), ""},
                                           {"OBJCTDEC", std::string("+30 05 00"), ""},
                                           {"FOCALLEN", 400.0, "mm"},
                                           {"XPIXSZ", 4.0, "um"},
                                           {"DATE-OBS", std::string("2024-03-01T22:00:00"), ""}};
        const std::filesystem::path image_path(argv[1]);
        if (image_path.has_parent_path()) {
            std::filesystem::create_directories(image_path.parent_path());
        }
        starbench::save_image(field.image, image_path);

        starbench::test::FakeArchive archive(field.sky);
        starbench::CatalogueBuildRequest request;
        request.centre = spec.centre;
        request.radius = 1.0;
        request.magnitude_limit = 20.0;
        starbench::build_local_catalogue(std::filesystem::path(argv[2]), request, archive);
    } catch (const std::exception& error) {
        std::cerr << "make_plate_field: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
