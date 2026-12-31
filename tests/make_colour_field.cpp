// SPDX-License-Identifier: GPL-3.0-or-later

// Writes a synthetic field for the colour calibration (plate_test_support.h, make_colour_field)
// for the tests of 'starbench-cli apply spectrophotometric_colour_calibration' and of
// starbench.calibrate_colour in Python: black-body stars rendered through the ideal bands with
// the channel gains 0.7, 1 and 0.55, as colour.fits with its solution in the header keywords and
// as unsolved.fits without (but with the position and scale a capture program writes), and a
// local catalogue of the field's stars with their spectra in the folder catalogue, built through
// the fake archive (catalogue_test_support.h) as 'catalogue build' builds one. Nothing goes to
// the network. The field is centred at RA 150, Dec +30, 3 arcsec/pixel, turned by 20 degrees.
// With without-spectra the catalogue has the same stars with their magnitudes but no spectrum
// (the stars are calibrated through their colour index BP - RP).
//
// Usage: make_colour_field <folder> [without-spectra|duo]

#include "catalogue_test_support.h"
#include "plate_test_support.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/image_io.h>
#include <starbench/world_coordinates.h>

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

int main(int argc, char* argv[]) {
    const bool without_spectra = argc == 3 && std::string_view(argv[2]) == "without-spectra";
    const bool duo = argc == 3 && std::string_view(argv[2]) == "duo";
    if (argc != 2 && !without_spectra && !duo) {
        std::cerr << "usage: make_colour_field <folder> [without-spectra|duo]\n";
        return EXIT_FAILURE;
    }
    try {
        const std::filesystem::path folder(argv[1]);
        std::filesystem::create_directories(folder);
        starbench::test::ColourFieldSpec spec;
        if (duo) {
            auto parameters =
                starbench::find_process(starbench::duo_narrowband_identifier)->default_parameters();
            parameters.set("colour_sensor", std::string("spcc.sony_imx477"));
            spec.camera = std::make_shared<starbench::CameraResponse>(
                starbench::colour_settings_of(parameters).camera);
        }
        if (without_spectra) {
            spec.spectrum_share = 0.0;
        }
        starbench::test::ColourField field = starbench::test::make_colour_field(spec);
        starbench::save_image(field.image, folder / "colour.fits");
        starbench::remove_world_coordinates(field.image.metadata());
        starbench::save_image(field.image, folder / "unsolved.fits");

        starbench::test::FakeArchive archive(field.sky);
        archive.spectrum_of = [&](std::int64_t source_id) { return field.spectra.at(source_id); };
        starbench::CatalogueBuildRequest request;
        request.centre = spec.centre;
        request.radius = 1.0;
        request.magnitude_limit = 20.0;
        request.spectra = true;
        request.spectra_limit = 15.0;
        starbench::build_local_catalogue(folder / "catalogue", request, archive);
    } catch (const std::exception& error) {
        std::cerr << "make_colour_field: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
