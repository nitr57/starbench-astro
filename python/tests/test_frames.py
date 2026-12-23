# SPDX-License-Identifier: GPL-3.0-or-later

"""Lists of frames: combining frames into a master, calibrating frames with masters and the
defect map of a master dark, with their reports, options, errors and progress."""

import pathlib

import numpy as np
import pytest

import starbench
from support import EXTENSIONS, built_formats

HEIGHT = 24
WIDTH = 31


def write_frame(path, samples, **keywords):
    image = starbench.Image(np.asarray(samples, dtype=np.float32))
    image.keywords = list(keywords.items())
    starbench.save_image(image, path)
    return path


def bias_frames(directory, count=10, seed=3):
    """Bias frames: a level of 0.02 with a column pattern and read noise of 0.002, and in frame 3
    a cosmic ray."""
    rng = np.random.default_rng(seed)
    level = 0.02 + 0.001 * (np.arange(WIDTH) % 4)[np.newaxis, :] + np.zeros((HEIGHT, 1))
    paths = []
    for k in range(count):
        samples = level + rng.normal(0.0, 0.002, size=(HEIGHT, WIDTH))
        if k == 3:
            samples[5, 7] += 0.5
        paths.append(write_frame(directory / f"bias_{k}.fits", samples, EXPTIME=0.0))
    return paths, level


def test_combine_frames_recovers_the_bias_and_rejects_a_cosmic_ray(tmp_path):
    paths, level = bias_frames(tmp_path)
    image, report = starbench.combine_frames(paths, rejection="sigma_clipping")
    assert isinstance(image, starbench.Image)
    assert image.shape == (1, HEIGHT, WIDTH)
    master = image.samples[0]
    assert np.sqrt(np.mean((master - level) ** 2)) < 1.3 * 0.002 / np.sqrt(len(paths))
    assert abs(master[5, 7] - level[5, 7]) < 0.003

    assert report["rejection"] == "sigma_clipping"
    assert report["normalisation"] == "none"
    assert len(report["frames"]) == len(paths)
    assert [frame["path"] for frame in report["frames"]] == paths
    assert isinstance(report["frames"][0]["path"], pathlib.Path)
    assert report["frames"][3]["rejected_high"] >= 1
    assert report["rejected_high"] == [sum(f["rejected_high"] for f in report["frames"])]
    assert report["frames"][0]["scale"] == [1.0]
    assert report["frames"][0]["noise"][0] > 0.0015
    assert report["strip_count"] == 1
    assert report["rows_per_strip"] == HEIGHT
    assert report["non_finite_samples"] == 0
    assert report["decoded_frames"] == 0
    assert report["warnings"] == []
    keywords = {keyword.name: keyword.value for keyword in image.keywords}
    assert keywords["NCOMBINE"] == len(paths)


def test_combine_frames_is_the_same_for_every_budget_and_thread_count(tmp_path):
    paths, _ = bias_frames(tmp_path, count=7)
    reference, reference_report = starbench.combine_frames(paths, threads=1)
    assert reference_report["rejection"] == "robust_sigma_clipping"
    for memory_budget, threads in [(1, 1), (1, 3), (7 * WIDTH * 4 * 5, 0)]:
        image, report = starbench.combine_frames(paths, memory_budget=memory_budget,
                                                 threads=threads)
        np.testing.assert_array_equal(image.samples, reference.samples)
        assert report["rejected_high"] == reference_report["rejected_high"]
    _, report = starbench.combine_frames(paths, memory_budget=1)
    assert report["rows_per_strip"] == 1
    assert report["strip_count"] == HEIGHT


def test_combine_frames_on_every_device_gives_the_cpu_bits(tmp_path, gpu_devices_under_test):
    paths, _ = bias_frames(tmp_path, count=12)
    budget = 12 * WIDTH * 4 * 5
    cpu, cpu_report = starbench.combine_frames(paths, memory_budget=budget)
    assert cpu_report["device"] == ""
    assert cpu_report["device_rows"] == 0
    assert cpu_report["device_note"] == ""
    for device in gpu_devices_under_test:
        gpu, report = starbench.combine_frames(paths, memory_budget=budget, device=device)
        np.testing.assert_array_equal(gpu.samples.view(np.uint32), cpu.samples.view(np.uint32))
        for name in ("rejected_low", "rejected_high", "non_finite_samples"):
            assert report[name] == cpu_report[name]
        if not device.info.float64:
            assert report["device"] == ""
            assert "64-bit floating point" in report["device_note"]
        elif report["device_rows"] > 0:
            assert report["device"] == device.name
            assert report["device_rows"] <= HEIGHT
            assert report["device_note"] == ""
        else:
            # The speeds of an earlier run of the same kind said the device would not help.
            assert "would not have made it faster" in report["device_note"]
    with pytest.raises(TypeError):
        starbench.combine_frames(paths, device="gpu")


def test_combine_frames_normalises_flats_after_subtracting_a_master(tmp_path):
    rng = np.random.default_rng(5)
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH]
    shape = 1.0 - 0.3 * ((x - WIDTH / 2) ** 2 + (y - HEIGHT / 2) ** 2) / (WIDTH**2 / 4)
    bias = write_frame(tmp_path / "bias.fits", np.full((HEIGHT, WIDTH), 0.02))
    paths = []
    for k in range(5):
        light = 0.4 + 0.05 * k
        samples = 0.02 + light * shape + rng.normal(0.0, 0.002, size=shape.shape)
        paths.append(write_frame(tmp_path / f"flat_{k}.fits", samples))
    image, report = starbench.combine_frames(paths, normalisation="multiplicative",
                                             subtract=str(bias), rejection="min_max",
                                             min_max_low=0, min_max_high=1)
    scales = [frame["scale"][0] for frame in report["frames"]]
    np.testing.assert_allclose(scales, [0.4 / (0.4 + 0.05 * k) for k in range(5)], rtol=0.01)
    flat = image.samples[0] / np.mean(image.samples[0])
    np.testing.assert_allclose(flat, shape / np.mean(shape), atol=0.02)
    assert report["rejected_low"] == [0]
    assert report["rejected_high"] == [HEIGHT * WIDTH]


def test_combine_frames_percentile_limits_decide_what_is_left_out(tmp_path):
    paths = [write_frame(tmp_path / f"flat_{k}.fits", np.full((HEIGHT, WIDTH), value))
             for k, value in enumerate([0.100, 0.100, 0.104])]
    # The third frame lies 4 % above the median: inside the default limit of 10 %.
    image, report = starbench.combine_frames(paths, rejection="percentile_clipping")
    assert report["rejected_high"] == [0]
    np.testing.assert_allclose(image.samples[0], 0.304 / 3, rtol=1e-6)
    # A limit of 2 % leaves it out.
    image, report = starbench.combine_frames(paths, rejection="percentile_clipping",
                                             percentile_high=0.02)
    assert report["frames"][2]["rejected_high"] == HEIGHT * WIDTH
    np.testing.assert_allclose(image.samples[0], 0.100, rtol=1e-6)


def test_combine_frames_takes_percentile_clipping_for_few_frames(tmp_path):
    paths, level = bias_frames(tmp_path, count=4)
    # Without a normalisation, as for bias and dark frames, few frames keep min/max.
    _, plain = starbench.combine_frames(paths)
    assert plain["rejection"] == "min_max"
    image, report = starbench.combine_frames(paths, normalisation="additive")
    assert report["rejection"] == "percentile_clipping"
    assert abs(image.samples[0][5, 7] - level[5, 7]) < 0.004
    assert report["frames"][3]["rejected_high"] >= 1
    # Limits so wide that nothing lies beyond them: the cosmic ray stays in the mean.
    image, report = starbench.combine_frames(paths, rejection="percentile_clipping",
                                             percentile_low=1.0, percentile_high=100.0)
    assert report["rejected_low"] == [0]
    assert report["rejected_high"] == [0]
    assert image.samples[0][5, 7] - level[5, 7] > 0.1


def test_combine_frames_reports_errors(tmp_path):
    paths, _ = bias_frames(tmp_path, count=3)
    with pytest.raises(starbench.ProcessError, match="empty"):
        starbench.combine_frames([])
    with pytest.raises(starbench.ParameterError, match="unknown value 'median'"):
        starbench.combine_frames(paths, rejection="median")
    with pytest.raises(starbench.ParameterError) as error:
        starbench.combine_frames(paths, normalisation="scaled")
    assert error.value.parameter == "normalisation"
    with pytest.raises(starbench.ParameterError):
        starbench.combine_frames(paths, memory_budget=0)
    with pytest.raises(starbench.ParameterError):
        starbench.combine_frames(paths, sigma_low=-1.0)
    with pytest.raises(starbench.ParameterError):
        starbench.combine_frames(paths, min_max_low=-1)
    with pytest.raises(starbench.ParameterError) as error:
        starbench.combine_frames(paths, percentile_high=-0.1)
    assert error.value.parameter == "percentile_high"
    with pytest.raises(ValueError):
        starbench.combine_frames(paths, threads=-1)
    with pytest.raises(starbench.ImageIoError):
        starbench.combine_frames([*paths, tmp_path / "missing.fits"])
    small = write_frame(tmp_path / "small.fits", np.zeros((HEIGHT, WIDTH - 1)))
    with pytest.raises(starbench.ProcessError, match="small.fits"):
        starbench.combine_frames([*paths, small])


def test_combine_frames_reports_progress_and_stops_when_the_callback_raises(tmp_path):
    paths, _ = bias_frames(tmp_path, count=3)
    fractions = []
    starbench.combine_frames(paths, progress=fractions.append)
    assert fractions[0] == 0.0
    assert fractions[-1] == 1.0
    assert fractions == sorted(fractions)

    class Stop(Exception):
        pass

    def stop(fraction):
        raise Stop

    with pytest.raises(Stop):
        starbench.combine_frames(paths, progress=stop)


def test_calibrate_frames_writes_results_and_reports(tmp_path):
    rng = np.random.default_rng(9)
    bias = np.full((HEIGHT, WIDTH), 0.02) + 0.001 * (np.arange(WIDTH) % 3)
    dark = np.full_like(bias, 0.004)  # dark current only, as dark_includes_bias=False says
    lights = []
    for k in range(3):
        samples = bias + 0.01 + 0.2 + rng.normal(0.0, 0.002, size=bias.shape)
        lights.append(write_frame(tmp_path / f"light_{k}.fits", samples, EXPTIME=120.0,
                                  GAIN=100))
    bias_path = write_frame(tmp_path / "bias.fits", bias)
    dark_path = write_frame(tmp_path / "dark.fits", dark, EXPTIME=60.0, GAIN=100)
    output = tmp_path / "calibrated"

    fractions = []
    report = starbench.calibrate_frames(lights, output, master_bias=bias_path,
                                        master_dark=dark_path, scale_dark=True,
                                        dark_includes_bias=False, progress=fractions.append)
    assert fractions[0] == 0.0
    assert fractions[-1] == 1.0
    assert report["calibrated"] == 3
    assert report["failed"] == 0
    assert report["flat_normalisation"] is None
    assert report["flat_means"] == []
    assert report["warnings"] == []
    for light, frame in zip(lights, report["frames"], strict=True):
        assert frame["input"] == light
        assert frame["output"] == output / f"{light.stem}_calibrated.fits"
        assert frame["status"] == "calibrated"
        assert frame["error"] is None
        assert frame["dark_scale"] == 2.0
        assert frame["samples_without_flat"] == 0
        assert frame["warnings"] == []
        result = starbench.load_image(frame["output"]).samples[0]
        raw = starbench.load_image(light).samples[0].astype(np.float64)
        expected = raw - bias.astype(np.float32) - 2.0 * dark.astype(np.float32)
        np.testing.assert_allclose(result, expected, atol=1e-6)

    # Existing results fail unless overwriting is allowed; the others go on.
    (output / "light_1_calibrated.fits").unlink()
    report = starbench.calibrate_frames(lights, output, master_bias=bias_path)
    assert [frame["status"] for frame in report["frames"]] == ["failed", "calibrated", "failed"]
    assert "exists already" in report["frames"][0]["error"]
    assert report["frames"][0]["dark_scale"] is None
    # Kept: the existing results stay and only the missing one is made.
    (output / "light_0_calibrated.fits").unlink()
    report = starbench.calibrate_frames(lights, output, master_bias=bias_path, existing="skip")
    assert [frame["status"] for frame in report["frames"]] == ["calibrated", "kept", "kept"]
    assert (report["calibrated"], report["kept"], report["failed"]) == (1, 2, 0)
    with pytest.raises(starbench.ParameterError):
        starbench.calibrate_frames(lights, output, master_bias=bias_path, existing="never")
    with pytest.raises(starbench.ParameterError):
        starbench.calibrate_frames(lights, output, master_bias=bias_path, existing="skip",
                                   overwrite=True)
    report = starbench.calibrate_frames(lights, output, master_bias=bias_path, overwrite=True,
                                        threads=2, memory_budget=1)
    assert report["calibrated"] == 3
    report = starbench.calibrate_frames(lights, output, master_bias=bias_path,
                                        existing="replace")
    assert report["calibrated"] == 3
    # The dark's bias, decided from the masters: this one holds the dark current only.
    assert report["dark_bias_evidence"] == "given"
    report = starbench.calibrate_frames(lights, output, master_bias=bias_path,
                                        master_dark=dark_path, scale_dark=True,
                                        dark_includes_bias="automatic", existing="replace")
    assert report["dark_includes_bias"] is False
    assert report["dark_bias_evidence"] == "medians"
    assert report["calibrated"] == 3
    # Automatic: the dark of 60 s does not fit the lights of 120 s, so it is fitted to them; it
    # fits a light of 60 s and is subtracted as it is.
    report = starbench.calibrate_frames(lights, output, master_bias=bias_path,
                                        master_dark=dark_path, dark_includes_bias=False,
                                        dark_scaling="automatic", existing="replace")
    assert [frame["dark_fits"] for frame in report["frames"]] == [False, False, False]
    assert all(frame["measured_dark_scale"] is None for frame in report["frames"])
    same = write_frame(tmp_path / "light_60.fits", bias + 0.004 + 0.2, EXPTIME=60.0, GAIN=100)
    report = starbench.calibrate_frames([same], output, master_bias=bias_path,
                                        master_dark=dark_path, dark_includes_bias=False,
                                        existing="replace")
    assert report["frames"][0]["dark_fits"] is True
    assert report["frames"][0]["dark_scale"] == 1.0
    with pytest.raises(starbench.ParameterError):
        starbench.calibrate_frames(lights, output, master_bias=bias_path,
                                   dark_includes_bias="perhaps")


@pytest.mark.skipif("xisf" not in built_formats(), reason="this build has no XISF support")
def test_calibrate_frames_with_a_flat_and_another_format(tmp_path):
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH]
    shape = 1.0 - 0.3 * ((x - WIDTH / 2) ** 2 + (y - HEIGHT / 2) ** 2) / (WIDTH**2 / 4)
    flat = write_frame(tmp_path / "flat.fits", 0.5 * shape)
    light = write_frame(tmp_path / "Dämmerung.fits", 0.2 * shape, EXPTIME=10.0)
    report = starbench.calibrate_frames([light], tmp_path / "out", master_flat=flat,
                                        format="xisf", suffix="-c", pedestal=655, flat_trim=0.0)
    assert report["flat_normalisation"] == "per_channel"
    assert len(report["flat_means"]) == 1
    assert len(report["warnings"]) == 1  # the flat divides the bias, as there is none
    frame = report["frames"][0]
    assert frame["output"] == tmp_path / "out" / f"Dämmerung-c{EXTENSIONS['xisf']}"
    result = starbench.load_image(frame["output"])
    np.testing.assert_allclose(result.samples[0], 0.2 * np.mean(shape) + 655 / 65535,
                               rtol=1e-5)
    keywords = {keyword.name: keyword.value for keyword in result.keywords}
    assert keywords["PEDESTAL"] == 655  # in 16-bit data numbers
    assert keywords["EXPTIME"] == 10.0


def test_calibrate_frames_reports_errors(tmp_path):
    light = write_frame(tmp_path / "light.fits", np.full((HEIGHT, WIDTH), 0.3))
    bias = write_frame(tmp_path / "bias.fits", np.full((HEIGHT, WIDTH), 0.02))
    with pytest.raises(starbench.ParameterError, match="master dark"):
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias, scale_dark=True)
    with pytest.raises(starbench.ParameterError) as error:
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias, format="tiff")
    assert error.value.parameter == "format"
    with pytest.raises(starbench.ParameterError):
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias,
                                   flat_normalisation="bayer")
    with pytest.raises(starbench.ProcessError, match="written over the input"):
        starbench.calibrate_frames([light, tmp_path / "light_x.fits"], tmp_path,
                                   master_bias=bias, suffix="_x")
    with pytest.raises(starbench.ImageIoError):
        starbench.calibrate_frames([light], tmp_path / "out",
                                   master_dark=tmp_path / "missing.fits")
    assert not (tmp_path / "out").exists()

    class Stop(Exception):
        pass

    def stop(fraction):
        raise Stop

    with pytest.raises(Stop):
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias, progress=stop)
    assert not (tmp_path / "out").exists()


def test_calibrate_frames_pedestals_formats_and_empty_frames(tmp_path):
    rng = np.random.default_rng(7)
    bias = write_frame(tmp_path / "bias.fits", np.full((HEIGHT, WIDTH), 0.02))
    # A light of background near the bias, stored with a pedestal of 100 data numbers.
    samples = 0.02 + 100 / 65535 + rng.normal(0.0, 0.002, (HEIGHT, WIDTH))
    light = write_frame(tmp_path / "light.fits", samples, PEDESTAL=100)
    empty = write_frame(tmp_path / "empty.fits", np.zeros((HEIGHT, WIDTH)))
    report = starbench.calibrate_frames([light, empty], tmp_path / "out", master_bias=bias,
                                        pedestal="automatic", pedestal_limit=0.0)
    assert report["calibrated"] == 1
    assert report["skipped"] == 1
    frame, skipped = report["frames"]
    assert frame["input_pedestal"] == 100
    assert frame["output_pedestal"] > 0
    assert frame["samples_below_zero"] == 0
    assert frame["data_number_scale"] == 1
    assert frame["noise"][0] == pytest.approx(0.002, rel=0.25)
    assert frame["cfa_pattern"] is None
    assert skipped["status"] == "skipped"
    assert "empty" in skipped["error"]
    result = starbench.load_image(frame["output"])
    keywords = {keyword.name: keyword.value for keyword in result.keywords}
    assert keywords["PEDESTAL"] == frame["output_pedestal"]
    assert keywords["NOISE00"] == pytest.approx(frame["noise"][0])
    assert result.samples.min() >= 0

    report = starbench.calibrate_frames([light], tmp_path / "u16", master_bias=bias,
                                        sample_format="uint16", measure_noise=False,
                                        pedestal=0.0)
    frame = report["frames"][0]
    assert frame["noise"] == []
    header = frame["output"].read_bytes()[:2880].decode("ascii")
    cards = {header[i:i + 8].strip(): header[i + 10:i + 30].strip()
             for i in range(0, len(header), 80)}
    assert cards["BITPIX"] == "16"
    assert starbench.load_image(frame["output"]).samples.min() == 0

    # Without pedestal it is automatic, as on the command line, and 0 where nothing is cut.
    def pedestal(name, **options):
        done = starbench.calibrate_frames([light], tmp_path / name, master_bias=bias, **options)
        return done["frames"][0]["output_pedestal"]

    automatic = pedestal("automatic", pedestal="automatic")
    assert automatic > 0
    assert pedestal("default") == automatic
    assert pedestal("none", pedestal=None) == automatic
    assert pedestal("unclipped", clip=False) == 0
    assert pedestal("unclipped_automatic", clip=False, pedestal="automatic") == automatic
    assert pedestal("fixed", pedestal=0) == 0

    with pytest.raises(starbench.ParameterError, match="sample_format"):
        starbench.calibrate_frames([light], tmp_path / "x", master_bias=bias,
                                   sample_format="float64")
    with pytest.raises(starbench.ParameterError, match="pedestal"):
        starbench.calibrate_frames([light], tmp_path / "x", master_bias=bias, pedestal="auto")
    with pytest.raises(starbench.ParameterError, match="input_pedestal"):
        starbench.calibrate_frames([light], tmp_path / "x", master_bias=bias,
                                   input_pedestal="PEDESTAL")


def defective_dark(seed=5):
    """A master dark of level 0.02 and noise 1e-4 with a hot pixel at (5, 7) and a cold one at
    (16, 20), each 500 noise units away."""
    rng = np.random.default_rng(seed)
    dark = 0.02 + rng.normal(0.0, 1e-4, size=(HEIGHT, WIDTH))
    dark[5, 7] += 0.05
    dark[16, 20] -= 0.05
    return dark


def history(image):
    return [keyword.comment for keyword in image.keywords if keyword.name == "HISTORY"]


def neighbour_median(samples, y, x, excluded=()):
    values = [samples[y + dy, x + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1)
              if (dy, dx) != (0, 0) and (y + dy, x + dx) not in excluded]
    return np.median(np.asarray(values, dtype=np.float64))


def test_make_defect_map_marks_the_defects_of_a_dark():
    dark = starbench.Image(defective_dark().astype(np.float32))
    fractions = []
    defects, report = starbench.make_defect_map(dark, dark_name="dark.fits",
                                                progress=fractions.append)
    assert isinstance(defects, starbench.Image)
    assert defects.shape == (1, HEIGHT, WIDTH)
    expected = np.zeros((HEIGHT, WIDTH), dtype=np.float32)
    expected[5, 7] = 1.0
    expected[16, 20] = 0.5
    np.testing.assert_array_equal(defects.samples[0], expected)
    assert fractions[0] == 0.0
    assert fractions[-1] == 1.0

    assert report["neighbours"] == "adjacent"
    assert report["hot"] == [1]
    assert report["cold"] == [1]
    assert report["hot_columns"] == [0]
    assert report["cold_columns"] == [0]
    assert report["pixels"] == HEIGHT * WIDTH
    assert report["noise"][0] == pytest.approx(1e-4 * np.sqrt(1.0 + 0.25 * np.pi / 8), rel=0.25)
    assert report["warnings"] == []
    keywords = {keyword.name: keyword.value for keyword in defects.keywords}
    assert keywords["DEFHOT"] == 1
    assert keywords["DEFCOLD"] == 1
    assert any("dark.fits" in entry for entry in history(defects))

    # The worst share adds pixels; the result does not depend on the threads.
    shared, report = starbench.make_defect_map(dark, hot_share=0.01, threads=1)
    assert report["hot"][0] >= 7
    for threads in (2, 3):
        other, _ = starbench.make_defect_map(dark, hot_share=0.01, threads=threads)
        np.testing.assert_array_equal(other.samples, shared.samples)


def test_make_defect_map_reports_errors():
    dark = starbench.Image(defective_dark().astype(np.float32))
    with pytest.raises(starbench.ParameterError) as error:
        starbench.make_defect_map(dark, hot_sigma=-1.0)
    assert error.value.parameter == "hot_sigma"
    with pytest.raises(starbench.ParameterError) as error:
        starbench.make_defect_map(dark, cold_share=1.5)
    assert error.value.parameter == "cold_share"
    with pytest.raises(starbench.ParameterError) as error:
        starbench.make_defect_map(dark, neighbours="bayer")
    assert error.value.parameter == "neighbours"
    colour = starbench.Image(np.zeros((3, HEIGHT, WIDTH), dtype=np.float32))
    with pytest.raises(starbench.ProcessError):
        starbench.make_defect_map(colour, neighbours="cfa")
    with pytest.raises(TypeError):
        starbench.make_defect_map("dark.fits")


def test_calibrate_frames_replaces_defects_of_a_map_and_those_it_finds(tmp_path):
    rng = np.random.default_rng(11)
    bias = np.full((HEIGHT, WIDTH), 0.02)
    bias_path = write_frame(tmp_path / "bias.fits", bias)
    defects, _ = starbench.make_defect_map(starbench.Image(defective_dark().astype(np.float32)))
    map_path = tmp_path / "defects.fits"
    starbench.save_image(defects, map_path)

    lights = []
    for k in range(3):
        samples = bias + 0.2 + rng.normal(0.0, 0.002, size=bias.shape)
        samples[5, 7] += 0.3  # hot in the map
        samples[16, 20] -= 0.1  # cold in the map
        samples[3 + 5 * k, 25] += 0.6  # a cosmic ray, found in the frame
        lights.append(write_frame(tmp_path / f"light_{k}.fits", samples, EXPTIME=60.0))

    plain = starbench.calibrate_frames(lights, tmp_path / "plain", master_bias=bias_path)
    for frame in plain["frames"]:
        assert frame["defects"] == {"hot": 0, "cold": 0, "from_map": 0, "found": 0,
                                    "replaced": 0, "without_neighbours": 0, "kept_in_stars": 0,
                                    "star_width": None}

    report = starbench.calibrate_frames(lights, tmp_path / "out", master_bias=bias_path,
                                        defect_map=map_path, detect_defects=True, threads=1)
    assert report["calibrated"] == 3
    assert report["warnings"] == []
    for k, (frame, plain_frame) in enumerate(zip(report["frames"], plain["frames"],
                                                 strict=True)):
        defects = dict(frame["defects"])
        # A frame without stars: the automatic sharpest stars fall back to 1 pixel.
        assert defects.pop("star_width") == {"fwhm": 1.0, "source": "too_few_stars",
                                             "measured": None, "stars": 0,
                                             "text": "1 px, too few stars to measure (0)"}
        assert defects == {"hot": 2, "cold": 1, "from_map": 2, "found": 1,
                           "replaced": 3, "without_neighbours": 0, "kept_in_stars": 0}
        assert frame["warnings"] == []
        before = starbench.load_image(plain_frame["output"]).samples[0]
        result = starbench.load_image(frame["output"])
        after = result.samples[0]
        places = [(5, 7), (16, 20), (3 + 5 * k, 25)]
        for y, x in places:
            assert after[y, x] == np.float32(neighbour_median(before, y, x))
        changed = np.argwhere(after != before)
        assert sorted(map(tuple, changed.tolist())) == sorted(places)
        keywords = {keyword.name: keyword.value for keyword in result.keywords}
        assert keywords["DEFHOT"] == 2
        assert keywords["DEFCOLD"] == 1
        assert keywords["DEFNAN"] == 0
        assert any("defective pixels" in entry for entry in history(result))

    # The same results with other threads and memory budgets.
    for threads, memory_budget in [(3, 1), (0, 10**9)]:
        other = starbench.calibrate_frames(lights, tmp_path / f"out_{threads}",
                                           master_bias=bias_path, defect_map=map_path,
                                           detect_defects=True, threads=threads,
                                           memory_budget=memory_budget)
        for frame, reference in zip(other["frames"], report["frames"], strict=True):
            assert frame["defects"] == reference["defects"]
            np.testing.assert_array_equal(starbench.load_image(frame["output"]).samples,
                                          starbench.load_image(reference["output"]).samples)


def test_calibrate_frames_detects_defects_with_cfa_neighbours(tmp_path):
    rng = np.random.default_rng(13)
    samples = 0.1 + rng.normal(0.0, 0.002, size=(HEIGHT, WIDTH))
    samples[0::2, 0::2] += 0.2  # one filter colour is much brighter
    samples[10, 12] += 0.5
    light = write_frame(tmp_path / "raw.fits", samples, BAYERPAT="RGGB")
    report = starbench.calibrate_frames([light], tmp_path / "out", detect_defects=True,
                                        star_fwhm=1.5)
    frame = report["frames"][0]
    assert frame["defects"]["found"] == 1
    assert frame["defects"]["replaced"] == 1
    after = starbench.load_image(frame["output"]).samples[0]
    raw = samples.astype(np.float32)
    values = [raw[10 + dy, 12 + dx] for dy in (-2, 0, 2) for dx in (-2, 0, 2) if dy or dx]
    assert after[10, 12] == np.float32(np.median(np.asarray(values, dtype=np.float64)))



def test_calibrate_frames_reports_defect_errors(tmp_path):
    light = write_frame(tmp_path / "light.fits", np.full((HEIGHT, WIDTH), 0.3))
    bias = write_frame(tmp_path / "bias.fits", np.full((HEIGHT, WIDTH), 0.02))
    with pytest.raises(starbench.ParameterError) as error:
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias,
                                   detect_defects=True, hot_sigma=0.0)
    assert error.value.parameter == "hot_sigma"
    with pytest.raises(starbench.ParameterError) as error:
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias,
                                   detect_defects=True, star_fwhm=0.2)
    assert error.value.parameter == "star_fwhm"
    with pytest.raises(starbench.ParameterError) as error:
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias,
                                   defect_neighbours="bayer")
    assert error.value.parameter == "defect_neighbours"
    small = write_frame(tmp_path / "small.fits", np.zeros((HEIGHT, WIDTH - 1)))
    with pytest.raises(starbench.ProcessError, match="defect map"):
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias, defect_map=small)
    with pytest.raises(starbench.ImageIoError):
        starbench.calibrate_frames([light], tmp_path / "out", master_bias=bias,
                                   defect_map=tmp_path / "missing.fits")
    assert not (tmp_path / "out").exists()


def test_master_overscan_and_bayer_sites(tmp_path):
    paths = []
    for k in range(3):
        data = np.full((HEIGHT, WIDTH), 0.125 * (k + 1))
        data[:, 1:] += 0.25
        data[:, 1::2] += 0.0625 * k
        paths.append(write_frame(tmp_path / f"raw{k}.fits", data, BAYERPAT="RGGB"))
    options = dict(normalisation="multiplicative",
                   overscan="1,0,30,24; 0,0,1,24 > 1,0,30,24")
    image, report = starbench.combine_frames(paths, large_scale_flats=True, **options)
    assert image.shape == (1, HEIGHT, WIDTH - 1)
    np.testing.assert_array_equal(image.samples, 0.25)
    assert report["frames"][1]["median"] == [0.3125, 0.25, 0.3125, 0.25]
    _, global_report = starbench.combine_frames(paths, cfa_sites=False, **options)
    assert len(global_report["frames"][1]["median"]) == 1
