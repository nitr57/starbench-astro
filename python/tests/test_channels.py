# SPDX-License-Identifier: GPL-3.0-or-later

"""Channels: combining one-channel images into a colour image (plain, mixed, by preset),
replacing the lightness, splitting a colour image and extracting its luminance, from Python and
from the command line; the astrometric solution the results keep."""

import os
import subprocess

import numpy as np
import pytest

import starbench
from support import make_image, run_cli

HEIGHT = 37
WIDTH = 53


def mono(seed, **keywords):
    image = starbench.Image(make_image(channels=1, seed=seed)[0])
    image.keywords = list(keywords.items())
    return image


def history(image):
    return [k.comment for k in image.keywords if k.name == "HISTORY"]


def test_plain_combination_and_split_give_the_image_back_bit_for_bit():
    samples = make_image(channels=3, seed=4)
    samples[1, 3, 4] = np.nan
    colour = starbench.Image(samples)
    red, green, blue = starbench.split_channels(colour, name="M1")
    assert red.shape == (1, HEIGHT, WIDTH)
    assert "the green channel of M1" in history(green)[-1]
    back = starbench.combine_channels([red, green, blue], names=["r", "g", "b"])
    assert back.shape == (3, HEIGHT, WIDTH)
    assert back.samples.tobytes() == colour.samples.tobytes()
    assert history(back)[-3:] == ["red = 1 x r", "green = 1 x g", "blue = 1 x b"]
    # Arrays are taken as well, and the sources are not changed.
    again = starbench.combine_channels([samples[0], samples[1], samples[2]])
    assert again.samples.tobytes() == colour.samples.tobytes()


def test_a_mix_is_the_weighted_sum_of_the_sources():
    a, b = mono(1), mono(2)
    result = starbench.combine_channels(
        [a, b], weights=[[0.5, 0.5], [1.0, 0.0], [0.0, 2.0]], names=["Ha.fits", "SII.fits"])
    expected = 0.5 * a.samples[0].astype(np.float64) + 0.5 * b.samples[0].astype(np.float64)
    assert np.array_equal(result.samples[0], expected.astype(np.float32))
    assert np.array_equal(result.samples[1], a.samples[0])
    assert np.array_equal(result.samples[2], (2.0 * b.samples[0].astype(np.float64)).astype(
        np.float32))
    assert "red = 0.5 x Ha.fits + 0.5 x SII.fits" in history(result)


def test_presets_take_the_filters_from_the_header_or_from_the_caller():
    ha, oiii, sii = mono(1, FILTER="Ha"), mono(2, FILTER="OIII"), mono(3, FILTER="SII")
    assert starbench.image_filter(ha) == "h_alpha"
    sho = starbench.combine_channels([ha, oiii, sii], preset="sho")
    assert np.array_equal(sho.samples[0], sii.samples[0])
    assert np.array_equal(sho.samples[1], ha.samples[0])
    assert np.array_equal(sho.samples[2], oiii.samples[0])
    assert all(k.name != "FILTER" for k in sho.keywords)
    # Without headers the caller says which is which.
    plain = [mono(1), mono(2)]
    hoo = starbench.combine_channels(plain, preset="hoo", filters=["Ha", "o_iii"])
    assert np.array_equal(hoo.samples[1], hoo.samples[2])
    with pytest.raises(starbench.ParameterError, match="no source is marked H-alpha"):
        starbench.combine_channels(plain, preset="hoo")
    presets = {p["identifier"]: p for p in starbench.channel_presets()}
    assert presets["sho"]["filters"] == ["s_ii", "h_alpha", "o_iii"]
    assert presets["hs_o_o"]["channels"][0] == [("h_alpha", 0.5), ("s_ii", 0.5)]
    assert ("o_iii", "O III") in starbench.channel_filters()


def test_combinations_that_cannot_be_made_are_refused():
    a = mono(1)
    small = starbench.Image(np.zeros((HEIGHT - 1, WIDTH), dtype=np.float32))
    with pytest.raises(starbench.ProcessError, match="'small' is 53 x 36 pixels.*register"):
        starbench.combine_channels([a, small, a], names=["a", "small", "c"])
    with pytest.raises(starbench.ProcessError, match="has 3 channels"):
        starbench.combine_channels([a, starbench.Image(make_image(3)), a])
    with pytest.raises(starbench.ParameterError, match="not a finite number"):
        starbench.combine_channels([a, a], weights=[[1, float("nan")], [1, 0], [0, 1]])
    with pytest.raises(starbench.ParameterError, match="No image contributes to blue"):
        starbench.combine_channels([a, a], weights=[[1, 0], [0, 1], [0, 0]])
    with pytest.raises(starbench.ParameterError, match="gives 1 weights for red"):
        starbench.combine_channels([a, a], weights=[[1], [0, 1], [1, 0]])
    with pytest.raises(starbench.ParameterError):
        starbench.combine_channels([a, a])


def test_lightness_replacement_and_extraction():
    colour = starbench.Image(make_image(channels=3, seed=8))
    luminance = mono(9)
    replaced = starbench.replace_lightness(colour, luminance, 1.0, luminance_name="L.fits")
    measured = starbench.extract_luminance(replaced, "lightness")
    assert np.max(np.abs(measured.samples - luminance.samples)) < 1e-5
    assert history(replaced)[-1] == "Starbench replace_lightness: CIE L* from L.fits, strength 1"
    same = starbench.replace_lightness(colour, luminance, 0.0)
    assert np.max(np.abs(same.samples - colour.samples)) < 1e-6
    linear = starbench.extract_luminance(colour, "luminance")
    weights = np.array([0.2126, 0.7152, 0.0722])
    expected = np.tensordot(weights, colour.samples.astype(np.float64), axes=1)
    assert np.max(np.abs(linear.samples[0] - expected)) < 1e-7
    with pytest.raises(starbench.ParameterError):
        starbench.replace_lightness(colour, luminance, 1.5)
    with pytest.raises(starbench.ParameterError):
        starbench.extract_luminance(colour, "brightness")
    with pytest.raises(starbench.ProcessError, match="has 1 channel"):
        starbench.split_channels(luminance)


def test_colour_spaces_are_listed_with_their_components():
    spaces = {space["identifier"]: space for space in starbench.colour_spaces()}
    assert list(spaces) == ["rgb", "hsv", "hsi", "xyz", "lab", "lch"]
    assert [c["identifier"] for c in spaces["hsv"]["components"]] == [
        "hue", "saturation", "value"]
    assert [c["suffix"] for c in spaces["lab"]["components"]] == ["L", "a", "b"]
    assert "256" in spaces["lab"]["components"][1]["range"]
    assert spaces["lch"]["label"] == "CIE L*c*h*"
    assert spaces["rgb"]["lightness_component"] is None
    assert spaces["xyz"]["lightness_component"] == 1
    assert spaces["lab"]["lightness_component"] == 0


def test_split_and_combine_in_a_colour_space():
    rng = np.random.default_rng(12)
    samples = rng.random((3, HEIGHT, WIDTH)).astype(np.float32)
    samples[:, 0, 0] = [1.0, 0.0, 0.0]
    samples[:, 0, 1] = [0.375, 0.375, 0.375]
    colour = starbench.Image(samples)
    for space in ["hsv", "hsi", "xyz", "lab", "lch"]:
        parts = starbench.split_channels(colour, name="M1", space=space)
        assert len(parts) == 3
        assert all(part.shape == (1, HEIGHT, WIDTH) for part in parts)
        assert all(0.0 <= part.samples.min() and part.samples.max() <= 1.0 for part in parts)
        back = starbench.combine_channels(list(parts), space=space, names=["a", "b", "c"])
        assert np.max(np.abs(back.samples - samples)) < 5e-6, space
    hue, saturation, value = starbench.split_channels(colour, space="hsv")
    # Red: hue 0, saturation 1, value 1; a grey: hue 0 by convention, saturation 0.
    assert (hue.samples[0, 0, 0], saturation.samples[0, 0, 0], value.samples[0, 0, 0]) == (0, 1, 1)
    assert (hue.samples[0, 0, 1], saturation.samples[0, 0, 1]) == (0, 0)
    assert "Hue of the image in HSV" in history(hue)[-1]
    lightness, a, b = starbench.split_channels(colour, space="lab")
    assert abs(lightness.samples[0, 0, 0] * 100 - 53.24) < 0.05
    assert abs((a.samples[0, 0, 0] - 0.5) * 256 - 80.09) < 0.05
    assert a.samples[0, 0, 1] == 0.5
    back = starbench.combine_channels([hue, saturation, value], space="hsv")
    assert "a colour image from 3 images as the components of HSV" in history(back)[-4]
    # A hue is taken modulo a full turn (hue + 1 is rounded to float: within that rounding).
    shifted = starbench.Image(hue.samples[0] + 1.0)
    again = starbench.combine_channels([shifted, saturation, value], space="hsv")
    assert np.max(np.abs(again.samples - back.samples)) < 1e-6


def test_mixes_and_presets_are_refused_outside_rgb():
    ha, oiii, sii = mono(1, FILTER="Ha"), mono(2, FILTER="OIII"), mono(3, FILTER="SII")
    with pytest.raises(starbench.ParameterError, match="apply to the space 'rgb' only"):
        starbench.combine_channels([ha, oiii, sii], preset="sho", space="hsv")
    with pytest.raises(starbench.ParameterError,
                       match="'b' has the weight 0.5 in Saturation, but in HSV each component"):
        starbench.combine_channels([ha, oiii, sii], weights=[[1, 0, 0], [0, 0.5, 0], [0, 0, 1]],
                                   names=["a", "b", "c"], space="hsv")
    with pytest.raises(starbench.ParameterError, match="unknown colour space 'cmyk'"):
        starbench.combine_channels([ha, oiii, sii], space="cmyk")
    with pytest.raises(starbench.ParameterError, match="unknown colour space"):
        starbench.split_channels(starbench.Image(make_image(3)), space="yuv")
    # The same source for two components is a valid choice.
    result = starbench.combine_channels([ha, oiii], weights=[[1, 0], [0, 1], [0, 1]], space="lch")
    assert result.shape == (3, HEIGHT, WIDTH)


def test_the_command_line_splits_and_combines(tmp_path):
    samples = make_image(channels=3, seed=5)
    colour = starbench.Image(samples)
    colour.keywords = [("OBJECT", "M1")]
    path = tmp_path / "colour.fits"
    starbench.save_image(colour, path)
    output = run_cli("split-channels", path, tmp_path / "parts")
    assert "colour_G.fits" in output
    parts = [tmp_path / "parts" / f"colour_{suffix}.fits" for suffix in "RGB"]
    run_cli("combine-channels", tmp_path / "back.fits", "--red", parts[0], "--green", parts[1],
            "--blue", parts[2])
    back = starbench.load_image(tmp_path / "back.fits")
    assert back.samples.tobytes() == colour.samples.tobytes()

    # A mix, a preset with filters given on the command line, and the lightness.
    output = run_cli("combine-channels", tmp_path / "mix.xisf", *parts, "--weights",
                     "0.5,0.5,0; 0,1,0; 0,0,1")
    assert "red:       0.5 x colour_R.fits + 0.5 x colour_G.fits" in output
    run_cli("combine-channels", tmp_path / "hoo.fits", f"ha={parts[0]}", f"oiii={parts[2]}",
            "--preset", "hoo")
    hoo = starbench.load_image(tmp_path / "hoo.fits")
    assert np.array_equal(hoo.samples[2], samples[2])
    run_cli("extract-luminance", tmp_path / "back.fits", tmp_path / "l.fits")
    run_cli("combine-channels", tmp_path / "lrgb.fits", "--colour", tmp_path / "back.fits",
            "--luminance", tmp_path / "l.fits", "--strength", "1")
    lrgb = starbench.load_image(tmp_path / "lrgb.fits")
    assert np.max(np.abs(lrgb.samples - samples)) < 1e-5
    run_cli("extract-luminance", tmp_path / "back.fits", tmp_path / "y.fits", "--kind",
            "luminance")

    # Refusals.
    small = starbench.Image(np.zeros((5, 5), dtype=np.float32))
    starbench.save_image(small, tmp_path / "small.fits")
    error = run_cli("combine-channels", tmp_path / "never.fits", "--red", parts[0], "--green",
                    tmp_path / "small.fits", "--blue", parts[2], exit_code=1)
    assert "'small.fits' is 5 x 5 pixels" in error and "register" in error
    error = run_cli("combine-channels", tmp_path / "never.fits", *parts, "--preset", "sho",
                    exit_code=2)
    assert "no source is marked S II" in error
    error = run_cli("combine-channels", tmp_path / "never.fits", *parts, "--weights", "1,0,0; 0,1",
                    exit_code=2)
    assert "weights" in error
    error = run_cli("combine-channels", tmp_path / "back.fits", "--red", parts[0], "--green",
                    parts[1], "--blue", parts[2], exit_code=1)
    assert "use --overwrite" in error
    error = run_cli("split-channels", parts[0], tmp_path / "again", exit_code=1)
    assert "has 1 channel" in error


def test_the_command_line_splits_and_combines_in_a_colour_space(tmp_path):
    samples = make_image(channels=3, seed=6)
    path = tmp_path / "colour.fits"
    starbench.save_image(starbench.Image(samples), path)
    colour = starbench.load_image(path)
    spaces = {space["identifier"]: space for space in starbench.colour_spaces()}
    for space in ["hsv", "hsi", "xyz", "lab", "lch"]:
        components = spaces[space]["components"]
        folder = tmp_path / space
        output = run_cli("split-channels", path, folder, "--space", space)
        parts = [folder / f"colour_{component['suffix']}.fits" for component in components]
        first = components[0]["identifier"]
        assert f"{first}: " in output and parts[0].name in output
        # The components Python gives, bit for bit, and the image Python makes of them.
        expected = starbench.split_channels(colour, space=space)
        for part, component in zip(parts, expected):
            assert starbench.load_image(part).samples.tobytes() == component.samples.tobytes()
        output = run_cli("combine-channels", tmp_path / f"{space}.fits", *parts, "--space", space)
        assert f"{first}: " in output and "1 x colour_" in output
        back = starbench.load_image(tmp_path / f"{space}.fits")
        again = starbench.combine_channels(list(expected), space=space)
        assert back.samples.tobytes() == again.samples.tobytes()
        assert np.max(np.abs(back.samples - colour.samples)) < 5e-6, space

    # The identity as --weights is the same; a mix is not.
    parts = [tmp_path / "hsv" / f"colour_{suffix}.fits" for suffix in "HSV"]
    run_cli("combine-channels", tmp_path / "weights.fits", *parts, "--space", "hsv", "--weights",
            "1,0,0; 0,1,0; 0,0,1")
    assert (starbench.load_image(tmp_path / "weights.fits").samples.tobytes()
            == starbench.load_image(tmp_path / "hsv.fits").samples.tobytes())
    error = run_cli("combine-channels", tmp_path / "never.fits", *parts, "--space", "hsv",
                    "--weights", "1,0,0; 0,0.5,0; 0,0,1", exit_code=2)
    assert "each component" in error
    # Refusals: an unknown space, red, green and blue or a preset in another space, a number of
    # images other than three, and a lightness where the space has one.
    error = run_cli("split-channels", path, tmp_path / "never", "--space", "cmyk", exit_code=2)
    assert "unknown value 'cmyk' of --space (use rgb, hsv, hsi, xyz, lab or lch)" in error
    error = run_cli("combine-channels", tmp_path / "never.fits", "--red", parts[0], "--green",
                    parts[1], "--blue", parts[2], "--space", "hsv", exit_code=2)
    assert "--red, --green and --blue belong to --space rgb" in error
    error = run_cli("combine-channels", tmp_path / "never.fits", *parts, "--preset", "sho",
                    "--space", "hsv", exit_code=2)
    assert "--preset belong to --space rgb" in error
    error = run_cli("combine-channels", tmp_path / "never.fits", *parts[:2], "--space", "lab",
                    exit_code=2)
    assert "--space lab takes three images" in error
    error = run_cli("combine-channels", tmp_path / "never.fits", *parts, "--space", "lab",
                    "--luminance", parts[2], exit_code=2)
    assert "--luminance does not apply in lab" in error
    assert not (tmp_path / "never.fits").exists() and not (tmp_path / "never").exists()


def solved(seed, shift, **keywords):
    """A one-channel image with an astrometric solution moved by shift pixels along x, and the
    solution."""
    image = mono(seed, **keywords)
    wcs = starbench.WorldCoordinates((148.9, 69.1), (WIDTH / 2 + shift, HEIGHT / 2),
                                     (-5e-4, 1e-5, 1e-5, 5e-4), a={(2, 0): 1e-6})
    starbench.write_world_coordinates(image, wcs)
    return image, wcs


def test_results_keep_the_astrometric_solution_of_their_sources(tmp_path):
    # Registered channels, solved one by one: the red one's solution.
    red, wcs = solved(1, 0.0, OBJECT="M 82", FILTER="R")
    green, _ = solved(2, 0.02, OBJECT="M 82", FILTER="G")
    blue, _ = solved(3, -0.03, OBJECT="M 82", FILTER="B")
    rgb = starbench.combine_channels([red, green, blue], preset="rgb")
    assert starbench.read_world_coordinates(rgb) == wcs
    names = [k.name for k in rgb.keywords]
    assert "OBJECT" in names and "FILTER" not in names
    for part in starbench.split_channels(rgb, name="RGB"):
        assert starbench.read_world_coordinates(part) == wcs
    assert starbench.read_world_coordinates(starbench.extract_luminance(rgb)) == wcs
    # Only one channel solved: its solution, since all have the same size.
    plain = [mono(1, FILTER="R"), mono(2, FILTER="G"), blue]
    assert (starbench.read_world_coordinates(starbench.combine_channels(plain, preset="rgb"))
            == starbench.read_world_coordinates(blue))
    # A channel that was not registered: none.
    shifted, _ = solved(3, 6.0, OBJECT="M 82", FILTER="B")
    unregistered = starbench.combine_channels([red, green, shifted], preset="rgb")
    assert starbench.read_world_coordinates(unregistered) is None
    # The lightness keeps it as well, from the luminance image, which comes first.
    lightness, _ = solved(4, 0.01, OBJECT="M 82", FILTER="L")
    lrgb = starbench.replace_lightness(rgb, lightness)
    assert starbench.read_world_coordinates(lrgb) == starbench.read_world_coordinates(lightness)

    # The command line: the same, and a warning that says why there is none.
    paths = {}
    for name, image in [("R", red), ("G", green), ("B", blue), ("Bshifted", shifted)]:
        paths[name] = tmp_path / f"M82_{name}.fits"
        starbench.save_image(image, paths[name])
    run_cli("combine-channels", tmp_path / "rgb.fits", "--red", paths["R"], "--green",
            paths["G"], "--blue", paths["B"])
    assert starbench.read_world_coordinates(starbench.load_image(tmp_path / "rgb.fits")) == wcs
    run_cli("split-channels", tmp_path / "rgb.fits", tmp_path / "parts")
    assert starbench.read_world_coordinates(
        starbench.load_image(tmp_path / "parts" / "rgb_G.fits")) == wcs
    result = subprocess.run(
        [os.environ["STARBENCH_TEST_CLI"], "combine-channels", str(tmp_path / "none.fits"),
         "--red", str(paths["R"]), "--green", str(paths["G"]), "--blue", str(paths["Bshifted"])],
        capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stderr
    assert "'M82_Bshifted.fits' from 'M82_R.fits' by up to 6.00 pixels" in result.stderr
    assert starbench.read_world_coordinates(starbench.load_image(tmp_path / "none.fits")) is None


def test_lrgb_combination_makes_and_changes_colour_images():
    colour = starbench.Image(make_image(channels=3, seed=12))
    red, green, blue = starbench.split_channels(colour, name="M42")
    lightness = starbench.extract_luminance(colour, "lightness")
    # The channels and the lightness of an image give the image back.
    made = starbench.lrgb_combine(red=red, green=green, blue=blue, luminance=lightness,
                                  names={"red": "M42_R", "green": "M42_G", "blue": "M42_B",
                                         "luminance": "M42_L"})
    assert np.max(np.abs(made.samples - colour.samples)) < 1e-5
    assert history(made)[-1].startswith("Starbench lrgb_combination: M42_L M42_R M42_G M42_B")
    # Another luminance on the colour image: the result has its lightness.
    luminance = mono(13)
    changed = starbench.lrgb_combine(colour=colour, luminance=luminance)
    measured = starbench.extract_luminance(changed, "lightness")
    assert np.max(np.abs(measured.samples - luminance.samples)) < 1e-5
    # The process without images keeps the image.
    same = starbench.Image(colour.samples.copy())
    starbench.lrgb_combination(same)
    assert np.max(np.abs(same.samples - colour.samples)) < 1e-5
    darker = starbench.lrgb_combine(colour=colour, luminance=luminance,
                                    parameters={"lightness": 0.7})
    assert np.mean(darker.samples) < np.mean(changed.samples)
    with pytest.raises(starbench.ParameterError, match="blue"):
        starbench.lrgb_combine(red=red, green=green)
    with pytest.raises(starbench.ParameterError):
        starbench.lrgb_combine(colour=colour, parameters={"lightness": 2.0})
    with pytest.raises(starbench.ParameterError, match="unknown role"):
        starbench.lrgb_combine(colour=colour, names={"alpha": "A"})
    small = starbench.Image(make_image(channels=1, height=20, width=30, seed=14))
    with pytest.raises(starbench.ProcessError, match="same size"):
        starbench.lrgb_combine(colour=colour, luminance=small)
    with pytest.raises(starbench.ProcessError, match="channels"):
        starbench.lrgb_combine(colour=colour, luminance=colour)


def test_the_command_line_combines_lrgb(tmp_path):
    colour = starbench.Image(make_image(channels=3, seed=15))
    path = tmp_path / "colour.fits"
    starbench.save_image(colour, path)
    run_cli("split-channels", path, tmp_path / "parts")
    parts = [tmp_path / "parts" / f"colour_{suffix}.fits" for suffix in "RGB"]
    run_cli("extract-luminance", path, tmp_path / "L.fits")
    output = run_cli("lrgb", tmp_path / "made.fits", "--red", parts[0], "--green", parts[1],
                     "--blue", parts[2], "--luminance", tmp_path / "L.fits")
    assert "luminance: L.fits" in output
    made = starbench.load_image(tmp_path / "made.fits")
    assert np.max(np.abs(made.samples - colour.samples)) < 1e-5
    # A colour image is changed with apply, which reads the files the parameters name.
    luminance = mono(16)
    starbench.save_image(luminance, tmp_path / "other.fits")
    run_cli("apply", "lrgb_combination", path, tmp_path / "changed.fits", "--luminance",
            tmp_path / "other.fits", "--saturation", "0.4")
    changed = starbench.load_image(tmp_path / "changed.fits")
    expected = starbench.lrgb_combine(colour=colour, luminance=luminance,
                                      parameters={"saturation": 0.4})
    assert np.max(np.abs(changed.samples - expected.samples)) < 1e-6
    # Refusals: a new image without green and blue, a setting out of its range, an unknown
    # option, images of different sizes, and an existing output.
    error = run_cli("lrgb", tmp_path / "never.fits", "--red", parts[0], exit_code=2)
    assert "green" in error
    error = run_cli("lrgb", tmp_path / "never.fits", "--red", parts[0], "--green", parts[1],
                    "--blue", parts[2], "--lightness", "1.5", exit_code=2)
    assert "--lightness" in error
    error = run_cli("lrgb", tmp_path / "never.fits", "--red", parts[0], "--hue", "1",
                    exit_code=2)
    assert "unknown option '--hue'" in error
    small = starbench.Image(make_image(channels=1, height=20, width=30, seed=17))
    starbench.save_image(small, tmp_path / "small.fits")
    error = run_cli("lrgb", tmp_path / "never.fits", "--red", parts[0], "--green", parts[1],
                    "--blue", parts[2], "--luminance", tmp_path / "small.fits", exit_code=1)
    assert "same size" in error
    error = run_cli("apply", "lrgb_combination", path, tmp_path / "never.fits", "--luminance",
                    tmp_path / "small.fits", exit_code=1)
    assert "same size" in error
    error = run_cli("lrgb", tmp_path / "made.fits", "--red", parts[0], "--green", parts[1],
                    "--blue", parts[2], exit_code=1)
    assert "overwrite" in error
    assert not (tmp_path / "never.fits").exists()


def test_pixel_math_reads_other_images_by_name():
    ha, oiii = mono(21), mono(22)
    ha_samples = ha.samples.reshape(-1)
    oiii_samples = oiii.samples.reshape(-1)
    name = 'O "III" [2]'
    images = {"Ha": ha, name: oiii}
    # A palette from two grey images as a new image, computed in double and rounded once.
    palette = starbench.pixel_math_images(
        ha, 'by_channel(image("Ha"), 0.3 * image("Ha") + 0.7 * image("O ""III"" [2]"), '
            'image("O ""III"" [2]"))', images, new_image=True)
    planes = palette.samples.reshape(3, -1)
    assert np.array_equal(planes[0], ha_samples)
    mixed = 0.3 * ha_samples.astype(np.float64) + 0.7 * oiii_samples.astype(np.float64)
    assert np.array_equal(planes[1], mixed.astype(np.float32))
    assert np.array_equal(planes[2], oiii_samples)
    # In place on a colour image: the grey image serves every channel; the image given stays.
    colour = starbench.Image(make_image(channels=3, seed=23))
    before = colour.samples.copy()
    result = starbench.pixel_math_images(colour, 'v * image("Ha")', images)
    assert np.array_equal(colour.samples, before)
    expected = before.reshape(3, -1).astype(np.float64) * ha_samples.astype(np.float64)
    assert np.array_equal(result.samples.reshape(3, -1), expected.astype(np.float32))
    # The refusals of the program.
    with pytest.raises(starbench.ProcessError, match="there is no image SII to read"):
        starbench.pixel_math_images(ha, 'image("SII")', images)
    small = starbench.Image(make_image(channels=1, height=20, width=30, seed=24))
    with pytest.raises(starbench.ProcessError, match="the image small is 30 x 20 pixels"):
        starbench.pixel_math_images(ha, 'v + image("small")', {"small": small})
    with pytest.raises(starbench.ParameterError, match="not closed"):
        starbench.pixel_math_images(ha, 'image("Ha', images)
    # The process function has no other images and refuses an expression that names one.
    with pytest.raises(starbench.ProcessError, match="no images were given"):
        starbench.pixel_math(mono(21), expression='image("Ha")')
    # A result outside 0 to 1 comes with a warning, new image or not; the result is returned.
    for new_image in (False, True):
        with pytest.warns(UserWarning, match=r"the expression gave samples outside 0 to 1, "
                                             r"counted over the whole image before any "
                                             r"selection or mask: 1961 samples above 1"):
            doubled = starbench.pixel_math_images(ha, 'v + image("Ha") + 1', images,
                                                  new_image=new_image)
        assert np.nanmin(doubled.samples) > 1


def test_colours_give_the_weights_of_the_hexcone():
    # Hues by hand: 30 orange (1, 0.5, 0), 210 at strength 2 (0, 1, 2), 100 (1/3, 1, 0); a turn
    # either way; the saturation mixes towards white.
    assert starbench.colour_weights(30) == (1.0, 0.5, 0.0)
    assert starbench.colour_weights(210, 2) == (0.0, 1.0, 2.0)
    assert starbench.colour_weights(-60) == (1.0, 0.0, 1.0)
    red, green, blue = starbench.colour_weights(100)
    assert red == pytest.approx(1 / 3, abs=1e-15) and (green, blue) == (1.0, 0.0)
    assert starbench.colour_weights(0, 1, 0.5) == (1.0, 0.5, 0.5)
    assert starbench.colour_of_weights(0.0, 0.8, 0.8) == (180.0, 0.8, 1.0)
    assert starbench.colour_of_weights(1.0, -0.1, 0.0) is None
    with pytest.raises(starbench.ParameterError, match="saturation of 'the colour' is 1.5"):
        starbench.colour_weights(0, 1, 1.5)


def test_presets_as_colours_equal_presets_as_weights_bit_for_bit():
    ha, oiii, sii = mono(1, FILTER="Ha"), mono(2, FILTER="OIII"), mono(3, FILTER="SII")
    by_filter = {"h_alpha": ha, "o_iii": oiii, "s_ii": sii}
    checked = 0
    for preset in starbench.channel_presets():
        if not all(f in by_filter for f in preset["filters"]):
            continue
        sources = [by_filter[f] for f in preset["filters"]]
        colours = [preset["colours"][f] for f in preset["filters"]]
        by_preset = starbench.combine_channels(sources, preset=preset["identifier"])
        by_colours = starbench.combine_channels(sources, colours=colours)
        assert by_preset.samples.tobytes() == by_colours.samples.tobytes(), preset["identifier"]
        checked += 1
    assert checked >= 4
    presets = {p["identifier"]: p for p in starbench.channel_presets()}
    assert presets["h_ho_o"]["colours"] == {"h_alpha": (30.0, 1.0, 1.0),
                                            "o_iii": (210.0, 1.0, 1.0)}
    # A hue alone or a sequence; one colour per source; one way of mixing.
    a, b = mono(4), mono(5)
    mixed = starbench.combine_channels([a, b], colours=[0, (180, 0.8)])
    weighted = starbench.combine_channels([a, b], weights=[[1, 0], [0, 0.8], [0, 0.8]])
    assert mixed.samples.tobytes() == weighted.samples.tobytes()
    with pytest.raises(starbench.ParameterError, match="give one colour per source"):
        starbench.combine_channels([a, b], colours=[0])
    with pytest.raises(starbench.ParameterError, match="not several"):
        starbench.combine_channels([a, b], colours=[0, 180], weights=[[1, 0], [0, 1], [0, 1]])
    with pytest.raises(starbench.ParameterError, match="strength of 'image 2' is -1"):
        starbench.combine_channels([a, b], colours=[0, (180, -1)])


def test_add_narrowband_puts_a_source_in_a_colour_into_a_colour_image():
    colour = starbench.Image(make_image(channels=3, seed=31))
    before = colour.samples.copy()
    ha = mono(32)
    # Red at strength 2, the source as it is: red plus twice the source, computed in double and
    # rounded once; green and blue bit for bit; the image given stays.
    added = starbench.add_narrowband_image(colour, ha, hue=0, strength=2, background="none")
    assert np.array_equal(colour.samples, before)
    expected = before[0].astype(np.float64) + 2.0 * ha.samples[0].astype(np.float64)
    assert np.array_equal(added.samples[0], expected.astype(np.float32))
    assert np.array_equal(added.samples[1:], before[1:])
    # Screen keeps an image within 0 to 1 within it.
    screened = starbench.add_narrowband_image(starbench.Image(np.clip(before, 0, 1)), ha,
                                              hue=180, strength=4, blend="screen")
    assert screened.samples.min() >= 0 and screened.samples.max() <= 1
    # The refusals: a colour source, a size that differs, a mono target, an unknown blend.
    with pytest.raises(starbench.ProcessError, match="has 3 channels; it needs one"):
        starbench.add_narrowband_image(colour, colour)
    small = starbench.Image(make_image(channels=1, height=20, width=30, seed=33))
    with pytest.raises(starbench.ProcessError, match="is 30 x 20 pixels"):
        starbench.add_narrowband_image(colour, small)
    with pytest.raises(starbench.ProcessError, match="Combine Channels"):
        starbench.add_narrowband_image(ha, ha)
    with pytest.raises(starbench.ParameterError, match="blend"):
        starbench.add_narrowband_image(colour, ha, blend="multiply")


def test_the_command_line_combines_by_colours_and_adds_narrowband(tmp_path):
    a, b = mono(6), mono(7)
    starbench.save_image(a, tmp_path / "a.fits")
    starbench.save_image(b, tmp_path / "b.fits")
    output = run_cli("combine-channels", tmp_path / "colours.fits", tmp_path / "a.fits",
                     tmp_path / "b.fits", "--colours", "30, 210:2")
    assert "green:     0.5 x a.fits + 1 x b.fits" in output
    by_api = starbench.combine_channels([a, b], colours=[30, (210, 2)])
    by_cli = starbench.load_image(tmp_path / "colours.fits")
    assert by_cli.samples.tobytes() == by_api.samples.tobytes()
    starbench.save_image(starbench.Image(make_image(channels=3, seed=34)), tmp_path / "rgb.fits")
    run_cli("apply", "add_narrowband", tmp_path / "rgb.fits", tmp_path / "added.fits",
            "--source", tmp_path / "a.fits", "--hue", "210", "--strength", "0.5")
    expected = starbench.add_narrowband_image(starbench.load_image(tmp_path / "rgb.fits"),
                                              starbench.load_image(tmp_path / "a.fits"),
                                              hue=210, strength=0.5)
    by_cli = starbench.load_image(tmp_path / "added.fits")
    assert by_cli.samples.tobytes() == expected.samples.tobytes()
    error = run_cli("combine-channels", tmp_path / "never.fits", tmp_path / "a.fits",
                    tmp_path / "b.fits", "--colours", "30", exit_code=2)
    assert "--colours gives 1 colour for 2 images" in error
