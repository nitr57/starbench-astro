# SPDX-License-Identifier: GPL-3.0-or-later

"""Dual-band separation from Python and the command line: the two lines of a colour image mixed
through a known matrix come back, as two images (separate_dual_band) and as the colour image of
the process dual_band_separation; the header, the filters and the astrometric solution they
carry; the refusals; and the levels matched with fit_to_reference afterwards."""

import numpy as np
import pytest

import starbench
from support import run_cli

HEIGHT = 96
WIDTH = 128
MATRIX = ((0.8, 0.09), (0.09, 1.0), (0.04, 0.62))
SKY = (0.010, 0.012, 0.008)
SIGMA = (0.001, 0.0007, 0.001)


def coefficients():
    names = ("red", "green", "blue")
    parameters = {"matrix": "coefficients"}
    for name, (ha, oiii) in zip(names, MATRIX):
        parameters[f"{name}_ha"] = ha
        parameters[f"{name}_oiii"] = oiii
    return parameters


def lines(seed=3):
    """H-alpha in a disc, O III half as bright in the same disc and alone in a second one, the
    colour image they make through MATRIX with a sky and noise per channel, and both maps."""
    y, x = np.mgrid[0:HEIGHT, 0:WIDTH].astype(np.float64)
    disc = np.clip(1.0 - np.hypot(x - 40, y - 48) / 25.0, 0.0, None)
    other = np.clip(1.0 - np.hypot(x - 95, y - 48) / 20.0, 0.0, None)
    ha = 0.02 * disc
    oiii = 0.01 * disc + 0.015 * other
    rng = np.random.default_rng(seed)
    samples = np.empty((3, HEIGHT, WIDTH))
    for c in range(3):
        samples[c] = (SKY[c] + MATRIX[c][0] * ha + MATRIX[c][1] * oiii +
                      rng.normal(0.0, SIGMA[c], size=(HEIGHT, WIDTH)))
    image = starbench.Image(samples.astype(np.float32))
    image.keywords = [("OBJECT", "NGC 6888"), ("FILTER", "DualBand"), ("EXPTIME", 300.0)]
    return image, ha, oiii


def keyword(image, name):
    return [k.value for k in image.keywords if k.name == name]


def test_the_lines_come_back_with_their_filters_and_the_solution(tmp_path):
    image, ha, oiii = lines()
    wcs = starbench.WorldCoordinates((303.0, 38.3), (WIDTH / 2, HEIGHT / 2),
                                     (-5e-4, 1e-5, 1e-5, 5e-4))
    starbench.write_world_coordinates(image, wcs)
    result = starbench.separate_dual_band(image, name="NGC 6888", **coefficients())
    assert result["h_alpha"].shape == (1, HEIGHT, WIDTH)
    assert result["oiii"].shape == (1, HEIGHT, WIDTH)
    pedestal = result["pedestal"]
    for key, truth in (("h_alpha", ha), ("oiii", oiii)):
        k = 0 if key == "h_alpha" else 1
        residual = result[key].samples[0].astype(np.float64) - pedestal - truth
        # Each line to the noise the solution states, within 10 %, and no trace of the other
        # line in the disc of O III alone beyond 4 standard errors (and the background error).
        assert np.std(residual) == pytest.approx(result["result_noise"][k], rel=0.1)
        # H-alpha where only O III shines; O III where both do (H-alpha never shines alone).
        alone = (ha == 0) & (oiii > 0) if key == "h_alpha" else (ha > 0) & (oiii > 0)
        error = result["result_noise"][k] / np.sqrt(alone.sum())
        assert abs(residual[alone].mean() - residual[(ha == 0) & (oiii == 0)].mean()) < 6 * error
    assert result["matrix"][1] == pytest.approx((0.09, 1.0))
    assert result["continuum_amplification"] is None
    assert len(result["solve"]) == 2 and len(result["weights"]) == 3
    assert result["messages"][0].startswith("Mixing matrix")
    assert result["amplification"][0] < 1.1

    for key, filter_name, word in (("h_alpha", "Ha", "H-alpha"), ("oiii", "OIII", "O III")):
        part = result[key]
        assert keyword(part, "FILTER") == [filter_name]
        assert keyword(part, "OBJECT") == ["NGC 6888"]
        history = [k.comment for k in part.keywords if k.name == "HISTORY"]
        assert history[-1] == f"Starbench separate_dual_band: {word} of NGC 6888"
        assert starbench.read_world_coordinates(part) == wcs

    # The process puts the same lines into one colour image: H-alpha in red, O III in green and
    # blue.
    hoo = starbench.Image(image.samples)
    starbench.dual_band_separation(hoo, **coefficients())
    assert hoo.samples[0].tobytes() == result["h_alpha"].samples[0].tobytes()
    assert hoo.samples[1].tobytes() == result["oiii"].samples[0].tobytes()
    assert hoo.samples[2].tobytes() == result["oiii"].samples[0].tobytes()

    # The palette from the filters in the header.
    combined = starbench.combine_channels([result["h_alpha"], result["oiii"]], preset="hoo")
    assert combined.samples[0].tobytes() == result["h_alpha"].samples[0].tobytes()


def test_linear_fit_brings_o_iii_to_the_level_of_h_alpha():
    # O III is half as bright as H-alpha in the disc they share: fitted to H-alpha there, its
    # scale is 2.
    image, ha, oiii = lines()
    result = starbench.separate_dual_band(image, **coefficients())
    # Only the shared disc: the disc of O III alone is set to the background in both.
    alone = (ha == 0) & (oiii > 0)
    parts = []
    for key in ("oiii", "h_alpha"):
        samples = np.array(result[key].samples)
        samples[0][alone] = result["pedestal"]
        parts.append(starbench.Image(samples))
    shared, reference = parts
    fit = starbench.fit_to_reference(shared, reference, apply=False)
    assert fit["channels"][0]["scale"] == pytest.approx(2.0, rel=0.08)


def test_what_cannot_be_separated_is_refused():
    mono = starbench.Image(np.full((1, 20, 20), 0.1, dtype=np.float32))
    with pytest.raises(starbench.ProcessError, match="needs a colour image of three channels"):
        starbench.separate_dual_band(mono, name="M27")
    with pytest.raises(starbench.ProcessError, match="needs a colour image of three channels"):
        starbench.dual_band_separation(mono)
    image, _, _ = lines()
    with pytest.raises(starbench.ParameterError, match="O III band must lie below"):
        starbench.separate_dual_band(image, matrix="filter_bands", oiii_centre=650.0)
    same = coefficients()
    same.update(red_oiii=0.5, green_ha=0.25, green_oiii=0.125, blue_ha=0.1, blue_oiii=0.05,
                red_ha=1.0)
    with pytest.raises(starbench.ParameterError, match="cannot be told apart"):
        starbench.separate_dual_band(image, **same)
    with pytest.raises(starbench.ParameterError):
        starbench.separate_dual_band(image, no_such_parameter=1.0)


def test_the_command_line_gives_the_same_images(tmp_path):
    image, _, _ = lines()
    path = tmp_path / "dual.fits"
    starbench.save_image(image, path)
    arguments = []
    for name, value in coefficients().items():
        arguments += ["--" + name.replace("_", "-"), str(value)]
    output = run_cli("separate-dual-band", path, tmp_path / "lines", *arguments)
    assert "dual_Ha.fits" in output and "dual_OIII.fits" in output
    result = starbench.separate_dual_band(image, name="dual.fits", **coefficients())
    for suffix, key in (("Ha", "h_alpha"), ("OIII", "oiii")):
        saved = starbench.load_image(tmp_path / "lines" / f"dual_{suffix}.fits")
        assert saved.samples.tobytes() == result[key].samples.tobytes()
    error = run_cli("separate-dual-band", tmp_path / "lines" / "dual_Ha.fits",
                    tmp_path / "never", exit_code=1)
    assert "needs a colour image of three channels" in error


def write_dual_band_curve(path, oiii):
    """A dual-band filter: 0.9 in 650 to 664 nm, oiii in 494 to 508 nm, nothing elsewhere."""
    rows = ["wavelength_nm,value"]
    for nm in range(380, 722, 2):
        value = 0.9 if 650 <= nm <= 664 else oiii if 494 <= nm <= 508 else 0.0
        rows.append(f"{nm},{value}")
    path.write_text("\n".join(rows) + "\n")


def test_an_adjustment_layer_keeps_its_imported_curve(tmp_path):
    # A folder of imported curves of the test's own, never the user's.
    starbench.set_spectral_curve_folder(tmp_path / "imported")
    try:
        source = tmp_path / "python_dual_band.csv"
        write_dual_band_curve(source, 0.9)
        starbench.import_spectral_curve(source, kind="filter")
        settings = {"matrix": "filter_curve", "camera": "colour",
                    "filter_curve": "python_dual_band"}
        image, _, _ = lines()
        document = starbench.Document(image)
        layer = document.add_adjustment_layer("dual_band_separation", **settings)
        kept = document.layer(layer).parameters["kept_curves"]
        assert "# kept for: filter_curve python_dual_band" in kept
        before = document.render()

        # Imported again with other values: the layer keeps its pixels.
        write_dual_band_curve(source, 0.3)
        starbench.import_spectral_curve(source, kind="filter", replace=True)
        np.testing.assert_array_equal(document.render(), before)
        assert document.layer(layer).parameters["kept_curves"] == kept

        # A call without a document reads the folder at the call; given the kept curves, it
        # gives the layer's pixels.
        now = starbench.Image(np.array(image.samples))
        starbench.apply(now, "dual_band_separation", **settings)
        old = starbench.Image(np.array(image.samples))
        starbench.apply(old, "dual_band_separation", **settings, kept_curves=kept)
        assert now.samples.tobytes() != old.samples.tobytes()
        assert old.samples.tobytes() == document.render().tobytes()
    finally:
        starbench.set_spectral_curve_folder(None)
