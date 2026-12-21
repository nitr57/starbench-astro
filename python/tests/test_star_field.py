# SPDX-License-Identifier: GPL-3.0-or-later

"""The stars of an image as a whole: their figures, the zones, the evaluation of the field and
the mosaic of crops, on synthetic fields whose truth is known."""

import numpy as np
import pytest

import starbench

HEIGHT = 480
WIDTH = 640


def render(fwhm_at, count=600, seed=3, noise=0.002):
    """Round Gaussian stars of the FWHM fwhm_at(x, y), integrated over each pixel by
    sub-sampling, on a sky of 0.1 with noise; fluxes from a power law."""
    rng = np.random.default_rng(seed)
    xs = rng.uniform(4.0, WIDTH - 4.0, count)
    ys = rng.uniform(4.0, HEIGHT - 4.0, count)
    fluxes = 2.0 / (1.0 - rng.uniform(0.0, 0.9, count))
    sub = 4
    offsets = (np.arange(sub) + 0.5) / sub
    image = np.zeros((HEIGHT, WIDTH))
    for sx, sy, flux in zip(xs, ys, fluxes):
        sigma = fwhm_at(sx, sy) / (2.0 * np.sqrt(2.0 * np.log(2.0)))
        left, right = max(int(sx) - 12, 0), min(int(sx) + 13, WIDTH)
        top, bottom = max(int(sy) - 12, 0), min(int(sy) + 13, HEIGHT)
        px = (np.arange(left, right)[:, np.newaxis] + offsets[np.newaxis, :]).ravel()
        py = (np.arange(top, bottom)[:, np.newaxis] + offsets[np.newaxis, :]).ravel()
        gx = np.exp(-0.5 * ((px - sx) / sigma) ** 2).reshape(-1, sub).mean(axis=1)
        gy = np.exp(-0.5 * ((py - sy) / sigma) ** 2).reshape(-1, sub).mean(axis=1)
        image[top:bottom, left:right] += flux / (2.0 * np.pi * sigma ** 2) * np.outer(gy, gx)
    return (0.1 + image + rng.normal(0.0, noise, image.shape)).astype(np.float32)


def test_uniform_field_has_nothing_notable():
    report = starbench.inspect_stars(render(lambda x, y: 3.2))
    summary = report["summary"]
    assert report["width"] == WIDTH and report["height"] == HEIGHT
    assert summary["used"] >= 100
    assert summary["used"] + summary["saturated"] + summary["faint"] + summary["crowded"] + \
        summary["edge"] + summary["poor_fit"] == summary["fitted"]
    # Pixel integration widens a star of FWHM f to sqrt(f^2 + 8 ln 2 / 12).
    assert summary["fwhm"]["median"] == pytest.approx(np.hypot(3.2, 0.68), rel=0.03)
    assert summary["eccentricity"]["median"] < 0.35
    assert summary["arcsec_per_pixel"] is None and summary["weight"] > 0.0
    assert len(report["zones"]) == 9
    evaluation = report["evaluation"]
    assert evaluation["judged"]
    assert evaluation["findings"] == []
    assert evaluation["verdict"].startswith("Nothing notable")
    stars = report["stars"]
    assert len(stars["use"]) == len(stars["x"]) == summary["fitted"]
    assert stars["use"].count("used") == summary["used"]


def test_tilt_is_found_with_its_direction():
    # FWHM grows from 2.6 at the left to 4.4 at the right edge.
    report = starbench.inspect_stars(render(lambda x, y: 2.6 + 1.8 * x / WIDTH),
                                     profile="gaussian", grid=5)
    evaluation = report["evaluation"]
    kinds = [finding["kind"] for finding in evaluation["findings"]]
    assert kinds[0] == "tilt"
    assert abs(evaluation["tilt_direction"]) < 10.0
    assert evaluation["tilt"] == pytest.approx(1.8, rel=0.15)
    assert "towards the right" in evaluation["verdict"]
    assert len(report["zones"]) == 25
    assert report["zones"][4]["fwhm"] > report["zones"][0]["fwhm"]


def test_moffat_profile_and_options():
    image = render(lambda x, y: 3.2, count=300)
    report = starbench.inspect_stars(image, profile="moffat", beta=4.0)
    assert report["profile"] == "moffat"
    assert report["summary"]["beta"]["median"] == pytest.approx(4.0)
    with pytest.raises(starbench.ParameterError):
        starbench.inspect_stars(image, profile="lorentz")
    with pytest.raises(starbench.ParameterError):
        starbench.inspect_stars(image, beta=4.0)
    with pytest.raises(starbench.ParameterError):
        starbench.inspect_stars(image, grid=12)


def test_mosaic():
    image = render(lambda x, y: 3.2, count=200)
    mosaic, crops = starbench.star_mosaic(image, crop_size=64, magnify=2, separation=4)
    assert len(crops) == 9
    assert mosaic.width == 3 * 128 + 2 * 4 and mosaic.height == 3 * 128 + 2 * 4
    assert crops[0]["left"] == 0 and crops[8]["left"] == WIDTH - 64
    assert crops[4]["mosaic_x"] == 132 and crops[4]["mosaic_y"] == 132
    linear, _ = starbench.star_mosaic(image, crop_size=64, stretch=False)
    # Without the stretch the sky keeps its value.
    assert np.median(linear.samples) == pytest.approx(0.1, abs=0.01)
    with pytest.raises(starbench.ParameterError):
        starbench.star_mosaic(image, magnify=2, reduce=2)
