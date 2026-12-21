# SPDX-License-Identifier: GPL-3.0-or-later

"""starbench.Image: creating images from arrays, the samples as views, their lifetime, copies,
keywords and the ICC profile."""

import copy
import gc

import numpy as np
import pytest

import starbench
from support import make_image


# --- Arrays --------------------------------------------------------------------------------------

def test_three_dimensional_array_round_trip():
    samples = make_image()
    image = starbench.Image(samples)
    assert image.shape == samples.shape == (image.channels, image.height, image.width)
    assert (image.channels, image.height, image.width) == (3, 37, 53)
    assert image.samples.dtype == np.float32
    assert image.samples.shape == samples.shape
    assert image.samples.flags.c_contiguous
    np.testing.assert_array_equal(image.samples, samples)


def test_two_dimensional_array_is_one_channel():
    samples = make_image(channels=1)[0]
    image = starbench.Image(samples)
    assert image.shape == (1, 37, 53)
    np.testing.assert_array_equal(image.samples[0], samples)


@pytest.mark.parametrize("dtype", [np.float64, np.float32, np.float16, np.uint8, np.uint16,
                                   np.int16, np.int32, np.int64, np.uint64])
def test_any_real_dtype_is_converted_to_float32(dtype):
    source = (np.arange(24).reshape(2, 3, 4) * 3).astype(dtype)
    image = starbench.Image(source)
    assert image.samples.dtype == np.float32
    np.testing.assert_array_equal(image.samples, source.astype(np.float32))


def test_values_are_converted_not_scaled():
    image = starbench.Image(np.array([[0, 255]], dtype=np.uint8))
    np.testing.assert_array_equal(image.samples, [[[0.0, 255.0]]])


def test_nan_infinity_and_values_outside_zero_to_one_are_kept():
    source = np.array([[np.nan, np.inf, -np.inf, -2.5, 7.0]], dtype=np.float32)
    image = starbench.Image(source)
    np.testing.assert_array_equal(image.samples[0], source)


def test_nested_lists_and_non_contiguous_arrays():
    image = starbench.Image([[1, 2], [3, 4]])
    np.testing.assert_array_equal(image.samples, [[[1, 2], [3, 4]]])

    source = make_image(channels=2, height=40, width=30)
    strided = source[:, ::2, ::3]
    transposed = source.transpose(0, 2, 1)
    for array in (strided, transposed, np.asfortranarray(source)):
        np.testing.assert_array_equal(starbench.Image(array).samples, array)


def test_samples_are_copied_from_the_array():
    source = make_image()
    image = starbench.Image(source)
    assert not np.shares_memory(image.samples, source)
    source[:] = 0.5
    assert not np.all(image.samples == 0.5)


@pytest.mark.parametrize("source", [
    np.array([[True, False]]),
    np.array([[1 + 2j]]),
    np.array([["a", "b"]]),
    np.array([[object(), object()]]),
])
def test_arrays_that_are_not_real_numbers_are_rejected(source):
    with pytest.raises(TypeError, match="real numbers"):
        starbench.Image(source)


@pytest.mark.parametrize("shape", [(5,), (1, 2, 3, 4), ()])
def test_arrays_of_other_dimensions_are_rejected(shape):
    with pytest.raises(ValueError, match="shape"):
        starbench.Image(np.zeros(shape, dtype=np.float32))


@pytest.mark.parametrize("shape", [(0, 4), (4, 0), (0, 3, 3), (3, 0, 3)])
def test_empty_arrays_are_rejected(shape):
    with pytest.raises(ValueError, match="at least one"):
        starbench.Image(np.zeros(shape, dtype=np.float32))


def test_image_requires_samples():
    with pytest.raises(TypeError):
        starbench.Image()


# --- Views -------------------------------------------------------------------------------------

def test_samples_is_a_writable_view_without_copy():
    image = starbench.Image(make_image())
    first = image.samples
    second = image.samples
    assert first is not second
    assert np.shares_memory(first, second)
    assert first.flags.writeable
    first[1, 2, 3] = 0.75
    assert second[1, 2, 3] == np.float32(0.75)
    assert image.samples[1, 2, 3] == np.float32(0.75)


def test_writing_to_a_view_changes_the_image_seen_by_the_engine():
    image = starbench.Image(np.zeros((1, 4, 4), dtype=np.float32))
    image.samples[0] = 0.25
    assert starbench.image_statistics(image)[0].mean == 0.25
    image.samples[...] = 1.0
    assert starbench.image_statistics(image)[0].minimum == 1.0


def test_a_view_outlives_the_image():
    source = make_image()
    image = starbench.Image(source)
    view = image.samples
    part = view[2, 10:20, 5:9]
    del image
    gc.collect()
    np.testing.assert_array_equal(view, source)
    np.testing.assert_array_equal(part, source[2, 10:20, 5:9])
    view[0, 0, 0] = 3.0
    del view
    gc.collect()
    np.testing.assert_array_equal(part, source[2, 10:20, 5:9])


def test_derived_arrays_keep_the_memory_alive():
    source = make_image()
    reshaped = starbench.Image(source).samples.reshape(-1)
    gc.collect()
    np.testing.assert_array_equal(reshaped, source.reshape(-1))


def test_views_follow_a_process_that_keeps_the_size():
    image = starbench.Image(make_image())
    view = image.samples
    part = view[1, 3:6]
    expected = image.copy()
    starbench.midtone_stretch(expected, midtone=0.2)
    starbench.midtone_stretch(image, midtone=0.2)
    np.testing.assert_array_equal(image.samples, expected.samples)
    np.testing.assert_array_equal(view, expected.samples)
    np.testing.assert_array_equal(part, expected.samples[1, 3:6])
    assert np.shares_memory(view, image.samples)


def test_views_keep_the_samples_from_before_a_process_that_changes_the_size():
    source = make_image()
    image = starbench.Image(source)
    image.keywords = [("CRPIX1", 10.5), ("OBJECT", "M31")]
    view = image.samples
    part = view[0, 1:3]
    starbench.crop(image, left=1, top=2, width=3, height=2)
    # The image has the new size and the cropped samples; the views keep the old ones.
    assert image.samples.shape == (source.shape[0], 2, 3)
    np.testing.assert_array_equal(image.samples, source[:, 2:4, 1:4])
    np.testing.assert_array_equal(view, source)
    np.testing.assert_array_equal(part, source[0, 1:3])
    assert not np.shares_memory(view, image.samples)
    assert [(k.name, k.value) for k in image.keywords] == [("CRPIX1", 9.5), ("OBJECT", "M31")]
    # Writing to an old view no longer changes the image.
    view[:] = 0.0
    np.testing.assert_array_equal(image.samples, source[:, 2:4, 1:4])


def test_a_failed_crop_leaves_the_image_and_its_views():
    source = make_image()
    image = starbench.Image(source)
    view = image.samples
    with pytest.raises(starbench.ProcessError, match="the image is"):
        starbench.crop(image, left=source.shape[2])
    assert image.samples.shape == source.shape
    assert np.shares_memory(view, image.samples)
    np.testing.assert_array_equal(image.samples, source)


def test_process_without_views_changes_the_image():
    image = starbench.Image(make_image())
    expected = make_image()
    starbench.midtone_stretch(image, black_point=0.05)
    assert not np.array_equal(image.samples, expected)


def test_copy_is_independent():
    image = starbench.Image(make_image())
    image.keywords = [("OBJECT", "M31")]
    image.icc_profile = b"profile"
    for duplicate in (image.copy(), copy.copy(image), copy.deepcopy(image)):
        assert duplicate is not image
        assert not np.shares_memory(duplicate.samples, image.samples)
        np.testing.assert_array_equal(duplicate.samples, image.samples)
        assert duplicate.keywords == image.keywords
        assert duplicate.icc_profile == b"profile"
        duplicate.samples[0, 0, 0] = 9.0
        duplicate.keywords = []
        assert image.samples[0, 0, 0] != 9.0
        assert image.keywords != []


def test_repr():
    image = starbench.Image(np.zeros((3, 4, 5)))
    assert repr(image) == "<starbench.Image 5x4, 3 channels, 0 keywords>"
    mono = starbench.Image(np.zeros((4, 5)))
    mono.keywords = [("A", 1)]
    mono.icc_profile = bytes(10)
    assert repr(mono) == ("<starbench.Image 5x4, 1 channel, 1 keywords, ICC profile of 10 "
                          "bytes>")


# --- Keywords and ICC profile ---------------------------------------------------------------

def test_keywords_keep_order_types_and_comments():
    image = starbench.Image(np.zeros((2, 2)))
    assert image.keywords == []
    image.keywords = [
        starbench.Keyword("OBJECT", "M 31", "target"),
        ("EXPTIME", 300.5, "seconds"),
        ("GAIN", 120),
        ["FLIPPED", True, ""],
        ("COMMENT", None, "free text"),
        ("NUMPY", np.float32(0.5)),
        ("NUMPYINT", np.int16(-3)),
        ("NUMPYBOOL", np.bool_(False)),
    ]
    keywords = image.keywords
    assert [k.name for k in keywords] == ["OBJECT", "EXPTIME", "GAIN", "FLIPPED", "COMMENT",
                                          "NUMPY", "NUMPYINT", "NUMPYBOOL"]
    values = [k.value for k in keywords]
    assert values == ["M 31", 300.5, 120, True, None, 0.5, -3, False]
    assert [type(v) for v in values] == [str, float, int, bool, type(None), float, int, bool]
    assert [k.comment for k in keywords] == ["target", "seconds", "", "", "free text", "", "",
                                             ""]


def test_keyword_list_is_a_copy():
    image = starbench.Image(np.zeros((2, 2)))
    image.keywords = [("A", 1)]
    keywords = image.keywords
    keywords.append(starbench.Keyword("B", 2))
    assert len(image.keywords) == 1


def test_keyword_equality_and_repr():
    keyword = starbench.Keyword("EXPTIME", 300.0, "seconds")
    assert keyword == starbench.Keyword("EXPTIME", 300.0, "seconds")
    assert keyword != starbench.Keyword("EXPTIME", 300, "seconds")
    assert keyword != ("EXPTIME", 300.0, "seconds")
    assert repr(keyword) == "Keyword('EXPTIME', 300.0, 'seconds')"
    assert starbench.Keyword("HISTORY").value is None
    with pytest.raises(AttributeError):
        keyword.value = 1


def test_keyword_text_survives_bytes_that_are_not_utf8():
    name = b"N\xff".decode("utf-8", "surrogateescape")
    image = starbench.Image(np.zeros((2, 2)))
    image.keywords = [(name, "café")]
    assert image.keywords[0].name == name
    assert image.keywords[0].value == "café"


@pytest.mark.parametrize("value", [[1], {"a": 1}, 1 + 1j, b"bytes"])
def test_keyword_values_of_other_types_are_rejected(value):
    with pytest.raises(TypeError, match="keyword value"):
        starbench.Keyword("A", value)


def test_keyword_integer_beyond_64_bits_is_rejected():
    with pytest.raises(ValueError, match="64 bits"):
        starbench.Keyword("A", 2**64)
    assert starbench.Keyword("A", -(2**63)).value == -(2**63)


@pytest.mark.parametrize("item", [("A",), ("A", 1, "c", "extra"), "A", 5])
def test_malformed_keyword_items_are_rejected(item):
    image = starbench.Image(np.zeros((2, 2)))
    image.keywords = [("KEEP", 1)]
    with pytest.raises(TypeError):
        image.keywords = [item]
    assert image.keywords == [starbench.Keyword("KEEP", 1)]


def test_icc_profile():
    image = starbench.Image(np.zeros((2, 2)))
    assert image.icc_profile == b""
    image.icc_profile = b"\x00\x01\x02"
    assert image.icc_profile == b"\x00\x01\x02"
    image.icc_profile = bytearray(b"abc")
    assert image.icc_profile == b"abc"
    assert isinstance(image.icc_profile, bytes)
    image.icc_profile = memoryview(b"xyz")
    assert image.icc_profile == b"xyz"
    image.icc_profile = None
    assert image.icc_profile == b""
    with pytest.raises(TypeError):
        image.icc_profile = "text"
    with pytest.raises(TypeError):
        image.icc_profile = 5
