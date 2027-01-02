# SPDX-License-Identifier: GPL-3.0-or-later

"""Integration of registered frames: the result, its report and maps, the options, errors and
the independence of the memory budget and threads."""

import pathlib

import numpy as np
import pytest

import starbench

HEIGHT = 40
WIDTH = 48


def write_frame(path, samples, **keywords):
    image = starbench.Image(np.asarray(samples, dtype=np.float32))
    image.keywords = list(keywords.items())
    starbench.save_image(image, path)
    return path


def light_frames(directory, sigmas=(0.01, 0.02, 0.01, 0.015, 0.01, 0.012, 0.01, 0.02), seed=7):
    """Frames of a gradient with offsets, noise of the given levels (also as NOISE00) and in
    frame 2 a cosmic ray."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH]
    signal = 0.2 + 0.002 * x + 0.001 * y
    paths = []
    for k, sigma in enumerate(sigmas):
        samples = signal + 0.01 * k + rng.normal(0.0, sigma, size=signal.shape)
        if k == 2:
            samples[10, 12] += 0.5
        paths.append(write_frame(directory / f"light_{k}.fits", samples, EXPTIME=60.0 * (k + 1),
                                 NOISE00=sigma))
    return paths, signal


def test_integrate_frames_returns_the_stack_and_its_report(tmp_path):
    paths, signal = light_frames(tmp_path)
    # By default winsorised sigma clipping rejects, and the scale is the biweight midvariance.
    _, defaults = starbench.integrate_frames(paths)
    assert defaults["rejection"] == "winsorised_sigma_clipping"
    assert defaults["scale_estimator"] == "biweight_midvariance"
    _, kept = starbench.integrate_frames(paths, rejection="none")
    assert kept["rejected_high"] == [0]

    image, report = starbench.integrate_frames(paths, rejection="winsorised_sigma_clipping")
    assert isinstance(image, starbench.Image)
    assert image.shape == (1, HEIGHT, WIDTH)
    stack = image.samples[0]
    assert abs(stack[10, 12] - signal[10, 12]) < 0.02
    assert np.sqrt(np.mean((stack - signal) ** 2)) < 0.01

    assert report["combination"] == "average"
    assert report["weights"] == "noise"
    assert report["rejection"] == "winsorised_sigma_clipping"
    assert report["reference"] == 0
    assert report["included"] == len(paths)
    assert report["region"] == (0, 0, WIDTH, HEIGHT)
    frames = report["frames"]
    assert [frame["path"] for frame in frames] == paths
    assert isinstance(frames[0]["path"], pathlib.Path)
    assert frames[0]["weight"] == [1.0]
    assert frames[0]["noise_source"] == "keyword"
    assert frames[1]["weight"][0] == pytest.approx((0.01 / 0.02) ** 2 /
                                                   frames[1]["output_scale"][0] ** 2)
    assert frames[2]["rejected_high"][0] >= 1
    assert report["rejected_high"] == [sum(f["rejected_high"][0] for f in frames)]
    assert report["noise"][0] > 0.0
    assert report["noise_reduction"][0] > 1.5
    assert report["non_finite_samples"] == 0
    low = report["low_rejection_map"]
    high = report["high_rejection_map"]
    assert isinstance(high, starbench.Image)
    assert high.samples[0][10, 12] == pytest.approx(1 / len(paths))
    assert low.shape == image.shape
    keywords = {keyword.name: keyword.value for keyword in image.keywords}
    assert keywords["NCOMBINE"] == len(paths)
    assert keywords["NOISE00"] == pytest.approx(report["noise"][0])
    # NOISE00 is propagated from the frames' noise keywords; MNOISE00 is measured on the result.
    weights = [frame["weight"][0] * frame["output_scale"][0] * frame["noise"][0]
               for frame in frames]
    assert report["noise"][0] == pytest.approx(
        np.sqrt(np.sum(np.square(weights))) / sum(frame["weight"][0] for frame in frames),
        rel=0.01)
    assert keywords["MNOISE00"] == pytest.approx(report["measured_noise"][0])


def test_integrate_frames_options(tmp_path):
    paths, _ = light_frames(tmp_path)
    image, report = starbench.integrate_frames(
        paths, combination="median", normalisation="additive", rejection_normalisation="none",
        scale_estimator="biweight_midvariance", weights="exposure_time", reference="best",
        rejection="percentile_clipping", percentile_low=0.5, percentile_high=0.5,
        rejection_maps=False, evaluate_noise=False, range_low=None, range_high=0.9)
    assert report["reference"] == len(paths) - 1
    assert report["frames"][0]["weight"] == [pytest.approx(1 / len(paths))]
    assert report["frames"][0]["rejection_scale"] == [1.0]
    assert report["low_rejection_map"] is None
    assert report["noise"] == []
    assert report["scale_estimator"] == "biweight_midvariance"

    _, report = starbench.integrate_frames(paths, weights="keyword", weight_keyword="EXPTIME",
                                           minimum_weight=0.3, reference="best")
    assert [frame["included"] for frame in report["frames"]] == [False, False] + [True] * 6
    assert report["included"] == 6
    # The first frame, the reference asked for, falls below the minimum weight: it is left out
    # and the frame of the highest weight takes its place.
    _, report = starbench.integrate_frames(paths, weights="exposure_time", minimum_weight=0.3)
    assert report["reference"] == len(paths) - 1
    assert not report["frames"][0]["included"]
    assert any("is the reference instead" in warning for warning in report["warnings"])


def test_integrate_frames_reports_the_sensor_model(tmp_path):
    paths, _ = light_frames(tmp_path)
    for path in paths:
        image = starbench.load_image(path)
        image.keywords = [*image.keywords, ("EGAIN", 0.5)]
        starbench.save_image(image, path)
    _, report = starbench.integrate_frames(paths, rejection="sensor_noise_clipping",
                                           sensor_gain_from_header=True)
    assert report["sensor_gain"] == 0.5
    assert report["sensor_gain_from_header"]
    _, report = starbench.integrate_frames(paths, rejection="sensor_noise_clipping",
                                           sensor_gain=0.7, sensor_read_noise=3.0)
    assert report["sensor_gain"] == 0.7
    assert report["sensor_read_noise"] == 3.0
    assert not report["sensor_gain_from_header"]


def test_integrate_frames_protects_against_weights_that_overshoot(tmp_path):
    paths, signal = light_frames(tmp_path)
    # Frame 3 claims a noise a hundredth of its own: its weight overshoots by far.
    noisy = signal + np.random.default_rng(3).normal(0.0, 0.015, size=signal.shape)
    write_frame(paths[3], noisy, NOISE00=0.00015)
    # Kept, it leaves every other frame below the minimum weight: frame 3 is the stack.
    _, kept = starbench.integrate_frames(paths)
    assert kept["weight_overshoot"] == "none"
    assert not kept["frames"][3]["weight_overshoot"]
    assert kept["included"] == 1
    # With the median weight it counts like the others, and they all count.
    _, median = starbench.integrate_frames(paths, weight_overshoot="median")
    assert median["weight_overshoot"] == "median"
    assert median["frames"][3]["weight_overshoot"]
    assert median["included"] == len(paths)
    others = [frame["weight"][0] for k, frame in enumerate(median["frames"]) if k != 3]
    assert min(others) <= median["frames"][3]["weight"][0] <= max(others)
    assert any("light_3.fits: its weight is more than 10 times" in warning
               for warning in median["warnings"])
    _, left = starbench.integrate_frames(paths, weight_overshoot="leave_out",
                                         weight_overshoot_limit=20)
    assert not left["frames"][3]["included"]
    assert left["included"] == len(paths) - 1
    with pytest.raises(starbench.ParameterError, match="unknown value 'cap'"):
        starbench.integrate_frames(paths, weight_overshoot="cap")
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, weight_overshoot_limit=1)


def test_integrate_frames_region_and_bits(tmp_path):
    paths, _ = light_frames(tmp_path)
    whole, _ = starbench.integrate_frames(paths, threads=1)
    part, report = starbench.integrate_frames(paths, region=(5, 7, 20, 11), memory_budget=1,
                                              threads=3)
    np.testing.assert_array_equal(part.samples[0], whole.samples[0][7:18, 5:25])
    assert report["region"] == (5, 7, 20, 11)
    assert report["rows_per_strip"] == 1
    assert report["strip_count"] == 11
    again, _ = starbench.integrate_frames(paths, memory_budget=WIDTH * 4 * 8 * 3)
    np.testing.assert_array_equal(again.samples, whole.samples)


def test_integrate_frames_on_every_device_gives_the_cpu_bits(tmp_path, gpu_devices_under_test):
    paths, _ = light_frames(tmp_path)
    cpu, cpu_report = starbench.integrate_frames(paths, memory_budget=WIDTH * 4 * 8 * 5)
    assert cpu_report["device"] == ""
    assert cpu_report["device_rows"] == 0
    assert cpu_report["device_note"] == ""
    for device in gpu_devices_under_test:
        gpu, report = starbench.integrate_frames(paths, memory_budget=WIDTH * 4 * 8 * 5,
                                                 device=device)
        np.testing.assert_array_equal(gpu.samples.view(np.uint32), cpu.samples.view(np.uint32))
        for name in ("low_rejection_map", "high_rejection_map"):
            np.testing.assert_array_equal(report[name].samples, cpu_report[name].samples)
        for name in ("rejected_low", "rejected_high", "all_rejected_pixels", "noise"):
            assert report[name] == cpu_report[name]
        if device.info.float64:
            assert report["device"] == device.name
            assert 0 < report["device_rows"] <= HEIGHT
            assert report["device_note"] == ""
        else:
            assert report["device"] == ""
            assert "64-bit floating point" in report["device_note"]
    with pytest.raises(TypeError):
        starbench.integrate_frames(paths, device="gpu")


def test_integrate_frames_reports_errors(tmp_path):
    paths, _ = light_frames(tmp_path)
    with pytest.raises(starbench.ProcessError, match="empty"):
        starbench.integrate_frames([])
    with pytest.raises(starbench.ParameterError, match="unknown value 'automatic'") as error:
        starbench.integrate_frames(paths, rejection="automatic")
    assert error.value.parameter == "rejection"
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, reference="first")
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, reference=len(paths))
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, region=(0, 0, WIDTH + 1, 1))
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, sigma_low=0.0)
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, memory_budget=0)
    with pytest.raises(starbench.ProcessError, match="NOSUCH"):
        starbench.integrate_frames(paths, weights="keyword", weight_keyword="NOSUCH")
    with pytest.raises(starbench.ImageIoError):
        starbench.integrate_frames([tmp_path / "missing.fits"])


def test_integrate_frames_large_scale_psf_and_normalisations(tmp_path):
    paths, signal = light_frames(tmp_path)
    plain, plain_report = starbench.integrate_frames(paths, rejection_maps=False)
    # Large-scale rejection does not grow the single cosmic ray of frame 2.
    grown, report = starbench.integrate_frames(paths, rejection_maps=False, large_scale="high",
                                               large_scale_layers=(2, 3),
                                               large_scale_growth=(1, 2))
    assert report["rejected_high"] == plain_report["rejected_high"]
    np.testing.assert_array_equal(grown.samples, plain.samples)
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, large_scale="sideways")
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, large_scale="low", large_scale_layers=(7, 2))

    _, scaled = starbench.integrate_frames(paths, normalisation="multiplicative_with_scaling",
                                           rejection_normalisation="multiplicative_with_scaling")
    first = scaled["frames"][0]
    for frame in scaled["frames"]:
        assert frame["output_scale"][0] == pytest.approx(
            first["scale"][0] / frame["scale"][0] * first["location"][0] / frame["location"][0])
    # Local without data beside the frames: an error, or the global normalisation.
    with pytest.raises(starbench.ProcessError, match="local normalisation data"):
        starbench.integrate_frames(paths, normalisation="local")
    _, fallen = starbench.integrate_frames(paths, normalisation="local", local_fallback=True)
    assert not fallen["local_output"]

    # The frames have no stars: the PSF signal weights cannot weigh them.
    with pytest.raises(starbench.ProcessError, match="PSF signal"):
        starbench.integrate_frames(paths, weights="psf_signal")
    _, noise = starbench.integrate_frames(paths)
    assert noise["frames"][0]["psf_signal_weight"] == []


def test_integration_records_and_crops_to_the_area_all_frames_cover(tmp_path):
    # Frame k has no data (NaN) in its first k columns and its last k rows.
    rng = np.random.default_rng(3)
    paths = []
    for k in range(8):
        samples = 0.2 + rng.normal(0.0, 0.01, size=(HEIGHT, WIDTH))
        samples[:, :k] = np.nan
        samples[HEIGHT - k:, :] = np.nan
        paths.append(write_frame(tmp_path / f"shifted_{k}.fits", samples, NOISE00=0.01))
    image, report = starbench.integrate_frames(paths, common_area_share=1)
    area = report["common_area"]
    assert area["found"] and not area["cropped"]
    assert area["rectangle"] == (7, 0, WIDTH - 7, HEIGHT - 7)
    assert (area["frames"], area["required"]) == (8, 8)
    assert area["limiting"][0]["frame"] == 7
    assert sorted(area["limiting"][0]["sides"]) == ["bottom", "left"]
    assert image.shape == (1, HEIGHT, WIDTH)
    keywords = {keyword.name: keyword.value for keyword in image.keywords}
    assert (keywords["CAREAX"], keywords["CAREAW"], keywords["CAREAFRM"]) == (7, WIDTH - 7, 8)

    # With the default share, 7 of the 8 frames are enough.
    _, report = starbench.integrate_frames(paths)
    assert report["common_area"]["rectangle"] == (6, 0, WIDTH - 6, HEIGHT - 6)

    # Cropped by the integration, or afterwards from the record: the same samples.
    cropped, report = starbench.integrate_frames(paths, common_area_share=1,
                                                 crop_to_common_area=True)
    assert report["common_area"]["cropped"]
    assert cropped.shape == (1, HEIGHT - 7, WIDTH - 7)
    assert report["low_rejection_map"].shape == cropped.shape
    found = starbench.crop_area(image)
    assert found["usable"] and found["source"] == "record"
    assert (found["frames"], found["required"], found["border"]) == (8, 8, None)
    starbench.apply(image, "crop", **found["parameters"])
    assert np.array_equal(image.samples, cropped.samples)


def test_crop_area_from_the_samples():
    samples = np.full((30, 40), 0.3, dtype=np.float32)
    samples[:, :5] = np.nan
    samples[25:, :] = np.nan
    found = starbench.crop_area(starbench.Image(samples))
    assert found["usable"] and found["source"] == "samples"
    assert found["border"] == "not_a_number" and found["frames"] is None
    assert found["rectangle"] == (5, 0, 35, 25)
    assert found["parameters"] == {"mode": "rectangle", "left": 5, "top": 0, "width": 35,
                                   "height": 25}
    whole = starbench.crop_area(starbench.Image(np.full((30, 40), 0.3, dtype=np.float32)))
    assert whole["border"] == "none" and whole["rectangle"] == (0, 0, 40, 30)
    # A border of zeros where the picture holds zeros of its own is refused.
    samples = np.full((30, 40), 0.3, dtype=np.float32)
    samples[:, :5] = 0.0
    samples[10:20:2, 10:30:2] = 0.0
    refused = starbench.crop_area(starbench.Image(samples))
    assert not refused["usable"] and "black sky" in refused["refusal"]
    assert refused["parameters"] == {}


def test_integrate_frames_reports_progress(tmp_path):
    paths, _ = light_frames(tmp_path)
    fractions = []
    starbench.integrate_frames(paths, progress=fractions.append)
    assert fractions[0] == 0.0
    assert fractions[-1] == 1.0
    assert fractions == sorted(fractions)


def test_integration_is_no_process_to_apply_to_an_image():
    # The program lists Integration among its processes, but it works on frames: there is no
    # process of that name to apply to an image or a document.
    assert "integration" not in [declaration.identifier for declaration in starbench.processes()]
    image = starbench.Image(np.full((4, 5), 0.5, dtype=np.float32))
    with pytest.raises(KeyError, match="no process 'integration'"):
        starbench.process("integration")
    with pytest.raises(KeyError, match="no process 'integration'"):
        starbench.apply(image, "integration")
    document = starbench.Document(image)
    with pytest.raises(KeyError, match="no process 'integration'"):
        document.apply("integration")
    assert len(document.history) == 0


def test_formula_and_stored_weights(tmp_path):
    paths, _ = light_frames(tmp_path)
    _, report = starbench.integrate_frames(paths, weights="formula",
                                           weight_formula="if(exposure > 60, exposure, 0)")
    assert not report["frames"][0]["included"]
    assert report["included"] == len(paths) - 1
    assert report["frames"][-1]["weight"] == [1.0]
    with pytest.raises(starbench.ParameterError):
        starbench.integrate_frames(paths, weights="formula", weight_formula="missing + 1")
    copies = [write_frame(tmp_path / f"weighted{k}.fits",
                          starbench.load_image(path).samples, SSWEIGHT=float(k + 1))
              for k, path in enumerate(paths)]
    _, stored = starbench.integrate_frames(copies, weights="stored")
    assert stored["frames"][1]["weight"] == [2.0]
