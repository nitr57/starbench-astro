# SPDX-License-Identifier: GPL-3.0-or-later

"""Loading and saving image files: every format of the build, every sample format, metadata,
errors."""

import pathlib
import struct
import zlib

import numpy as np
import pytest

import starbench
from support import EXTENSIONS, built_formats, make_image, run_cli

FORMATS = built_formats()
INTEGER_SAMPLES = {"u8": 255, "u16": 65535, "u32": 4294967295}


def test_available_formats_match_the_build():
    assert starbench.available_formats() == FORMATS
    assert "fits" in FORMATS


@pytest.mark.parametrize("file_format", FORMATS)
@pytest.mark.parametrize("channels", [1, 3])
def test_float_round_trip_is_exact(tmp_path, file_format, channels):
    samples = make_image(channels=channels)
    samples[0, 1, 2] = np.nan
    samples[-1, 3, 4] = -0.5
    samples[-1, 4, 4] = 1.5
    path = tmp_path / f"image{EXTENSIONS[file_format]}"
    starbench.save_image(starbench.Image(samples), path)
    loaded = starbench.load_image(path)
    assert loaded.shape == samples.shape
    np.testing.assert_array_equal(loaded.samples, samples)


@pytest.mark.parametrize("file_format", FORMATS)
@pytest.mark.parametrize("sample_format", sorted(INTEGER_SAMPLES))
def test_integer_round_trip(tmp_path, file_format, sample_format):
    samples = make_image()
    samples[0, 0, 0] = -0.25
    samples[0, 0, 1] = 1.25
    samples[0, 0, 2] = np.nan
    path = tmp_path / f"image{EXTENSIONS[file_format]}"
    # The samples the integers limit are counted, in one UserWarning; the file is written.
    with pytest.warns(UserWarning) as caught:
        starbench.save_image(starbench.Image(samples), str(path), samples=sample_format)
    assert [str(warning.message) for warning in caught] == [
        f"image{EXTENSIONS[file_format]}: written with integer samples ({sample_format}), which "
        "hold 0 to 1 only, so saving limited 1 sample above 1 (the highest 1.25) to 1, 1 below 0 "
        "(the lowest -0.25) to 0, and 1 without a value to 0. Written all the same; a "
        "floating-point format (f32) keeps such samples."]
    loaded = starbench.load_image(str(path)).samples
    largest = INTEGER_SAMPLES[sample_format]
    expected = np.round(np.clip(np.nan_to_num(samples.astype(np.float64), nan=0.0), 0, 1)
                        * largest) / largest
    np.testing.assert_allclose(loaded, expected, rtol=0, atol=1e-6)
    assert loaded[0, 0, 0] == 0.0
    assert loaded[0, 0, 1] == 1.0
    assert loaded[0, 0, 2] == 0.0


@pytest.mark.parametrize("file_format", FORMATS)
def test_format_option_overrides_the_extension(tmp_path, file_format):
    path = tmp_path / "image.data"
    samples = make_image(channels=1)
    starbench.save_image(starbench.Image(samples), path, format=file_format)
    np.testing.assert_array_equal(starbench.load_image(path).samples, samples)


def keywords_for_test():
    return [
        starbench.Keyword("OBJECT", "M 31", "target"),
        starbench.Keyword("EXPTIME", 300.5, "seconds"),
        starbench.Keyword("GAIN", 120, ""),
        starbench.Keyword("FLIPPED", True, "mirrored"),
        starbench.Keyword("HISTORY", None, "processed"),
        starbench.Keyword("OBJECT", "duplicate names keep their order", ""),
    ]


@pytest.mark.parametrize("file_format", [f for f in FORMATS if f in ("fits", "xisf")])
def test_keywords_round_trip(tmp_path, file_format):
    image = starbench.Image(make_image())
    image.keywords = keywords_for_test()
    path = tmp_path / f"image{EXTENSIONS[file_format]}"
    starbench.save_image(image, path, samples="u16")
    assert starbench.load_image(path).keywords == keywords_for_test()


@pytest.mark.parametrize("file_format", [f for f in FORMATS if f in ("xisf", "tiff")])
def test_icc_profile_round_trip(tmp_path, file_format):
    image = starbench.Image(make_image())
    profile = bytes((i * 37) & 0xFF for i in range(300))
    image.icc_profile = profile
    path = tmp_path / f"image{EXTENSIONS[file_format]}"
    starbench.save_image(image, path)
    assert starbench.load_image(path).icc_profile == profile


def display_function_for_test():
    return starbench.DisplayFunction(m=(0.1, 0.2, 1 / 3, 0.5), s=(0.001, 0.002, 0.003, 0.0),
                                     h=(1.0, 0.9, 0.8, 1.0), l=(0.0, -0.1, 0.0, 0.0),
                                     r=(1.0, 1.0, 1.5, 1.0), name="Screen & <stretch>")


def test_display_function_objects():
    identity = starbench.DisplayFunction()
    assert identity.identity
    assert identity.m == (0.5, 0.5, 0.5, 0.5)
    assert identity.s == (0.0, 0.0, 0.0, 0.0)
    assert identity.h == (1.0, 1.0, 1.0, 1.0)
    assert identity.l == (0.0, 0.0, 0.0, 0.0)
    assert identity.r == (1.0, 1.0, 1.0, 1.0)
    assert identity.name == ""
    function = display_function_for_test()
    assert not function.identity
    assert function.m == (0.1, 0.2, 1 / 3, 0.5)
    assert function == display_function_for_test()
    assert function != identity
    assert starbench.DisplayFunction(name="named").identity
    assert "m=(0.1, 0.2" in repr(function) and "Screen & <stretch>" in repr(function)
    with pytest.raises(ValueError, match="0..1"):
        starbench.DisplayFunction(m=(1.5, 0.5, 0.5, 0.5))
    with pytest.raises(ValueError):
        starbench.DisplayFunction(s=(0.6, 0, 0, 0), h=(0.5, 1, 1, 1))
    with pytest.raises(ValueError):
        starbench.DisplayFunction(l=(0.1, 0, 0, 0))
    with pytest.raises(ValueError):
        starbench.DisplayFunction(r=(1, 1, float("inf"), 1))
    with pytest.raises(TypeError, match="four numbers"):
        starbench.DisplayFunction(m=(0.5, 0.5, 0.5))
    with pytest.raises(TypeError, match="four numbers"):
        starbench.DisplayFunction(m="0.5:0.5:0.5:0.5")
    with pytest.raises(TypeError):
        starbench.DisplayFunction((0.5, 0.5, 0.5, 0.5))


def test_display_function_of_an_image():
    image = starbench.Image(make_image())
    assert image.display_function is None
    image.display_function = display_function_for_test()
    assert image.display_function == display_function_for_test()
    assert "display function" in repr(image)
    assert image.copy().display_function == display_function_for_test()
    with pytest.raises(TypeError, match="DisplayFunction or None"):
        image.display_function = (0.5, 0.5, 0.5, 0.5)
    image.display_function = None
    assert image.display_function is None


@pytest.mark.parametrize("sample_format", ["u16", "f32"])
def test_display_function_round_trip(tmp_path, sample_format):
    if "xisf" not in FORMATS:
        pytest.skip("XISF not built in")
    samples = make_image()
    image = starbench.Image(samples)
    image.display_function = display_function_for_test()
    path = tmp_path / "image.xisf"
    starbench.save_image(image, path, samples=sample_format)
    loaded = starbench.load_image(path)
    assert loaded.display_function == display_function_for_test()
    # Read and written again, it stays as it was.
    starbench.save_image(loaded, tmp_path / "again.xisf")
    assert starbench.load_image(tmp_path / "again.xisf").display_function == \
        display_function_for_test()
    # Saved without one, the file has none; the samples are the same either way.
    plain = starbench.Image(samples)
    starbench.save_image(plain, tmp_path / "plain.xisf", samples=sample_format)
    reloaded = starbench.load_image(tmp_path / "plain.xisf")
    assert reloaded.display_function is None
    np.testing.assert_array_equal(reloaded.samples, loaded.samples)


def test_the_command_line_shows_and_keeps_the_display_function(tmp_path):
    if "xisf" not in FORMATS:
        pytest.skip("XISF not built in")
    image = starbench.Image(make_image())
    image.display_function = display_function_for_test()
    path = tmp_path / "image.xisf"
    starbench.save_image(image, path)
    output = run_cli("info", path)
    assert ("display:   m=0.1:0.2:0.3333333333:0.5 s=0.001:0.002:0.003:0 h=1:0.9:0.8:1 "
            "l=0:-0.1:0:0 r=1:1:1.5:1 name=\"Screen & <stretch>\"\n") in output
    starbench.save_image(starbench.Image(make_image()), tmp_path / "plain.xisf")
    assert "display:" not in run_cli("info", tmp_path / "plain.xisf")
    identity = starbench.Image(make_image())
    identity.display_function = starbench.DisplayFunction()
    starbench.save_image(identity, tmp_path / "identity.xisf")
    assert "(identity)" in run_cli("info", tmp_path / "identity.xisf")

    # Read and written: kept exactly. A process that keeps the image linear keeps it; a stretch
    # drops it, since the result would be shown stretched twice.
    run_cli("convert", path, tmp_path / "converted.xisf", "--samples", "u16")
    assert starbench.load_image(tmp_path / "converted.xisf").display_function == \
        display_function_for_test()
    run_cli("apply", "gaussian_blur", path, tmp_path / "blurred.xisf")
    assert starbench.load_image(tmp_path / "blurred.xisf").display_function == \
        display_function_for_test()
    run_cli("apply", "auto_stretch", path, tmp_path / "stretched.xisf")
    assert starbench.load_image(tmp_path / "stretched.xisf").display_function is None


@pytest.mark.parametrize("file_format", [f for f in FORMATS if f != "xisf"])
def test_other_formats_have_no_display_function(tmp_path, file_format):
    image = starbench.Image(make_image())
    image.display_function = display_function_for_test()
    path = tmp_path / f"image{EXTENSIONS[file_format]}"
    with pytest.warns(UserWarning, match="does not hold the display function"):
        starbench.save_image(image, path)
    assert starbench.load_image(path).display_function is None


def test_paths_may_be_str_or_path_like_and_contain_any_character(tmp_path):
    directory = tmp_path / "étoiles 星"
    directory.mkdir()
    path = directory / "nébuleuse.fits"
    samples = make_image(channels=1)
    starbench.save_image(starbench.Image(samples), path)
    np.testing.assert_array_equal(starbench.load_image(str(path)).samples, samples)
    np.testing.assert_array_equal(starbench.load_image(pathlib.PurePath(path)).samples, samples)


def test_loading_a_missing_file_raises_image_io_error(tmp_path):
    with pytest.raises(starbench.ImageIoError, match="missing.fits.*does not exist") as error:
        starbench.load_image(tmp_path / "missing.fits")
    assert isinstance(error.value, OSError)


def test_loading_a_file_that_is_not_an_image(tmp_path):
    path = tmp_path / "text.fits"
    path.write_text("not an image\n")
    with pytest.raises(starbench.ImageIoError, match="text.fits"):
        starbench.load_image(path)


def test_saving_with_an_unknown_extension(tmp_path):
    with pytest.raises(starbench.ImageIoError, match="cannot tell the file format"):
        starbench.save_image(starbench.Image(np.zeros((2, 2))), tmp_path / "image.bmp")
    assert list(tmp_path.iterdir()) == []


def test_saving_into_a_missing_directory(tmp_path):
    with pytest.raises(starbench.ImageIoError, match="image.fits"):
        starbench.save_image(starbench.Image(np.zeros((2, 2))),
                             tmp_path / "missing" / "image.fits")


def test_save_options_are_checked(tmp_path):
    image = starbench.Image(np.zeros((2, 2)))
    with pytest.raises(ValueError, match="sample format 'i16'"):
        starbench.save_image(image, tmp_path / "image.fits", samples="i16")
    with pytest.raises(ValueError, match="file format 'bmp'"):
        starbench.save_image(image, tmp_path / "image.fits", format="bmp")
    with pytest.raises(TypeError):
        starbench.save_image(image, tmp_path / "image.fits", "u16")
    with pytest.raises(TypeError, match="starbench.Image"):
        starbench.save_image(np.zeros((2, 2)), tmp_path / "image.fits")
    assert list(tmp_path.iterdir()) == []


def test_xisf_checksums_are_written_when_asked_for(tmp_path):
    image = starbench.Image(make_image())
    if "xisf" in FORMATS:
        path = tmp_path / "image.xisf"
        starbench.save_image(image, path)
        assert b"checksum=" not in path.read_bytes()
        starbench.save_image(image, path, checksums=True)
        data = bytearray(path.read_bytes())
        assert data.count(b' checksum="sha-256:') == 1
        np.testing.assert_array_equal(starbench.load_image(path).samples, image.samples)
        data[-1] ^= 1
        path.write_bytes(bytes(data))
        with pytest.raises(starbench.ImageIoError, match="does not match its checksum"):
            starbench.load_image(path)
        path.unlink()
    for name in ("image.fits", "image.png"):
        with pytest.raises(ValueError, match="checksums is for XISF files only"):
            starbench.save_image(image, tmp_path / name, checksums=True)
    assert list(tmp_path.iterdir()) == []


def test_command_line_writes_checksums(tmp_path):
    if "xisf" not in FORMATS:
        pytest.skip("XISF is not part of this build")
    source, target = tmp_path / "image.fits", tmp_path / "image.xisf"
    starbench.save_image(starbench.Image(make_image()), source)
    for command in (("convert",), ("apply", "midtone_stretch")):
        run_cli(*command, source, target)
        assert b"checksum=" not in target.read_bytes()
        run_cli(*command, source, target, "--checksums")
        assert target.read_bytes().count(b' checksum="sha-256:') == 1
        starbench.load_image(target)


def test_saving_replaces_an_existing_file(tmp_path):
    path = tmp_path / "image.fits"
    starbench.save_image(starbench.Image(np.full((2, 2), 0.25)), path)
    starbench.save_image(starbench.Image(np.full((2, 2), 0.75)), path)
    assert starbench.load_image(path).samples[0, 0, 0] == 0.75
    assert [p.name for p in tmp_path.iterdir()] == ["image.fits"]


@pytest.mark.parametrize("file_format", [f for f in ("xisf", "tiff") if f not in FORMATS])
def test_formats_not_built_in_give_a_clear_error(tmp_path, file_format):
    with pytest.raises(starbench.ImageIoError, match="not"):
        starbench.save_image(starbench.Image(np.zeros((2, 2))),
                             tmp_path / f"image{EXTENSIONS[file_format]}")


def test_a_float_file_in_data_numbers_opens_as_0_to_1(tmp_path):
    samples = make_image(channels=3) * np.float32(0.5) + np.float32(0.01)
    path = tmp_path / "counts.fits"
    starbench.save_image(starbench.Image(samples * np.float32(65535)), path)
    with pytest.warns(UserWarning, match=r"counts\.fits stored its samples as data numbers "
                      r"\(median [0-9]+\); they were divided by 65535 to the range 0 to 1\. "
                      r"Give as_stored=True"):
        loaded = starbench.load_image(path)
    np.testing.assert_allclose(loaded.samples, samples, rtol=1e-6)
    assert any(k.name == "HISTORY" and "divided by 65535" in k.comment for k in loaded.keywords)
    # Saved, it is 0 to 1 and opens without a warning.
    starbench.save_image(loaded, tmp_path / "scaled.fits")
    np.testing.assert_array_equal(starbench.load_image(tmp_path / "scaled.fits").samples,
                                  loaded.samples)
    # As stored, it stays in data numbers, and the stretches refuse it.
    stored = starbench.load_image(path, as_stored=True)
    np.testing.assert_array_equal(stored.samples, samples * np.float32(65535))
    with pytest.raises(starbench.ProcessError, match="is at or above 1"):
        starbench.apply(stored, "arcsinh_stretch")


def test_a_few_samples_above_1_are_kept(tmp_path):
    samples = make_image(channels=1)
    samples[0, 1, 2] = 40.0
    samples[0, 2, 2] = 3.0
    path = tmp_path / "bright.fits"
    starbench.save_image(starbench.Image(samples), path)
    np.testing.assert_array_equal(starbench.load_image(path).samples, samples)


# --- Export to PNG and JPEG -------------------------------------------------------------------

def png_chunks(path):
    """The chunks of a PNG file as (type, data) pairs (PNG specification, section 5)."""
    data = pathlib.Path(path).read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    chunks, position = [], 8
    while position < len(data):
        length = struct.unpack(">I", data[position:position + 4])[0]
        kind = data[position + 4:position + 8].decode("ascii")
        chunks.append((kind, data[position + 8:position + 8 + length]))
        position += 12 + length
    return chunks


def png_samples(path):
    """The samples of a non-interlaced grey or RGB PNG file of 8 or 16 bits, as an array of
    shape (height, width, channels), unfiltered as section 9 of the specification says."""
    chunks = png_chunks(path)
    width, height, bits, colour_type, _, _, interlace = struct.unpack(">IIBBBBB", chunks[0][1])
    assert interlace == 0
    channels = {0: 1, 2: 3}[colour_type]
    size = bits // 8
    stride = width * channels * size
    raw = zlib.decompress(b"".join(data for kind, data in chunks if kind == "IDAT"))
    rows, previous = [], bytearray(stride)
    for y in range(height):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            left = line[i - channels * size] if i >= channels * size else 0
            up = previous[i]
            corner = previous[i - channels * size] if i >= channels * size else 0
            if kind == 1:
                line[i] = (line[i] + left) & 0xFF
            elif kind == 2:
                line[i] = (line[i] + up) & 0xFF
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 0xFF
            elif kind == 4:
                p = left + up - corner
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                predictor = left if pa <= pb and pa <= pc else up if pb <= pc else corner
                line[i] = (line[i] + predictor) & 0xFF
        rows.append(bytes(line))
        previous = line
    dtype = ">u2" if bits == 16 else "u1"
    return np.frombuffer(b"".join(rows), dtype=dtype).reshape(height, width, channels)


def jpeg_markers(path):
    """The markers of a JPEG file up to the start of the scan, as (code, data) pairs."""
    data = pathlib.Path(path).read_bytes()
    assert data[:2] == b"\xff\xd8"
    markers, position = [], 2
    while True:
        code = data[position + 1]
        length = struct.unpack(">H", data[position + 2:position + 4])[0]
        markers.append((code, data[position + 4:position + 2 + length]))
        position += 2 + length
        if code == 0xDA:
            return markers


def expected_integers(samples, largest):
    clipped = np.clip(np.nan_to_num(samples.astype(np.float64), nan=0.0), 0.0, 1.0)
    return np.floor(clipped * largest + 0.5).astype(np.int64)


@pytest.mark.parametrize("channels", [1, 3])
@pytest.mark.parametrize("samples_name, largest", [("u8", 255), ("u16", 65535)])
def test_png_export_holds_the_rounded_samples(tmp_path, channels, samples_name, largest):
    samples = make_image(channels=channels)
    samples[0, 0, 0] = np.nan
    samples[0, 0, 1] = -0.5
    samples[0, 0, 2] = 1.5
    image = starbench.Image(samples)
    image.keywords = [starbench.Keyword("OBSERVER", "Ada Quietwater")]
    path = tmp_path / "picture.png"
    with pytest.warns(UserWarning, match=r"saving limited 1 sample above 1 \(the highest 1\.5\)"):
        starbench.save_image(image, path, samples=samples_name)
    written = png_samples(path)
    expected = expected_integers(np.moveaxis(samples, 0, -1), largest)
    np.testing.assert_array_equal(written.astype(np.int64), expected)
    kinds = [kind for kind, _ in png_chunks(path)]
    assert "sRGB" in kinds and "gAMA" in kinds and "iCCP" not in kinds
    assert ("cHRM" in kinds) == (channels == 3)
    assert b"Ada Quietwater" not in path.read_bytes()
    assert [p.name for p in tmp_path.iterdir()] == ["picture.png"]


def test_jpeg_export_has_its_quality_size_and_profile(tmp_path):
    samples = make_image(channels=3)
    path = tmp_path / "picture.jpg"
    starbench.save_image(starbench.Image(samples), path, quality=95, longest_side=6)
    markers = jpeg_markers(path)
    frame = next(data for code, data in markers if code == 0xC0)
    height, width, components = struct.unpack(">HHB", frame[1:6])
    assert max(width, height) == 6
    assert components == 3
    # Chroma at full resolution: every component sampled 1 x 1.
    assert [frame[6 + 3 * i + 1] for i in range(3)] == [0x11, 0x11, 0x11]
    profiles = [data for code, data in markers if code == 0xE2 and data.startswith(b"ICC_PROFILE")]
    assert len(profiles) == 1
    # After "ICC_PROFILE\0", the sequence number and the count (14 bytes), the profile header.
    assert profiles[0][14 + 12:14 + 16] == b"mntr"
    assert profiles[0][14 + 16:14 + 20] == b"RGB "
    comments = [data for code, data in markers if code == 0xFE]
    assert comments == [b"Starbench " + starbench.__version__.encode("ascii")]


def test_export_options_are_checked(tmp_path):
    image = starbench.Image(np.zeros((2, 2)))
    with pytest.raises(ValueError, match="a PNG file holds samples 'u8' or 'u16'"):
        starbench.save_image(image, tmp_path / "image.png", samples="f32")
    with pytest.raises(ValueError, match="a JPEG file holds samples 'u8'"):
        starbench.save_image(image, tmp_path / "image.jpg", samples="u16")
    with pytest.raises(ValueError, match="quality is for JPEG files only"):
        starbench.save_image(image, tmp_path / "image.png", quality=90)
    with pytest.raises(ValueError, match="quality is from 1 to 100"):
        starbench.save_image(image, tmp_path / "image.jpg", quality=101)
    with pytest.raises(ValueError, match="longest_side is from 1"):
        starbench.save_image(image, tmp_path / "image.jpg", longest_side=0)
    with pytest.raises(ValueError, match="for PNG and JPEG files only"):
        starbench.save_image(image, tmp_path / "image.fits", longest_side=10)
    assert list(tmp_path.iterdir()) == []
    # format names the export whatever the extension.
    starbench.save_image(image, tmp_path / "image.data", format="png")
    assert (tmp_path / "image.data").read_bytes()[:4] == b"\x89PNG"


def test_export_warns_of_the_samples_its_integers_limit(tmp_path):
    samples = make_image(channels=1)
    samples[0, 2, 3] = 3.5
    samples[0, 4, 5] = np.inf
    with pytest.warns(UserWarning) as caught:
        starbench.save_image(starbench.Image(samples), tmp_path / "out.png")
    assert len(caught) == 1
    assert str(caught[0].message).startswith(
        "out.png: written with integer samples (u8), which hold 0 to 1 only, so saving limited 1 "
        "sample above 1 (the highest 3.5) to 1 and 1 infinite one to 1 or 0 by sign.")
    # Floating point keeps them without a word (a warning would fail the test).
    starbench.save_image(starbench.Image(samples), tmp_path / "out.fits")
    # Integers within 0 to 1 say nothing either.
    starbench.save_image(starbench.Image(make_image()), tmp_path / "within.tif", samples="u16")


def test_export_divides_data_numbers_with_a_warning(tmp_path):
    counts = np.arange(1000, 1000 + 7 * 5, dtype=np.float32).reshape(5, 7)
    path = tmp_path / "counts.png"
    with pytest.warns(UserWarning, match="divided them by 65535"):
        starbench.save_image(starbench.Image(counts), path, samples="u16")
    np.testing.assert_array_equal(png_samples(path)[:, :, 0], counts.astype(np.int64))
