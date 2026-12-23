# SPDX-License-Identifier: GPL-3.0-or-later

"""Cosmetic correction (also within a calibration), the superbias of a master bias and
debayering: of lists of frames and of one image, with their reports, options and errors."""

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


def mosaic(seed=5):
    """A raw RGGB frame: each colour a smooth level of its own with read noise of 0.002."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH]
    samples = 0.2 + 0.001 * x + 0.0005 * y
    samples[0::2, 0::2] += 0.1  # red
    samples[1::2, 1::2] -= 0.05  # blue
    return samples + rng.normal(0.0, 0.002, size=samples.shape)


def same_colour_median(samples, y, x):
    values = [samples[y + dy, x + dx] for dy in (-2, 0, 2) for dx in (-2, 0, 2)
              if (dy or dx) and 0 <= y + dy < HEIGHT and 0 <= x + dx < WIDTH]
    return np.float32(np.median(np.asarray(values, dtype=np.float64)))


def history(image):
    return [keyword.comment for keyword in image.keywords if keyword.name == "HISTORY"]


def test_cosmetic_correct_frames_replaces_found_and_listed_defects(tmp_path):
    frames = []
    for k in range(2):
        samples = mosaic(seed=k)
        samples[10, 12] += 0.5  # a hot pixel, found
        samples[25, 30 + k] -= 0.15  # a cold pixel, found
        frames.append(write_frame(tmp_path / f"raw_{k}.fits", samples, BAYERPAT="RGGB"))
    (tmp_path / "defects.txt").write_text("# a defective column\ncolumn 7 0 9\n")

    report = starbench.cosmetic_correct_frames(frames, tmp_path / "out",
                                               defect_list=tmp_path / "defects.txt", threads=1)
    assert report["corrected"] == 2
    assert report["failed"] == 0
    assert report["sources"] == {"dark_hot": 0, "dark_cold": 0, "dark_columns": 0,
                                 "from_map": 0, "listed": 10, "warnings": []}
    for k, (frame, path) in enumerate(zip(report["frames"], frames, strict=True)):
        assert frame["status"] == "corrected"
        assert frame["error"] is None
        assert frame["neighbours"] == "cfa"
        assert frame["output"] == tmp_path / "out" / f"raw_{k}_cc.fits"
        assert frame["defects"]["found"] == 2
        assert frame["defects"]["from_map"] == 10
        assert frame["defects"]["replaced"] == 12
        before = starbench.load_image(path).samples[0]
        result = starbench.load_image(frame["output"])
        after = result.samples[0]
        places = [(10, 12), (25, 30 + k)] + [(row, 7) for row in range(10)]
        for y, x in [(10, 12), (25, 30 + k)]:
            assert after[y, x] == same_colour_median(before, y, x)
        changed = sorted(map(tuple, np.argwhere(after != before).tolist()))
        assert changed == sorted(places)
        assert any("Starbench cosmetic correction: 12 samples replaced" in entry
                   for entry in history(result))

    # The same results with other threads and memory budgets, and from the one-image function.
    for threads, memory_budget in [(3, 1), (0, 10**9)]:
        other = starbench.cosmetic_correct_frames(frames, tmp_path / f"out_{threads}",
                                                  defect_list=tmp_path / "defects.txt",
                                                  threads=threads, memory_budget=memory_budget)
        for frame, reference in zip(other["frames"], report["frames"], strict=True):
            assert frame["defects"] == reference["defects"]
            np.testing.assert_array_equal(starbench.load_image(frame["output"]).samples,
                                          starbench.load_image(reference["output"]).samples)
    image = starbench.load_image(frames[0])
    original = image.samples.copy()
    corrected, single = starbench.cosmetic_correct_image(image,
                                                         defect_list=tmp_path / "defects.txt")
    np.testing.assert_array_equal(image.samples, original)
    assert single["neighbours"] == "cfa"
    assert single["defects"] == report["frames"][0]["defects"]
    assert single["sources"]["listed"] == 10
    np.testing.assert_array_equal(corrected.samples,
                                  starbench.load_image(report["frames"][0]["output"]).samples)


def series_frames(tmp_path, count):
    """Dithered monochrome frames of 64 x 64 pixels with three stars, sky levels of their own and
    hot pixels of 15 noise units at fixed places of the sensor, too faint for the test of a single
    frame at the sharpest stars of 1 pixel that it falls back to with so few stars."""
    rng = np.random.default_rng(11)
    y, x = np.mgrid[0:64, 0:64]
    hot = [(12 + 16 * (k // 3), 8 + 20 * (k % 3)) for k in range(9)]
    frames = []
    for k in range(count):
        dy, dx = rng.integers(-4, 5, size=2)
        samples = 0.1 * (0.8 + 0.5 * rng.uniform()) + rng.normal(0.0, 0.002, size=(64, 64))
        for cy, cx in [(20.3, 19.6), (44.8, 40.1), (30.2, 52.7)]:
            samples += 0.05 * np.exp(-((x - cx - dx) ** 2 + (y - cy - dy) ** 2) / (2.0 * 0.85**2))
        for row, column in hot:
            samples[row, column] += 0.03
        frames.append(write_frame(tmp_path / f"series_{k}.fits", samples))
    return frames, hot


def test_cosmetic_correct_frames_finds_the_defects_that_recur(tmp_path):
    frames, hot = series_frames(tmp_path, 12)
    report = starbench.cosmetic_correct_frames(frames, tmp_path / "out", threads=2)
    series = report["series"]
    assert series["frames"] == 12
    assert series["judged"] is True
    assert series["hot"] >= 6
    assert series["text"].startswith("a series of 12 frames: ")
    assert series["star_width"]["source"] in ("measured", "too_few_stars")
    for frame in report["frames"]:
        assert frame["defects"]["found"] <= 2
        assert frame["defects"]["from_map"] >= series["hot"]
        result = starbench.load_image(frame["output"])
        assert any("defects of a series of 12 frames" in entry for entry in history(result))

    off = starbench.cosmetic_correct_frames(frames, tmp_path / "off", series=False)
    assert off["series"] is None
    for frame in off["frames"]:
        assert frame["defects"]["from_map"] == 0

    few = starbench.cosmetic_correct_frames(frames[:7], tmp_path / "few")
    assert few["series"]["judged"] is False
    assert few["series"]["hot"] == 0
    assert "fewer than 8" in few["series"]["text"]

    # Within a calibration: the cosmetic correction's series, and the calibration's own.
    calibrated = starbench.calibrate_frames(frames, tmp_path / "cal",
                                            cosmetic_correction={})
    assert calibrated["series"]["judged"] is True
    assert calibrated["series"]["hot"] == series["hot"]
    own = starbench.calibrate_frames(frames, tmp_path / "own", series_defects=True)
    assert own["series"]["hot"] >= 6
    assert starbench.calibrate_frames(frames, tmp_path / "none",
                                      detect_defects=True)["series"] is None
    with pytest.raises(starbench.ParameterError):
        starbench.calibrate_frames(frames, tmp_path / "both", series_defects=True,
                                   cosmetic_correction={})


def star_field(fwhm, seed=3):
    """A monochrome frame of 100 x 100 pixels with 25 Gaussian stars of the given FWHM and a hot
    pixel in the background."""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:100, 0:100]
    samples = 0.1 + rng.normal(0.0, 0.002, size=(100, 100))
    sigma = fwhm / 2.3548
    for row in range(5):
        for column in range(5):
            cy = 10.0 + 20.0 * row + rng.uniform(-1.0, 1.0)
            cx = 10.0 + 20.0 * column + rng.uniform(-1.0, 1.0)
            peak = 0.02 * 20.0 ** rng.uniform()
            samples += peak * np.exp(-((x - cx) ** 2 + (y - cy) ** 2) / (2.0 * sigma ** 2))
    samples[20, 20] += 0.3
    return starbench.Image(np.asarray(samples, dtype=np.float32))


def test_cosmetic_correction_chooses_the_sharpest_stars(tmp_path):
    image = star_field(1.5)
    corrected, report = starbench.cosmetic_correct_image(image)
    width = report["defects"]["star_width"]
    assert width["source"] == "measured"
    assert width["stars"] >= 20
    assert 1.3 < width["measured"] < 1.8
    assert width["fwhm"] == pytest.approx(round(0.8 * width["measured"], 2))
    assert "measured on" in width["text"]
    assert report["warnings"] == []
    assert corrected.samples[0][20, 20] < 0.2
    assert any(entry.startswith("sharpest stars kept: ") for entry in history(corrected))
    # 'automatic' and 0 are the default; a value by hand wins, with a warning above the stars.
    assert starbench.cosmetic_correct_image(image, star_fwhm="automatic")[1] == report
    assert starbench.cosmetic_correct_image(image, star_fwhm=0)[1] == report
    _, by_hand = starbench.cosmetic_correct_image(image, star_fwhm=2.5)
    assert by_hand["defects"]["star_width"]["source"] == "given"
    assert by_hand["defects"]["star_width"]["fwhm"] == 2.5
    assert len(by_hand["warnings"]) == 1
    assert "wider than the stars measure" in by_hand["warnings"][0]
    # Raw colour data is not measured, and too few stars give 1 pixel.
    raw = starbench.Image(np.asarray(mosaic(), dtype=np.float32))
    raw.keywords = [("BAYERPAT", "RGGB")]
    colour = starbench.cosmetic_correct_image(raw)[1]["defects"]["star_width"]
    assert colour["source"] == "raw_colour"
    assert colour["fwhm"] == 2.0
    assert colour["measured"] is None
    empty = starbench.Image(np.asarray(mosaic(), dtype=np.float32))
    few = starbench.cosmetic_correct_image(empty)[1]["defects"]["star_width"]
    assert few["source"] == "too_few_stars"
    assert few["fwhm"] == 1.0
    with pytest.raises(starbench.ParameterError) as error:
        starbench.cosmetic_correct_image(image, star_fwhm="wide")
    assert error.value.parameter == "star_fwhm"
    # The same in frame files.
    path = tmp_path / "stars.fits"
    starbench.save_image(image, path)
    frames = starbench.cosmetic_correct_frames([path], tmp_path / "out", star_fwhm=2.5)
    assert frames["frames"][0]["defects"]["star_width"]["source"] == "given"
    assert any("wider than the stars measure" in warning
               for warning in frames["frames"][0]["warnings"])


def test_cosmetic_correct_frames_with_a_master_dark_and_errors(tmp_path):
    dark = np.full((HEIGHT, WIDTH), 0.01) + np.random.default_rng(1).normal(0.0, 0.001,
                                                                            (HEIGHT, WIDTH))
    dark[20, 20] = 0.4
    dark_path = write_frame(tmp_path / "dark.fits", dark)
    samples = mosaic()
    samples[20, 20] += 0.05  # weak, but hot in the dark
    light = write_frame(tmp_path / "light.fits", samples)
    report = starbench.cosmetic_correct_frames([light], tmp_path / "out", master_dark=dark_path,
                                               detect=False, neighbours="adjacent", format="xisf")
    assert report["sources"]["dark_hot"] == 1
    frame = report["frames"][0]
    assert frame["output"].suffix == ".xisf"
    assert frame["neighbours"] == "adjacent"
    assert frame["defects"]["from_map"] == 1
    assert frame["defects"]["replaced"] == 1

    with pytest.raises(starbench.ProcessError, match="nothing to correct"):
        starbench.cosmetic_correct_frames([light], tmp_path / "x", detect=False)
    with pytest.raises(starbench.ProcessError, match="nothing to correct"):
        starbench.cosmetic_correct_image(starbench.load_image(light), detect=False)
    with pytest.raises(starbench.ParameterError) as error:
        starbench.cosmetic_correct_frames([light], tmp_path / "x", neighbours="bayer")
    assert error.value.parameter == "neighbours"
    with pytest.raises(starbench.ParameterError) as error:
        starbench.cosmetic_correct_frames([light], tmp_path / "x", master_dark=dark_path,
                                          dark_hot_level=-1.0)
    assert error.value.parameter == "dark_hot_level"
    (tmp_path / "bad.txt").write_text("pixel 1\n")
    with pytest.raises(starbench.ParameterError, match="line 1"):
        starbench.cosmetic_correct_frames([light], tmp_path / "x",
                                          defect_list=tmp_path / "bad.txt")
    with pytest.raises(starbench.ParameterError) as error:
        starbench.cosmetic_correct_frames([light], tmp_path / "x", sample_format="float64")
    assert error.value.parameter == "sample_format"
    assert not (tmp_path / "x").exists()

    other = write_frame(tmp_path / "other.fits", np.zeros((HEIGHT, WIDTH + 2)))
    report = starbench.cosmetic_correct_frames([light, other], tmp_path / "y",
                                               master_dark=dark_path)
    assert report["corrected"] == 1
    assert report["frames"][1]["status"] == "failed"
    assert "defect sources" in report["frames"][1]["error"]


def test_cosmetic_correct_frames_removes_the_line_pattern(tmp_path):
    # A raw RGGB frame as mosaic() makes, larger, so that each colour has lines of some length.
    rng = np.random.default_rng(3)
    y, x = np.mgrid[0:160, 0:192]
    samples = 0.2 + 0.00025 * x + 0.000125 * y
    samples[0::2, 0::2] += 0.1
    samples[1::2, 1::2] -= 0.05
    samples = samples + rng.normal(0.0, 0.002, size=samples.shape)
    rows = rng.normal(0.0, 0.004, 160)  # twice the noise, a different offset per row
    light = write_frame(tmp_path / "light.fits", samples + rows[:, None], BAYERPAT="RGGB",
                        NOISE00=0.5)

    report = starbench.cosmetic_correct_frames([light], tmp_path / "out", detect=False,
                                               line_pattern={"lines": "rows"})
    frame = report["frames"][0]
    assert frame["status"] == "corrected"
    lines = frame["line_pattern"]
    assert lines["changed"]
    assert lines["summary"].startswith("rows ")
    assert len(lines["planes"]) == 4
    assert [plane["place"] for plane in lines["planes"]] == [0, 1, 2, 3]
    assert all(plane["rows_found"] and not plane["columns_found"] for plane in lines["planes"])
    # The noise about the background: twice the read noise with the pattern, the read noise after.
    assert all(plane["noise_before"] > 0.004 for plane in lines["planes"])
    assert all(0.0018 < plane["noise_after"] < 0.0023 for plane in lines["planes"])
    result = starbench.load_image(frame["output"])
    after = np.asarray(result.samples[0], dtype=np.float64)
    # The offsets of the rows are mostly gone: what is left of them against the mosaic's own.
    left = (after - samples).mean(axis=1)
    assert np.std(left - left.mean()) < 0.25 * np.std(rows)
    assert any(entry.startswith("Starbench line pattern removal: rows")
               for entry in history(result))
    noise = [keyword.value for keyword in result.keywords if keyword.name == "NOISE00"]
    assert noise and 0.001 < noise[0] < 0.004

    # The one-image function gives the same samples; without line_pattern there is no report.
    image, single = starbench.cosmetic_correct_image(starbench.load_image(light), detect=False,
                                                     line_pattern={"lines": "rows"})
    assert np.array_equal(np.asarray(image.samples[0]), np.asarray(result.samples[0]))
    assert single["line_pattern"]["summary"] == lines["summary"]
    plain = starbench.cosmetic_correct_frames([light], tmp_path / "plain", detect=True)
    assert plain["frames"][0]["line_pattern"] is None

    with pytest.raises(starbench.ParameterError) as error:
        starbench.cosmetic_correct_frames([light], tmp_path / "x", line_pattern={"lines": "all"})
    assert error.value.parameter == "line_pattern"
    with pytest.raises(starbench.ParameterError) as error:
        starbench.cosmetic_correct_frames([light], tmp_path / "x", line_pattern={"pieces": 40})
    assert error.value.parameter == "pieces"
    with pytest.raises(starbench.ParameterError) as error:
        starbench.cosmetic_correct_frames([light], tmp_path / "x", line_pattern={"size": 4})
    assert error.value.parameter == "line_pattern"


def test_line_pattern_removal_as_a_process_keeps_the_sky():
    rng = np.random.default_rng(8)
    y, x = np.mgrid[0:120, 0:160].astype(np.float64)
    sky = 0.1 + 0.0004 * x + 0.0003 * y + 0.05 * np.exp(-((x - 100) ** 2 + (y - 60) ** 2) / 200)
    clean = sky + rng.normal(0.0, 0.002, sky.shape)
    columns = rng.normal(0.0, 0.003, 160)
    image = starbench.Image((clean + columns[None, :]).astype(np.float32))
    pattern = starbench.Image(image.samples)
    starbench.line_pattern_removal(image, lines="columns")
    starbench.line_pattern_removal(pattern, lines="columns", result="pattern")
    after = np.asarray(image.samples[0], dtype=np.float64)
    left = (after - clean).mean(axis=0)
    assert np.std(left - left.mean()) < 0.3 * np.std(columns)
    # The pattern shown is what was subtracted.
    before = (clean + columns[None, :]).astype(np.float32)
    assert np.array_equal(np.asarray(image.samples[0]),
                          before - np.asarray(pattern.samples[0], dtype=np.float32))


def test_debayer_frames_recovers_the_colours_of_a_smooth_scene(tmp_path):
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH].astype(np.float64)
    truth = np.stack([0.3 + 0.2 * np.sin(x / 9.0), 0.4 + 0.1 * np.cos(y / 7.0),
                      0.2 + 0.002 * (x + y)])
    raw = np.empty((HEIGHT, WIDTH))
    raw[0::2, 0::2] = truth[0, 0::2, 0::2]
    raw[0::2, 1::2] = truth[1, 0::2, 1::2]
    raw[1::2, 0::2] = truth[1, 1::2, 0::2]
    raw[1::2, 1::2] = truth[2, 1::2, 1::2]
    raw = raw.astype(np.float32)
    path = write_frame(tmp_path / "raw.fits", raw, BAYERPAT="RGGB")

    report = starbench.debayer_frames([path], tmp_path / "out", threads=1)
    assert report["debayered"] == 1
    assert report["failed"] == 0
    frame = report["frames"][0]
    assert frame["status"] == "debayered"
    assert frame["error"] is None
    assert frame["method"] == "rcd"
    assert frame["pattern"] == "RGGB"
    assert frame["pattern_source"] == "bayerpat"
    assert frame["non_finite_samples"] == 0
    assert len(frame["noise"]) == 3
    assert frame["outputs"] == [tmp_path / "out" / "raw_debayered.fits"]
    result = starbench.load_image(frame["outputs"][0])
    assert result.shape == (3, HEIGHT, WIDTH)
    inside = (slice(None), slice(6, -6), slice(6, -6))
    assert np.max(np.abs(result.samples[inside] - truth[inside])) < 5e-3
    names = [keyword.name for keyword in result.keywords]
    assert "BAYERPAT" not in names
    assert {"NOISE00", "NOISE01", "NOISE02"} <= set(names)

    # The one-image function gives the same samples; the image given is not changed.
    image = starbench.load_image(path)
    colour, single = starbench.debayer_image(image, threads=3)
    assert image.shape == (1, HEIGHT, WIDTH)
    assert single["pattern"] == "RGGB"
    assert single["pattern_source"] == "bayerpat"
    np.testing.assert_array_equal(colour.samples, result.samples)

    # Superpixel, a given pattern and the channels as files.
    report = starbench.debayer_frames([path], tmp_path / "half", method="superpixel",
                                      pattern="RGGB", output="channels", measure_noise=False)
    frame = report["frames"][0]
    assert frame["pattern_source"] == "given"
    assert frame["noise"] == []
    assert [p.name for p in frame["outputs"]] == ["raw_debayered_R.fits", "raw_debayered_G.fits",
                                                  "raw_debayered_B.fits"]
    red, green, blue = (starbench.load_image(p).samples[0] for p in frame["outputs"])
    np.testing.assert_array_equal(red, raw[0::2, 0::2])
    np.testing.assert_allclose(green, (raw[0::2, 1::2] + raw[1::2, 0::2]) / 2, rtol=1e-6)
    np.testing.assert_array_equal(blue, raw[1::2, 1::2])


def test_debayer_frames_reports_errors(tmp_path):
    raw = write_frame(tmp_path / "raw.fits", np.full((HEIGHT, WIDTH), 0.2), BAYERPAT="RGGB")
    plain = write_frame(tmp_path / "plain.fits", np.full((HEIGHT, WIDTH), 0.2))
    colour = tmp_path / "colour.fits"
    starbench.save_image(starbench.Image(np.full((3, HEIGHT, WIDTH), 0.2, dtype=np.float32)),
                         colour)
    report = starbench.debayer_frames([raw, plain, colour], tmp_path / "out")
    assert report["debayered"] == 1
    assert report["failed"] == 2
    assert [frame["status"] for frame in report["frames"]] == ["debayered", "failed", "failed"]
    assert "records no colour filter pattern" in report["frames"][1]["error"]
    assert "3 channels" in report["frames"][2]["error"]
    assert report["frames"][1]["pattern"] is None

    for name, value in [("method", "ahd"), ("pattern", "RGBG"), ("output", "all"),
                        ("format", "tiff"), ("sample_format", "float64")]:
        with pytest.raises(starbench.ParameterError) as error:
            starbench.debayer_frames([raw], tmp_path / "x", **{name: value})
        assert error.value.parameter == name
    with pytest.raises(starbench.ProcessError):
        starbench.debayer_image(starbench.load_image(plain))
    assert not (tmp_path / "x").exists()

    class Stop(Exception):
        pass

    def stop(fraction):
        raise Stop

    with pytest.raises(Stop):
        starbench.debayer_frames([raw], tmp_path / "x", progress=stop)
    assert not (tmp_path / "x").exists()


def test_calibrate_frames_with_cosmetic_correction_equals_the_batch(tmp_path):
    rng = np.random.default_rng(17)
    bias = np.full((HEIGHT, WIDTH), 0.02)
    bias_path = write_frame(tmp_path / "bias.fits", bias)
    dark = 0.02 + rng.normal(0.0, 1e-4, size=(HEIGHT, WIDTH))
    dark[6, 9] += 0.05
    dark_path = write_frame(tmp_path / "dark.fits", dark, EXPTIME=60.0)
    frames = []
    for k in range(2):
        samples = mosaic(seed=20 + k) + 0.02
        samples[6, 9] += 0.3  # hot in the dark
        samples[20 + 2 * k, 30] += 0.4  # found in the frame
        frames.append(write_frame(tmp_path / f"light_{k}.fits", samples, EXPTIME=60.0,
                                  BAYERPAT="RGGB"))
    settings = {"master_dark": True, "dark_hot_sigma": 20.0}
    inside = starbench.calibrate_frames(frames, tmp_path / "inside", master_bias=bias_path,
                                        master_dark=dark_path, dark_scaling="none",
                                        dark_includes_bias=False, cosmetic_correction=settings)
    assert inside["calibrated"] == 2
    assert inside["cosmetic_sources"]["dark_hot"] == 1
    plain = starbench.calibrate_frames(frames, tmp_path / "plain", master_bias=bias_path,
                                       master_dark=dark_path, dark_scaling="none",
                                       dark_includes_bias=False)
    assert plain["cosmetic_sources"] is None
    # The batch reads the master dark from its file; the calibration takes the one it loaded.
    batch = starbench.cosmetic_correct_frames([frame["output"] for frame in plain["frames"]],
                                              tmp_path / "batch", master_dark=dark_path)
    for one, two in zip(inside["frames"], batch["frames"], strict=True):
        assert one["defects"] == two["defects"]
        assert one["defects"]["from_map"] == 1
        assert one["defects"]["found"] == 1
        np.testing.assert_array_equal(starbench.load_image(one["output"]).samples,
                                      starbench.load_image(two["output"]).samples)
        assert any(entry.startswith("cosmetic correction: repaired 2 samples")
                   for entry in history(starbench.load_image(one["output"])))
    # The same with one thread.
    single = starbench.calibrate_frames(frames, tmp_path / "single", master_bias=bias_path,
                                        master_dark=dark_path, dark_scaling="none",
                                        dark_includes_bias=False, cosmetic_correction=settings,
                                        threads=1)
    for one, two in zip(inside["frames"], single["frames"], strict=True):
        np.testing.assert_array_equal(starbench.load_image(one["output"]).samples,
                                      starbench.load_image(two["output"]).samples)

    # Errors: an unknown entry, master_dark True without a dark, and the older defect options.
    for settings, parameter in [({"hot": 3.0}, "cosmetic_correction"),
                                ({"master_dark": True}, "cosmetic_correction"),
                                ({"hot_sigma": "five"}, "cosmetic_correction"),
                                ({"star_fwhm": 0.1}, "star_fwhm")]:
        with pytest.raises(starbench.ParameterError) as error:
            starbench.calibrate_frames(frames, tmp_path / "x", master_bias=bias_path,
                                       cosmetic_correction=settings)
        assert error.value.parameter == parameter
    with pytest.raises(starbench.ParameterError) as error:
        starbench.calibrate_frames(frames, tmp_path / "x", master_bias=bias_path,
                                   detect_defects=True, cosmetic_correction={})
    assert error.value.parameter == "cosmetic_correction"
    with pytest.raises(starbench.ParameterError):
        starbench.calibrate_frames(frames, tmp_path / "x", master_bias=bias_path,
                                   cosmetic_correction=[1])
    assert not (tmp_path / "x").exists()


def test_make_superbias_models_the_columns_of_a_master_bias():
    rng = np.random.default_rng(23)
    columns = rng.normal(0.0, 4e-4, size=WIDTH)
    pattern = 0.02 + np.zeros((HEIGHT, 1)) + columns[np.newaxis, :]
    master = pattern + rng.normal(0.0, 0.001, size=(HEIGHT, WIDTH))
    fractions = []
    superbias, report = starbench.make_superbias(
        starbench.Image(master.astype(np.float32)), layers=3, bias_name="bias.fits",
        progress=fractions.append)
    assert isinstance(superbias, starbench.Image)
    assert superbias.shape == (1, HEIGHT, WIDTH)
    assert fractions[-1] == 1.0
    error = superbias.samples[0].astype(np.float64) - pattern
    # Far closer to the pattern than the master's noise.
    assert np.sqrt(np.mean(error ** 2)) < 0.5 * 0.001
    assert report["residual_noise"][0] == pytest.approx(0.001, rel=0.25)
    assert report["row_spread"] == [0.0]
    assert report["warnings"] == []
    keywords = {keyword.name: keyword.value for keyword in superbias.keywords}
    assert keywords["BIASMODL"] == "superbias"
    assert keywords["BIASSRC"] == "bias.fits"
    for threads in (1, 3):
        other, _ = starbench.make_superbias(starbench.Image(master.astype(np.float32)),
                                            layers=3, bias_name="bias.fits", threads=threads)
        np.testing.assert_array_equal(other.samples, superbias.samples)

    # A column without any value stays without one, with a warning.
    gap = master.astype(np.float32)
    gap[:, 5] = np.nan
    empty_column, report = starbench.make_superbias(starbench.Image(gap), layers=3)
    assert np.isnan(empty_column.samples[0][:, 5]).all()
    assert len(report["warnings"]) == 1
    assert "no value in 1 column;" in report["warnings"][0]

    image = starbench.Image(master.astype(np.float32))
    for name, value in [("layers", 0), ("layers", 11), ("trim", 0.5), ("transform", "wavelet")]:
        with pytest.raises(starbench.ParameterError) as error:
            starbench.make_superbias(image, **{name: value})
        assert error.value.parameter == name
    with pytest.raises(starbench.ParameterError) as error:
        starbench.make_superbias(image, columns=False)
    assert error.value.parameter == "columns"
