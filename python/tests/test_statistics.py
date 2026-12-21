# SPDX-License-Identifier: GPL-3.0-or-later

"""starbench.image_statistics against numpy and against the command-line program."""

import math

import numpy as np
import pytest

import starbench
from support import make_image, run_cli

FIELDS = ("finite_count", "non_finite_count", "minimum", "maximum", "mean", "standard_deviation",
          "median", "mad")


def numpy_statistics(channel):
    """The statistics of one channel computed independently with numpy, in double precision."""
    values = channel.astype(np.float64).ravel()
    finite = values[np.isfinite(values)]
    if finite.size == 0:
        nan = math.nan
        return dict(finite_count=0, non_finite_count=values.size, minimum=nan, maximum=nan,
                    mean=nan, standard_deviation=nan, median=nan, mad=nan)
    median = np.median(finite)
    return dict(finite_count=finite.size, non_finite_count=values.size - finite.size,
                minimum_count=int((finite == finite.min()).sum()),
                maximum_count=int((finite == finite.max()).sum()),
                minimum=finite.min(), maximum=finite.max(), mean=finite.mean(),
                standard_deviation=finite.std(), median=median,
                mad=np.median(np.abs(finite - median)))


def check_against_numpy(samples, statistics):
    assert len(statistics) == samples.shape[0]
    for channel, result in zip(samples, statistics):
        expected = numpy_statistics(channel)
        assert result.finite_count == expected["finite_count"]
        assert result.non_finite_count == expected["non_finite_count"]
        if expected["finite_count"] == 0:
            for field in FIELDS[2:]:
                assert math.isnan(getattr(result, field)), field
            assert result.minimum_count == 0 and result.maximum_count == 0
            continue
        assert result.minimum == expected["minimum"]
        assert result.maximum == expected["maximum"]
        assert result.minimum_count == expected["minimum_count"]
        assert result.maximum_count == expected["maximum_count"]
        for field in ("mean", "standard_deviation", "median", "mad"):
            assert getattr(result, field) == pytest.approx(expected[field], rel=1e-12,
                                                           abs=1e-15), field


@pytest.mark.parametrize("height,width", [(37, 53), (40, 50), (1, 1), (2, 1)])
def test_statistics_match_numpy(height, width):
    samples = make_image(height=height, width=width, seed=height * width)
    check_against_numpy(samples, starbench.image_statistics(starbench.Image(samples)))


def test_nan_and_infinity_are_counted_and_ignored():
    samples = make_image()
    samples[0, :5, :] = np.nan
    samples[1, 3, 3] = np.inf
    samples[1, 4, 4] = -np.inf
    samples[2] = np.nan
    statistics = starbench.image_statistics(starbench.Image(samples))
    check_against_numpy(samples, statistics)
    assert statistics[0].non_finite_count == 5 * 53
    assert statistics[1].non_finite_count == 2
    assert statistics[2].finite_count == 0


def test_result_does_not_depend_on_the_number_of_threads():
    image = starbench.Image(make_image(height=300, width=301))
    reference = starbench.image_statistics(image, threads=1)
    for threads in (0, 2, 7):
        for a, b in zip(reference, starbench.image_statistics(image, threads=threads)):
            assert [getattr(a, f) for f in FIELDS] == [getattr(b, f) for f in FIELDS]
            assert (a.minimum_count, a.maximum_count) == (b.minimum_count, b.maximum_count)


def test_samples_at_the_extremes_are_counted():
    # A clipped image: 1.0 in 4023 pixels, the minimum 0 in one, NaN in none of them.
    samples = np.full((1, 100, 100), 0.25, np.float32)
    samples.reshape(-1)[:4023] = 1.0
    samples[0, 99, 99] = 0.0
    samples[0, 99, 98] = np.nan
    channel = starbench.image_statistics(starbench.Image(samples), median=False, mad=False)[0]
    assert (channel.maximum, channel.maximum_count) == (1.0, 4023)
    assert (channel.minimum, channel.minimum_count) == (0.0, 1)
    # The range leaves both out; the rest is one value, both extremes at once.
    ranged = starbench.image_statistics(starbench.Image(samples), range=(0.0, 1.0))[0]
    assert ranged.minimum_count == ranged.maximum_count == ranged.count == 10000 - 4023 - 2


def test_fields_are_read_only_and_repr_names_them():
    channel = starbench.image_statistics(starbench.Image(np.array([[0.5, 1.0]])))[0]
    with pytest.raises(AttributeError):
        channel.mean = 0
    assert repr(channel) == (
        "<starbench.ChannelStatistics finite_count=2 non_finite_count=0 minimum=0.5 maximum=1.0 "
        "mean=0.75 standard_deviation=0.25 median=0.75 mad=0.25>")


def test_progress_is_reported():
    fractions = []
    starbench.image_statistics(starbench.Image(make_image()), progress=fractions.append)
    assert fractions[0] == 0.0
    assert fractions[-1] == 1.0
    assert fractions == sorted(fractions)


def test_arguments_are_checked():
    with pytest.raises(TypeError, match="starbench.Image"):
        starbench.image_statistics(make_image())
    image = starbench.Image(make_image())
    with pytest.raises(ValueError, match="threads"):
        starbench.image_statistics(image, threads=-1)
    with pytest.raises(TypeError, match="progress"):
        starbench.image_statistics(image, progress=5)
    with pytest.raises(TypeError):
        starbench.image_statistics(image, 1)


def cli_text(value):
    """A statistic as the command-line program prints it."""
    return "-" if math.isnan(value) else f"{value:.6g}"


def test_statistics_equal_those_of_the_command_line_program(tmp_path):
    samples = make_image()
    samples[0, 2, :] = np.nan
    samples[2] = np.nan
    path = tmp_path / "image.fits"
    starbench.save_image(starbench.Image(samples), path)
    rows = [line.split() for line in run_cli("stats", path).splitlines()[1:]]
    statistics = starbench.image_statistics(starbench.load_image(path))
    assert len(rows) == len(statistics)
    for row, channel in zip(rows, statistics):
        assert row[1:] == [str(channel.finite_count), str(channel.non_finite_count)] + [
            cli_text(getattr(channel, field)) for field in FIELDS[2:]]


def numpy_with_options(channel, region=None, value_range=None, mask=None, mask_inverted=False):
    """The statistics of one channel with options, computed independently with numpy."""
    values = channel.astype(np.float64)
    chosen = np.ones(values.shape, dtype=bool)
    if region is not None:
        x, y, width, height = region
        inside = np.zeros(values.shape, dtype=bool)
        inside[y:y + height, x:x + width] = True
        chosen &= inside
    if mask is not None:
        chosen &= (mask < 1.0) if mask_inverted else (mask > 0.0)
    finite = chosen & np.isfinite(values)
    kept = finite.copy()
    if value_range is not None:
        low, high = value_range
        kept &= (values > low) & (values < high)
    samples = values[kept]
    median = np.median(samples)
    deviations = np.abs(samples - median)
    mad = np.median(deviations)
    u = (samples - median) / (9.0 * mad)
    near = np.abs(u) < 1.0
    numerator = np.sum((samples[near] - median) ** 2 * (1.0 - u[near] ** 2) ** 4)
    denominator = np.sum((1.0 - u[near] ** 2) * (1.0 - 5.0 * u[near] ** 2))
    rows, columns = np.nonzero(kept & (values == samples.min()))
    first_minimum = (int(columns[0]), int(rows[0]))
    rows, columns = np.nonzero(kept & (values == samples.max()))
    first_maximum = (int(columns[0]), int(rows[0]))
    return dict(finite_count=int(finite.sum()), non_finite_count=int((chosen & ~finite).sum()),
                out_of_range_count=int((finite & ~kept).sum()), count=samples.size,
                minimum_count=int((samples == samples.min()).sum()),
                maximum_count=int((samples == samples.max()).sum()),
                minimum=samples.min(), maximum=samples.max(), mean=samples.mean(),
                variance=samples.var(), median=median, mad=mad,
                average_deviation=deviations.mean(),
                biweight_midvariance=samples.size * numerator / denominator ** 2,
                minimum_position=first_minimum, maximum_position=first_maximum)


ALL = dict(average_deviation=True, biweight_midvariance=True, extreme_positions=True)


@pytest.mark.parametrize("region,value_range,masked", [
    (None, None, False), ((5, 3, 30, 20), None, False), (None, (0.07, 0.5), False),
    ((2, 1, 40, 30), (0.07, 0.5), True)])
def test_statistics_with_options_match_numpy(region, value_range, masked):
    samples = make_image(seed=4)
    samples[1, 2, :7] = np.nan
    samples[0, 5, 5] = np.inf
    mask = np.clip(np.linspace(-0.5, 1.5, samples.shape[2]), 0.0, 1.0)[np.newaxis, :].repeat(
        samples.shape[1], axis=0).astype(np.float32)
    keywords = dict(ALL)
    if region is not None:
        keywords["region"] = region
    if value_range is not None:
        keywords["range"] = value_range
    if masked:
        keywords["mask"] = starbench.Image(mask[np.newaxis])
    statistics = starbench.image_statistics(starbench.Image(samples), **keywords)
    for channel, result in zip(samples, statistics):
        expected = numpy_with_options(channel, region, value_range, mask if masked else None)
        for field in ("finite_count", "non_finite_count", "out_of_range_count", "count",
                      "minimum", "maximum", "median", "mad", "minimum_position",
                      "maximum_position", "minimum_count", "maximum_count"):
            assert getattr(result, field) == expected[field], field
        for field in ("mean", "variance", "average_deviation", "biweight_midvariance"):
            assert getattr(result, field) == pytest.approx(expected[field], rel=1e-9), field


def test_statistics_not_asked_for_are_nan_and_noise_is_measured():
    image = starbench.Image(make_image())
    plain = starbench.image_statistics(image)[0]
    assert math.isnan(plain.average_deviation)
    assert math.isnan(plain.biweight_midvariance)
    assert math.isnan(plain.noise)
    assert plain.minimum_position is None
    assert plain.count == plain.finite_count
    assert plain.out_of_range_count == 0
    bare = starbench.image_statistics(image, median=False, mad=False)[0]
    assert math.isnan(bare.median)
    assert bare.mean == plain.mean
    rng = np.random.default_rng(3)
    noisy = starbench.Image(rng.normal(0.2, 0.01, size=(1, 300, 300)))
    measured = starbench.image_statistics(noisy, noise=True)[0]
    assert measured.noise == pytest.approx(0.01, rel=0.03)
    # With the mask inverted, a mask of weight 1 everywhere chooses nothing.
    nothing = starbench.image_statistics(noisy, mask=np.ones((1, 300, 300), np.float32),
                                         mask_inverted=True)[0]
    assert nothing.finite_count == 0 and math.isnan(nothing.median)


def test_luminance_statistics_equal_those_of_the_extracted_luminance():
    image = starbench.Image(make_image(seed=6))
    luminance = starbench.luminance_statistics(image, **ALL)
    extracted = starbench.extract_luminance(image, kind="luminance")
    reference = starbench.image_statistics(extracted, **ALL)[0]
    for field in FIELDS + ("variance", "average_deviation", "biweight_midvariance",
                           "minimum_position", "maximum_position", "minimum_count",
                           "maximum_count"):
        assert getattr(luminance, field) == getattr(reference, field), field
    with pytest.raises(starbench.ProcessError, match="three channels"):
        starbench.luminance_statistics(starbench.Image(make_image(channels=1)))


def test_options_are_checked():
    image = starbench.Image(make_image())
    with pytest.raises(ValueError, match="region"):
        starbench.image_statistics(image, region=(0, 0, 10))
    with pytest.raises(ValueError, match="region"):
        starbench.image_statistics(image, region=(50, 0, 10, 10))
    with pytest.raises(ValueError, match="range"):
        starbench.image_statistics(image, range=(1.0, 0.0))
    with pytest.raises(ValueError, match="one channel"):
        starbench.image_statistics(image, mask=make_image())
    with pytest.raises(ValueError, match="mask"):
        starbench.image_statistics(image, mask=np.ones((1, 3, 3), np.float32))


def test_statistics_with_options_equal_those_of_the_command_line_program(tmp_path):
    samples = make_image()
    path = tmp_path / "image.fits"
    starbench.save_image(starbench.Image(samples), path)
    rows = [line.split() for line in run_cli(
        "stats", path, "--with",
        "variance,average_deviation,biweight_midvariance,extreme_positions,extreme_counts",
        "--range", "0.07,0.9", "--region", "3,4,40,30").splitlines()[1:]]
    statistics = starbench.image_statistics(starbench.load_image(path), region=(3, 4, 40, 30),
                                            range=(0.07, 0.9), **ALL)
    for row, channel in zip(rows, statistics):
        assert row[1:4] == [str(channel.finite_count), str(channel.non_finite_count),
                            str(channel.out_of_range_count)]
        assert row[4:13] == [cli_text(getattr(channel, field)) for field in (
            "minimum", "maximum", "mean", "standard_deviation", "median", "mad", "variance",
            "average_deviation", "biweight_midvariance")]
        assert row[13:] == ["%d,%d" % channel.minimum_position,
                            "%d,%d" % channel.maximum_position,
                            str(channel.minimum_count), str(channel.maximum_count)]
