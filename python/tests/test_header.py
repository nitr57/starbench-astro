# SPDX-License-Identifier: GPL-3.0-or-later

"""The header of an image: read_header, keyword_uses, image_properties and the process
image_header, which edits the keywords. Headers are made up."""

import numpy as np
import pytest
import starbench
from support import EXTENSIONS, built_formats, make_image


def header_image():
    image = starbench.Image(make_image())
    image.keywords = [
        starbench.Keyword("OBJECT", "Test field", "made up"),
        starbench.Keyword("EXPTIME", 60.0, "seconds"),
        starbench.Keyword("HISTORY", None, "first"),
    ]
    return image


def test_image_header_edits_the_keywords_in_place_and_keeps_the_samples():
    image = header_image()
    samples = image.samples.copy()
    starbench.image_header(image, edits="set FILTER = 'Ha' / filter used\n"
                                        "add HISTORY at start 'zero'\n"
                                        "rename EXPTIME to EXPOSURE\n"
                                        "move FILTER after OBJECT")
    assert image.keywords == [
        starbench.Keyword("HISTORY", None, "zero"),
        starbench.Keyword("OBJECT", "Test field", "made up"),
        starbench.Keyword("FILTER", "Ha", "filter used"),
        starbench.Keyword("EXPOSURE", 60.0, "seconds"),
        starbench.Keyword("HISTORY", None, "first"),
    ]
    np.testing.assert_array_equal(image.samples, samples)
    # starbench.apply does the same.
    starbench.apply(image, "image_header", edits="remove HISTORY")
    assert [keyword.name for keyword in image.keywords] == ["OBJECT", "FILTER", "EXPOSURE"]


def test_image_header_refuses_what_it_cannot_do_and_leaves_the_image():
    image = header_image()
    with pytest.raises(starbench.ParameterError, match="'high' is no value"):
        starbench.image_header(image, edits="set GAIN = high")
    with pytest.raises(starbench.ProcessError, match="the header has no AIRMASS"):
        starbench.image_header(image, edits="set A = 1\nrename AIRMASS to X")
    with pytest.raises(starbench.ParameterError, match="BITPIX"):
        starbench.image_header(image, edits="set BITPIX = 8")
    assert image.keywords == header_image().keywords


def test_the_declaration_says_it_changes_only_the_header():
    declaration = starbench.process("image_header")
    assert declaration.label == "Image Header"
    assert [parameter.identifier for parameter in declaration.parameters] == ["edits"]


@pytest.mark.parametrize("file_format", [f for f in built_formats() if f in ("fits", "xisf")])
def test_read_header_and_properties_of_a_file(tmp_path, file_format):
    image = header_image()
    starbench.image_header(image, edits="set NOTE = '" + "n" * 120 + "' / continued\n"
                                        "set REAL = 0.1")
    path = tmp_path / f"header{EXTENSIONS[file_format]}"
    starbench.save_image(image, path, samples="u16")
    assert starbench.read_header(path) == image.keywords
    properties = {entry["identifier"]: entry for entry in starbench.image_properties(path)}
    assert properties["Image:Width"]["value"] == str(image.samples.shape[2])
    assert properties["Header:Records"]["value"] == "5"
    assert "Astrometry:ReferencePoint" not in properties
    assert starbench.image_properties(image) == starbench.image_properties(path)


@pytest.mark.parametrize("file_format", built_formats())
def test_file_written_is_separate_from_exposure_metadata(tmp_path, file_format):
    image = header_image()
    observed = starbench.Keyword("DATE-OBS", "2019-08-17T02:25:00", "")
    if file_format != "tiff":
        image.keywords = [observed]
    path = tmp_path / f"time{EXTENSIONS[file_format]}"
    starbench.save_image(image, path)
    written = starbench.file_written(path)
    if file_format == "tiff":
        assert written is None
        return
    assert starbench.read_header(path) == [observed]
    assert isinstance(written, str) and len(written) >= 19
    assert written.encode() in path.read_bytes()
    assert starbench.file_written(str(path), image=0) == written
    with pytest.raises(IndexError):
        starbench.file_written(path, image=1)


def test_file_written_reads_the_fits_card_and_allows_it_to_be_absent(tmp_path):
    path = tmp_path / "time.fits"
    starbench.save_image(header_image(), path)
    data = bytearray(path.read_bytes())
    start = data.index(b"DATE    = '")
    data[start:start + 80] = b"DATE    = '19/12/98'".ljust(80)
    path.write_bytes(data)
    assert starbench.file_written(path) == "19/12/98"
    data[start:start + 80] = b" " * 80
    path.write_bytes(data)
    assert starbench.file_written(path) is None


def test_keyword_uses_name_the_readers():
    readers = [reader for reader, _ in starbench.keyword_uses("focallen")]
    assert any("Plate Solve" in reader for reader in readers)
    assert starbench.keyword_uses("WINDSPD") == []


def test_a_document_records_one_metadata_step_that_replays():
    document = starbench.Document(header_image())
    document.apply("image_header", edits="set FILTER = 'L'")
    [step] = document.history
    assert step.kind == "set_metadata" and step.process == "image_header"
    assert step.replayable and step.target is None
    assert step.description == "Image Header (set FILTER)"
    assert document.flattened_image().keywords[-1] == starbench.Keyword("FILTER", "L", "")
    document.undo()
    assert document.flattened_image().keywords == header_image().keywords
    with pytest.raises(starbench.ProcessError, match="not its pixels"):
        document.add_adjustment_layer("image_header", edits="set FILTER = 'L'")
