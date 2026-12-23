# SPDX-License-Identifier: GPL-3.0-or-later

"""What a saved file holds of an image and what it does not: the colour pattern of raw frames
whatever the row order of their file, the notes of a save, and the files a save does not replace.
Every case runs through starbench.load_image and save_image and through the command-line program.
The files are built by hand."""

import base64
import os
import re
import struct
import subprocess
import warnings

import numpy as np
import pytest

import starbench
from support import built_formats

FORMATS = built_formats()
COLOURS = {"R": 0.75, "G": 0.5, "B": 0.25}
SHAPES = [(12, 10), (13, 10), (12, 11), (13, 11)]


def command(*arguments, exit_code=0, stream="stderr"):
    """Runs the command-line program; returns its error stream, or its output."""
    program = os.environ.get("STARBENCH_TEST_CLI")
    if not program:
        pytest.skip("STARBENCH_TEST_CLI is not set (run the tests through ctest)")
    result = subprocess.run([program, *map(str, arguments)], capture_output=True, text=True,
                            check=False)
    assert result.returncode == exit_code, result.stderr
    return getattr(result, stream)


def record(name, value, comment=""):
    if isinstance(value, bool):
        text = f"{'T' if value else 'F':>20}"
    elif isinstance(value, str):
        text = f"'{value:<8}'"
    else:
        text = f"{value:>20}"
    line = f"{name:<8}= {text}" + (f" / {comment}" if comment else "")
    assert len(line) <= 80
    return line.ljust(80)


def hdu(first, records, data=b""):
    header = "".join([first, *records, "END".ljust(80)]).encode("ascii")
    header += b" " * (-len(header) % 2880)
    return header + data + b"\0" * (-len(data) % 2880)


def image_records(samples):
    axes = samples.shape[::-1]
    return [record("BITPIX", -32), record("NAXIS", len(axes)),
            *(record(f"NAXIS{i + 1}", n) for i, n in enumerate(axes))]


def fits_primary(samples, *records):
    return hdu(record("SIMPLE", True), [*image_records(samples), *records],
               samples.astype(">f4").tobytes())


def fits_image_extension(samples):
    return hdu(record("XTENSION", "IMAGE"),
               [*image_records(samples), record("PCOUNT", 0), record("GCOUNT", 1)],
               samples.astype(">f4").tobytes())


def fits_table():
    return hdu(record("XTENSION", "BINTABLE"),
               [record("BITPIX", 8), record("NAXIS", 2), record("NAXIS1", 4),
                record("NAXIS2", 2), record("PCOUNT", 0), record("GCOUNT", 1),
                record("TFIELDS", 1), record("TFORM1", "1E")], bytes(8))


def write_xisf(path, samples, inside="", attributes="", images=1):
    data = base64.b64encode(samples.astype("<f4").tobytes()).decode("ascii")
    height, width = samples.shape
    image = (f'<Image geometry="{width}:{height}:1" sampleFormat="Float32" bounds="0:1" '
             f'colorSpace="Gray" location="embedded" {attributes}>'
             f'<Data encoding="base64">{data}</Data>{inside}</Image>')
    xml = ('<?xml version="1.0" encoding="UTF-8"?><xisf version="1.0">' + image * images +
           "</xisf>").encode("utf-8")
    path.write_bytes(b"XISF0100" + struct.pack("<II", len(xml), 0) + xml)


def write_tiff(path, pages):
    """A TIFF file of 8-bit pages: (width, height, samples per pixel, NewSubfileType)."""
    out = bytearray(b"II*\0" + struct.pack("<I", 0))
    link = 4
    for width, height, samples, kind in pages:
        pixels = len(out)
        out += bytes(range(1, width * height * samples + 1))
        out += b"\0" * (len(out) % 2)
        bits = len(out)
        out += struct.pack("<4H", 8, 8, 8, 8)
        entries = [(254, 4, 1, kind), (256, 4, 1, width), (257, 4, 1, height),
                   (258, 3, samples, 8 if samples == 1 else bits), (259, 3, 1, 1),
                   (262, 3, 1, 1 if samples < 3 else 2), (273, 4, 1, pixels),
                   (277, 3, 1, samples), (278, 4, 1, height),
                   (279, 4, 1, width * height * samples)]
        if samples == 4:
            entries.append((338, 3, 1, 2))
        struct.pack_into("<I", out, link, len(out))
        out += struct.pack("<H", len(entries))
        for entry in entries:
            out += struct.pack("<HHII", *entry)
        link = len(out)
        out += struct.pack("<I", 0)
    path.write_bytes(out)


def mosaic(pattern, height, width):
    """The samples of a frame, top row first, whose colours are flat; pattern names the top left."""
    cell = np.array([COLOURS[c] for c in pattern], dtype=np.float32).reshape(2, 2)
    return np.tile(cell, (height, width))[:height, :width]


def write_raw_frame(path, source, pattern, height, width):
    samples = mosaic(pattern, height, width)
    if source == "xisf":
        write_xisf(path, samples,
                   f'<ColorFilterArray pattern="{pattern}" width="2" height="2"/>')
        return
    stored = samples if source == "top-down" else samples[::-1]
    # BAYERPAT of a FITS file names the pixels as the file stores them.
    names = {value: name for name, value in COLOURS.items()}
    bayer = "".join(names[float(v)] for v in stored[:2, :2].ravel())
    path.write_bytes(fits_primary(stored, record("ROWORDER", source.upper()),
                                  record("BAYERPAT", bayer)))


def check_named_pattern(path):
    """That BAYERPAT of a file written top row first names the colours of its pixels."""
    header = {k.name: k.value for k in starbench.read_header(path)}
    image = starbench.load_image(path)
    pattern = header["BAYERPAT"]
    np.testing.assert_array_equal(image.samples[0], mosaic(pattern, image.height, image.width))
    assert "XBAYROFF" not in header


def check_debayered(image):
    inner = np.asarray(image.samples)[:, 3:-3, 3:-3]
    for plane, colour in zip(inner, "RGB"):
        np.testing.assert_allclose(plane, COLOURS[colour], atol=1e-6)


@pytest.mark.parametrize("height, width", SHAPES)
@pytest.mark.parametrize("source", ["top-down", "bottom-up", "xisf"])
@pytest.mark.parametrize("extension", ["fits", "xisf"])
@pytest.mark.parametrize("way", ["python", "convert", "apply"])
def test_a_saved_frame_names_its_colours(tmp_path, way, extension, source, height, width):
    if "xisf" not in FORMATS and "xisf" in (extension, source):
        pytest.skip("XISF not built in")
    frame = tmp_path / ("frame.xisf" if source == "xisf" else "frame.fits")
    write_raw_frame(frame, source, "RGGB", height, width)
    saved = tmp_path / f"saved.{extension}"
    if way == "python":
        starbench.save_image(starbench.load_image(frame), saved)
    elif way == "convert":
        command("convert", frame, saved)
    else:
        command("apply", "pixel_math", frame, saved, "--expression", "v")
    check_named_pattern(saved)
    # Read again, by the steps on images and by those on files: the row order counts once.
    colour, report = starbench.debayer_image(starbench.load_image(saved))
    assert report["pattern"] == "RGGB"
    check_debayered(colour)
    for name, given in (("from_frame", frame), ("from_saved", saved)):
        command("debayer", tmp_path / name, given, "--format", "fits", "--quiet")
        check_debayered(starbench.load_image(next((tmp_path / name).iterdir())))


@pytest.mark.parametrize("height, width", SHAPES)
@pytest.mark.parametrize("source", ["top-down", "bottom-up", "xisf"])
def test_debayer_image_takes_the_pattern_of_the_file(tmp_path, source, height, width):
    if source == "xisf" and "xisf" not in FORMATS:
        pytest.skip("XISF not built in")
    frame = tmp_path / ("frame.xisf" if source == "xisf" else "frame.fits")
    write_raw_frame(frame, source, "GRBG", height, width)
    colour, report = starbench.debayer_image(starbench.load_image(frame))
    assert report["pattern"] == "GRBG"
    check_debayered(colour)


def noted(call):
    """The texts of the UserWarnings of a call."""
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter("always")
        call()
    return [str(w.message) for w in caught if w.category is UserWarning]


def notes_both_ways(source, target):
    """The notes of a save by Python and by the command line, which must be the same."""
    before = target.read_bytes() if target.exists() else None
    image = starbench.load_image(source)
    python = noted(lambda: starbench.save_image(image, target))
    if before is None:
        target.unlink()
    else:
        target.write_bytes(before)
    lines = command("convert", source, target).splitlines()
    assert [line.removeprefix("starbench-cli: warning: ") for line in lines] == python
    return python


SOLUTION = [record("CTYPE1", "RA---TAN"), record("CTYPE2", "DEC--TAN"), record("CRVAL1", 10.0),
            record("CRVAL2", 20.0), record("CRPIX1", 2.0), record("CRPIX2", 2.0),
            record("CD1_1", -0.001), record("CD1_2", 0.0), record("CD2_1", 0.0),
            record("CD2_2", 0.001)]
SMALL = np.full((4, 6), 0.5, dtype=np.float32)


@pytest.mark.skipif("tiff" not in FORMATS or "xisf" not in FORMATS, reason="needs all formats")
def test_a_tiff_file_says_what_it_does_not_hold(tmp_path):
    source = tmp_path / "in.fits"
    source.write_bytes(fits_primary(SMALL, record("FILTER", "Ha"), *SOLUTION))
    assert notes_both_ways(source, tmp_path / "out.tif") == [
        "out.tif: TIFF does not hold 11 header keywords and the astrometric solution; save as "
        "FITS or XISF to keep them."]
    # FITS and XISF hold all of it, and an image without anything to lose says nothing.
    assert notes_both_ways(source, tmp_path / "out.fits") == []
    assert notes_both_ways(source, tmp_path / "out.xisf") == []
    source.write_bytes(fits_primary(SMALL))
    assert notes_both_ways(source, tmp_path / "out.tif") == []


@pytest.mark.skipif("tiff" not in FORMATS or "xisf" not in FORMATS, reason="needs all formats")
def test_a_fits_file_says_what_it_does_not_hold(tmp_path):
    image = starbench.Image(SMALL)
    image.icc_profile = b"profile"
    image.display_function = starbench.DisplayFunction(m=(0.1, 0.5, 0.5, 0.5))
    source = tmp_path / "in.xisf"
    assert noted(lambda: starbench.save_image(image, source)) == []
    assert notes_both_ways(source, tmp_path / "out.fits") == [
        "out.fits: FITS does not hold the display function; save as XISF to keep it.",
        "out.fits: FITS does not hold the ICC profile; save as XISF or TIFF to keep it."]
    assert notes_both_ways(source, tmp_path / "out.tif") == [
        "out.tif: TIFF does not hold the display function; save as XISF to keep it."]
    assert notes_both_ways(source, tmp_path / "out.xisf") == []


@pytest.mark.skipif("xisf" not in FORMATS, reason="needs XISF")
def test_keywords_a_header_cannot_hold_are_named(tmp_path):
    source = tmp_path / "in.xisf"
    long = "x" * 90
    write_xisf(source, SMALL,
               '<FITSKeyword name="FOCUSPOSITION" value="1" comment=""/>'
               '<FITSKeyword name="OBSERVER" value="\'Zoë\'" comment=""/>'
               f'<FITSKeyword name="OBJECT" value="\'{long}\'" comment=""/>'
               f'<FITSKeyword name="GAIN" value="100" comment="{long}"/>'
               f'<FITSKeyword name="SITE" value="\'{long}\'" comment="{long}"/>')
    everywhere = [
        "1 header keyword (FOCUSPOSITION) is not written: a name has at most 8 characters, only "
        "the letters A to Z, digits, - and _. Rename the keyword to keep it.",
        "In 1 header keyword (OBSERVER), characters other than plain ASCII are written as '?', "
        "since a header holds no others."]
    assert notes_both_ways(source, tmp_path / "out.xisf") == [
        "out.xisf: " + text for text in everywhere]
    assert notes_both_ways(source, tmp_path / "out.fits") == ["out.fits: " + text for text in [
        "FITS has no room for the whole text of 1 header keyword (OBJECT), which is cut; save as "
        "XISF to keep it whole.",
        "FITS has no room for the whole comment of 1 header keyword (GAIN), which is cut; save "
        "as XISF to keep it whole.", *everywhere]]
    header = {k.name: k for k in starbench.read_header(tmp_path / "out.fits")}
    assert header["SITE"].value == long  # continued over further records, so not named
    assert len(header["OBJECT"].value) < 90 and len(header["GAIN"].comment) < 90

    image = starbench.Image(SMALL)
    image.keywords = [("CCD-TEMP", float("nan"), "")]
    assert noted(lambda: starbench.save_image(image, tmp_path / "nan.fits")) == [
        "nan.fits: 1 header keyword (CCD-TEMP) is written without a value: a header holds no "
        "infinite or undefined numbers."]


GONE = ", now lost. Save under another name to keep such a file."


@pytest.mark.skipif("xisf" not in FORMATS, reason="needs XISF")
def test_saving_over_a_file_says_what_it_also_held(tmp_path):
    path = tmp_path / "in.xisf"
    write_xisf(path, SMALL,
               '<Property id="Observation:Object:Name" type="String">M 1</Property>'
               '<Property id="Instrument:ExposureTime" type="Float32" value="60"/>'
               '<Resolution horizontal="300" vertical="300" unit="inch"/>',
               'id="stack" orientation="90"')
    # The exposure is a keyword of the image, so that its property is not lost.
    assert notes_both_ways(path, path) == [
        "in.xisf: the file that was replaced also held 1 property, the id of the image, the "
        "resolution and the orientation" + GONE]
    # The file is one of Starbench now.
    assert notes_both_ways(path, path) == []


def test_saving_over_a_fits_file_says_what_it_also_held(tmp_path):
    path = tmp_path / "in.fits"
    empty = hdu(record("SIMPLE", True),
                [record("BITPIX", 8), record("NAXIS", 0), record("TELESCOP", "made up")])
    profile = hdu(record("XTENSION", "IMAGE"),
                  [record("BITPIX", 8), record("NAXIS", 1), record("NAXIS1", 5),
                   record("PCOUNT", 0), record("GCOUNT", 1)], b"12345")
    path.write_bytes(empty + fits_image_extension(SMALL) + profile)
    assert notes_both_ways(path, path) == [
        "in.fits: the file that was replaced also held 1 other extension and 1 keyword of the "
        "primary header" + GONE]
    # A solution that cannot be read is not turned with the rows of a file stored bottom up.
    path.write_bytes(fits_primary(SMALL, record("ROWORDER", "BOTTOM-UP"),
                                  record("CTYPE1", "RA---ZEA"), *SOLUTION[1:]))
    assert notes_both_ways(path, path) == [
        "in.fits: the file that was replaced also held an astrometric solution that cannot be "
        "read" + GONE]


@pytest.mark.skipif("tiff" not in FORMATS, reason="needs TIFF")
def test_saving_over_a_tiff_file_says_what_it_also_held(tmp_path):
    path = tmp_path / "in.tif"
    write_tiff(path, [(4, 3, 4, 0), (2, 2, 1, 1)])
    assert notes_both_ways(path, path) == [
        "in.tif: the file that was replaced also held 1 reduced copy and 1 extra channel" + GONE]


def several_images(tmp_path, kind):
    if kind == "xisf":
        path = tmp_path / "several.xisf"
        write_xisf(path, SMALL, images=2)
        return path, "2 images"
    if kind == "tiff":
        path = tmp_path / "several.tif"
        write_tiff(path, [(4, 3, 1, 0), (4, 3, 1, 0), (4, 3, 1, 0)])
        return path, "3 images"
    path = tmp_path / "several.fits"
    if kind == "table":
        path.write_bytes(fits_primary(SMALL) + fits_table())
        return path, "1 image and 1 table"
    path.write_bytes(fits_primary(SMALL) + fits_image_extension(SMALL) + fits_table())
    return path, "2 images and 1 table"


@pytest.mark.parametrize("kind", ["fits", "table", "tiff", "xisf"])
def test_a_file_of_several_images_is_not_replaced(tmp_path, kind):
    if kind in ("tiff", "xisf") and kind not in FORMATS:
        pytest.skip(f"{kind} not built in")
    path, holds = several_images(tmp_path, kind)
    before = path.read_bytes()
    message = (f"the file holds {holds}, and saving would replace everything in it with one "
               "image; choose another file name")
    source = tmp_path / "in.fits"
    source.write_bytes(fits_primary(SMALL))
    image = starbench.Image(SMALL)
    with pytest.raises(starbench.ImageIoError, match=re.escape(message)):
        starbench.save_image(image, path)
    with pytest.raises(starbench.ImageIoError, match=re.escape(message)):
        starbench.save_image(image, path, format="png")
    assert message in command("convert", source, path, exit_code=1)
    assert message in command("apply", "invert", source, path, exit_code=1)
    assert path.read_bytes() == before
    # Reading it and saving under another name works as before.
    command("convert", path, tmp_path / "first.fits")
    assert len(starbench.list_images(path)) == (2 if kind == "xisf" else 1)


@pytest.mark.parametrize("way", ["python", "convert", "apply"])
def test_unreadable_first_image_protects_the_whole_fits_file(tmp_path, way):
    path = tmp_path / "several.fits"
    cube = np.zeros((2, 2, 3, 4), dtype=np.float32)
    before = fits_primary(cube, record("EXTEND", True)) + fits_image_extension(SMALL)
    path.write_bytes(before)
    with pytest.raises(starbench.ImageIoError, match="data with 4 axes"):
        starbench.load_image(path)
    if way == "python":
        with pytest.raises(starbench.ImageIoError, match="choose another file name"):
            starbench.save_image(starbench.Image(SMALL), path)
    else:
        source = tmp_path / "in.fits"
        source.write_bytes(fits_primary(SMALL))
        args = ["convert"] if way == "convert" else ["apply", "invert"]
        assert "choose another file name" in command(*args, source, path, exit_code=1)
    assert path.read_bytes() == before


@pytest.mark.parametrize("damage", ["special records", "cut header", "bad header"])
def test_what_follows_the_image_does_not_stop_the_reading(tmp_path, damage):
    path = tmp_path / "in.fits"
    behind = {"special records": b"?" * 2880, "cut header": fits_table()[:400],
              "bad header": record("XTENSION", "IMAGE").ljust(2880).encode("ascii")}[damage]
    path.write_bytes(fits_primary(SMALL) + behind)
    np.testing.assert_array_equal(starbench.load_image(path).samples[0], SMALL)
    assert notes_both_ways(path, path) == []


def test_a_colour_image_in_fits_is_one_image(tmp_path):
    path = tmp_path / "colour.fits"
    image = starbench.Image(np.stack([SMALL] * 3))
    assert noted(lambda: starbench.save_image(image, path)) == []
    assert noted(lambda: starbench.save_image(image, path)) == []


@pytest.mark.skipif("xisf" not in FORMATS, reason="needs XISF")
def test_a_project_is_not_replaced_with_a_picture(tmp_path):
    path = tmp_path / "project.xisf"
    document = starbench.Document(starbench.Image(SMALL))
    starbench.save_project(document, path)
    before = path.read_bytes()
    message = ("the file is a Starbench project, and saving would replace its layers with one "
               "image; choose another file name")
    source = tmp_path / "in.fits"
    source.write_bytes(fits_primary(SMALL))
    with pytest.raises(starbench.ImageIoError, match=re.escape(message)):
        starbench.save_image(starbench.Image(SMALL), path)
    assert message in command("convert", source, path, exit_code=1)
    assert message in command("apply", "invert", source, path, exit_code=1)
    assert message in command("apply", "invert", path, path, exit_code=1)
    assert path.read_bytes() == before
    # A project still replaces a project, and its picture goes into another file.
    starbench.save_project(document, path)
    command("convert", path, tmp_path / "picture.xisf")
    np.testing.assert_array_equal(starbench.load_image(tmp_path / "picture.xisf").samples[0], SMALL)


@pytest.mark.skipif("fits" not in FORMATS, reason="built without FITS")
@pytest.mark.parametrize("order", ["TOP-DOWN", "BOTTOM-UP"])
def test_info_names_distortion_terms_whatever_the_row_order(tmp_path, order):
    path = tmp_path / "field.fits"
    path.write_bytes(fits_primary(
        np.zeros((12, 10), np.float32), record("ROWORDER", order),
        record("CTYPE1", "RA---TAN"), record("CTYPE2", "DEC--TAN"),
        record("CRVAL1", 10.0), record("CRVAL2", 20.0), record("CRPIX1", 5.5),
        record("CRPIX2", 6.5), record("CD1_1", -0.001), record("CD1_2", 0.0),
        record("CD2_1", 0.0), record("CD2_2", 0.001), record("PV2_3", 0.01)))
    output = command("info", path, stream="stdout")
    assert "solution:  TAN\n" in output
    assert re.search(r"^note: .*PV2_3", output, re.MULTILINE), output
