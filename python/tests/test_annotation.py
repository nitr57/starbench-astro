# SPDX-License-Identifier: GPL-3.0-or-later

"""Annotation from Python, without a network: the files of the object catalogue and their
checksums, a download through a transport of the test that is refused, files given by hand,
the objects of a field, and the process annotate with objects it is given."""

import numpy as np
import pytest

import starbench
from support import make_image

CENTRE = (150.0, 20.0)


def solved_image(width=400, height=300):
    image = starbench.Image(np.full((3, height, width), 0.2, dtype=np.float32))
    wcs = starbench.WorldCoordinates.from_pointing(CENTRE, width, height, 3.0)
    starbench.write_world_coordinates(image, wcs)
    return image


def test_the_catalogue_files_are_pinned(tmp_path):
    files = starbench.object_catalogue_files(tmp_path)
    assert [f["name"] for f in files] == ["NGC.csv", "addendum.csv", "IAU-CSN.txt", "ybsc5.gz"]
    for f in files:
        assert len(f["sha256"]) == 64
        assert f["bytes"] > 0
        assert f["licence"] and f["url"].startswith("https://")
        assert not f["present"]
    bright = files[-1]
    assert bright["url"] == "https://vizier.cfa.harvard.edu/ftp/cats/V/50/catalog.gz"
    assert bright["bytes"] == 573921
    assert bright["sha256"] == "3dc44b1e90be8fbe5bcc7656032560f51275f985c7e3f783c9028e1838ec7bed"
    assert "OpenNGC" in starbench.object_catalogue_credit()


def test_a_download_that_differs_is_refused(tmp_path):
    asked = []

    def transport(url, body, content_type, byte_range=None):
        asked.append((url, byte_range))
        first, last = byte_range
        # The right length, the wrong bytes.
        return 206, "application/octet-stream", b"x" * (last - first + 1), None

    lines = []
    with pytest.raises(starbench.CatalogueError, match="NGC.csv.*not kept"):
        starbench.download_object_catalogue(folder=tmp_path, transport=transport,
                                            progress=lines.append)
    assert asked and asked[0][0].endswith("NGC.csv")
    assert lines and "NGC.csv" in lines[0]
    assert not (tmp_path / "NGC.csv").exists()

    def missing(url, body, content_type, byte_range=None):
        return 404, "text/plain", b"not found", None

    with pytest.raises(starbench.CatalogueError, match="HTTP 404"):
        starbench.download_object_catalogue(folder=tmp_path, transport=missing)


def test_files_given_by_hand_must_be_the_catalogues(tmp_path):
    other = tmp_path / "other.csv"
    other.write_text("Name;Type\n")
    with pytest.raises(starbench.CatalogueError, match="none of the files"):
        starbench.install_object_catalogue_files([other], folder=tmp_path / "objects")


def test_the_objects_of_a_field_need_a_solution_and_the_catalogue(tmp_path):
    with pytest.raises(ValueError):
        starbench.field_objects(starbench.Image(make_image()), folder=tmp_path)
    with pytest.raises(starbench.CatalogueError, match="starbench-cli objects download"):
        starbench.field_objects(solved_image(), folder=tmp_path)


def test_annotate_draws_the_objects_it_is_given():
    image = solved_image()
    before = image.samples.copy()
    objects = f"galaxy | NGC 1 | | Invented | {CENTRE[0]} | {CENTRE[1]} | 2 | 1 | 30 | 9 |\n"
    starbench.apply(image, "annotate", objects=objects)
    assert image.samples.shape == before.shape
    assert not np.array_equal(image.samples, before)
    assert starbench.read_world_coordinates(image) is not None

    # Without a solution: nothing is drawn.
    unsolved = starbench.Image(make_image())
    samples = unsolved.samples.copy()
    starbench.apply(unsolved, "annotate", objects=objects)
    assert np.array_equal(unsolved.samples, samples)

    with pytest.raises(ValueError, match="Line 1"):
        starbench.apply(solved_image(), "annotate", objects="comet | X | | | 1 | 1 | | | | |\n")


def test_further_catalogues_are_sets_fetched_one_by_one(tmp_path):
    sets = starbench.object_catalogue_sets(tmp_path)
    identifiers = [s["identifier"] for s in sets]
    assert "sharpless" in identifiers and "constellations" in identifiers
    for s in sets:
        assert s["files"][0]["name"].endswith(".ReadMe")
        assert not s["present"]
        assert s["credit"]
    assert [s["objects"] for s in sets if s["identifier"] == "constellations"] == [False]
    lines = [s for s in sets if s["identifier"] == "constellation_lines"]
    assert len(lines) == 1 and not lines[0]["objects"]
    assert lines[0]["files"][-1]["name"] == "d3-celestial.constellations.lines.json"
    assert "raw.githubusercontent.com" in lines[0]["files"][-1]["url"]

    asked = []

    def missing(url, body, content_type, byte_range=None):
        asked.append(url)
        return 404, "text/plain", b"not found", None

    # Only the set's files are asked for.
    with pytest.raises(starbench.CatalogueError, match="HTTP 404"):
        starbench.download_object_catalogue(folder=tmp_path, transport=missing,
                                            sets=["sharpless"])
    assert asked and asked[0].endswith("VII/20/ReadMe")
    with pytest.raises(ValueError, match="pgc"):
        starbench.download_object_catalogue(folder=tmp_path, transport=missing, sets=["pgc"])

    with pytest.raises(starbench.CatalogueError, match="sharpless"):
        starbench.field_objects(solved_image(), folder=tmp_path, catalogues="sharpless, pgc")
    with pytest.raises(starbench.CatalogueError):
        starbench.field_constellations(solved_image(), folder=tmp_path)
    with pytest.raises(starbench.CatalogueError, match="constellation_lines"):
        starbench.field_constellation_lines(solved_image(), folder=tmp_path)
    assert "Sharpless" in starbench.object_catalogue_credit("sharpless")
    assert "Sharpless" not in starbench.object_catalogue_credit()


def test_annotate_draws_borders_from_the_boundaries_it_is_given():
    # A field of about seven degrees, with a border through it at the equinox of B1875 (which
    # moves it by less than two degrees).
    image = starbench.Image(np.full((3, 300, 400), 0.2, dtype=np.float32))
    starbench.write_world_coordinates(
        image, starbench.WorldCoordinates.from_pointing(CENTRE, 400, 300, 60.0))
    plain = image.copy()
    ra = CENTRE[0] / 15.0
    boundaries = (f"LEO {ra - 1} -10, {ra - 1} 30, {ra} 30, {ra} -10\n"
                  f"SEX {ra} -10, {ra} 30, {ra + 1} 30, {ra + 1} -10\n")
    starbench.apply(image, "annotate", constellations=boundaries, constellation_borders=True,
                    grid=False)
    starbench.apply(plain, "annotate", constellations=boundaries, grid=False)
    assert not np.array_equal(image.samples, plain.samples)
    with pytest.raises(ValueError):
        starbench.apply(solved_image(), "annotate", constellations="LEO 1 2")


def test_annotate_draws_the_figure_lines_it_is_given():
    # An invented line through the field: drawn where asked, kept in the parameter figures.
    image = solved_image()
    plain = image.copy()
    ra = CENTRE[0] / 15.0
    figures = f"Leo {ra - 0.01} {CENTRE[1] - 0.1}, {ra + 0.01} {CENTRE[1] + 0.1}\n"
    starbench.apply(image, "annotate", figures=figures, constellation_lines=True, grid=False)
    starbench.apply(plain, "annotate", figures=figures, grid=False)
    assert not np.array_equal(image.samples, plain.samples)
    with pytest.raises(ValueError):
        starbench.apply(solved_image(), "annotate", figures="Leo 1 2")
