# SPDX-License-Identifier: GPL-3.0-or-later

"""Colour from spectra: curves (listing, reading, importing into a folder of the test's own),
synthetic photometry, the fit of the colour factors on arrays, the photometry of stars at given
positions and the calibration of a rendered image of black-body stars with known channel
gains."""

import math
import os
import subprocess
import sys

import numpy as np
import pytest

import starbench

WAVELENGTH = np.arange(336.0, 1021.0, 2.0)
CHANNELS = ["ideal_red", "ideal_green", "ideal_blue"]
GAINS = np.array([0.7, 1.0, 0.55])


def test_local_temperature_table_is_shared_and_reversible(tmp_path):
    # A new process for each client ensures that the user's choice is never modified.
    cli = os.environ.get("STARBENCH_TEST_CLI")
    if not cli:
        pytest.skip("run through CTest to include the command line")
    env = dict(os.environ, XDG_DATA_HOME=str(tmp_path), HOME=str(tmp_path), APPDATA=str(tmp_path))
    source = tmp_path / "input.csv"
    data = "BP-RP,Teff\n-0.12,10700\n1,5500\n4.86,2570\n"
    source.write_text(data, encoding="utf-8")

    def curves(*args, check=True):
        return subprocess.run([cli, "curves", *args], env=env, text=True, capture_output=True,
                              check=check)

    assert "formula" in curves("--temperature-status").stdout
    assert "3 rows" in curves("--import-temperature", source).stdout
    assert "3 rows" in curves("--temperature-status").stdout
    bad = tmp_path / "bad.txt"
    bad.write_text("invalid", encoding="utf-8")
    assert curves("--import-temperature", bad, check=False).returncode != 0
    assert curves("--reset-temperature", "--search", "x", check=False).returncode != 0
    subprocess.run([sys.executable, "-c", """
import starbench as sb
import sys
assert sb.temperature_table_status() == {"rows": 3, "problem": ""}
assert abs(sb.temperature_from_bp_rp(1) - 5500) < 1e-8
assert abs(sb.bp_rp_from_temperature(5500) - 1) < 1e-12
sb.reset_temperature_table()
assert sb.temperature_table_status()["rows"] == 0
assert abs(sb.temperature_from_bp_rp(1) - 5500) > 1
sb.import_temperature_table(sys.argv[1])
assert sb.temperature_table_status()["rows"] == 3
""", str(source)], env=env, check=True)
    assert "3 rows" in curves("--temperature-status").stdout
    assert "formula" in curves("--reset-temperature").stdout
    assert source.read_text(encoding="utf-8") == data


def test_spcc_requires_explicit_consent():
    for kwargs in ({}, {"allow_download": False}):
        with pytest.raises(ValueError, match="allow_download"):
            starbench.download_spcc_database(**kwargs)
    with pytest.raises(TypeError):
        starbench.download_spcc_database(allow_download="yes")


def black_body(temperature, scale=1.0):
    c2 = 6.62607015e-34 * 299792458.0 / 1.380649e-23 * 1e9
    return scale * (WAVELENGTH / 500.0) ** -5 / np.expm1(c2 / (WAVELENGTH * temperature))


def true_factors(white="black_body_5772"):
    w = starbench.curve_signals(white, CHANNELS, sensor="flat_qe")
    return np.array([GAINS[1] * w[1] / (GAINS[0] * w[0]), 1.0, GAINS[1] * w[1] / (GAINS[2] * w[2])])


def test_curves_are_listed_and_found():
    listed = starbench.spectral_curves(folder="/nonexistent-folder-of-curves")
    identifiers = [entry["identifier"] for entry in listed]
    assert "ideal_red" in identifiers and "black_body_5772" in identifiers
    red = starbench.spectral_curve("ideal_red")
    assert red["kind"] == "filter" and red["built_in"]
    assert red["wavelength"].tolist() == [600.0, 700.0]
    galaxy = starbench.spectral_curve("galaxy_sb")
    assert galaxy["kind"] == "white_reference" and galaxy["built_in"]
    assert galaxy["wavelength"][0] == 300.0 and galaxy["wavelength"][-1] == 992.0
    assert "sun_measured" in identifiers
    with pytest.raises(KeyError):
        starbench.spectral_curve("no_such_curve")


def test_the_collections_curves_are_listed_with_their_descriptions(tmp_path):
    curves = starbench.spectral_curves(folder=tmp_path)
    collected = [curve for curve in curves if curve["collection"] is not None]
    assert len(collected) == 109  # Basic collection and synthetic CTest responses.
    assert all(not curve["built_in"] for curve in collected)
    built_in = [curve for curve in curves if curve["built_in"]]
    assert all(curve["maker"] is None and curve["quality"] is None for curve in built_in)
    # A colour sensor of the Siril SPCC database: three channels of one model.
    imx571 = [curve for curve in collected if curve["model"] == "Sony IMX571"]
    assert [curve["channel"] for curve in imx571] == ["red", "green", "blue"]
    red = imx571[0]
    assert red["identifier"] == "spcc.sony_imx571.red"
    assert red["kind"] == "filter" and red["type"] == "colour sensor"
    assert red["maker"] == "Sony" and red["collection"] == "Siril SPCC database"
    assert red["file"] == "osc_sensors/Sony_IMX571.json"
    assert red["quality"] == 2 and red["quality_text"].startswith("scanned from a plot")
    assert red["data_source"]
    assert red["value"].max() <= 1.0
    # A mono sensor of Starbench's own collection.
    mono = starbench.spectral_curve("starbench.sony_imx455_mono")
    assert mono["kind"] == "sensor" and mono["type"] == "mono sensor"
    assert mono["collection"] == "Starbench curve collection"
    assert mono["data_source"] == "https://arxiv.org/abs/2302.03700v2"
    assert mono["value"].max() == pytest.approx(0.8)
    np.testing.assert_array_equal(mono["wavelength"], np.arange(350, 1101, 25))
    for model in ("411", "461", "533", "571"):
        proxy = starbench.spectral_curve(f"starbench.sony_imx{model}_mono")
        assert proxy["model"] == f"Sony IMX{model} (mono)"
        assert "approximation from Sony IMX455" in proxy["name"]
        np.testing.assert_array_equal(proxy["wavelength"], mono["wavelength"])
        np.testing.assert_array_equal(proxy["value"], mono["value"])
    # The curves serve the synthetic photometry like any other.
    signals = starbench.curve_signals(
        "black_body_5772", [curve["identifier"] for curve in imx571], sensor="flat_qe"
    )
    assert np.all(np.asarray(signals) > 0.0)


def test_curve_files_are_read_and_imported(tmp_path):
    source = tmp_path / "Night Red.txt"
    source.write_text("Wavelength (nm);T (%)\n580;0\n600;95,5\n700;96\n720;0\n")
    read = starbench.read_spectral_curve(source, kind="filter")
    assert read["identifier"] == "night_red"
    assert read["value"] == pytest.approx([0.0, 0.955, 0.96, 0.0])

    store = tmp_path / "store"
    imported = starbench.import_spectral_curve(source, kind="filter", folder=store)
    assert not imported["built_in"]
    assert (store / "night_red.csv").exists()
    stored = starbench.spectral_curve("night_red", folder=store)
    assert stored["value"] == pytest.approx(read["value"])
    with pytest.raises(ValueError):
        starbench.import_spectral_curve(source, kind="filter", folder=store)
    starbench.import_spectral_curve(source, kind="filter", folder=store, replace=True, name="Mine")
    assert starbench.spectral_curve("night_red", folder=store)["name"] == "Mine"
    # Whose response it is, where the import says it.
    assert starbench.spectral_curve("night_red", folder=store)["response"] is None
    starbench.import_spectral_curve(
        source, kind="filter", folder=store, replace=True, response="colour_sensor"
    )
    assert starbench.spectral_curve("night_red", folder=store)["response"] == "colour_sensor"
    with pytest.raises(ValueError, match="response"):
        starbench.read_spectral_curve(source, kind="filter", response="lens")
    with pytest.raises(ValueError, match="kind filter"):
        starbench.read_spectral_curve(source, kind="sensor", response="filter")

    broken = tmp_path / "broken.csv"
    broken.write_text("400,0.1\n500,x\n")
    with pytest.raises(ValueError, match="line 2"):
        starbench.read_spectral_curve(broken, kind="sensor")
    with pytest.raises(ValueError, match="kind"):
        starbench.read_spectral_curve(source, kind="lens")


def test_files_that_are_left_out_are_named(tmp_path):
    (tmp_path / "broken.csv").write_text("no curve at all\n")
    with pytest.warns(UserWarning, match="broken.csv") as said:
        curves = starbench.spectral_curves(folder=tmp_path)
    assert len(said) == 1
    assert len(curves) > 100

    (tmp_path / "broken.csv").unlink()
    (tmp_path / "cameras.tsv").write_text("Me\tMy Cam 7\n")
    image = starbench.Image(np.zeros((3, 4, 6), dtype=np.float32))
    image.keywords = [("INSTRUME", "ZWO ASI2600MC Pro")]
    with pytest.warns(UserWarning, match="cameras.tsv line 1") as said:
        found = starbench.camera_suggestions(image, folder=tmp_path)
    assert len(said) == 1
    # The table that comes with Starbench goes on answering.
    assert found[1]["settings"]["colour_sensor"] == "spcc.sony_imx571"


def test_synthetic_signals_of_arrays_and_curves():
    fluxes = np.stack([black_body(4000.0), black_body(9000.0, 1e-3)])
    signals = starbench.synthetic_signals(WAVELENGTH, fluxes, CHANNELS, sensor="flat_qe")
    assert signals.shape == (2, 3)
    assert signals[0, 0] / signals[0, 2] > signals[1, 0] / signals[1, 2]
    single = starbench.synthetic_signals(WAVELENGTH, fluxes[0], CHANNELS)
    assert single.shape == (3,)
    assert single == pytest.approx(signals[0], rel=1e-12)
    # A curve given as arrays, and a channel of two filters.
    band = (np.array([600.0, 700.0]), np.array([1.0, 1.0]))
    both = starbench.synthetic_signals(WAVELENGTH, fluxes[0], [band, ["ideal_luminance", band]])
    assert both[0] == pytest.approx(both[1], rel=1e-12)
    assert both[0] == pytest.approx(single[0], rel=1e-12)
    # A flat spectrum in photons through a 100 nm band of transmission 1: photons per nm
    # times 100 nm.
    flat = starbench.curve_signals("flat_photons", ["ideal_green"],
                                   detector="photon_counting")
    energy = starbench.curve_signals("flat_photons", ["ideal_green"],
                                     detector="energy_integrating")
    assert flat[0] > 0.0 and energy[0] > 0.0
    with pytest.raises(ValueError):
        starbench.synthetic_signals(WAVELENGTH, fluxes[:, :10], CHANNELS)


def test_the_fit_gives_gains_back_from_arrays():
    rng = np.random.default_rng(3)
    temperatures = 3200.0 * (12000.0 / 3200.0) ** rng.uniform(size=80)
    expected = starbench.synthetic_signals(
        WAVELENGTH, np.stack([black_body(t) for t in temperatures]), CHANNELS, sensor="flat_qe")
    measured = expected * GAINS * (1.0 + 0.01 * rng.normal(size=expected.shape))
    measured[::10, 0] *= 1.5
    white = starbench.curve_signals("black_body_5772", CHANNELS, sensor="flat_qe")
    result = starbench.fit_colour(measured, expected, white, uncertainty=0.01 * measured)
    assert result["refusal"] is None
    assert np.array(result["factors"]) == pytest.approx(true_factors(), rel=0.005)
    assert result["rejected"] >= 8
    assert not result["stars"]["used"][0, 0]
    few = starbench.fit_colour(measured[:5], expected[:5], white)
    assert "at least 10" in few["refusal"]


def render(stars, size=320, fwhm=3.2, sky=(0.02, 0.03, 0.015), noise=0.0005, seed=1):
    """Gaussian stars integrated over pixels by sub-sampling, per channel."""
    sigma = fwhm / (2.0 * math.sqrt(2.0 * math.log(2.0)))
    sub = 5
    offsets = (np.arange(sub) + 0.5) / sub
    image = np.zeros((3, size, size))
    for c in range(3):
        image[c] += sky[c]
    for x, y, flux in stars:
        left, right = int(x) - 12, int(x) + 13
        top, bottom = int(y) - 12, int(y) + 13
        px = (np.arange(left, right)[:, None] + offsets[None, :]).ravel()
        py = (np.arange(top, bottom)[:, None] + offsets[None, :]).ravel()
        gx = np.exp(-0.5 * ((px - x) / sigma) ** 2).reshape(-1, sub).mean(axis=1)
        gy = np.exp(-0.5 * ((py - y) / sigma) ** 2).reshape(-1, sub).mean(axis=1)
        profile = np.outer(gy, gx) / (2.0 * math.pi * sigma ** 2)
        for c in range(3):
            image[c, top:bottom, left:right] += flux[c] * profile
    rng = np.random.default_rng(seed)
    return (image + rng.normal(0.0, noise, image.shape)).astype(np.float32)


def test_the_calibration_of_an_image():
    rng = np.random.default_rng(5)
    positions = []
    spectra = []
    stars = []
    for row in range(7):
        for column in range(7):
            x = (column + 0.5 + 0.3 * (rng.uniform() - 0.5)) * 320 / 7
            y = (row + 0.5 + 0.3 * (rng.uniform() - 0.5)) * 320 / 7
            temperature = 3200.0 * (12000.0 / 3200.0) ** rng.uniform()
            signals = starbench.synthetic_signals(WAVELENGTH, black_body(temperature), CHANNELS,
                                                  sensor="flat_qe")
            green = 0.4 * 20.0 ** rng.uniform()
            stars.append((x, y, green * GAINS * signals / (GAINS[1] * signals[1])))
            positions.append((x + 0.5, y - 0.4))
            spectra.append(black_body(temperature, 1e-3))
    image = starbench.Image(render(stars))
    photometry = starbench.measure_star_fluxes(image, np.array(positions))
    assert photometry["found"] == len(stars)
    assert photometry["stars"]["flux"].shape == (len(stars), 3)
    assert photometry["stars"]["usable"].all()

    result = starbench.calibrate_colour_from_spectra(image, np.array(positions), WAVELENGTH,
                                                     np.array(spectra), CHANNELS,
                                                     sensor="flat_qe", threads=2)
    assert result["refusal"] is None
    assert np.array(result["factors"]) == pytest.approx(true_factors(), rel=0.01)
    assert result["left_out"] == [""] * len(stars)
    assert result["expected"].shape == (len(stars), 3)
    starbench.colour_balance(image, red=result["factors"][0], green=result["factors"][1],
                             blue=result["factors"][2])


def test_the_header_suggests_the_camera(tmp_path):
    image = starbench.Image(np.zeros((1, 4, 6), dtype=np.float32))
    image.keywords = [("BAYERPAT", "RGGB"), ("INSTRUME", "ZWO CCD ASI2600MC Pro"),
                      ("FILTER", "L-Pro")]
    found = {entry["topic"]: entry
             for entry in starbench.camera_suggestions(image, folder=tmp_path)}
    assert set(found) == {"camera_kind", "sensor", "front_filter"}
    assert found["camera_kind"]["certain"]
    assert found["camera_kind"]["keywords"] == ["BAYERPAT"]
    assert found["sensor"]["status"] == "suggested"
    assert found["sensor"]["camera"] == "ZWO ASI2600MC Pro"
    assert found["sensor"]["settings"] == {"camera": "colour",
                                           "colour_sensor": "spcc.sony_imx571"}
    assert found["front_filter"]["settings"] == {
        "front_filter": "spcc.optolong_l-pro_light_pollution"}

    # The same from the file; nothing is applied to the image.
    path = tmp_path / "named.fits"
    starbench.save_image(image, path)
    assert starbench.camera_suggestions(path, folder=tmp_path) == list(found.values())
    assert image.keywords[1].value == "ZWO CCD ASI2600MC Pro"

    # The user's own camera table in the folder of imported curves.
    (tmp_path / "cameras.tsv").write_text("Me\tMy Cam 7\tSony IMX585\tcolour\tmeasured\n")
    image.keywords = [("INSTRUME", "My Cam 7"), ("FILTER_R", "SII"), ("FILTER_G", "Ha"),
                      ("FILTER_B", "OIII")]
    mine = {entry["topic"]: entry
            for entry in starbench.camera_suggestions(image, folder=tmp_path)}
    assert mine["sensor"]["settings"]["colour_sensor"] == "spcc.sony_imx585"
    # A colour camera has no channels' filters of its own.
    assert "channel_filters" not in mine

    colour = starbench.Image(np.zeros((3, 4, 6), dtype=np.float32))
    colour.keywords = [("INSTRUME", "Twin 99"), ("FILTER_R", "SII"), ("FILTER_G", "Ha"),
                       ("FILTER_B", "OIII")]
    other = {entry["topic"]: entry
             for entry in starbench.camera_suggestions(colour, folder=tmp_path)}
    assert other["sensor"]["status"] == "unknown"
    assert other["sensor"]["settings"] == {}
    assert other["channel_filters"]["settings"] == {"filters": "narrowband", "red_centre": 672.4,
                                                    "green_centre": 656.28,
                                                    "blue_centre": 500.68}
    assert other["camera_kind"]["settings"] == {"camera": "mono"}


def write_band(path, low, high):
    """A filter of 0.95 from low to high nm and 0.02 elsewhere from 380 to 720 nm."""
    rows = ["wavelength_nm,value"]
    for nm in range(380, 722, 2):
        rows.append(f"{nm},{0.95 if low <= nm <= high else 0.02}")
    path.write_text("\n".join(rows) + "\n")


def test_a_step_of_broadband_star_colour_keeps_the_imported_curves_it_read(tmp_path):
    # A folder of imported curves of the test's own, never the user's.
    starbench.set_spectral_curve_folder(tmp_path / "imported")
    try:
        source = tmp_path / "python_red.csv"
        write_band(source, 580, 700)
        starbench.import_spectral_curve(source, kind="filter")
        # The colours measured in the image need no catalogue: the history can compute the step
        # again, and does so with the curves the step read.
        settings = {"colour_sources": "measured", "target_camera": "mono",
                    "red_band": "python_red"}
        samples = np.full((3, 24, 24), 0.1, dtype=np.float32)
        document = starbench.Document(starbench.Image(samples))
        document.apply("broadband_star_colour", **settings)
        kept = document.history[-1].parameters["kept_curves"]
        assert "# kept for: red_band python_red" in kept
        assert "green_band" not in kept

        # Imported again: the step keeps the curve as it was read.
        write_band(source, 600, 660)
        starbench.import_spectral_curve(source, kind="filter", replace=True)
        assert document.history[-1].parameters["kept_curves"] == kept
        # A call without a document takes the kept curves as a parameter too.
        starbench.apply(starbench.Image(samples.copy()), "broadband_star_colour", **settings,
                        kept_curves=kept)
    finally:
        starbench.set_spectral_curve_folder(None)
