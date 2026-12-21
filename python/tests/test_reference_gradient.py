# SPDX-License-Identifier: GPL-3.0-or-later

"""Gradient Removal by Reference from Python: remove_gradient_by_reference removes the gradient
of an image against a reference image of the same sky and keeps the nebula, gives parameters
that repeat the result without the reference, only fits with apply=False, and refuses a
reference of another part of the sky; the process function alone has no reference. The two
images are made up: one invented sky (a faint nebula, clumps and stars) seen through two
solutions, the reference four times as wide, turned, at 0.6 times the gain. The H-alpha
all-sky map as the reference comes from a fake hips2fits, a transport that answers each request
with the grid it asks for, filled with the map of an invented H-alpha sky; nothing goes to the
network."""

import json
import math
import urllib.parse

import numpy as np
import pytest
import starbench

CENTRE = (83.8, 22.0)
NEBULA = 0.02


def sources():
    """The sky: offsets east and north in degrees, peaks and widths (sigma, arcseconds); a
    width of 0 is a star whose peak is that at a width of 10 arcseconds."""
    rng = np.random.default_rng(5)
    found = [(0.03, -0.02, NEBULA, 300.0)]
    for _ in range(800):
        found.append((rng.uniform(-1.0, 1.0), rng.uniform(-0.7, 0.7), rng.uniform(0.003, 0.009),
                      rng.uniform(60.0, 150.0)))
    for _ in range(1500):
        found.append((rng.uniform(-1.0, 1.0), rng.uniform(-0.7, 0.7),
                      0.02 * 100.0 ** rng.random() ** 2, 0.0))
    return found


def view(width, height, scale, rotation, psf, gain, level, gradient, noise, seed):
    """The sky seen through a solution: each source as a Gaussian in pixels, times the gain,
    plus the level, the gradient (slopes along x and y over the image) and noise."""
    solution = starbench.WorldCoordinates.from_pointing(CENTRE, width, height, scale, rotation)
    light = np.zeros((height, width))
    cosine = math.cos(math.radians(CENTRE[1]))
    for east, north, peak, sigma in sources():
        place = solution.sky_to_pixel(CENTRE[0] + east / cosine, CENTRE[1] + north)
        if place is None:
            continue
        if sigma > 0.0:
            spread = math.hypot(sigma, psf)
            peak *= (sigma / spread) ** 2
        else:
            spread = psf
            peak *= 100.0 / psf ** 2
        reach = 5.0 * spread / scale + 1.0
        x, y = place
        left, right = max(0, int(x - reach)), min(width, int(x + reach) + 1)
        top, bottom = max(0, int(y - reach)), min(height, int(y + reach) + 1)
        if left >= right or top >= bottom:
            continue
        cut_y, cut_x = np.mgrid[top:bottom, left:right] + 0.5
        light[top:bottom, left:right] += peak * np.exp(
            -((cut_x - x) ** 2 + (cut_y - y) ** 2) / (2.0 * (spread / scale) ** 2))
    ys, xs = np.mgrid[0:height, 0:width] + 0.5
    u = 2.0 * xs / width - 1.0
    v = 2.0 * ys / height - 1.0
    background = level + gradient[0] * u + gradient[1] * v
    rng = np.random.default_rng(seed)
    samples = gain * light + background + rng.normal(0.0, noise, size=(height, width))
    image = starbench.Image(samples[np.newaxis].astype(np.float32))
    starbench.write_world_coordinates(image, solution)
    return image, background


@pytest.fixture(scope="module")
def views():
    image, background = view(360, 240, 4.0, 0.0, 4.0, 1.0, 0.1, (0.02, -0.01), 0.002, 1)
    reference, _ = view(480, 320, 12.0, 20.0, 13.0, 0.6, 0.03, (0.0, 0.0), 0.0015, 2)
    return image, background, reference


def test_the_gradient_goes_and_the_nebula_stays(views):
    image, background, reference = views
    original = image.samples.copy()
    corrected = starbench.Image(original.copy())
    starbench.write_world_coordinates(corrected, starbench.read_world_coordinates(image))
    result = starbench.remove_gradient_by_reference(corrected, reference)
    assert any("covers 100 % of the image" in message for message in result["messages"])
    scale = next(message for message in result["messages"] if ": scale " in message)
    assert float(scale.split(": scale ")[1].split()[0]) == pytest.approx(1.0 / 0.6, rel=0.05)

    # What was taken away is the gradient, apart from a constant: the nebula stays, where
    # Gradient Removal, which sees the image alone, takes much of it for the background.
    def departure(after):
        difference = (original - after)[0] - (background - background.mean())
        difference -= np.median(difference)
        return np.abs(difference).max(), np.sqrt(np.mean(difference ** 2))

    largest, rms = departure(corrected.samples)
    assert largest < 0.25 * NEBULA
    assert rms < 0.05 * NEBULA
    alone = starbench.Image(original.copy())
    starbench.gradient_removal(alone, model="flexible")
    assert rms < 0.2 * departure(alone.samples)[1]

    # The parameters repeat the result bit for bit, without the reference.
    parameters = result["parameters"]
    assert parameters["model"] == "given"
    assert parameters["given_model"].startswith("model 360 240 ")
    again = starbench.Image(original.copy())
    starbench.write_world_coordinates(again, starbench.read_world_coordinates(image))
    starbench.reference_gradient_removal(again, **parameters)
    np.testing.assert_array_equal(again.samples, corrected.samples)

    # apply=False only fits.
    untouched = starbench.Image(original.copy())
    starbench.write_world_coordinates(untouched, starbench.read_world_coordinates(image))
    fitted = starbench.remove_gradient_by_reference(untouched, reference, apply=False)
    np.testing.assert_array_equal(untouched.samples, original)
    assert fitted["parameters"]["given_model"] == parameters["given_model"]


def test_what_it_refuses(views):
    image, _, _ = views
    elsewhere = starbench.Image(np.full((1, 100, 100), 0.1, dtype=np.float32))
    starbench.write_world_coordinates(
        elsewhere, starbench.WorldCoordinates.from_pointing((150.0, 30.0), 100, 100, 12.0))
    with pytest.raises(starbench.ProcessError, match="does not overlap the image"):
        starbench.remove_gradient_by_reference(image, elsewhere, apply=False)
    with pytest.raises(starbench.ParameterError, match="the reference is the second argument"):
        starbench.remove_gradient_by_reference(image, elsewhere, model="given")
    # The process function alone has no other images.
    with pytest.raises(starbench.ProcessError, match="no images were given"):
        starbench.reference_gradient_removal(image, reference="Wide")


# --- The H-alpha all-sky map as the reference ---------------------------------------------------

HALPHA_CENTRE = (83.8, 22.0)


def halpha_map(ra, dec, beam_arcmin=6.0):
    """The invented H-alpha sky in rayleighs as a map of 6 arcminutes shows it: a glow of 3, a
    nebula of 1 degree and clumps of 4 to 8 arcminutes (sigma), the beam added to each. With a
    beam of 0 it is the sky as a sharp image shows it."""
    rng = np.random.default_rng(9)
    cosine = math.cos(math.radians(HALPHA_CENTRE[1]))
    beam = beam_arcmin / 60.0 / 2.3548
    sources = [(0.3, -0.2, 10.0, 1.0)]
    for _ in range(600):
        sources.append((rng.uniform(-5.0, 5.0), rng.uniform(-4.0, 4.0), rng.uniform(2.0, 8.0),
                        rng.uniform(4.0, 8.0) / 60.0))
    value = np.full(np.shape(ra), 3.0)
    for east, north, peak, sigma in sources:
        spread2 = sigma ** 2 + beam ** 2
        dx = (ra - HALPHA_CENTRE[0]) * cosine - east
        dy = dec - HALPHA_CENTRE[1] - north
        value = value + peak * sigma ** 2 / spread2 * np.exp(-(dx ** 2 + dy ** 2) / (2 * spread2))
    return value


def fake_hips2fits(asked):
    """A transport that answers a hips2fits request with a FITS file of the grid of its wcs
    parameter (FITS world coordinate keywords in JSON), the map at each pixel centre."""
    def transport(url, body, content_type):
        asked.append(url)
        assert body is None and content_type is None
        assert url.startswith("https://alasky.cds.unistra.fr/hips-image-services/hips2fits?")
        query = urllib.parse.parse_qs(urllib.parse.urlsplit(url).query)
        assert set(query) == {"hips", "width", "height", "format", "wcs"}
        assert query["hips"] == ["CDS/P/Finkbeiner"]
        wcs = json.loads(query["wcs"][0])
        width, height = wcs["NAXIS1"], wcs["NAXIS2"]
        ys, xs = np.mgrid[0:height, 0:width] + 1.0
        dx, dy = xs - wcs["CRPIX1"], ys - wcs["CRPIX2"]
        xi = np.radians(wcs["CD1_1"] * dx + wcs["CD1_2"] * dy)
        eta = np.radians(wcs["CD2_1"] * dx + wcs["CD2_2"] * dy)
        ra0, dec0 = math.radians(wcs["CRVAL1"]), math.radians(wcs["CRVAL2"])
        across = math.cos(dec0) - eta * math.sin(dec0)
        ra = np.degrees(ra0 + np.arctan2(xi, across))
        dec = np.degrees(np.arctan2(math.sin(dec0) + eta * math.cos(dec0), np.hypot(xi, across)))
        cards = [("SIMPLE", "T"), ("BITPIX", "-32"), ("NAXIS", "2"), ("NAXIS1", str(width)),
                 ("NAXIS2", str(height)), ("CTYPE1", "'RA---TAN'"), ("CTYPE2", "'DEC--TAN'")]
        cards += [(key, f"{float(wcs[key]):.17E}")
                  for key in ("CRVAL1", "CRVAL2", "CRPIX1", "CRPIX2", "CD1_1", "CD1_2", "CD2_1",
                              "CD2_2")]
        header = "".join(f"{key:<8}= {value}".ljust(80) for key, value in cards) + "END".ljust(80)
        header = header.ljust(-(-len(header) // 2880) * 2880)
        data = halpha_map(ra, dec).astype(">f4").tobytes()
        data += bytes(-len(data) % 2880)
        return 200, "application/fits", header.encode("ascii") + data
    return transport


@pytest.fixture(scope="module")
def halpha_image():
    """An H-alpha image of 5 x 3.4 degrees of the invented sky at 1/1000 of a rayleigh per unit,
    with a slope of 0.02 across it."""
    solution = starbench.WorldCoordinates.from_pointing(HALPHA_CENTRE, 200, 135, 90.0)
    ra = np.zeros((135, 200))
    dec = np.zeros((135, 200))
    for y in range(135):
        for x in range(200):
            ra[y, x], dec[y, x] = solution.pixel_to_sky(x + 0.5, y + 0.5)
    sky = halpha_map(ra, dec, beam_arcmin=0.0)
    slope = 0.0001 * (np.arange(200) + 0.5)
    samples = (0.001 * sky + 0.1 + slope[np.newaxis, :])[np.newaxis].astype(np.float32)

    def made():
        image = starbench.Image(samples.copy())
        starbench.write_world_coordinates(image, solution)
        image.keywords = [(k.name, k.value) for k in image.keywords] + [("FILTER", "Ha")]
        return image
    return made, samples


def test_the_h_alpha_map_as_the_reference(tmp_path, halpha_image):
    made, samples = halpha_image
    asked = []
    image = made()
    result = starbench.remove_gradient_by_reference(image, "halpha_survey", cache=tmp_path,
                                                    transport=fake_hips2fits(asked))
    assert len(asked) == 1
    messages = result["messages"]
    assert any("Asking hips2fits at the CDS (alasky.cds.unistra.fr) for the H-alpha all-sky map "
               "of Finkbeiner (2003) (CDS/P/Finkbeiner): sent are the centre of the field"
               in message for message in messages)
    scale = next(message for message in messages if ": scale " in message)
    assert float(scale.split(": scale ")[1].split()[0]) == pytest.approx(0.001, rel=0.1)
    assert result["cautions"] == []
    # The slope of 0.02 across the image is gone.
    taken = (samples - image.samples)[0]
    assert (taken[:, -1].mean() - taken[:, 0].mean()) == pytest.approx(0.0199, abs=0.003)

    # The parameters hold the model, which repeats the result without the survey.
    parameters = result["parameters"]
    assert parameters["model"] == "given"
    assert parameters["reference_source"] == "halpha_survey"
    again = made()
    starbench.reference_gradient_removal(again, **parameters)
    np.testing.assert_array_equal(again.samples, image.samples)

    # The second time the map comes from the cache, also offline; apply=False only fits.
    untouched = made()
    cached = starbench.remove_gradient_by_reference(untouched, "halpha_survey", cache=tmp_path,
                                                    online=False, apply=False)
    assert len(asked) == 1
    assert any("from the cache; nothing was sent." in message for message in cached["messages"])
    assert cached["parameters"]["given_model"] == parameters["given_model"]
    np.testing.assert_array_equal(untouched.samples, samples)


def test_what_the_h_alpha_map_refuses(tmp_path, halpha_image):
    made, _ = halpha_image
    with pytest.raises(starbench.ProcessError, match="online queries are off"):
        starbench.remove_gradient_by_reference(made(), "halpha_survey", cache=tmp_path,
                                               online=False)
    with pytest.raises(ValueError, match="there is no survey \"nowhere\""):
        starbench.remove_gradient_by_reference(made(), "nowhere", online=False)
    with pytest.raises(TypeError, match="for a survey as the reference"):
        starbench.remove_gradient_by_reference(made(), made(), cache=tmp_path)
    with pytest.raises(starbench.ParameterError, match="the reference is the second argument"):
        starbench.remove_gradient_by_reference(made(), "halpha_survey", online=False,
                                               reference_source="image")
    colour = starbench.Image(np.full((3, 135, 200), 0.1, dtype=np.float32))
    starbench.write_world_coordinates(colour, starbench.read_world_coordinates(made()))
    with pytest.raises(starbench.ProcessError, match="this image has 3 channels"):
        starbench.remove_gradient_by_reference(colour, "halpha_survey", cache=tmp_path,
                                               transport=fake_hips2fits([]))
