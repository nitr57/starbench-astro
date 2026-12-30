# SPDX-License-Identifier: GPL-3.0-or-later

"""The star catalogue: stars of Gaia DR3 in a cone of the sky, brightest first.

    result = starbench.query_catalogue((83.82, -5.39), 1.0, limit=12)
    for star in result["stars"]:
        print(star["source_id"], star["ra"], star["dec"], star["g"])

Stars come from a local catalogue (local=, by default the downloaded catalogue that
download_catalogue fills and the program and the command line share) where it covers the cone
down to the limit, else from the cache (by default the cache folder of Starbench, which they
share too), else online over HTTPS: from the Gaia archive of ESA (gea.esac.esa.int), and when it
does not answer from the files of Gaia DR3 for bulk download that ESA publishes
(cdn.gea.esac.esa.int: 210 to 235 MB of stars and 13 to 77 MB of spectra a file, each for a region
of the sky, read once and kept in the cache in the catalogue's own form; more than 500 MB for one
request are not read), then from VizieR at the CDS (vizier.cds.unistra.fr) or one of its mirrors
in the USA, South Africa and India, which serve the same data. Sent are sky positions, the
radius, the magnitude limit, ranges of Gaia source_id, single source_id for spectra and the names
of files, with the user agent "Starbench/<version>"; with online=False nothing is sent. Requests go out one at a time; a
service that does not answer within a few seconds is left out for a while.

A transport sends the requests: a callable transport(url, body, content_type) that returns
(status, content_type, body), body as bytes; one that also takes the keyword arguments timeout
and time_limit gets the time limits of each request in seconds. One that takes the keyword
argument byte_range as well fetches parts of files: called as transport(url, None, None,
byte_range=(first, last), ...) it sends a GET with the header Range and returns (status,
content_type, body, file_size), file_size from the header Content-Range (None without one); the
files of Gaia DR3 are read only through such a transport. The default, urllib_transport, does
all of it with urllib, the system's certificates and proxy settings, and follows redirections
only within the same host.

The data are ESA/Gaia/DPAC's under CC BY-NC 3.0 IGO. Work that uses them should say: "This work
has made use of data from the European Space Agency (ESA) mission Gaia
(https://www.cosmos.esa.int/gaia), processed by the Gaia Data Processing and Analysis Consortium
(DPAC, https://www.cosmos.esa.int/web/gaia/dpac/consortium). Funding for the DPAC has been provided
by national institutions, in particular the institutions participating in the Gaia Multilateral
Agreement." The spectra are described by De Angeli et al. 2023 (A&A 674, A2) and Montegriffo et
al. 2023 (A&A 674, A3). Where VizieR served them, the CDS would appreciate: "This research has made
use of the VizieR catalogue access tool, CDS, Strasbourg, France (DOI: 10.26093/cds/vizier). The
original description of the VizieR service was published in A&AS 143, 23."
"""

import gzip
import os
import time
import urllib.error
import urllib.parse
import urllib.request

import numpy as np

from . import _engine

#: The wavelengths of the sampled spectra in nm: 336 to 1020 in steps of 2 (343 values).
SPECTRUM_WAVELENGTHS = np.arange(336.0, 1021.0, 2.0)

#: The longest urllib_transport waits for the connection and for each part of an answer, in
#: seconds, when the request gives no limit of its own.
REQUEST_TIMEOUT = 300


class _SameHostRedirects(urllib.request.HTTPRedirectHandler):
    """Follows a redirection only to the same scheme and host; another one ends as the HTTP error
    of the redirection."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        old = urllib.parse.urlsplit(req.full_url)
        new = urllib.parse.urlsplit(urllib.parse.urljoin(req.full_url, newurl))
        if (old.scheme, old.netloc) != (new.scheme, new.netloc):
            return None
        return super().redirect_request(req, fp, code, msg, headers, newurl)


_OPENER = urllib.request.build_opener(_SameHostRedirects)


def _read(response, deadline):
    """The body of a response, read in parts; TimeoutError once the deadline (a time.monotonic()
    value, or None) has passed. A body sent with gzip is decompressed."""
    parts = []
    while True:
        if deadline is not None and time.monotonic() > deadline:
            raise TimeoutError("the answer did not come within its time limit")
        part = response.read(1 << 16)
        if not part:
            break
        parts.append(part)
    body = b"".join(parts)
    if response.headers.get("Content-Encoding", "").lower() == "gzip":
        body = gzip.decompress(body)
    return body


def _read_part(response, deadline, most):
    """At most most bytes of a response; OSError for an answer longer than that (a server that
    ignored the range), TimeoutError as _read."""
    parts = []
    size = 0
    while True:
        if deadline is not None and time.monotonic() > deadline:
            raise TimeoutError("the answer did not come within its time limit")
        part = response.read(1 << 16)
        if not part:
            break
        size += len(part)
        if size > most:
            raise OSError("the server sent more than the part of the file asked for")
        parts.append(part)
    return b"".join(parts)


def _file_size(headers):
    """The length of the whole file from Content-Range ("bytes 0-99/1234"), or None."""
    value = headers.get("Content-Range", "")
    try:
        return int(value.rsplit("/", 1)[1])
    except (IndexError, ValueError):
        return None


def urllib_transport(url, body, content_type, timeout=None, time_limit=None, byte_range=None):
    """Sends a request with urllib: a POST of body to url. Returns (status, content_type, body);
    an HTTP error status is returned as an answer, a failure to reach the host raises. timeout is
    the longest wait in seconds for the connection and for each part of the answer
    (REQUEST_TIMEOUT when None), time_limit that for the whole answer (none when None); either
    raises TimeoutError. With byte_range=(first, last), a GET of those bytes of a file instead,
    which returns (status, content_type, body, file_size). With body None and no byte_range, a GET
    of url, as a cutout of an all-sky survey is asked for."""
    deadline = None if time_limit is None else time.monotonic() + time_limit
    wait = REQUEST_TIMEOUT if timeout is None else timeout
    if byte_range is not None:
        first, last = byte_range
        request = urllib.request.Request(
            url, method="GET",
            headers={"User-Agent": _engine._catalogue_user_agent(),
                     "Range": f"bytes={first}-{last}", "Accept-Encoding": "identity"})
        most = last - first + 1
        try:
            with _OPENER.open(request, timeout=wait) as response:
                return (response.status, response.headers.get("Content-Type", ""),
                        _read_part(response, deadline, most), _file_size(response.headers))
        except urllib.error.HTTPError as error:
            with error:
                return (error.code, error.headers.get("Content-Type", ""),
                        _read_part(error, deadline, most), None)
        except urllib.error.URLError as error:
            if isinstance(error.reason, TimeoutError):
                raise TimeoutError(str(error.reason)) from None
            raise
    if body is None:
        request = urllib.request.Request(
            url, method="GET",
            headers={"User-Agent": _engine._catalogue_user_agent(), "Accept-Encoding": "gzip"})
    else:
        request = urllib.request.Request(
            url, data=bytes(body), method="POST",
            headers={"User-Agent": _engine._catalogue_user_agent(), "Content-Type": content_type,
                     "Accept-Encoding": "gzip"})
    try:
        with _OPENER.open(request, timeout=wait) as response:
            return (response.status, response.headers.get("Content-Type", ""),
                    _read(response, deadline))
    except urllib.error.HTTPError as error:
        with error:
            if 300 <= error.code < 400:
                raise OSError(f"{url} redirects to another host, which is not followed") from None
            return error.code, error.headers.get("Content-Type", ""), _read(error, deadline)
    except urllib.error.URLError as error:
        # A connection that timed out comes wrapped.
        if isinstance(error.reason, TimeoutError):
            raise TimeoutError(str(error.reason)) from None
        raise


def _folder(path):
    return None if path is None else os.fspath(path)


def _local(path):
    return local_catalogue_folder() if path is None else os.fspath(path)


def local_catalogue_folder():
    """The folder of the downloaded catalogue (download_catalogue) that the program, the command
    line and Python share; a local catalogue that the cache's limit never trims."""
    return _engine._local_catalogue_folder()


def catalogue_cache_folder():
    """The cache folder of the star catalogue that the program, the command line and Python
    share."""
    return _engine._catalogue_cache_folder()


def query_catalogue(centre, radius, *, limit=12.0, count=0, epoch=None, spectra=False,
                    local=None, cache=None, online=True, transport=None, progress=None):
    """The stars of Gaia DR3 within radius degrees of centre (ra, dec), with G up to limit,
    brightest first; at most count of them (0: all).

    epoch (a Julian year, such as from approximate_pointing) brings the positions there with the
    proper motions; without it they are at 2016.0. spectra=True adds the sampled BP/RP spectra
    of the stars that have one (SPECTRUM_WAVELENGTHS, flux in W m^-2 nm^-1), fetched once and
    kept. local is the folder of a local catalogue (default: local_catalogue_folder()), cache
    the cache folder (default: catalogue_cache_folder()). online=False sends nothing; transport
    replaces urllib_transport. progress, if given, receives messages about the requests as str.

    Returns a dict: stars (a list of dicts with source_id, ra and dec at the epoch, ra_2016,
    dec_2016, parallax, pm_ra, pm_dec in mas/yr, g, bp, rp, has_spectrum, distance from the
    centre in degrees, flux and flux_error as numpy arrays or None), complete_through (the G
    down to which the list is complete, below limit where the archive gave fewer rows than the
    region holds), local_tiles, cached_tiles, fetched_tiles and requests.

    Raises CatalogueError when the stars cannot be had, with what to do; ValueError for
    arguments out of range.
    """
    if online and transport is None:
        transport = urllib_transport
    return _engine._query_catalogue(
        centre, radius, limit, count, epoch, spectra, _local(local), _folder(cache),
        transport if online else None, progress)


def build_local_catalogue(folder, centre, radius, limit, *, spectra=False, spectra_limit=15.0,
                          cache=None, transport=None, progress=None):
    """Fetches the stars of a cone down to G = limit into a local catalogue folder (made if
    needed), for use without a network, or extends one. Tiles the folder has down to the limit
    are kept, tiles of the cache are copied. spectra=True adds the sampled spectra of the stars
    down to spectra_limit. Returns a dict: tiles, fetched_tiles, kept_tiles, copied_tiles,
    spectra, requests, complete_through."""
    return _engine._build_local_catalogue(
        os.fspath(folder), centre, radius, limit, spectra, spectra_limit, _folder(cache),
        urllib_transport if transport is None else transport, progress)


def _download_arguments(whole_sky, centre, radius, limit, spectra, spectra_limit, most_spectra):
    if whole_sky == (centre is not None):
        raise ValueError("a download is of the whole sky (whole_sky=True) or of a region (centre "
                         "and radius)")
    return (whole_sky, centre, 0.0 if radius is None else radius, limit, spectra, spectra_limit,
            most_spectra)


def plan_catalogue_download(limit, *, whole_sky=False, centre=None, radius=None, spectra=False,
                            spectra_limit=15.0, most_spectra=20000, folder=None, cache=None):
    """What download_catalogue would take, before anything is sent: a dict with tiles (HEALPix
    tiles of order 6 in the region), stored_tiles (those the folder has down to limit or
    further), cached_tiles (those the cache has, which are copied), missing_tiles, requests,
    stars (about as many as the region has down to limit), missing_stars, missing_bytes (what
    they take on disk), folder_bytes (what the folder holds now), spectra, spectra_through,
    stored_spectra, missing_spectra, spectrum_requests, spectra_bytes, spectra_estimated
    (True while the region's stars are not stored, so that the spectra are estimated),
    spectrum_files and spectrum_file_bytes (about how many files of Gaia DR3 for bulk download,
    and how many bytes, the spectra come from first) and pause_seconds (the pauses between the
    requests at least). The counts of stars and bytes
    are estimates from a rough model of the sky's density; requests is the least number of
    requests: a request whose answer reaches the archive's limit of 50000 rows, in a field
    denser than estimated, is split and asked again, a single tile in parts."""
    return _engine._plan_catalogue_download(
        _local(folder),
        *_download_arguments(whole_sky, centre, radius, limit, spectra, spectra_limit,
                             most_spectra),
        _folder(cache) if cache is not None else catalogue_cache_folder())


def download_catalogue(limit, *, whole_sky=False, centre=None, radius=None, spectra=False,
                       spectra_limit=15.0, most_spectra=20000, folder=None, cache=None,
                       transport=None, progress=None, wait=None):
    """Downloads the stars of Gaia DR3 down to G = limit, of the whole sky (whole_sky=True,
    down to G = 16 at most) or of the region within radius degrees of centre (ra, dec), into
    folder (default: local_catalogue_folder()), for use without a network. The data stay on
    this computer for the user's own use (CC BY-NC 3.0 IGO).

    Tiles the folder has down to the limit or further are not asked for again, tiles that the
    cache has are copied, and every answer is stored when it arrives: after an interruption
    or a failure the same call asks only for the rest. Requests go out one at a time with a
    pause of a second after each answer; when no service of the chain could answer a request,
    for a fault of its own or in time, the download waits a minute and asks again, and after
    three such failures in a row it stops with CatalogueError. spectra=True (for a region only)
    adds the sampled spectra of the stars
    with one down to spectra_limit, at most most_spectra of them, the brightest. wait, if
    given, is called with the seconds of each pause in place of sleeping.

    Returns a dict: tiles, stored_tiles, copied_tiles, fetched_tiles, spectra, copied_spectra,
    requests, bytes (received), service_errors (requests sent again after no online service
    could answer) and complete_through (the G that every tile of the region reaches).
    Raises ValueError for a whole sky with spectra or fainter than G = 16, with the size."""
    return _engine._download_catalogue(
        _local(folder),
        *_download_arguments(whole_sky, centre, radius, limit, spectra, spectra_limit,
                             most_spectra),
        _folder(cache) if cache is not None else catalogue_cache_folder(),
        urllib_transport if transport is None else transport, progress, wait)


def catalogue_coverage(folder):
    """What a catalogue folder holds, as a dict: tiles (HEALPix tiles of the given order), area
    (square degrees), complete_through (the G every tile reaches), deepest, stars, spectra,
    bytes and order."""
    return _engine._catalogue_coverage(os.fspath(folder))


def clear_catalogue(folder=None):
    """Deletes the stars of a catalogue folder (by default the cache) and nothing else."""
    _engine._clear_catalogue(os.fspath(folder) if folder is not None else catalogue_cache_folder())


def solve(image, *, centre=None, scale=None, focal_length=None, pixel_size=None, radius=2.0,
          order=2, timeout=120.0, local=None, cache=None, online=True, transport=None,
          progress=None, apply=True, threads=0, blind="when_needed"):
    """Finds the astrometric solution of an image (plate solving) from its stars and those of
    Gaia DR3 around an approximate centre, and with apply=True puts it into the image's header
    keywords (write_world_coordinates), replacing an earlier one.

    The approximate centre (ra, dec) and the pixel scale (arcseconds per pixel) come from an
    earlier solution of the image, else from its header keywords (approximate_pointing; a scale
    from FOCALLEN and XPIXSZ is also tried times XBINNING), unless centre, scale, or focal_length
    (mm) with pixel_size (micrometres) are given.
    Without a scale, scales from 0.3 to 30 arcsec/pixel are tried. radius is how far from the
    centre the image may lie in degrees, order the order of the SIP distortion (2 to 5, 0 for
    none), timeout the most seconds the search may take (0 or None: no limit). The stars come as
    for query_catalogue (local, cache, online, transport); progress, if given, receives messages
    as str.

    blind says when Skyshot, a blind plate solver that runs as a separate program (the external
    tool "skyshot", with the folder of its index from set_skyshot_index or the environment
    variable STARBENCH_SKYSHOT_INDEX), finds the rough position from the stars alone, around
    which the image is then solved: "when_needed" (no centre, or no match around it), "always"
    (first) or "off". Without Skyshot it does nothing, and a solve without a centre fails.

    Returns a dict: solution (a WorldCoordinates), matches (a list of dicts with x, y and flux of
    the image's star, source_id, ra, dec and g of the catalogue's star, residual_pixels and
    residual_arcsec), rms_pixels, rms_arcsec, catalogue_depth (the G down to which the
    catalogue's stars were fitted: deeper than search_depth, which the search needed, where the
    local catalogue or the cache holds more), catalogue_source (where they came from, such as
    "the local catalogue"), order, pixel_scale, rotation, mirrored, centre, field_width and
    field_height (degrees), hint_offset (degrees between the centre given and the one found,
    None without a centre), hint_scale_ratio (found over given, None without a scale), epoch,
    detected_stars, fields_tried and blind_solver (the blind solver that gave the position, such
    as "Skyshot 0.1.0", or None).

    Raises PlateSolveError when no solution is found, with why (its status attribute says it in
    one word); ParameterError or ValueError for arguments out of range.
    """
    if online and transport is None:
        transport = urllib_transport
    return _engine._solve(
        image, centre, scale, focal_length, pixel_size, radius, order, timeout,
        _local(local), _folder(cache), transport if online else None, progress, apply, threads,
        blind)


def calibrate_colour(image, *, local=None, cache=None, online=True, transport=None,
                     progress=None, apply=True, threads=0, duo_narrowband=False, **parameters):
    """Calibrates the colours of a linear colour image with the stars of its field whose spectra
    Gaia DR3 has: the process spectrophotometric_colour_calibration (SPCC), whose parameters
    are given as keyword arguments (starbench.process("spectrophotometric_colour_calibration")
    lists them; factors must stay "fit"). With colour_index_stars=True (the default) stars
    without a spectrum take part too, as black bodies of the temperature their colour BP - RP
    gives, corrected by the relation the stars with a spectrum show where there are enough.

    With duo_narrowband=True, supply the parameters of duo_narrowband_calibration instead.
    The fit uses only stars with spectra, with a fixed slope and an H-alpha and O III line
    reference. The largest factor is 1. Replay with starbench.duo_narrowband_calibration.
    To assume equal gains without a catalogue, call that process with factors="response".

    The image needs an astrometric solution in its header keywords (solve, or
    solve_first=True, which solves it from the header's hint and writes the solution). The
    stars come as for query_catalogue (local, cache, online, transport); progress, if given,
    receives messages as str. With apply=True the factors are applied to the image in place,
    as starbench.spectrophotometric_colour_calibration(image, **result["parameters"]) does
    without a catalogue; apply=False only fits. Applied, the broadband calibration
    is also recorded in the image's header keywords: the white reference and the curves
    (CALWHITE, CALSENS, CALFRONT, CALGLASS, CALRED, CALGREEN and CALBLUE). A flux calibration in
    the header no longer holds: it is removed, with a UserWarning.

    Returns a dict: factors (red, green, blue; green is 1 unless normalisation="largest"),
    factor_errors (relative, to green), parameters (the process's parameters with
    factors="given" and the factors: they repeat the calibration bit for bit without the
    catalogue), stars_used, stars_rejected, spectrum_stars (catalogue stars with a spectrum in
    the image), colour_index_stars (those without, taken through their colour index),
    spectrum_stars_used and colour_index_stars_used (of stars_used), colour_index_as
    ("field_relation", "black_body", or None without such stars), colour_index_uncertainty (the
    standard deviation given to their expected colours, natural logarithms of red/green and
    blue/green), unreliable_colour_index (stars left out whose BP and RP disagree with G),
    field_stars, catalogue_stars, magnitude_limit, scatter (of the stars around the fitted
    lines of red/green and blue/green, in natural logarithms, about a fraction), slopes,
    white_colour (the expected log colours of the white point), warnings, summary (sentences),
    solved (whether the image was solved first) and stars (a list of dicts with source_id, g,
    x, y, bp_rp (or None), expected_from ("spectrum", "black_body", "field_relation", or None),
    left_out (why, or None), expected_colour and measured_colour (natural logarithms of
    red/green and blue/green, or None) and used).

    Raises ProcessError with what to do when the calibration refuses (no solution, not three
    channels, too few stars, a catalogue that cannot give the field, a curve that is gone, the
    fit's own refusals); ParameterError for parameters that are not allowed.
    """
    if online and transport is None:
        transport = urllib_transport
    return _engine._calibrate_colour(
        image, parameters, _local(local), _folder(cache), transport if online else None,
        progress, apply, threads, duo_narrowband)


def calibrate_flux(image, *, local=None, cache=None, online=True, transport=None,
                   progress=None, apply=True, threads=0, **parameters):
    """Measures how much light one unit of the samples of a linear, plate-solved image stands for
    in each channel, from the stars of its field whose spectra Gaia DR3 has: the process
    flux_calibration, whose parameters are given as keyword arguments
    (starbench.process("flux_calibration") lists them; measurement must stay "fit"). The camera
    is described as for calibrate_colour; an image of one channel has its own filter (filter, or
    line_centre and line_width with filters="narrowband").

    The image needs an astrometric solution (solve, or solve_first=True). The stars come as for
    query_catalogue (local, cache, online, transport); progress, if given, receives messages as
    str. With apply=True the zero points are written into the image's header keywords (PHOTZP,
    or PHOTZP_R, PHOTZP_G and PHOTZP_B, with PHOTSYS, FLUXCAL, FLUXCAT, FLUXPSCL and the others),
    and with sample_scale="scale" the samples become janskys per square arcsecond; apply=False only
    measures.

    Returns a dict, one value per channel where it is a tuple: zero_points (AB magnitudes of a
    star whose samples sum to 1: m = zero point - 2.5 log10(sum)), zero_point_errors
    (magnitudes), factors (janskys of a sum of 1, 3631 * 10^(-0.4 zero point)), factor_errors
    (relative), pivot_wavelengths (nm), passbands, pixel_scale (arcseconds), slopes (of the
    measured over the expected light in logarithms, 1 for a linear image; None where the stars
    span too little), scatter (relative), aperture_corrections, sky_brightness (mag/arcsec^2 of
    the image's median, None where the background was taken off), parameters (the process's
    parameters with measurement="given" and the scale in measured_scale: they record it again
    without the catalogue), stars_used, stars_rejected, spectrum_stars, colour_index_stars,
    spectrum_stars_used, colour_index_stars_used, field_stars, catalogue_stars,
    magnitude_limit, warnings, summary, solved and stars (a list of dicts with source_id, g, x,
    y, bp_rp, expected_from, expected and measured (janskys per channel, or None), left_out (why,
    or None) and used).

    Raises ProcessError with what to do when the calibration refuses (no solution, a stretched
    image, too few stars, a factor too uncertain, a catalogue that cannot give the field, a
    curve that is gone); ParameterError for parameters that are not allowed.
    """
    if online and transport is None:
        transport = urllib_transport
    return _engine._calibrate_flux(
        image, parameters, _local(local), _folder(cache), transport if online else None,
        progress, apply, threads)


def remove_gradient_by_reference(image, reference, *, cache=None, online=True, transport=None,
                                 apply=True, threads=0, progress=None, **parameters):
    """Removes the gradients of a plate-solved linear image by comparing it with a reference of
    the same sky, with the process reference_gradient_removal: both are brought together through
    their astrometric solutions, the reference is scaled to the image by the structures both
    show, and the smooth surface in which they differ is subtracted, so that large faint nebulae
    the reference shows stay. The image needs an astrometric solution.

    reference is a starbench.Image (or an array-like) with an astrometric solution in its header,
    of any size; or the name of a survey, "halpha_survey" for the H-alpha all-sky map of
    Finkbeiner (2003), for an H-alpha image of one channel whose longer side spans at least 3.2
    degrees (32 where only WHAM covers the field). The survey's cutout for the image's field comes
    from the cache of the star catalogue (cache, by default catalogue_cache_folder()) or from
    hips2fits at the CDS in Strasbourg, through transport (as for query_catalogue; online=False
    asks nothing): the request sends the field's centre, size and orientation, with the name and
    version of Starbench, nothing else.

    The other parameters of the process are given as keyword arguments (reference_channel,
    gradient_scale, reference_gradient, vignetting, result, reference_scale, given_scales,
    tolerance); those not given keep their defaults. The image is corrected in place (apply=False
    only fits). Returns a dict: parameters (those of the process with model="given" and the
    fitted model: starbench.reference_gradient_removal(image, **parameters) repeats the result
    bit for bit without the reference, the network and the cache), messages (the coverage, the
    ratio of the fields, what was asked of the survey and what it resolves, and per channel the
    scale, the level, the largest correction and how well the two agree before and after it)
    and cautions. Raises ProcessError where the images do not overlap, show different skies, the
    structures do not fix the scale, the survey is no reference for the image or the field, or
    its cutout is neither in the cache nor online; ParameterError for parameters that are not
    allowed. threads and progress work as for processes.
    """
    if isinstance(reference, str):
        if online and transport is None:
            transport = urllib_transport
        return _engine._remove_gradient_by_survey(
            image, reference, parameters, _folder(cache), transport if online else None,
            progress, apply, threads)
    if cache is not None or transport is not None or not online:
        raise TypeError("cache, online and transport are for a survey as the reference")
    return _engine._remove_gradient_by_reference(
        image, reference, apply=apply, threads=threads, progress=progress, **parameters)


def read_flux_scale(image):
    """The flux calibration an image's header holds, or None: a dict with zero_points,
    zero_point_errors, factors (janskys of a sum of samples of 1), pivot_wavelengths (nm) and
    passbands per channel, pixel_scale (arcseconds; the solution's where the image has one,
    with the zero points moved to it after a resample), catalogue and samples_scaled (whether
    the samples are janskys per square arcsecond). The surface brightness of a sample value v
    is zero point - 2.5 log10(v / pixel_scale^2) mag/arcsec^2."""
    return _engine._read_flux_scale(image)


def match_fields(fields, *, gains=True, background="plane", reference=None, local=None,
                 cache=None, online=True, transport=None, threads=0, progress=None):
    """Brings fields that lie on one sky grid to one brightness and background, as the process
    field_match does: fields is a dict of names and Images (or a list). All fields are solved
    together from their overlaps: per channel a gain from the stars measured in both fields
    (held at 1 where they do not pin it to 2 %, or with gains=False), then per field a
    background, "constant", "plane" or "curved" (a plane and a gentle second-degree bend), from
    the differences in small cells; a slope no overlap shows stays 0.

    reference names the field that keeps its values (None: the one with the most overlaps;
    "mean": none, the corrections are 0 on average; "catalogue": the stars of the star catalogue
    with a spectrum tie every field's gain, so that fields no overlap ties share one brightness,
    the mean gain stays 1 and the backgrounds are 0 on average). With "catalogue" the stars come
    as for query_catalogue (local, cache, online, transport); a field the catalogue cannot
    measure (no stars at hand, a narrowband filter in its header, fewer than 10 stars with a
    spectrum measured) raises ProcessError with what to do, and the fields are not matched
    another way. With gains=False no gain is measured and the catalogue is not asked: "catalogue"
    then gives what "mean" gives.

    Returns a dict: fields (the corrected Images by name; the given ones stay as they are), gains
    (per field a list per channel), backgrounds (per field and channel the terms b0 + b1 u + b2 w
    + b3 u^2 + b4 u w + b5 w^2, u and w from -1 to 1 across its box), solution (the text that
    field_match takes as given_solution, to correct a field again without the others), messages
    (the report: gains with their errors and stars, backgrounds, what was held, every overlap's
    step in units of the noise before and after) and warnings. Raises ProcessError for fewer than
    two fields, fields not on one grid, of different numbers of channels or taking the same box.
    Releases the GIL; progress and Ctrl-C work as for processes. Join the corrected fields with
    join_fields.
    """
    anchors = None
    if reference == "catalogue" and not gains:
        reference = "mean"
    if reference == "catalogue":
        if online and transport is None:
            transport = urllib_transport
        anchors = _engine._catalogue_anchors(fields, _local(local), _folder(cache),
                                             transport if online else None, threads)
    return _engine._match_fields(fields, gains=gains, background=background,
                                 reference=reference, anchors=anchors, threads=threads,
                                 progress=progress)
