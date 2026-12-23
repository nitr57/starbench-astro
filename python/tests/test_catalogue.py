# SPDX-License-Identifier: GPL-3.0-or-later

"""World coordinates and the star catalogue from Python, without a network: the solution in the
header keywords, the pointing of acquisition keywords, queries whose requests go to the fake curl
program of the C++ tests (which answers like the Gaia archive from a made-up sky), the cache, a
local catalogue, a download with its plan, failures and cancellation of the transport, and
urllib_transport against an HTTP server of the test on this computer."""

import gzip
import http.server
import math
import os
import pathlib
import subprocess
import sys
import threading
import time

import numpy as np
import pytest

import starbench
from support import built_formats, make_image, run_cli

FAKE_CURL = os.environ.get("STARBENCH_TEST_FAKE_CURL")
needs_fake_curl = pytest.mark.skipif(not FAKE_CURL, reason="STARBENCH_TEST_FAKE_CURL is not set")

ORION = (83.8, -5.4)


def fake_curl_transport(tmp_path, log=None):
    """A transport that has the fake curl answer each request; log collects the requests."""
    def transport(url, body, content_type):
        if log is not None:
            log.append((url, bytes(body), content_type))
        output = tmp_path / f"answer-{len(log or ())}"
        result = subprocess.run(
            [FAKE_CURL, "--data-raw", body.decode("ascii"), "--output", str(output),
             "--write-out", "%{http_code} %{content_type}", url],
            capture_output=True, text=True, check=True)
        status, _, content = result.stdout.partition(" ")
        return int(status), content, output.read_bytes()
    return transport


# --- World coordinates --------------------------------------------------------------------------


def test_world_coordinates_map_pixels_to_the_sky_and_back():
    wcs = starbench.WorldCoordinates.from_pointing(ORION, 4000, 3000, 1.5, rotation=30.0,
                                                   mirrored=True)
    assert wcs.pixel_scale == pytest.approx(1.5)
    assert wcs.rotation == pytest.approx(30.0)
    assert wcs.mirrored
    assert wcs.field_centre(4000, 3000) == pytest.approx(ORION)
    assert wcs.field_radius(4000, 3000) == pytest.approx(
        math.degrees(math.atan(math.radians(math.hypot(2000, 1500) * 1.5 / 3600))))
    for x, y in [(0.5, 0.5), (3999.5, 10.0), (1234.0, 2345.0)]:
        ra, dec = wcs.pixel_to_sky(x, y)
        assert wcs.sky_to_pixel(ra, dec) == pytest.approx((x, y), abs=1e-7)
    assert wcs.sky_to_pixel(ORION[0] + 180.0, -ORION[1]) is None

    distorted = starbench.WorldCoordinates(ORION, (100.0, 80.0), (-1e-4, 0.0, 0.0, 1e-4),
                                           a={(2, 0): 1e-6, (0, 2): -2e-6}, b={(1, 1): 3e-6})
    assert distorted.a == {(2, 0): 1e-6, (0, 2): -2e-6}
    assert distorted.b == {(1, 1): 3e-6}
    assert distorted.ap == {}
    assert distorted.reference_pixel == (100.0, 80.0)
    assert distorted.sky_to_pixel(*distorted.pixel_to_sky(900.0, 700.0)) == pytest.approx(
        (900.0, 700.0), abs=1e-7)
    with pytest.raises(ValueError):
        starbench.WorldCoordinates(ORION, (0, 0), (0.0, 0.0, 0.0, 0.0))
    with pytest.raises(ValueError):
        starbench.WorldCoordinates((10.0, 95.0), (0, 0), (1e-4, 0.0, 0.0, 1e-4))


@pytest.mark.parametrize("extension", [".fits", ".xisf"])
def test_world_coordinates_travel_in_the_header(tmp_path, extension):
    if extension.lstrip(".") not in built_formats():
        pytest.skip(f"no {extension} in this build")
    image = starbench.Image(make_image())
    assert starbench.read_world_coordinates(image) is None
    wcs = starbench.WorldCoordinates(ORION, (26.0, 18.0), (-2e-4, 1e-5, 1e-5, 2e-4),
                                     a={(2, 0): 1e-6}, b={(0, 2): 2e-6})
    starbench.write_world_coordinates(image, wcs)
    names = [keyword.name for keyword in image.keywords]
    assert "CTYPE1" in names and "A_2_0" in names
    assert dict((k.name, k.value) for k in image.keywords)["CRPIX1"] == 26.5
    assert starbench.read_world_coordinates(image) == wcs
    path = tmp_path / f"solved{extension}"
    starbench.save_image(image, path)
    assert starbench.read_world_coordinates(starbench.load_image(path)) == wcs
    starbench.remove_world_coordinates(image)
    assert starbench.read_world_coordinates(image) is None

    image.keywords = [("CTYPE1", "RA---TPV"), ("CTYPE2", "DEC--TPV"), ("CRVAL1", 1.0),
                      ("CRVAL2", 2.0), ("CRPIX1", 1.0), ("CRPIX2", 1.0), ("CD1_1", 1e-4),
                      ("CD2_2", 1e-4)]
    with pytest.raises(ValueError, match="projection TPV"):
        starbench.read_world_coordinates(image)


def test_the_pointing_of_acquisition_keywords():
    image = starbench.Image(make_image())
    image.keywords = [("OBJCTRA", "05 35 17.30"), ("OBJCTDEC", "-05 23 28.0"),
                      ("FOCALLEN", 530.0), ("XPIXSZ", 3.76), ("XBINNING", 1),
                      ("DATE-OBS", "2016-01-01T12:00:00")]
    pointing = starbench.approximate_pointing(image)
    assert pointing["centre"] == pytest.approx((83.82208333, -5.39111111))
    assert pointing["centre_keywords"] == "OBJCTRA/OBJCTDEC"
    assert pointing["pixel_scale"] == pytest.approx(206.264806247 * 3.76 / 530.0)
    assert pointing["epoch"] == 2016.0
    assert pointing["binning"] == 1.0
    image.keywords = []
    assert starbench.approximate_pointing(image)["centre"] is None
    assert starbench.parse_sexagesimal("-00:30:00") == -0.5
    assert starbench.parse_sexagesimal("north") is None


# --- The catalogue ------------------------------------------------------------------------------


@needs_fake_curl
def test_a_query_and_the_cache(tmp_path):
    log = []
    cache = tmp_path / "cache"
    messages = []
    result = starbench.query_catalogue(ORION, 0.5, limit=12, cache=cache,
                                       transport=fake_curl_transport(tmp_path, log),
                                       progress=messages.append)
    stars = result["stars"]
    assert stars
    assert result["complete_through"] == 12.0
    assert result["fetched_tiles"] > 0 and result["requests"] == len(log)
    assert any("The stars come from the Gaia archive of ESA (gea.esac.esa.int)" in message
               for message in messages)
    magnitudes = [star["g"] for star in stars]
    assert magnitudes == sorted(magnitudes)
    assert all(star["distance"] <= 0.5 for star in stars)
    assert all(star["g"] <= 12.0 for star in stars)
    assert all(star["flux"] is None for star in stars)
    # Only the position, radius and limit go out, as source_id ranges, with the user agent.
    url, body, content_type = log[0]
    assert url == "https://gea.esac.esa.int/tap-server/tap/sync"
    assert content_type == "application/x-www-form-urlencoded"
    assert b"source_id%20BETWEEN" in body and b"phot_g_mean_mag%20%3C%3D%2012" in body

    # Again from the cache, also without a transport.
    again = starbench.query_catalogue(ORION, 0.5, limit=12, cache=cache, online=False)
    assert again["requests"] == 0 and again["cached_tiles"] == result["fetched_tiles"]
    assert [star["source_id"] for star in again["stars"]] == [s["source_id"] for s in stars]
    brightest = starbench.query_catalogue(ORION, 0.5, limit=12, count=3, cache=cache,
                                          online=False)
    assert [s["source_id"] for s in brightest["stars"]] == [s["source_id"] for s in stars[:3]]

    # At an epoch the positions move with the proper motions (and the cone needs a wider margin
    # of tiles, which may take requests).
    later = starbench.query_catalogue(ORION, 0.5, limit=12, epoch=2036.0, cache=cache,
                                      transport=fake_curl_transport(tmp_path, log))
    moved = [s for s in later["stars"] if s["pm_ra"] is not None and abs(s["pm_ra"]) > 50]
    assert moved
    assert all((s["ra"], s["dec"]) != (s["ra_2016"], s["dec_2016"]) for s in moved)

    # Spectra: 343 samples, fetched once.
    with_spectra = starbench.query_catalogue(ORION, 0.5, limit=12, spectra=True, cache=cache,
                                             transport=fake_curl_transport(tmp_path, log))
    for star in with_spectra["stars"]:
        assert (star["flux"] is not None) == star["has_spectrum"]
        if star["flux"] is not None:
            assert star["flux"].shape == (343,) and star["flux"].dtype == np.float32
            assert star["flux_error"].shape == (343,)
    assert len(starbench.SPECTRUM_WAVELENGTHS) == 343
    assert starbench.SPECTRUM_WAVELENGTHS[[0, -1]].tolist() == [336.0, 1020.0]
    requests = len(log)
    starbench.query_catalogue(ORION, 0.5, limit=12, spectra=True, cache=cache,
                              transport=fake_curl_transport(tmp_path, log))
    assert len(log) == requests

    starbench.clear_catalogue(cache)
    assert starbench.catalogue_coverage(cache)["tiles"] == 0
    with pytest.raises(starbench.CatalogueError, match="online queries are off"):
        starbench.query_catalogue(ORION, 0.5, limit=12, cache=cache, online=False)


@needs_fake_curl
def test_a_local_catalogue(tmp_path):
    local = tmp_path / "local"
    report = starbench.build_local_catalogue(local, ORION, 1.0, 11.0, spectra=True,
                                             cache=tmp_path / "cache",
                                             transport=fake_curl_transport(tmp_path))
    assert report["tiles"] == report["fetched_tiles"] > 0
    assert report["complete_through"] == 11.0
    coverage = starbench.catalogue_coverage(local)
    assert coverage["tiles"] == report["tiles"]
    assert coverage["complete_through"] == 11.0
    assert coverage["order"] == 6
    assert coverage["spectra"] == report["spectra"] > 0
    result = starbench.query_catalogue(ORION, 0.8, limit=10.5, spectra=True, local=local,
                                       cache=tmp_path / "empty", online=False)
    assert result["local_tiles"] > 0 and result["requests"] == 0
    with pytest.raises(starbench.CatalogueError, match="starbench-cli catalogue download"):
        starbench.query_catalogue((200.0, 40.0), 0.5, local=local, cache=tmp_path / "empty",
                                  online=False)


@needs_fake_curl
def test_a_download(tmp_path):
    folder = tmp_path / "downloaded"
    # The whole sky in at least 63 requests down to G = 12; nothing is sent for a plan.
    plan = starbench.plan_catalogue_download(12.0, whole_sky=True, folder=folder,
                                             cache=tmp_path / "cache")
    assert plan["tiles"] == plan["missing_tiles"] == 49152
    assert plan["requests"] == 63
    assert round(plan["stars"], -5) == 2_500_000
    assert plan["pause_seconds"] == 62.0

    log = []
    pauses = []
    messages = []
    region = dict(centre=ORION, radius=1.0, folder=folder, cache=tmp_path / "cache")
    planned = starbench.plan_catalogue_download(12.0, spectra=True, most_spectra=60, **region)
    assert planned["stored_tiles"] == 0 and planned["spectra_estimated"]
    report = starbench.download_catalogue(12.0, spectra=True, most_spectra=60, **region,
                                          transport=fake_curl_transport(tmp_path, log),
                                          progress=messages.append, wait=pauses.append)
    assert report["fetched_tiles"] == report["tiles"] == planned["tiles"]
    assert report["complete_through"] == 12.0
    assert report["spectra"] == 60
    assert planned["spectrum_requests"] == 2
    assert report["requests"] == len(log) == planned["requests"] + 2
    # A second between the requests, given to wait in place of sleeping.
    assert pauses == [1.0] * (len(log) - 1)
    assert any("request 1 of" in message for message in messages)
    after = starbench.plan_catalogue_download(12.0, spectra=True, most_spectra=60, **region)
    assert after["stored_tiles"] == report["tiles"] and after["requests"] == 0
    assert after["stored_spectra"] == 60 and not after["spectra_estimated"]
    assert after["folder_bytes"] == starbench.catalogue_coverage(folder)["bytes"]

    # Again: nothing is asked for.
    again = starbench.download_catalogue(12.0, spectra=True, most_spectra=60, **region,
                                         transport=fake_curl_transport(tmp_path, log))
    assert again["stored_tiles"] == report["tiles"] and again["requests"] == 0

    # Offline, the downloaded region is enough.
    result = starbench.query_catalogue(ORION, 0.5, limit=12, local=folder,
                                       cache=tmp_path / "empty", online=False)
    assert result["local_tiles"] > 0 and result["requests"] == 0

    # Spectra only for a region; an exception of wait stops the download.
    with pytest.raises(ValueError, match="spectra are downloaded for a region only"):
        starbench.download_catalogue(12.0, whole_sky=True, spectra=True, folder=folder,
                                     transport=fake_curl_transport(tmp_path))
    with pytest.raises(ValueError):
        starbench.plan_catalogue_download(12.0, folder=folder)

    class Stop(Exception):
        pass

    def stop(seconds):
        raise Stop(seconds)

    # Near the galactic centre down to G = 16, a request covers a few sky tiles: the pause after
    # the first answer stops the download.
    with pytest.raises(Stop):
        starbench.download_catalogue(16.0, centre=(266.4, -28.9), radius=2.0,
                                     folder=tmp_path / "other", cache=tmp_path / "cache",
                                     transport=fake_curl_transport(tmp_path), wait=stop)
    assert starbench.catalogue_coverage(tmp_path / "other")["tiles"] >= 1


@needs_fake_curl
def test_a_transport_gets_the_time_limits_and_a_time_out_passes_to_the_next_service(tmp_path):
    answer = fake_curl_transport(tmp_path)
    asked = []

    def archive_silent(url, body, content_type, timeout=None, time_limit=None):
        asked.append((url, timeout, time_limit))
        if "gea.esac.esa.int" in url:
            raise TimeoutError("timed out")
        return answer(url, body, content_type)

    messages = []
    result = starbench.query_catalogue(ORION, 0.5, limit=12, cache=tmp_path / "cache",
                                       transport=archive_silent, progress=messages.append)
    assert result["stars"]
    assert asked[0][0].startswith("https://gea.esac.esa.int/")
    assert all(url.startswith("https://vizier.cds.unistra.fr/") for url, _, _ in asked[1:])
    # Seconds: the connection and the silence, and the whole request; VizieR gets longer ones.
    _, timeout, time_limit = asked[0]
    assert 10 <= timeout <= 90 and 60 <= time_limit <= 300
    assert all(90 <= timeout <= 180 and 180 <= time_limit <= 600
               for _, timeout, time_limit in asked[1:])
    assert any("no answer from gea.esac.esa.int in time (timed out)" in message
               for message in messages)
    assert any("The stars come from VizieR at the CDS in Strasbourg" in message
               for message in messages)


def test_a_callable_gets_the_limits_only_if_it_takes_both(tmp_path):
    asked = []

    def refuse(*arguments, **limits):
        asked.append((arguments, limits))
        raise OSError("refused")

    def only_one(url, body, content_type, timeout=None):
        refuse(url, body, content_type, timeout)

    def both(url, body, content_type, *, timeout, time_limit):
        refuse(url, body, content_type, timeout=timeout, time_limit=time_limit)

    def ask(transport, folder):
        asked.clear()
        with pytest.raises(starbench.CatalogueError, match="refused"):
            starbench.query_catalogue(ORION, 0.5, cache=tmp_path / folder, transport=transport)
        return asked[0]

    # With one of the two it is called with the three arguments and keeps its own limit.
    arguments, limits = ask(only_one, "one")
    assert len(arguments) == 4 and arguments[3] is None and limits == {}
    # The longer of the limits for the connection (10 s) and for silence, and that of the whole.
    for transport in (both, refuse):
        _, limits = ask(transport, transport.__name__)
        assert set(limits) == {"timeout", "time_limit"}
        assert 10 < limits["timeout"] <= limits["time_limit"]


def test_the_downloaded_catalogue_folder_is_the_programs():
    folder = pathlib.Path(starbench.local_catalogue_folder())
    assert folder.name == "catalogue"
    assert folder.is_absolute()


def test_a_failing_transport(tmp_path):
    cache = tmp_path / "cache"

    def unreachable(url, body, content_type):
        raise OSError("no route to host")

    with pytest.raises(starbench.CatalogueError, match="cannot reach gea.esac.esa.int: no route"):
        starbench.query_catalogue(ORION, 0.5, cache=cache, transport=unreachable)

    # Every service of the chain is named with its reason.
    with pytest.raises(starbench.CatalogueError, match="cannot reach vizier.iucaa.in: no route"):
        starbench.query_catalogue(ORION, 0.5, cache=cache, transport=unreachable)

    def odd(url, body, content_type):
        return "yes"

    with pytest.raises(starbench.CatalogueError, match=r"\(status, content_type, body\)"):
        starbench.query_catalogue(ORION, 0.5, cache=cache, transport=odd)

    def malformed(url, body, content_type):
        return 200, "text/csv", b"source_id,ra\n1,\"open\n"

    with pytest.raises(starbench.CatalogueError, match="malformed"):
        starbench.query_catalogue(ORION, 0.5, cache=cache, transport=malformed)

    def refused(url, body, content_type):
        return (400, "text/xml", b'<VOTABLE><INFO name="QUERY_STATUS" value="ERROR">'
                b"Cannot parse query</INFO></VOTABLE>")

    with pytest.raises(starbench.CatalogueError, match="refused the request.*Cannot parse"):
        starbench.query_catalogue(ORION, 0.5, cache=cache, transport=refused)

    # Ctrl-C in the transport stops the query and reaches the caller as it is.
    def interrupted(url, body, content_type):
        raise KeyboardInterrupt

    with pytest.raises(KeyboardInterrupt):
        starbench.query_catalogue(ORION, 0.5, cache=cache, transport=interrupted)
    assert starbench.catalogue_coverage(cache)["tiles"] == 0

    # So does an exception of the progress callback.
    class Stop(Exception):
        pass

    def stop(message):
        raise Stop(message)

    empty = (200, "text/csv", b"source_id,ra,dec,parallax,pmra,pmdec,phot_g_mean_mag,"
             b"phot_bp_mean_mag,phot_rp_mean_mag,has_xp_sampled\n")
    with pytest.raises(Stop):
        starbench.query_catalogue(ORION, 0.5, cache=cache,
                                  transport=lambda url, body, content_type: empty, progress=stop)
    with pytest.raises(TypeError):
        starbench.query_catalogue(ORION, 0.5, cache=cache, transport=42)
    with pytest.raises(ValueError):
        starbench.query_catalogue(ORION, 0.0, cache=cache, online=False)


def test_the_cache_folder_is_the_programs():
    folder = pathlib.Path(starbench.catalogue_cache_folder())
    assert folder.name == "catalogue"
    assert folder.is_absolute()


class _Handler(http.server.BaseHTTPRequestHandler):
    received = []

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        type(self).received.append((self.path, dict(self.headers), self.rfile.read(length)))
        if self.path == "/elsewhere":
            self.send_response(302)
            self.send_header("Location", "http://localhost.invalid/tap")
            self.end_headers()
            return
        if self.path == "/silent":
            time.sleep(1.0)
        status = 400 if self.path == "/bad" else 200
        body = b"source_id\n1\n" if status == 200 else b"<VOTABLE/>"
        self.send_response(status)
        self.send_header("Content-Type", "text/csv" if status == 200 else "text/xml")
        if self.path == "/gzip":
            body = gzip.compress(body)
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        type(self).received.append((self.path, dict(self.headers), b""))
        data = bytes(range(256)) * 4
        if self.path == "/whole":
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        first, last = (int(v) for v in self.headers["Range"].split("=")[1].split("-"))
        part = data[first:last + 1]
        self.send_response(206)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Range", f"bytes {first}-{first + len(part) - 1}/{len(data)}")
        self.send_header("Content-Length", str(len(part)))
        self.end_headers()
        self.wfile.write(part)

    def log_message(self, *arguments):
        pass


@pytest.fixture
def local_server():
    _Handler.received = []
    server = http.server.HTTPServer(("127.0.0.1", 0), _Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    yield f"http://127.0.0.1:{server.server_address[1]}"
    server.shutdown()
    server.server_close()
    thread.join()


def test_the_urllib_transport(local_server):
    status, content_type, body = starbench.urllib_transport(
        local_server + "/tap", b"QUERY=SELECT%201", "application/x-www-form-urlencoded")
    assert (status, content_type, body) == (200, "text/csv", b"source_id\n1\n")
    path, headers, sent = _Handler.received[-1]
    assert path == "/tap" and sent == b"QUERY=SELECT%201"
    assert headers["User-Agent"] == "Starbench/" + starbench.__version__
    assert headers["Content-Type"] == "application/x-www-form-urlencoded"
    assert "Cookie" not in headers

    assert starbench.urllib_transport(local_server + "/bad", b"x", "text/plain")[:2] == (
        400, "text/xml")
    with pytest.raises(Exception, match="another host"):
        starbench.urllib_transport(local_server + "/elsewhere", b"x", "text/plain")

    # A compressed answer is undone; one that does not come in time is a time-out.
    assert headers["Accept-Encoding"] == "gzip"
    assert starbench.urllib_transport(local_server + "/gzip", b"x", "text/plain")[2] == (
        b"source_id\n1\n")
    with pytest.raises(TimeoutError):
        starbench.urllib_transport(local_server + "/silent", b"x", "text/plain", timeout=0.2,
                                   time_limit=0.5)


def test_the_urllib_transport_reads_parts_of_files(local_server):
    # As the files of Gaia DR3 for bulk download are read: a GET of a range, the length of the
    # whole file from Content-Range.
    status, content_type, body, size = starbench.urllib_transport(
        local_server + "/file.csv.gz", None, None, byte_range=(10, 19))
    assert (status, body, size) == (206, bytes(range(10, 20)), 1024)
    path, headers, _ = _Handler.received[-1]
    assert headers["Range"] == "bytes=10-19"
    assert headers["Accept-Encoding"] == "identity"
    assert headers["User-Agent"] == "Starbench/" + starbench.__version__
    # A server that ignores the range and sends more is stopped.
    with pytest.raises(OSError, match="more than the part"):
        starbench.urllib_transport(local_server + "/whole", None, None, byte_range=(0, 9))


# --- Clearing the cache on the command line -----------------------------------------------------


@pytest.mark.skipif(not sys.platform.startswith("linux"), reason="sets XDG_DATA_HOME")
@pytest.mark.parametrize("way", ["plain", "slash", "dots", "link", "linked tiles", "parent",
                                 "relative"])
def test_clearing_the_cache_never_deletes_the_downloaded_catalogue(tmp_path, monkeypatch, way):
    # "parent": a folder whose own tiles hold the folder of the catalogue.
    data = tmp_path / "outer" / "tiles" if way == "parent" else tmp_path / "data"
    monkeypatch.setenv("XDG_DATA_HOME", str(data))
    monkeypatch.chdir(tmp_path)
    folder = data / "Starbench" / "Starbench" / "catalogue"
    tile = folder / "tiles" / "6" / "12.stars"
    tile.parent.mkdir(parents=True)
    tile.write_bytes(b"made up")
    link = tmp_path / "link"
    if way == "link":
        link.symlink_to(folder, target_is_directory=True)
    elif way == "linked tiles":
        link.mkdir()
        (link / "tiles").symlink_to(folder / "tiles", target_is_directory=True)
    named = {"plain": folder, "slash": f"{folder}/", "dots": f"{folder}/tiles/..", "link": link,
             "linked tiles": link, "parent": tmp_path / "outer",
             "relative": folder.relative_to(tmp_path)}[way]
    error = run_cli("catalogue", "clear-cache", "--cache", named, exit_code=1)
    assert "would delete the downloaded catalogue in its standard folder" in error
    assert tile.read_bytes() == b"made up"


def test_clearing_another_folder_deletes_its_tiles(tmp_path):
    tile = tmp_path / "cache" / "tiles" / "6" / "12.stars"
    tile.parent.mkdir(parents=True)
    tile.write_bytes(b"made up")
    assert "cleared:" in run_cli("catalogue", "clear-cache", "--cache", tmp_path / "cache")
    assert not tile.exists()
