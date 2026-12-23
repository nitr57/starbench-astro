# SPDX-License-Identifier: GPL-3.0-or-later

"""Local normalisation of registered frames: the data files, their reading and application, the
star signal, and integration with the data."""

import hashlib

import numpy as np
import pytest

import starbench

HEIGHT = 160
WIDTH = 200
SCALE = 64


def star_field(rng, count=160):
    """Positions and fluxes of stars that keep away from the edges."""
    x = rng.uniform(8, WIDTH - 8, size=count)
    y = rng.uniform(8, HEIGHT - 8, size=count)
    flux = rng.uniform(0.4, 4.0, size=count)
    return x, y, flux


def render(stars, brightness, sky, noise, rng):
    """A frame of Gaussian stars (FWHM 3 pixels) times brightness on the sky given per pixel."""
    sx, sy, flux = stars
    sigma = 3.0 / 2.3548
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH] + 0.5
    samples = np.array(sky, dtype=np.float64, copy=True)
    for cx, cy, f in zip(sx, sy, flux):
        x0, x1 = int(cx) - 7, int(cx) + 8
        y0, y1 = int(cy) - 7, int(cy) + 8
        patch = np.exp(-((x[y0:y1, x0:x1] - cx) ** 2 + (y[y0:y1, x0:x1] - cy) ** 2)
                       / (2 * sigma ** 2))
        samples[y0:y1, x0:x1] += brightness * 0.02 * f * patch
    samples += rng.normal(0.0, noise, size=samples.shape)
    return samples.astype(np.float32)


def write_frames(directory, count=4):
    """Frames of one star field with brightness 1 + 0.05 i and a sky that tilts more each frame.
    Returns the paths and the skies."""
    rng = np.random.default_rng(3)
    stars = star_field(rng)
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH]
    paths = []
    skies = []
    for i in range(count):
        sky = 0.05 + 0.01 * i + 0.00002 * i * (x - y)
        samples = render(stars, 1.0 + 0.05 * i, sky, 0.001, rng)
        path = directory / f"light_{i}.fits"
        starbench.save_image(starbench.Image(samples), path)
        paths.append(path)
        skies.append(sky)
    return paths, skies


def test_normalise_frames_locally_writes_data_that_match_the_frames(tmp_path):
    paths, _ = write_frames(tmp_path)
    out = tmp_path / "out"
    report = starbench.normalise_frames_locally(
        paths, out, scale=SCALE, reference=paths[0], least_stars=5, normalised_frames=True)
    assert report["scale"] == SCALE
    assert report["normalised"] == len(paths)
    assert report["failed"] == 0
    assert report["reference_file"] == paths[0]
    for i, frame in enumerate(report["frames"]):
        assert frame["status"] == "normalised"
        # k brings each frame's stars to the reference's: 1 / (1 + 0.05 i).
        assert frame["brightness"][0] == pytest.approx(1.0 / (1.0 + 0.05 * i), rel=0.02)
        # Gradients of the sky alone: k is the same everywhere.
        assert frame["brightness_change"] == [0.0]
        assert frame["data_file"] == starbench.local_normalisation_path(paths[i], out)
        assert frame["normalised_file"] == out / f"light_{i}_n.fits"

    data = starbench.load_local_normalisation(report["frames"][2]["data_file"])
    assert data["frame"] == "light_2.fits"
    assert (data["width"], data["height"]) == (WIDTH, HEIGHT)
    assert data["valid"]
    assert data["channels"][0]["offsets"].shape == (report["grid"][1], report["grid"][0])
    assert data["channels"][0]["brightness_slope"] == (0.0, 0.0)
    assert data["channels"][0]["brightness_change"] == 0.0

    # The frame normalised: its sky becomes the reference's.
    frame = starbench.load_image(paths[2])
    normalised = starbench.apply_local_normalisation(frame, report["frames"][2]["data_file"])
    written = starbench.load_image(out / "light_2_n.fits")
    np.testing.assert_array_equal(normalised.samples, written.samples)
    reference = starbench.load_image(paths[0]).samples[0]
    middle = (slice(40, 120), slice(40, 160))
    difference = np.median(normalised.samples[0][middle] - reference[middle])
    assert abs(difference) < 0.002


def test_normalise_frames_locally_follows_a_gradient_of_transparency(tmp_path):
    rng = np.random.default_rng(7)
    stars = star_field(rng, count=400)
    sky = np.full((HEIGHT, WIDTH), 0.05)
    # The frame's stars are 6 % fainter at the right edge than at the left.
    sx, sy, flux = stars
    dimmed = (sx, sy, flux * (1.0 - 0.06 * (sx / WIDTH - 0.5)))
    paths = []
    for name, field, noise in (("reference", stars, 0.0005), ("frame", dimmed, 0.001)):
        path = tmp_path / f"{name}.fits"
        starbench.save_image(starbench.Image(render(field, 1.0, sky, noise, rng)), path)
        paths.append(path)
    report = starbench.normalise_frames_locally(
        paths[1:], tmp_path / "out", scale=SCALE, reference=paths[0], least_stars=5)
    frame = report["frames"][0]
    assert frame["status"] == "normalised"
    assert frame["brightness"][0] == pytest.approx(1.0, abs=0.01)
    assert frame["brightness_change"][0] == pytest.approx(0.06, abs=0.02)
    slope_x, slope_y = starbench.load_local_normalisation(
        frame["data_file"])["channels"][0]["brightness_slope"]
    assert slope_x == pytest.approx(0.06 / WIDTH, rel=0.25)
    assert abs(slope_y) * HEIGHT < 0.02


def test_normalise_frames_locally_options_and_errors(tmp_path):
    paths, _ = write_frames(tmp_path, count=3)
    with pytest.raises(starbench.ParameterError, match="unknown value 'drop'") as error:
        starbench.normalise_frames_locally(paths, tmp_path, unmeasured_scale="drop")
    assert error.value.parameter == "unmeasured_scale"
    with pytest.raises(starbench.ProcessError, match="at most 64"):
        starbench.normalise_frames_locally(paths, tmp_path / "never")
    with pytest.raises(starbench.ParameterError):
        starbench.normalise_frames_locally(paths, tmp_path, scale=SCALE, memory_budget=0)

    # Without brightness matching k stays 1; the best frame is a reference of its own.
    report = starbench.normalise_frames_locally(
        paths, tmp_path / "plain", scale=SCALE, match_brightness=False, reference="best_frame",
        reference_output=tmp_path / "reference.fits")
    assert [frame["brightness"] for frame in report["frames"]] == [[1.0]] * 3
    assert len(report["reference_frames"]) == 1
    assert (tmp_path / "reference.fits").exists()
    # The best frame by the number of stars.
    report = starbench.normalise_frames_locally(
        paths, tmp_path / "stars", scale=SCALE, reference="best_frame",
        reference_criterion="stars", least_stars=5)
    assert "(the most stars)" in report["reference"]
    assert max(frame["weight"] for frame in report["frames"]) == 1.0
    with pytest.raises(starbench.ParameterError, match="unknown value 'fwhm'"):
        starbench.normalise_frames_locally(paths, tmp_path, reference_criterion="fwhm")


def test_measure_star_signal_ranks_by_the_stars(tmp_path):
    rng = np.random.default_rng(5)
    stars = star_field(rng)
    sky = np.full((HEIGHT, WIDTH), 0.05)
    bright = starbench.measure_star_signal(starbench.Image(render(stars, 1.0, sky, 0.001, rng)))
    faint = starbench.measure_star_signal(starbench.Image(render(stars, 0.5, sky, 0.001, rng)))
    assert bright["stars"] > 50
    assert faint["weight"][0] < bright["weight"][0]
    # The noise of the finest scales, with what of the stars remains there.
    assert 0.0009 < bright["noise"][0] < 0.0015


def test_integrate_frames_with_local_normalisation(tmp_path):
    paths, skies = write_frames(tmp_path)
    starbench.normalise_frames_locally(paths, tmp_path, scale=SCALE, reference=paths[0],
                                       least_stars=5)
    image, report = starbench.integrate_frames(paths, local_normalisation=True,
                                               local_rejection=False)
    assert report["local_output"]
    assert not report["local_rejection"]
    assert "light_0.fits" in report["local_reference"]
    # The result's sky is the reference's, without the tilts of the others.
    def tilt(samples):
        return np.median(samples[10:30, 170:190]) - np.median(samples[130:150, 10:30])

    assert abs(tilt(image.samples[0]) - tilt(skies[0])) < 0.0005
    assert abs(tilt(skies[3]) - tilt(skies[0])) > 0.01

    # A frame written again with other samples under its name: a warning names it.
    data = starbench.load_local_normalisation(starbench.local_normalisation_path(paths[2]))
    size = f"{WIDTH}x{HEIGHT}x1:".encode()
    samples = np.asarray(starbench.load_image(paths[2]).samples, dtype="<f4")
    assert data["frame_fingerprint"] == hashlib.sha256(size + samples.tobytes()).hexdigest()[:32]
    assert not any("other samples" in warning for warning in report["warnings"])
    starbench.save_image(starbench.Image(np.asarray(samples)[:, ::-1].copy()), paths[2])
    _, report = starbench.integrate_frames(paths, local_normalisation=True)
    assert report["included"] == len(paths)
    assert sum("light_2.fits were made from other samples" in warning
               for warning in report["warnings"]) == 1

    with pytest.raises(starbench.ProcessError, match="no local normalisation data"):
        starbench.integrate_frames(paths, local_normalisation=tmp_path / "missing")
    _, report = starbench.integrate_frames(paths, local_normalisation=tmp_path / "missing",
                                           local_fallback=True)
    assert not report["local_output"]


def test_normalise_frames_locally_on_a_device_writes_the_same_data(tmp_path,
                                                                   gpu_devices_under_test):
    paths, _ = write_frames(tmp_path)
    data = {}
    for index, device in enumerate([None, *gpu_devices_under_test]):
        folder = tmp_path / f"data_{index}"
        folder.mkdir()
        reference = folder / "reference.fits"
        report = starbench.normalise_frames_locally(paths, folder, scale=SCALE, least_stars=5,
                                                    reference_output=reference, device=device)
        data[index] = ([frame["brightness"] for frame in report["frames"]],
                       starbench.load_image(reference).samples)
        if index == 0:
            assert report["device"] == "" and report["device_rows"] == 0
        else:
            assert report["device"] == device.name or report["device_note"]
            assert data[index][0] == data[0][0]
            assert np.array_equal(data[index][1], data[0][1], equal_nan=True)
