# SPDX-License-Identifier: GPL-3.0-or-later

"""The object catalogue of Annotation: the galaxies, nebulae, clusters and named stars that the
process annotate marks in a plate-solved picture.

    starbench.download_object_catalogue()          # once, about 4.5 MB
    picture = starbench.load_image("m42.xisf")     # with an astrometric solution
    annotated = starbench.annotate(picture, labels="few")

Starbench does not ship the catalogue. download_object_catalogue fetches it on request, once,
into a folder that the program and the command line share (object_catalogue_folder()); nothing
is fetched otherwise, and nothing about the user or the picture is sent. Each file is pinned to a
release by its address, length and SHA-256, and a file that differs is refused:

- NGC.csv (3.9 MB) and addendum.csv (17 kB) of OpenNGC, release v20260501, by Mattia Verga, from
  raw.githubusercontent.com (https://github.com/mattiaverga/OpenNGC), under CC BY-SA 4.0;
- IAU-CSN.txt (72 kB), the IAU Catalog of Star Names of 2022-04-04, from www.pas.rochester.edu;
  the names are free to use, the file is released under Creative Commons Attribution;
- ybsc5.gz (0.6 MB), the Bright Star Catalogue, 5th Revised Ed. (Hoffleit and Warren, 1991), from
  vizier.cfa.harvard.edu (VizieR V/50/catalog.gz) over HTTPS. No licence is stated.

On a computer without network, install_object_catalogue_files copies the same files, got by
other means, into the folder; each is recognised by its checksum. object_catalogue_files says
which files the folder holds.

Further catalogues are optional sets, fetched one by one in the same way and only when asked for
(object_catalogue_sets lists them with their files, sources and licences; none of their ReadMes
states a licence): Sharpless's H II regions, Lynds's bright and dark nebulae, Barnard's dark
nebulae, van den Bergh's reflection nebulae, Arp's peculiar galaxies, Hickson's compact groups,
the Uppsala General Catalogue of galaxies, Abell's clusters of galaxies and the Strasbourg-ESO
planetary nebulae, as tables of VizieR from vizier.cfa.harvard.edu with their ReadMe; the
boundaries of the constellations (VizieR VI/49) for the borders and names that annotate draws
with constellation_borders=True or constellation_names=True; and the figure lines of the
constellations (constellation_lines, 36 kB) for the lines that annotate draws with
constellation_lines=True and in the style chart: the lines of the IAU's constellation charts,
made with Sky & Telescope (CC BY 4.0), in the file constellations.lines.json of d3-celestial by
Olaf Frohn, release v0.7.32, with its data readme and its licence (BSD-3-Clause), from
raw.githubusercontent.com (https://github.com/ofrohn/d3-celestial). Without them annotate draws
the picture without the lines and says so:

    starbench.download_object_catalogue(sets=["sharpless", "constellations"])
    annotated = starbench.annotate(picture, catalogues="sharpless", constellation_borders=True)

annotate reads the catalogue when its parameter objects is empty. field_objects gives the
objects of a picture's field as the text of that parameter, so that the result can be drawn
again without the catalogue: annotate(picture, objects=field_objects(picture)); the same for
the boundaries with field_constellations and the parameter constellations, and for the figure
lines with field_constellation_lines and the parameter figures. A picture
published with the annotation should carry the credit line (object_catalogue_credit()), which
annotate draws under the caption unless credit_line=False.
"""

import os

from . import _engine
from ._catalogue import urllib_transport


def object_catalogue_folder():
    """The folder of the object catalogue that the program, the command line and Python share,
    next to the cache of the star catalogue; the environment variable STARBENCH_OBJECT_CATALOGUE
    names another."""
    return _engine._object_catalogue_folder()


def _objects_folder(folder):
    return object_catalogue_folder() if folder is None else os.fspath(folder)


def object_catalogue_files(folder=None):
    """The files of the object catalogue: a list of dicts with name, title, url, bytes, sha256,
    licence, credit and present (whether the folder holds the file, unchanged)."""
    return _engine._object_catalogue_files(_objects_folder(folder))


def object_catalogue_sets(folder=None):
    """The optional sets of the object catalogue: a list of dicts with identifier (for
    download_object_catalogue's sets and annotate's catalogues), title, source, credit, objects
    (False for the boundaries and the figure lines of the constellations), files (as
    object_catalogue_files gives
    them) and present (whether the folder holds all of them, unchanged)."""
    return _engine._object_catalogue_sets(_objects_folder(folder))


def download_object_catalogue(*, folder=None, transport=None, progress=None, sets=None):
    """Fetches the files of the object catalogue that the folder (default:
    object_catalogue_folder()) lacks, from the addresses the module's description names, and
    keeps each whose length and SHA-256 are those of the pinned release; with sets, a list of
    identifiers of object_catalogue_sets, the files of those sets instead. A file that differs
    is refused and not kept: CatalogueError says which and how. transport is as for
    query_catalogue and must fetch parts of files (the default urllib_transport does); progress,
    if given, receives a line per file as str."""
    _engine._download_object_catalogue(
        _objects_folder(folder), urllib_transport if transport is None else transport, progress,
        [] if sets is None else [str(s) for s in sets])


def install_object_catalogue_files(files, *, folder=None):
    """Copies files of the object catalogue or its optional sets got by other means into the
    folder (default: object_catalogue_folder()), each recognised by its SHA-256 whatever its
    name. Returns the names of the catalogue files installed. CatalogueError for a file that is
    none of them."""
    return _engine._install_object_catalogue_files(
        _objects_folder(folder), [os.fspath(f) for f in files])


def field_objects(image, *, folder=None, catalogues=""):
    """The objects of the catalogue, with those of the optional sets that catalogues names (as
    annotate's parameter, such as "sharpless, ldn"), in the field of an image with an
    astrometric solution, and a margin around it, as the text of the parameter objects of
    annotate. ValueError for an image without a solution, CatalogueError when the catalogue or a
    set is not installed or a name is no set."""
    return _engine._field_objects(image, _objects_folder(folder), str(catalogues))


def field_constellations(image, *, folder=None):
    """The boundaries of the constellations about the field of an image with an astrometric
    solution, as the text of the parameter constellations of annotate. ValueError for an image
    without a solution, CatalogueError when the boundaries are not installed."""
    return _engine._field_constellations(image, _objects_folder(folder))


def field_constellation_lines(image, *, folder=None):
    """The figure lines of the constellations that pass through the field of an image with an
    astrometric solution, as the text of the parameter figures of annotate: a row per line, the
    constellation's abbreviation and the stars it joins (right ascension in hours, declination in
    degrees, J2000). ValueError for an image without a solution, CatalogueError when the figure
    lines are not installed."""
    return _engine._field_constellation_lines(image, _objects_folder(folder))


def object_catalogue_credit(catalogues=""):
    """The credit line for a picture annotated with the catalogue and the optional sets that
    catalogues names."""
    return _engine._object_catalogue_credit(str(catalogues))
