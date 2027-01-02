# SPDX-License-Identifier: GPL-3.0-or-later

"""Stars and registration: measuring the stars of synthetic fields, registering frames of a field
onto a reference, with their reports, options, errors, progress, quality limits and registration
record, aligning one image onto another, and drizzling the frames of a record."""

import json
import pathlib

import numpy as np
import pytest

import starbench

HEIGHT = 200
WIDTH = 260
FWHM = 3.0


def field(count=160, seed=5):
    """Stars spread over a region a little larger than the frame, with fluxes from a power law."""
    rng = np.random.default_rng(seed)
    x = rng.uniform(-30.0, WIDTH + 30.0, count)
    y = rng.uniform(-30.0, HEIGHT + 30.0, count)
    flux = 0.3 / (1.0 - rng.uniform(0.0, 0.97, count))
    return x, y, flux


def similarity(degrees, dx, dy):
    """From reference to frame coordinates: turned about the centre, then shifted."""
    angle = np.radians(degrees)
    c, s = np.cos(angle), np.sin(angle)
    cx, cy = WIDTH / 2.0, HEIGHT / 2.0
    return np.array([[c, -s, cx - c * cx + s * cy + dx],
                     [s, c, cy - s * cx - c * cy + dy],
                     [0.0, 0.0, 1.0]])


def render(stars, matrix=np.eye(3), seed=1, noise=0.002, fwhm=FWHM):
    """A frame of the stars through the matrix: Gaussian stars integrated over each pixel by
    sub-sampling, on a sky of 0.1 with noise."""
    x, y, flux = stars
    fx = matrix[0, 0] * x + matrix[0, 1] * y + matrix[0, 2]
    fy = matrix[1, 0] * x + matrix[1, 1] * y + matrix[1, 2]
    sigma = fwhm / (2.0 * np.sqrt(2.0 * np.log(2.0)))
    sub = 4
    offsets = (np.arange(sub) + 0.5) / sub
    image = np.zeros((HEIGHT, WIDTH))
    for sx, sy, f in zip(fx, fy, flux):
        left, right = max(int(sx) - 10, 0), min(int(sx) + 11, WIDTH)
        top, bottom = max(int(sy) - 10, 0), min(int(sy) + 11, HEIGHT)
        if left >= right or top >= bottom:
            continue
        px = (np.arange(left, right)[:, np.newaxis] + offsets[np.newaxis, :]).ravel()
        py = (np.arange(top, bottom)[:, np.newaxis] + offsets[np.newaxis, :]).ravel()
        gx = np.exp(-0.5 * ((px - sx) / sigma) ** 2).reshape(-1, sub).mean(axis=1)
        gy = np.exp(-0.5 * ((py - sy) / sigma) ** 2).reshape(-1, sub).mean(axis=1)
        image[top:bottom, left:right] += f / (2.0 * np.pi * sigma ** 2) * np.outer(gy, gx)
    rng = np.random.default_rng(seed)
    return (0.1 + image + rng.normal(0.0, noise, image.shape)).astype(np.float32)


def write_frame(path, samples, **keywords):
    image = starbench.Image(np.asarray(samples, dtype=np.float32))
    image.keywords = list(keywords.items())
    starbench.save_image(image, path)
    return path


POSES = [(0.0, 0.0, 0.0), (7.5, 12.25, -5.5), (180.0, -3.0, 2.0), (-2.0, 0.5, 9.0)]


def frames(directory, stars):
    paths = []
    for k, pose in enumerate(POSES):
        samples = render(stars, similarity(*pose), seed=10 + k)
        paths.append(write_frame(directory / f"light_{k}.fits", samples, EXPTIME=60.0))
    return paths


def test_register_frames_on_every_device_gives_the_cpu_bits(tmp_path, gpu_devices_under_test):
    paths = frames(tmp_path, field())
    cpu = starbench.register_frames(paths, tmp_path / "cpu", reference=paths[0])
    assert cpu["registered"] == len(paths)
    assert (cpu["device"], cpu["device_frames"], cpu["device_note"]) == ("", 0, "")
    for index, device in enumerate(gpu_devices_under_test):
        folder = tmp_path / f"gpu_{index}"
        report = starbench.register_frames(paths, folder, reference=paths[0], device=device)
        for ours, theirs in zip(report["frames"], cpu["frames"]):
            np.testing.assert_array_equal(
                starbench.load_image(ours["output"]).samples.view(np.uint32),
                starbench.load_image(theirs["output"]).samples.view(np.uint32))
        if report["device"]:
            assert report["device"] == device.name
            # The reference is written as it is.
            assert report["device_frames"] == len(paths) - 1
            assert report["device_note"] == ""
        else:
            assert report["device_frames"] == 0
            assert "64-bit" in report["device_note"]
    with pytest.raises(TypeError):
        starbench.register_frames(paths, tmp_path / "never", device="gpu")


def test_measure_stars_finds_the_stars_with_their_widths(tmp_path):
    stars = field()
    samples = render(stars)
    result = starbench.measure_stars(samples)
    assert result["width"] == WIDTH
    assert result["height"] == HEIGHT
    assert result["count"] == len(result["stars"]["x"]) > 50
    assert result["median_fwhm"] == pytest.approx(FWHM, rel=0.05)
    assert result["median_elongation"] < 1.08
    assert result["noise"] == pytest.approx(0.002, rel=0.15)
    assert result["saturated"] == 0
    columns = result["stars"]
    assert set(columns) == {"x", "y", "flux", "amplitude", "background", "fwhm", "elongation",
                            "angle", "signal_to_noise", "saturated"}
    assert columns["x"].dtype == np.float64
    assert columns["saturated"].dtype == np.bool_
    assert np.all(np.diff(columns["flux"]) <= 0.0)

    # The brightest stars without a neighbour within 6 pixels lie at their true positions.
    x, y, flux = stars
    checked = 0
    for k in range(15):
        distance = np.hypot(x - columns["x"][k], y - columns["y"][k])
        nearest = np.argmin(distance)
        if np.sort(np.hypot(x - x[nearest], y - y[nearest]))[1] < 6.0:
            continue
        assert distance[nearest] < 0.05
        assert columns["flux"][k] == pytest.approx(flux[nearest], rel=0.03)
        checked += 1
    assert checked >= 10

    # The same from an Image, from three dimensions and from a file.
    assert starbench.measure_stars(starbench.Image(samples))["count"] == result["count"]
    assert starbench.measure_stars(samples[np.newaxis])["count"] == result["count"]
    path = write_frame(tmp_path / "frame.fits", samples)
    from_file = starbench.measure_stars(path, threads=1)
    assert np.array_equal(from_file["stars"]["x"], columns["x"])
    assert starbench.measure_stars(str(path))["count"] == result["count"]


def test_measure_stars_checks_its_options_and_handles_empty_images(tmp_path):
    flat = starbench.measure_stars(np.zeros((40, 50), dtype=np.float32))
    assert flat["count"] == 0
    assert flat["median_fwhm"] is None
    assert len(flat["stars"]["x"]) == 0
    with pytest.raises(starbench.ParameterError):
        starbench.measure_stars(np.zeros((40, 50), dtype=np.float32), faintest=1.0)
    with pytest.raises(starbench.ParameterError):
        starbench.measure_stars(np.zeros((40, 50), dtype=np.float32), largest=500.0)
    with pytest.raises(starbench.ImageIoError):
        starbench.measure_stars(tmp_path / "missing.fits")


def test_register_frames_registers_onto_the_reference(tmp_path):
    stars = field()
    paths = frames(tmp_path, stars)
    report = starbench.register_frames(paths, tmp_path / "out", reference=paths[0])
    assert report["registered"] == 4
    assert report["failed"] == 0
    assert report["reference"] == paths[0]
    assert isinstance(report["reference"], pathlib.Path)
    assert report["reference_index"] == 0
    assert report["reference_reason"] == "given"
    assert report["reference_stars"]["stars"] > 50
    assert report["reference_stars"]["median_fwhm"] == pytest.approx(FWHM, rel=0.05)
    # Stars of this width are not undersampled.
    assert report["warnings"] == []
    for k, (frame, pose) in enumerate(zip(report["frames"], POSES)):
        assert frame["input"] == paths[k]
        assert frame["output"] == tmp_path / "out" / f"light_{k}_registered.fits"
        assert frame["status"] == "registered"
        assert frame["error"] is None
        assert frame["is_reference"] == (k == 0)
        assert frame["stars"] > 50
        # Projective by default, affine where the stars show no perspective.
        assert frame["model"] == ("projective" if k == 0 else "affine")
        assert frame["warnings"] == []
        if k == 0:
            continue
        assert frame["pairs"] > 40
        assert frame["rms_residual"] < 0.12
        assert frame["max_residual"] >= frame["rms_residual"]
        truth = similarity(*pose)
        assert np.allclose(np.array(frame["matrix"]), truth, atol=2e-3 * WIDTH)
        rotation = (frame["rotation"] - pose[0] + 180.0) % 360.0 - 180.0
        assert abs(rotation) < 0.03
        assert frame["scale"] == pytest.approx(1.0, abs=5e-4)
        assert frame["mirrored"] is False

    # The stars of a registered frame lie where they lie in the reference.
    reference = starbench.measure_stars(report["frames"][0]["output"])["stars"]
    turned = starbench.measure_stars(report["frames"][2]["output"])["stars"]
    distances = []
    for x, y in zip(turned["x"][:20], turned["y"][:20]):
        d = np.hypot(reference["x"] - x, reference["y"] - y)
        distances.append(d.min())
    assert np.median(distances) < 0.06

    # 32-bit floating point, the keywords, HISTORY, NaN where the frame does not reach.
    image = starbench.load_image(report["frames"][1]["output"])
    assert image.samples.dtype == np.float32
    assert image.samples.shape == (1, HEIGHT, WIDTH)
    keywords = {k.name: k.value for k in image.keywords if k.name != "HISTORY"}
    history = [k.comment for k in image.keywords if k.name == "HISTORY"]
    assert keywords["EXPTIME"] == 60.0
    assert history[0] == "Starbench register: onto light_0.fits"
    # The line of the resampling is longer than a HISTORY card and goes on in the next.
    assert any(line.startswith("resampled with lanczos3, ringing limit 0.3") for line in history)
    assert np.isnan(image.samples).any()
    assert np.isfinite(image.samples).mean() > 0.8


def test_register_frames_chooses_a_reference_and_is_deterministic(tmp_path):
    stars = field()
    paths = frames(tmp_path, stars)
    # The sharpest frame becomes the reference.
    write_frame(paths[2], render(stars, similarity(*POSES[2]), seed=12, fwhm=2.5))
    one = starbench.register_frames(paths, tmp_path / "a", threads=1, memory_budget=1)
    many = starbench.register_frames(paths, tmp_path / "b", threads=4)
    assert one["reference_index"] == many["reference_index"] == 2
    assert "smallest median FWHM" in one["reference_reason"]
    for a, b in zip(one["frames"], many["frames"]):
        assert a["matrix"] == b["matrix"]
        assert a["pairs"] == b["pairs"]
        assert np.array_equal(starbench.load_image(a["output"]).samples,
                              starbench.load_image(b["output"]).samples, equal_nan=True)


def test_register_frames_reports_failures_and_errors(tmp_path):
    stars = field()
    paths = frames(tmp_path, stars)
    blank = write_frame(tmp_path / "blank.fits",
                        np.random.default_rng(4).normal(0.1, 0.002, (HEIGHT, WIDTH)))
    elsewhere = write_frame(tmp_path / "elsewhere.fits", render(field(seed=77), seed=3))
    report = starbench.register_frames(paths + [blank, elsewhere], tmp_path / "out",
                                       reference=paths[0])
    assert report["registered"] == 4
    assert report["failed"] == 2
    assert report["frames"][4]["status"] == "failed"
    assert "blank.fits: too few stars" in report["frames"][4]["error"]
    assert "pairs" not in report["frames"][4]
    assert "elsewhere.fits: no match" in report["frames"][5]["error"]
    assert not (tmp_path / "out" / "blank_registered.fits").exists()

    # Results that exist already fail unless overwrite; stop_on_error leaves the rest.
    report = starbench.register_frames(paths, tmp_path / "out", reference=paths[0],
                                       stop_on_error=True, threads=1)
    assert report["failed"] == 1
    assert "exists already" in report["frames"][0]["error"]
    assert report["frames"][1]["status"] == "not_started"
    report = starbench.register_frames(paths, tmp_path / "out", reference=paths[0],
                                       overwrite=True, format="fits")
    assert report["registered"] == 4

    with pytest.raises(starbench.ParameterError):
        starbench.register_frames(paths, tmp_path / "never", model="perspective")
    with pytest.raises(starbench.ParameterError):
        starbench.register_frames(paths, tmp_path / "never", interpolation="sinc")
    with pytest.raises(starbench.ParameterError):
        starbench.register_frames(paths, tmp_path / "never", minimum_pairs=1)
    with pytest.raises(starbench.ParameterError):
        starbench.register_frames(paths, tmp_path / "never", format="png")
    with pytest.raises(starbench.ProcessError, match="suffix"):
        starbench.register_frames(paths, tmp_path / "never", suffix="")
    with pytest.raises(starbench.ImageIoError):
        starbench.register_frames(paths, tmp_path / "never", reference=tmp_path / "missing.fits")
    assert not (tmp_path / "never").exists()


def test_register_frames_reports_progress_and_stops_when_the_callback_raises(tmp_path):
    paths = frames(tmp_path, field())
    fractions = []
    starbench.register_frames(paths, tmp_path / "out", progress=fractions.append)
    assert fractions[-1] == 1.0
    assert all(b >= a for a, b in zip(fractions, fractions[1:]))

    class Stop(Exception):
        pass

    def stop(fraction):
        raise Stop

    with pytest.raises(Stop):
        starbench.register_frames(paths, tmp_path / "stopped", progress=stop)


def test_register_frames_keeps_transformations_and_rejects_frames(tmp_path):
    stars = field()
    paths = frames(tmp_path, stars)
    soft = write_frame(tmp_path / "soft.fits", render(stars, similarity(3.0, 1.0, 2.0), seed=21,
                                                      fwhm=4.5))
    report = starbench.register_frames(paths + [soft], tmp_path / "out", reference=paths[0],
                                       distortion=True, ringing_limit=0.3,
                                       maximum_fwhm_ratio=1.3, record="registration.json",
                                       transforms_only=True)
    assert report["registered"] == 4
    assert report["rejected"] == 1
    assert report["failed"] == 0
    assert report["record"] == tmp_path / "out" / "registration.json"
    assert report["frames"][4]["status"] == "rejected"
    assert "times as wide as the reference's" in report["frames"][4]["error"]
    # Transformations only: no image, the record has every frame.
    assert sorted(p.name for p in (tmp_path / "out").iterdir()) == ["registration.json"]
    for frame in report["frames"][:4]:
        assert frame["output"] == pathlib.Path()
        assert frame["distortion"] is None or frame["distortion"]["nodes"] > 0
        assert frame["rms_without_distortion"] >= frame["rms_residual"] - 1e-12
    record = json.loads((tmp_path / "out" / "registration.json").read_text(encoding="utf-8"))
    assert record["format"] == "starbench-registration"
    assert record["version"] == 1
    assert record["reference"]["width"] == WIDTH
    assert [f["status"] for f in record["frames"]] == ["registered"] * 4 + ["rejected"]
    for entry, frame in zip(record["frames"], report["frames"]):
        if frame["status"] == "registered":
            assert entry["matrix"] == [v for row in frame["matrix"] for v in row]

    with pytest.raises(starbench.ParameterError, match="record"):
        starbench.register_frames(paths, tmp_path / "never", transforms_only=True)
    with pytest.raises(starbench.ParameterError):
        starbench.register_frames(paths, tmp_path / "never", ringing_limit=2.0)
    with pytest.raises(starbench.ParameterError):
        starbench.register_frames(paths, tmp_path / "never", minimum_stars=-1)


def test_register_frames_aligns_the_channels_of_colour_frames_each_by_itself(tmp_path):
    stars = field()
    # Red and blue lie apart from green, as the air spreads them, differently in each frame.
    spreads = [((0.3, -0.2), (-0.5, 0.6)), ((0.6, -0.3), (-1.0, 1.2))]
    paths = []
    for k, (red, blue) in enumerate(spreads):
        pose = similarity(*POSES[k])
        planes = []
        for c, (dx, dy) in enumerate([red, (0.0, 0.0), blue]):
            planes.append(render(stars, np.array([[1.0, 0.0, dx], [0.0, 1.0, dy],
                                                  [0.0, 0.0, 1.0]]) @ pose, seed=30 + 3 * k + c))
        paths.append(write_frame(tmp_path / f"colour_{k}.fits", np.stack(planes)))
    plain = starbench.register_frames(paths, tmp_path / "plain", reference=paths[0])
    assert all(frame["channels"] is None for frame in plain["frames"])
    report = starbench.register_frames(paths, tmp_path / "out", reference=paths[0],
                                       align_channels=True, record="registration.json")
    assert report["registered"] == 2
    for frame, (red, blue) in zip(report["frames"], spreads):
        channels = frame["channels"]
        assert [c["fit"] for c in channels] == ["shift_and_scale"] * 3
        # Each against the frame's transformation; their differences from green are the spread.
        for channel, truth in [(channels[0], red), (channels[2], blue)]:
            assert channel["shift_x"] - channels[1]["shift_x"] == pytest.approx(truth[0], abs=0.03)
            assert channel["shift_y"] - channels[1]["shift_y"] == pytest.approx(truth[1], abs=0.03)
            assert channel["pairs"] > 50
            assert channel["shift_error"] < 0.02
    reference = report["frames"][0]["channels"][1]
    assert (reference["shift_x"], reference["shift_y"], reference["scale"]) == (0.0, 0.0, 1.0)
    record = json.loads((tmp_path / "out" / "registration.json").read_text(encoding="utf-8"))
    assert record["version"] == 2
    assert [c["fit"] for c in record["frames"][1]["channels"]] == ["shift_and_scale"] * 3


def test_align_image_aligns_one_image_onto_another():
    stars = field()
    reference = render(stars, seed=31)
    turned = render(stars, similarity(*POSES[2]), seed=32)
    image = starbench.Image(turned)
    result = starbench.align_image(reference, image, ringing_limit=0.3, threads=1)
    assert result["pairs"] > 40
    assert result["rms_residual"] < 0.12
    assert np.allclose(np.array(result["matrix"]), similarity(*POSES[2]), atol=2e-3 * WIDTH)
    assert result["mirrored"] is False
    assert result["reference_stars"]["stars"] > 50
    aligned = result["image"]
    assert isinstance(aligned, starbench.Image)
    assert aligned.samples.shape == (1, HEIGHT, WIDTH)
    # The input is unchanged; the result carries the HISTORY.
    assert np.array_equal(image.samples[0], turned)
    history = [k.comment for k in aligned.keywords if k.name == "HISTORY"]
    assert history[0] == "Starbench align: onto a reference image"
    # The stars of the result lie where they lie in the reference.
    found = starbench.measure_stars(aligned)["stars"]
    wanted = starbench.measure_stars(reference)["stars"]
    distances = [np.hypot(wanted["x"] - x, wanted["y"] - y).min()
                 for x, y in zip(found["x"][:20], found["y"][:20])]
    assert np.median(distances) < 0.06
    again = starbench.align_image(reference, image, ringing_limit=0.3, threads=3)
    assert np.array_equal(again["image"].samples, aligned.samples, equal_nan=True)

    with pytest.raises(starbench.ProcessError, match="too few stars"):
        starbench.align_image(reference, np.full((HEIGHT, WIDTH), 0.1, dtype=np.float32))


def test_drizzle_frames_drizzles_the_frames_of_a_registration_record(tmp_path):
    stars = field()
    paths = frames(tmp_path, stars)
    registered = starbench.register_frames(paths, tmp_path / "out", reference=paths[0],
                                           record="registration.json", transforms_only=True)
    record = registered["record"]
    image, weights, report = starbench.drizzle_frames(record, scale=1.5, threads=1)
    assert isinstance(image, starbench.Image)
    assert image.shape == (1, round(HEIGHT * 1.5), round(WIDTH * 1.5))
    assert weights.shape == image.shape
    assert report["included"] == 4
    assert report["width"] == round(WIDTH * 1.5)
    assert report["kernel"] == "square"
    assert report["first_pass"]
    assert report["sensor_gain"] == 1.0
    assert not report["sensor_gain_from_header"]
    # The rejection's curvature term is scaled to the stars the registration measured.
    assert report["rejection_fwhm"] == pytest.approx(FWHM, rel=0.15)
    assert [frame["path"] for frame in report["frames"]] == paths
    assert report["reference"] == 0
    # The stars keep their width, in reference pixels.
    measured = starbench.measure_stars(image)
    assert measured["median_fwhm"] / 1.5 == pytest.approx(FWHM, rel=0.15)

    same, _, _ = starbench.drizzle_frames(record, scale=1.5, threads=4, memory_budget=1 << 20)
    assert np.array_equal(same.samples, image.samples, equal_nan=True)
    # The area all frames cover is recorded; cropped to it, the result and the weight map are
    # those rectangles of the whole ones.
    area = report["common_area"]
    assert area["found"] and not area["cropped"]
    assert area["required"] == 4
    x, y, w, h = area["rectangle"]
    assert starbench.crop_area(image)["rectangle"] == (x, y, w, h)
    cropped, cropped_weights, cropped_report = starbench.drizzle_frames(
        record, scale=1.5, crop_to_common_area=True)
    assert cropped_report["common_area"]["cropped"]
    assert cropped.shape == (1, h, w)
    assert np.array_equal(cropped.samples, image.samples[:, y:y + h, x:x + w], equal_nan=True)
    assert np.array_equal(cropped_weights.samples, weights.samples[:, y:y + h, x:x + w])
    plain, none, _ = starbench.drizzle_frames(record, scale=1, kernel="point", weight_map=False)
    assert plain.shape == (1, HEIGHT, WIDTH)
    assert none is None
    with pytest.raises(starbench.ParameterError):
        starbench.drizzle_frames(record, kernel="lanczos")
    with pytest.raises(starbench.ParameterError):
        starbench.drizzle_frames(record, scale=4.5)
    # Circular drops at the largest scale, with the median for weights that overshoot.
    disc, disc_weights, disc_report = starbench.drizzle_frames(
        record, scale=4, kernel="circular", rejection="none", weight_overshoot="median")
    assert disc.shape == (1, HEIGHT * 4, WIDTH * 4)
    assert disc_report["kernel"] == "circular"
    assert disc_report["weight_overshoot"] == "median"
    assert np.nanmax(disc_weights.samples) > 0
    with pytest.raises(starbench.ImageIoError):
        starbench.drizzle_frames(tmp_path / "missing.json")


def recorded_frames(tmp_path):
    """The registration record of the frames, with their transformations only."""
    paths = frames(tmp_path, field())
    return starbench.register_frames(paths, tmp_path / "out", reference=paths[0],
                                     record="registration.json", transforms_only=True)["record"]


def test_drizzle_frames_takes_the_reference_and_the_limits_of_every_method(tmp_path):
    record = recorded_frames(tmp_path)
    kept, _, report = starbench.drizzle_frames(record, scale=1, reference="record")
    best, _, best_report = starbench.drizzle_frames(record, scale=1, reference="best")
    assert report["reference"] == 0
    weights = [frame["weight"][0] for frame in best_report["frames"]]
    assert best_report["reference"] == int(np.argmax(weights))
    with pytest.raises(starbench.ParameterError, match="reference"):
        starbench.drizzle_frames(record, reference="first")
    # The defaults are those of integrate_frames; each limit reaches the first result's method.
    same, _, _ = starbench.drizzle_frames(record, scale=1, winsorisation_cutoff=5.0)
    assert np.array_equal(same.samples, kept.samples, equal_nan=True)
    for rejection, limits in (
            ("winsorised_sigma_clipping", {"winsorisation_cutoff": 0.5}),
            ("linear_fit_clipping", {"linear_fit_low": 0.0}),
            ("linear_fit_clipping", {"linear_fit_high": 0.0}),
            ("generalised_esd", {"esd_outliers": 2.0}),
            ("generalised_esd", {"esd_significance": 2.0}),
            ("generalised_esd", {"esd_low_relaxation": 0.5})):
        with pytest.raises(starbench.ParameterError, match=next(iter(limits))):
            starbench.drizzle_frames(record, rejection=rejection, **limits)


def test_drizzle_frames_on_a_device_gives_the_same_bits(tmp_path, gpu_devices_under_test):
    record = recorded_frames(tmp_path)
    image, weights, report = starbench.drizzle_frames(record, scale=1.5, device=None)
    assert report["device"] == "" and report["device_rows"] == 0
    for device in gpu_devices_under_test:
        drizzled, drops, on_device = starbench.drizzle_frames(record, scale=1.5, device=device)
        assert np.array_equal(drizzled.samples, image.samples, equal_nan=True)
        assert np.array_equal(drops.samples, weights.samples)
        # The first result was combined there, or a note says why it was not.
        assert on_device["device"] == device.name or on_device["device_note"]
