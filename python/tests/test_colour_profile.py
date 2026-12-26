# SPDX-License-Identifier: GPL-3.0-or-later

"""Colour profiles: colour_profile, the process convert_to_srgb on images, files and documents,
and the warning of save_image for PNG and JPEG. The profiles are built here from published
numbers, after ICC.1:2001-04 (matrix and tone curves)."""

import struct
import warnings

import numpy as np
import pytest
import starbench
from support import EXTENSIONS, built_formats, make_image, run_cli

# The colorants of Adobe RGB (1998) under D50, by row X, Y, Z, as its encoding specification
# prints them for ICC profiles; the exponent 2.19921875 = 563 / 256.
ADOBE_RGB = ((0.60974, 0.20528, 0.14919), (0.31111, 0.62567, 0.06322), (0.01947, 0.06087, 0.74457))
NAME = "Adobe RGB (1998)"


def profile(name=NAME, space=b"RGB ", colorants=ADOBE_RGB, exponent=563):
    """The bytes of a display profile of version 2.4, with every tag that the specification
    requires (table 25)."""
    text = name.encode("ascii") + b"\0"
    tags = [(b"desc", b"desc" + bytes(4) + struct.pack(">I", len(text)) + text + bytes(78)),
            (b"cprt", b"text" + bytes(4) + b"Made for a test, no copyright\0"),
            (b"wtpt", b"XYZ " + bytes(4) + struct.pack(">3i", 63190, 65536, 54061))]
    for i, colour in enumerate((b"r", b"g", b"b")):
        numbers = [round(row[i] * 65536) for row in colorants]
        tags.append((colour + b"XYZ", b"XYZ " + bytes(4) + struct.pack(">3i", *numbers)))
        tags.append((colour + b"TRC", b"curv" + bytes(4) + struct.pack(">IH", 1, exponent)))
    table, data = struct.pack(">I", len(tags)), b""
    start = 128 + 4 + 12 * len(tags)
    for signature, content in tags:
        table += signature + struct.pack(">II", start + len(data), len(content))
        data += content + bytes(-len(content) % 4)
    header = (struct.pack(">I", start + len(data)) + bytes(4) + bytes((2, 0x40, 0, 0)) + b"mntr"
              + space + b"XYZ " + bytes(12) + b"acsp" + bytes(28)
              + struct.pack(">3i", 63190, 65536, 54061) + bytes(48))
    assert len(header) == 128
    return header + table + data


def adobe_image():
    image = starbench.Image(make_image())
    image.icc_profile = profile()
    return image


def test_colour_profile_says_what_a_profile_is():
    image = starbench.Image(make_image())
    assert starbench.colour_profile(image) is None
    image.icc_profile = profile()
    assert starbench.colour_profile(image) == {
        "kind": "convertible", "name": NAME, "reason": ""}
    image.icc_profile = profile(name="sRGB")
    assert starbench.colour_profile(image)["kind"] == "convertible"
    image.icc_profile = profile(space=b"CMYK")
    found = starbench.colour_profile(image)
    assert found["kind"] == "not_convertible"
    assert "CMYK" in found["reason"]
    image.icc_profile = b"profile"
    found = starbench.colour_profile(image)
    assert (found["kind"], found["name"]) == ("not_convertible", "")
    assert "damaged" in found["reason"]
    mono = starbench.Image(make_image(channels=1))
    mono.icc_profile = profile()
    assert starbench.colour_profile(mono) is None
    with pytest.raises(TypeError):
        starbench.colour_profile(profile())


def test_convert_to_srgb_converts_in_place():
    # The colours of tests/convert_to_srgb_test.cpp, computed apart from the engine.
    colours = np.array([[0.8, 0.3, 0.2], [0.2, 0.7, 0.4], [1.0, 1.0, 1.0]], np.float32)
    kept = np.array([[0.9201246, 0.2950360, 0.1800939], [-0.4116859, 0.7058664, 0.3802285],
                     [1.0, 1.0, 1.0]])
    desaturated = np.array([[0.9201246, 0.2950360, 0.1800939], [0.0, 0.6715113, 0.4591476],
                            [1.0, 1.0, 1.0]])
    for choice, expected in (("keep", kept), ("desaturate", desaturated)):
        image = starbench.Image(colours.T.reshape(3, 1, 3))
        image.icc_profile = profile()
        starbench.convert_to_srgb(image, outside_colours=choice)
        np.testing.assert_allclose(image.samples.reshape(3, 3).T, expected, atol=1e-6)
        assert starbench.colour_profile(image)["kind"] == "srgb"


def test_convert_to_srgb_fits_colours_into_the_range_unless_told_to_keep_them(tmp_path):
    # Kept, two of the three samples of this colour lie above 1, and an export would take the
    # picture for one in data numbers and write it black.
    image = starbench.Image(np.ones((3, 4, 5), np.float32)
                            * np.array([1.0, 0.0, 1.0], np.float32).reshape(3, 1, 1))
    image.icc_profile = profile()
    before = image.samples.copy()
    with pytest.raises(starbench.ProcessError, match="Choose Desaturate"):
        starbench.convert_to_srgb(image, outside_colours="keep")
    assert np.array_equal(image.samples, before)
    assert image.icc_profile == profile()
    starbench.convert_to_srgb(image)
    expected = np.array([1.0, 0.4164574, 0.8975731]).reshape(3, 1, 1)
    np.testing.assert_allclose(image.samples, np.broadcast_to(expected, (3, 4, 5)), atol=1e-6)
    for extension in [EXTENSIONS[f] for f in built_formats()]:
        with warnings.catch_warnings():
            # FITS says that it does not hold the profile, but nothing is scaled.
            warnings.filterwarnings("error", message=".*data numbers.*")
            warnings.filterwarnings("ignore", message=".*ICC profile.*")
            starbench.save_image(image, tmp_path / f"fits_in{extension}")
            again = starbench.load_image(tmp_path / f"fits_in{extension}")
        assert np.array_equal(again.samples, image.samples)


def test_convert_to_srgb_refuses_what_needs_no_conversion():
    image = starbench.Image(make_image())
    before = image.samples.copy()
    with pytest.raises(starbench.ProcessError, match="has no colour profile"):
        starbench.convert_to_srgb(image)
    assert np.array_equal(image.samples, before)
    image = adobe_image()
    starbench.convert_to_srgb(image)
    before = image.samples.copy()
    with pytest.raises(starbench.ProcessError, match="is sRGB already"):
        starbench.convert_to_srgb(image)
    assert np.array_equal(image.samples, before)


@pytest.mark.parametrize("file_format", [f for f in built_formats() if f in ("xisf", "tiff")])
def test_the_command_line_converts_files_as_python_does(tmp_path, file_format):
    source = tmp_path / f"adobe{EXTENSIONS[file_format]}"
    target = tmp_path / f"srgb{EXTENSIONS[file_format]}"
    image = adobe_image()
    starbench.save_image(image, source)
    # The file keeps the samples and the profile until someone converts them.
    loaded = starbench.load_image(source)
    assert np.array_equal(loaded.samples, image.samples)
    assert loaded.icc_profile == image.icc_profile
    assert f'"{NAME}"' in run_cli("header", source, "--properties")
    run_cli("apply", "convert_to_srgb", source, target)
    starbench.convert_to_srgb(image)
    converted = starbench.load_image(target)
    assert np.array_equal(converted.samples, image.samples)
    assert converted.icc_profile == image.icc_profile
    assert starbench.colour_profile(converted)["kind"] == "srgb"


def test_a_document_converts_every_layer_whatever_is_selected():
    image = adobe_image()
    document = starbench.Document(image)
    hidden = document.add_pixel_layer(make_image(seed=2), name="Hidden")
    document.set_layer_visible(hidden, False)
    document.select_rectangle(2, 2, 5, 5)
    document.apply("convert_to_srgb", layer=document.layer_ids[0])
    for layer, seed in zip(document.layers, (1, 2)):
        alone = starbench.Image(make_image(seed=seed))
        alone.icc_profile = image.icc_profile
        starbench.convert_to_srgb(alone)
        assert np.array_equal(layer.pixels, alone.samples)
    assert document.selection is not None
    assert document.icc_profile != image.icc_profile
    document.undo()
    assert document.icc_profile == image.icc_profile
    assert np.array_equal(document.layers[0].pixels, image.samples)


@pytest.mark.parametrize("extension", [".png", ".jpg"])
def test_an_export_warns_of_a_foreign_profile(tmp_path, extension):
    image = adobe_image()
    path = tmp_path / f"adobe{extension}"
    with pytest.warns(UserWarning, match="Convert to sRGB") as caught:
        starbench.save_image(image, path)
    assert len(caught) == 1
    assert f'"{NAME}"' in str(caught[0].message)
    # The file is the one that an image without a profile gives.
    with warnings.catch_warnings():
        warnings.simplefilter("error")
        plain = starbench.Image(make_image())
        starbench.save_image(plain, tmp_path / f"plain{extension}")
        assert path.read_bytes() == (tmp_path / f"plain{extension}").read_bytes()
        starbench.convert_to_srgb(image)
        starbench.save_image(image, path)
        # Other formats keep the profile and have nothing to warn of.
        if "xisf" in built_formats():
            starbench.save_image(adobe_image(), tmp_path / "adobe.xisf")
