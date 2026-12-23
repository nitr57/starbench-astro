# SPDX-License-Identifier: GPL-3.0-or-later

"""Mosaics from Python: the automatic sky grid of two solved fields (sky_grid), each field put
onto it by the process sky_grid_reprojection, the match of both (match_fields) and the
correction again from its solution by the process field_match, the join of both (join_fields)
with its maps and report; the refusals of fields without a solution or off the grid. The fields
are made up: a smooth sky seen through two solutions side by side."""

import math

import numpy as np
import pytest
import starbench

CENTRE = (150.0, 30.0)
WIDTH, HEIGHT = 80, 60


def sky(ra, dec):
    """A smooth sky: a level and a slope in both directions, in degrees from the centre."""
    east = (ra - CENTRE[0]) * math.cos(math.radians(CENTRE[1]))
    return 0.1 + 0.5 * east + 0.3 * (dec - CENTRE[1])


def field(ra):
    """A field of the sky centred at ra, Dec of the centre, 2 arcsec/pixel, solved."""
    solution = starbench.WorldCoordinates.from_pointing((ra, CENTRE[1]), WIDTH, HEIGHT, 2.0)
    samples = np.empty((1, HEIGHT, WIDTH), dtype=np.float32)
    for y in range(HEIGHT):
        for x in range(WIDTH):
            samples[0, y, x] = sky(*solution.pixel_to_sky(x + 0.5, y + 0.5))
    image = starbench.Image(samples)
    starbench.write_world_coordinates(image, solution)
    return image


@pytest.fixture
def fields():
    # 80 pixels of 2 arcsec are 0.0444 degrees; the fields overlap by about a quarter.
    step = 0.0333 / math.cos(math.radians(CENTRE[1]))
    return {"West": field(CENTRE[0] - step / 2), "East": field(CENTRE[0] + step / 2)}


def test_the_grid_the_reprojection_and_the_join(fields):
    grid = starbench.sky_grid(fields)
    assert grid["scale"] == pytest.approx(2.0)
    assert grid["rotation"] == pytest.approx(0.0)
    assert grid["centre_ra"] == pytest.approx(CENTRE[0], abs=1e-6)
    assert grid["adopted_from"] is None
    assert grid["cautions"] == []
    assert set(grid["boxes"]) == {"West", "East"}
    for name, image in fields.items():
        starbench.apply(image, "sky_grid_reprojection", grid="given",
                        centre_ra=grid["centre_ra"], centre_dec=grid["centre_dec"],
                        scale=grid["scale"], rotation=grid["rotation"])
        left, top, width, height = grid["boxes"][name]
        assert (image.width, image.height) == (width, height)
    # On the grid now: planned again, the grid is that of the fields.
    assert starbench.sky_grid(fields)["adopted_from"] is not None

    joined = starbench.join_fields(fields, feather=10, maps=True)
    mosaic = joined["mosaic"]
    assert (mosaic.width, mosaic.height) == grid["canvas"][2:]
    assert joined["canvas"] == grid["canvas"]
    assert np.nanmax(joined["coverage"].samples) == 2
    assert set(np.unique(joined["field_index"].samples)) <= {0.0, 1.0, 2.0}
    assert any("West" in line for line in joined["messages"])
    # The joined values are the sky's, where the fields have data.
    solution = starbench.read_world_coordinates(mosaic)
    samples = mosaic.samples[0]
    checked = 0
    for y in range(2, mosaic.height - 2, 7):
        for x in range(2, mosaic.width - 2, 7):
            if np.isfinite(samples[y, x]):
                expected = sky(*solution.pixel_to_sky(x + 0.5, y + 0.5))
                assert samples[y, x] == pytest.approx(expected, abs=2e-4)
                checked += 1
    assert checked > 50


def test_matching_the_fields(fields):
    grid = starbench.sky_grid(fields)
    for image in fields.values():
        starbench.apply(image, "sky_grid_reprojection", grid="given",
                        centre_ra=grid["centre_ra"], centre_dec=grid["centre_dec"],
                        scale=grid["scale"], rotation=grid["rotation"])
    # The eastern field is brighter by an offset; the sky has no stars to measure gains with.
    east = fields["East"]
    east.samples[0] += 0.05
    matched = starbench.match_fields(fields, reference="West")
    assert set(matched["fields"]) == {"West", "East"}
    assert matched["gains"]["East"] == [1.0]
    assert matched["backgrounds"]["East"][0][0] == pytest.approx(-0.05, abs=2e-3)
    assert matched["backgrounds"]["West"][0] == (0.0,) * 6
    assert matched["solution"].startswith("grid ")
    assert any(line.startswith("East and West") or line.startswith("West and East")
               for line in matched["messages"])
    assert any("stays 1" in warning for warning in matched["warnings"])
    # The given images stay as they are; the corrected one agrees with the western field.
    assert np.nanmean(east.samples) > np.nanmean(matched["fields"]["East"].samples) + 0.04
    # The solution corrects the field again without the other, as a step of the process.
    again = east.copy()
    starbench.apply(again, "field_match", solution="given",
                    given_solution=matched["solution"])
    assert np.array_equal(again.samples, matched["fields"]["East"].samples, equal_nan=True)
    with pytest.raises(starbench.ProcessError, match="at least two images"):
        starbench.match_fields({"West": fields["West"]})
    with pytest.raises(starbench.ParameterError, match="background"):
        starbench.match_fields(fields, background="bumpy")


def test_refusals(fields):
    plain = starbench.Image(np.full((1, 20, 30), 0.1, dtype=np.float32))
    with pytest.raises(starbench.ProcessError, match="Solve it first"):
        starbench.sky_grid({"Plain": plain})
    with pytest.raises(starbench.ProcessError, match="not on a sky grid"):
        starbench.join_fields(fields)
    with pytest.raises(starbench.ParameterError):
        starbench.join_fields("West")
    with pytest.raises(starbench.ParameterError, match="orientation"):
        starbench.sky_grid(fields, orientation="sideways")


def test_placement_seam_lines_and_the_catalogue(fields, tmp_path):
    # The smooth sky has no stars: the placement is refined from none, each field keeps its
    # solution, and the report says so.
    placed = starbench.refine_placement(fields)
    assert placed["corrections"].startswith("grid ")
    assert set(placed["fields"]) == {"West", "East"}
    assert all(field["too_few"] for field in placed["fields"].values())
    assert any("too few" in warning for warning in placed["warnings"])
    assert placed["messages"][0].startswith("Reproject to Sky Grid: placement refined")
    with pytest.raises(starbench.ParameterError, match="model"):
        starbench.refine_placement(fields, model="bent")
    strict = starbench.refine_placement(fields, scatter="one_axis")
    assert strict["corrections"] == placed["corrections"]
    with pytest.raises(starbench.ParameterError, match="scatter"):
        starbench.refine_placement(fields, scatter="neither")
    grid = starbench.sky_grid(fields)
    for image in fields.values():
        starbench.apply(image, "sky_grid_reprojection", grid="given",
                        centre_ra=grid["centre_ra"], centre_dec=grid["centre_dec"],
                        scale=grid["scale"], rotation=grid["rotation"], placement="recorded",
                        placement_corrections=placed["corrections"])
    joined = starbench.join_fields(fields, seam="line")
    assert "seam lines with a band of 8 px" in joined["messages"][0]
    with pytest.raises(starbench.ParameterError, match="seam"):
        starbench.join_fields(fields, seam="wide")
    # Offline without the stars at hand, the catalogue as the reference is refused with what
    # to do, never replaced by another reference.
    with pytest.raises(starbench.ProcessError, match="Choose another Reference"):
        starbench.match_fields(fields, reference="catalogue", cache=tmp_path / "empty",
                               online=False)


def test_without_gains_the_catalogue_is_not_asked(fields, tmp_path):
    grid = starbench.sky_grid(fields)
    for image in fields.values():
        starbench.apply(image, "sky_grid_reprojection", grid="given",
                        centre_ra=grid["centre_ra"], centre_dec=grid["centre_dec"],
                        scale=grid["scale"], rotation=grid["rotation"])
    catalogue = starbench.match_fields(fields, gains=False, reference="catalogue",
                                       cache=tmp_path / "empty", online=False)
    mean = starbench.match_fields(fields, gains=False, reference="mean")
    assert catalogue["solution"] == mean["solution"]
