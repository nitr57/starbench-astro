# SPDX-License-Identifier: GPL-3.0-or-later

"""Continuum Subtraction from Python and the command line: a narrowband image whose stars are a
known share of a broadband image's comes back as its nebula; the parameters returned repeat the
result without measuring; two continuum images get their weights; the refusals; and the command
line reads the continuum image from a file."""

import numpy as np
import pytest

import starbench
from support import run_cli

SIZE = 320
FWHM = 3.0


def stars(count=140, seed=4):
    rng = np.random.default_rng(seed)
    x = rng.uniform(12, SIZE - 12, count)
    y = rng.uniform(12, SIZE - 12, count)
    flux = np.exp(rng.uniform(np.log(1.5), np.log(8.0), count))
    return x, y, flux


def render(x, y, flux, sky, seed, fwhm=FWHM):
    """Gaussian stars of the given fluxes (samples times pixels) on a sky, with noise."""
    sigma = fwhm / 2.3548200450309493
    samples = np.full((SIZE, SIZE), sky, dtype=np.float64)
    rows, columns = np.mgrid[0:SIZE, 0:SIZE].astype(np.float64)
    for cx, cy, f in zip(x, y, flux):
        top, bottom = int(max(cy - 12, 0)), int(min(cy + 13, SIZE))
        left, right = int(max(cx - 12, 0)), int(min(cx + 13, SIZE))
        dy = rows[top:bottom, left:right] + 0.5 - cy
        dx = columns[top:bottom, left:right] + 0.5 - cx
        samples[top:bottom, left:right] += (f / (2 * np.pi * sigma**2) *
                                            np.exp(-(dx**2 + dy**2) / (2 * sigma**2)))
    samples += np.random.default_rng(seed).normal(0.0, 0.0005, samples.shape)
    return samples


def nebula():
    rows, columns = np.mgrid[0:SIZE, 0:SIZE].astype(np.float64)
    return 0.03 * np.exp(-((columns - 130) ** 2 + (rows - 160) ** 2) / (2 * 70.0**2))


def image_of(samples):
    return starbench.Image(samples[np.newaxis].astype(np.float32))


def field(scale=0.2):
    x, y, flux = stars()
    red = render(x, y, flux, 0.05, 1)
    ha = render(x, y, scale * flux, 0.02, 2) + nebula()
    return image_of(ha), image_of(red)


def test_the_scale_is_measured_and_the_nebula_stays():
    ha, red = field(0.2)
    before = ha.samples.copy()
    result = starbench.subtract_continuum(ha, {"R": red}, continuum="R")
    # The image given stays as it is.
    np.testing.assert_array_equal(ha.samples, before)
    [candidate] = result["candidates"]
    assert candidate["image"] == "R"
    assert candidate["channel"] == "grey"
    assert candidate["weight"] == pytest.approx(0.2, abs=max(4 * candidate["weight_error"], 0.002))
    assert candidate["share"] == pytest.approx(1.0)
    assert result["stars"]["used"] >= 30
    assert result["alignment"][0]["matched"] >= 30
    assert result["cautions"] == []
    assert any("weight" in message for message in result["messages"])
    line = result["image"].samples[0]
    residual = line - (0.02 + nebula())
    assert np.sqrt(np.mean(residual[10:-10, 10:-10] ** 2)) < 0.0015

    # The parameters returned hold the weight; they repeat the result without measuring.
    parameters = result["parameters"]
    assert parameters["weights"] == "given"
    again = starbench.subtract_continuum(ha, {"R": red}, **parameters)
    np.testing.assert_array_equal(again["image"].samples, result["image"].samples)
    assert again["candidates"] is None


def test_two_continuum_images_get_their_weights():
    x, y, flux = stars(seed=7)
    rng = np.random.default_rng(9)
    colour = np.exp(rng.uniform(np.log(0.3), np.log(3.0), len(flux)))
    green = render(x, y, flux, 0.05, 3)
    blue = render(x, y, colour * flux, 0.04, 4)
    oiii = render(x, y, (0.15 + 0.05 * colour) * flux, 0.02, 5) + nebula()
    result = starbench.subtract_continuum(
        image_of(oiii), {"G": image_of(green), "B": image_of(blue)}, continuum="G",
        second_continuum="B")
    weights = [candidate["weight"] for candidate in result["candidates"]]
    assert weights == pytest.approx([0.15, 0.05], abs=0.01)
    assert result["parameters"]["given_weights"].count(";") == 1


def test_what_cannot_be_measured_is_refused():
    ha, red = field()
    with pytest.raises(starbench.ParameterError, match="Without stars needs a star removal"):
        starbench.subtract_continuum(ha, {"R": red}, continuum="R", stars="without")
    with pytest.raises(starbench.ProcessError, match="choose the continuum image"):
        starbench.subtract_continuum(ha, {})
    with pytest.raises(starbench.ProcessError, match="there is no image R"):
        starbench.subtract_continuum(ha, {}, continuum="R")
    empty = image_of(np.full((SIZE, SIZE), 0.05) +
                     np.random.default_rng(1).normal(0, 0.0005, (SIZE, SIZE)))
    with pytest.raises(starbench.ProcessError, match="Register the images|could be used"):
        starbench.subtract_continuum(ha, {"R": empty}, continuum="R")
    # The process alone has no other images and refuses to read one.
    with pytest.raises(starbench.ProcessError):
        starbench.apply(ha, "continuum_subtraction", continuum="R")


def test_the_command_line_reads_the_continuum_image_from_a_file(tmp_path):
    ha, red = field()
    starbench.save_image(ha, tmp_path / "ha.fits")
    starbench.save_image(red, tmp_path / "red.fits")
    run_cli("apply", "continuum_subtraction", tmp_path / "ha.fits", tmp_path / "line.fits",
            "--continuum", tmp_path / "red.fits")
    line = starbench.load_image(tmp_path / "line.fits")
    expected = starbench.subtract_continuum(ha, {str(tmp_path / "red.fits"): red},
                                            continuum=str(tmp_path / "red.fits"))
    np.testing.assert_array_equal(line.samples, expected["image"].samples)
