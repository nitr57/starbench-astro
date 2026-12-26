# SPDX-License-Identifier: GPL-3.0-or-later

"""Line and cross profiles through Python and the command line, against the engine."""

import errno
import os
import subprocess
import sys
import threading

import numpy as np
import pytest

import starbench
from support import cli_value, run_cli


def test_grey_edge_and_gap():
    assert "line_profile" in starbench.__all__
    image = starbench.Image([[1, 2, np.nan, 4]])
    profile = starbench.line_profile(image, [(-0.5, 0.5), (4.5, 0.5)])
    assert profile["cross"] is None
    assert (profile["length"], profile["spacing"], profile["across"]) == (5, 1, 1)
    for name in ("distances", "x", "y", "counts", "values"):
        column = profile[name]
        assert isinstance(column, np.ndarray)
        assert column.shape == ((6, 1) if name == "values" else (6,))
        if name == "counts":
            assert np.issubdtype(column.dtype, np.integer)
        else:
            assert column.dtype == np.float64
    np.testing.assert_array_equal(profile["distances"], np.arange(6))
    np.testing.assert_array_equal(profile["x"], np.arange(6) - 0.5)
    np.testing.assert_array_equal(profile["y"], np.full(6, 0.5))
    np.testing.assert_array_equal(profile["counts"], [0, 1, 1, 0, 1, 0])
    np.testing.assert_array_equal(profile["values"][:, 0], [np.nan, 1, 2, np.nan, 4, np.nan])


def test_shorter_than_one_step_and_cross_at_end():
    points = np.array([[0.5, 0.5], [np.nextafter(0.5, 1.0), 0.5]])
    length = points[1, 0] - points[0, 0]
    profile = starbench.line_profile([[0.75]], points, cross_at=length)
    assert profile["length"] == length
    np.testing.assert_array_equal(profile["values"], [[0.75]])
    cross = profile["cross"]
    assert cross["cross"] is None
    assert (cross["length"], cross["spacing"], cross["across"]) == (40, 1, 1)
    np.testing.assert_array_equal(cross["y"], np.arange(41) - 19.5)
    assert cross["counts"].sum() == 1
    assert cross["values"][20, 0] == 0.75


def test_fractional_steps_as_stored(tmp_path):
    image = starbench.Image([[100, 200], [300, 400]])
    source = tmp_path / "counts.fits"
    starbench.save_image(image, source)
    points = [(0.5, 0.5), (1.5, 0.5)]
    profile = starbench.line_profile(image, points, spacing=0.25, cross_at=0.5, cross_length=1)
    np.testing.assert_array_equal(profile["values"][:, 0], [100, 125, 150, 175, 200])
    np.testing.assert_array_equal(profile["cross"]["values"][:, 0], [150, 150, 150, 200, 250])
    text = run_cli("line-profile", source, "--points", cli_value(points), "--spacing", 0.25)
    assert [float(line.split()[-1]) for line in text.splitlines()[2:]] == [100, 125, 150, 175, 200]


@pytest.mark.parametrize("channels", [1, 2, 3])
def test_exact_engine_results(tmp_path, channels):
    # check_cli_line_profile compares both CSV files directly with starbench::line_profile.
    # The change of direction is at the cross profile. One channel has a gap across the path.
    data = np.random.default_rng(77).random((channels, 5, 7), dtype=np.float32)
    data[-1, :, 2] = np.nan
    image = starbench.Image(data)
    image.keywords = [("FOCALLEN", 530.0), ("XPIXSZ", 3.76)]  # A hint alone gives no scale.
    source = tmp_path / "input.fits"
    starbench.save_image(image, source)
    points = np.array([[-1.25, 4.5, 2.25], [1.5, 1.5, 4.2]]).T
    profile = starbench.line_profile(image, points, width=2.4, spacing=0.37, most_samples=11,
                                     cross_at=5.75, cross_length=4.6)
    along = tmp_path / "along.csv"
    cross = tmp_path / "cross.csv"
    assert run_cli("line-profile", source, "--points", cli_value(points.tolist()),
                   "--width", 2.4, "--spacing", 0.37, "--most-samples", 11, "--cross-at", 5.75,
                   "--cross-length", 4.6, "--csv", along, "--cross-csv", cross) == ""
    subprocess.run([os.environ["STARBENCH_TEST_CHECK_LINE_PROFILE"], source, along, cross],
                   check=True)
    for path, part in [(along, profile), (cross, profile["cross"])]:
        text = path.read_text(encoding="utf-8")
        assert "distance_arcsec" not in text and "Pixel scale" not in text
        assert part["across"] == 3
        assert part["values"].shape == (11, channels)
        lines = text.splitlines()
        assert float(lines[5].split()[2]) == part["spacing"]
        assert float(lines[6].split()[2]) == part["length"]
        rows = np.array([[float(value) for value in line.split(",")] for line in lines[8:]])
        for i, key in enumerate(("distances", "x", "y", "counts")):
            np.testing.assert_array_equal(part[key], rows[:, i])
        np.testing.assert_array_equal(part["values"], rows[:, 4:])
    assert np.isnan(profile["values"][profile["counts"] == 0]).all()
    np.testing.assert_array_equal(image.samples, data)


def test_defaults_and_inclusive_limits(tmp_path):
    image = starbench.Image([[0.25, 0.75]])
    points = [(0, 0), (999, 0)]
    profile = starbench.line_profile(image, points, cross_at=0)
    assert profile["distances"].size == 500
    assert profile["spacing"] == 999 / 499
    assert profile["cross"]["length"] == 40
    source = tmp_path / "grey.fits"
    starbench.save_image(image, source)
    text = run_cli("line-profile", source, "--points", cli_value(points))
    assert len(text.splitlines()) == 502
    path = [(0, 0)] * 999 + [(10**9, 0)]
    result = starbench.line_profile(image, path, width=0.01, spacing=10**6, most_samples=2,
                                    cross_at=10**9, cross_length=0.01)
    assert result["spacing"] == 10**9 and result["cross"]["length"] == 0.01
    result = starbench.line_profile(image, [(0, 0), (1, 0)], width=200, spacing=0.01,
                                    most_samples=10000, cross_at=0, cross_length=10**6)
    assert result["across"] == 200 and result["cross"]["distances"].size == 10000
    text = run_cli("line-profile", source, "--points", cli_value(path), "--width", 0.01,
                   "--spacing", 10**6, "--most-samples", 2, "--cross-at", 10**9,
                   "--cross-length", 0.01)
    assert "Cross profile" in text


def test_line_profile_locks_the_image():
    image = starbench.Image([[0.25, 0.75]])

    def progress(fraction):
        # At zero the calling thread already holds the image lock.
        if fraction == 0:
            starbench.line_profile(image, [(0.5, 0.5), (1.5, 0.5)])

    with pytest.raises(RuntimeError, match="progress callback must not use the image"):
        starbench.midtone_stretch(image, midtone=0.4, progress=progress)


def test_gil_released():
    image = starbench.Image(np.ones((256, 256)))
    ready = threading.Event()
    start = threading.Event()
    ran = threading.Event()

    def other_thread():
        ready.set()
        start.wait()
        ran.set()

    thread = threading.Thread(target=other_thread)
    thread.start()
    ready.wait()
    # Suppress the interpreter's periodic switch between setting start and checking ran.
    interval = sys.getswitchinterval()
    try:
        sys.setswitchinterval(10)
        start.set()
        starbench.line_profile(image, [(0, 128), (250, 128)], width=200, spacing=0.01,
                               most_samples=10000)
        assert ran.is_set()
    finally:
        sys.setswitchinterval(interval)
        thread.join()


@pytest.fixture
def source(tmp_path):
    path = tmp_path / "grey.fits"
    starbench.save_image(starbench.Image([[0.25, np.nan, 0.75]]), path)
    return path


@pytest.mark.parametrize("points", [
    [], [(0, 0)], [(0, 0)] * 1000 + [(1, 1)], [(1, 2), (1, 2)],
    [(0, 1), (2,)], [(0, 1), (2, 3, 4)], [0, 1, 2, 3], np.zeros((2, 2, 1)),
    [(np.inf, 2), (0, 1)], [(0, np.nan), (0, 1)], [(-1e308, 0), (1e308, 0)],
    [("1", 2), ("3", 4)], None, "0,0;1,1",
])
def test_bad_points(points):
    with pytest.raises(starbench.ParameterError) as error:
        starbench.line_profile([[0]], points)
    assert error.value.parameter == "points"


@pytest.mark.parametrize("settings, parameter", [
    ({"width": 0.009}, "width"), ({"width": 200.01}, "width"), ({"width": np.nan}, "width"),
    ({"spacing": 0.009}, "spacing"), ({"spacing": 1000001}, "spacing"),
    ({"spacing": np.inf}, "spacing"),
    ({"most_samples": 1}, "most_samples"), ({"most_samples": 10001}, "most_samples"),
    ({"cross_at": -0.01}, "cross_at"), ({"cross_at": np.nan}, "cross_at"),
    ({"cross_at": 1000000001}, "cross_at"), ({"cross_length": 40}, "cross_length"),
    ({"cross_at": 0, "cross_length": 0.009}, "cross_length"),
    ({"cross_at": 0, "cross_length": 1000001}, "cross_length"),
    ({"cross_at": 0, "cross_length": np.nan}, "cross_length"),
])
def test_bad_settings(source, settings, parameter):
    points = [(0, 0), (2e9, 0)]
    with pytest.raises(starbench.ParameterError) as error:
        starbench.line_profile([[0]], points, **settings)
    assert error.value.parameter == parameter
    arguments = []
    for key, value in settings.items():
        arguments += ["--" + key.replace("_", "-"), value]
    message = run_cli("line-profile", source, "--points", cli_value(points), *arguments,
                      exit_code=2)
    assert "--" + parameter.replace("_", "-") in message.splitlines()[0]
    assert "Usage: starbench-cli line-profile" in message


def test_beyond_end_and_wrong_types(source):
    points = [(0, 0), (1, 0)]
    with pytest.raises(starbench.ParameterError, match="beyond"):
        starbench.line_profile([[0]], points, cross_at=np.nextafter(1.0, 2.0))
    with pytest.raises(starbench.ParameterError):
        starbench.line_profile([[0]], points, cross_length=None)
    with pytest.raises(TypeError):
        starbench.line_profile([[0]], points, most_samples=2.5)
    with pytest.raises(TypeError):
        starbench.line_profile([[0]], points, selection=True)
    assert "beyond" in run_cli("line-profile", source, "--points", "0,0;1,0",
                               "--cross-at", "1.0000000000000002", exit_code=2)


@pytest.mark.parametrize("arguments", [
    ["--points", pair] for pair in (
        "", "0,0", "0,0;0,0", "0,0;1", "0,0;1,1,1", "0,0;1,1;", "0,0;;1,1", "0,0;1,1!",
        "1 2;3,4", "nan,0;1,1", "0,0;1,inf", "-1e308,0;1e308,0", "0,0;" * 1000 + "1,1",
    )
] + [
    ["--points", "0,0;1,1", *options] for options in (
        ["--image", "absent"], ["--selection"], ["--points", "0,0;2,2"], ["another.fits"],
        ["--cross-csv", "out.csv"], ["--most-samples", "1.5"], ["--width"],
        ["--csv", "--overwrite"], ["--csv", ""], ["--cross-at", 0, "--cross-csv"],
    )
])
def test_cli_usage(source, arguments):
    message = run_cli("line-profile", source, *arguments, exit_code=2)
    assert "Usage: starbench-cli line-profile" in message


def test_csv_name_gap_and_independent_tables(source, tmp_path):
    name = "M 31.α" if os.name == "nt" else "M\n31.\rα"
    source = source.rename(tmp_path / (name + ".fits"))
    clean = name.replace("\n", " ").replace("\r", " ")
    along, cross = tmp_path / "along.csv", tmp_path / "cross.csv"
    command = ["line-profile", source, "--points", "0.5, 0.5 ; 2.5,0.5", "--cross-at", 0,
               "--cross-length", 2]
    text = run_cli(*command, "--csv", along)
    assert text.startswith("Cross profile at 0 px") and text.count("distance_px") == 1
    assert along.read_bytes() == (
        f"# Starbench line profile\n# Image: {clean}\n# File: {clean}.fits\n"
        "# Line: 0.5, 0.5 to 2.5, 0.5\n# Width: 1 px\n# Spacing: 1 px\n# Length: 2 px\n"
        "distance_px,x,y,count,grey\n0,0.5,0.5,1,0.25\n1,1.5,0.5,0,nan\n2,2.5,0.5,1,0.75\n"
    ).encode("utf-8")
    text = run_cli(*command, "--cross-csv", cross)
    assert "Cross profile" not in text and text.count("distance_px") == 1
    assert text.splitlines()[3].split() == ["1", "1.5", "0.5", "0", "-"]
    assert "# Line: 0.5, -0.5 to 0.5, 1.5\n" in cross.read_text(encoding="utf-8")


@pytest.mark.skipif(os.name != "posix", reason="needs byte file names")
def test_csv_replaces_invalid_utf8_bytes(source, tmp_path):
    # A stray byte, overlong form, surrogate, code point above U+10FFFF and a truncated sequence.
    name = b"M\xff31-\xc0\xaf-\xed\xa0\x80-\xf4\x90\x80\x80-" + "α星🌟".encode("utf-8") + b"\xe2"
    try:
        source = source.rename(tmp_path / os.fsdecode(name + b".fits"))
    except OSError as error:
        if error.errno in (errno.EILSEQ, errno.EINVAL):
            pytest.skip("the file system requires valid UTF-8 names")
        raise
    along = tmp_path / "along.csv"
    run_cli("line-profile", source, "--points", "0,0;1,0", "--csv", along)
    clean = name.decode("utf-8", errors="replace")
    assert along.read_text(encoding="utf-8").splitlines()[1:3] == [
        f"# Image: {clean}", f"# File: {clean}.fits"]


@pytest.mark.parametrize("option", ["--csv", "--cross-csv"])
@pytest.mark.parametrize("name", ["frame.cr2", "frame.csv"])
def test_csv_never_overwrites_camera_raw(source, tmp_path, option, name):
    # Test the extension alone (a readable FITS file) and the signature alone (a truncated CR2).
    contents = source.read_bytes() if name == "frame.cr2" else b"II*\0\x10\0\0\0CR\x02\0"
    raw = tmp_path / name
    raw.write_bytes(contents)
    other = tmp_path / "other.csv"
    along, cross = (raw, other) if option == "--csv" else (other, raw)
    run_cli("line-profile", source, "--points", "0,0;1,0", "--cross-at", 0,
            "--csv", along, "--cross-csv", cross, "--overwrite", exit_code=1)
    assert raw.read_bytes() == contents
    assert set(tmp_path.iterdir()) == {source, raw}


def test_csv_overwrite_and_preflight(source, tmp_path):
    along, cross = tmp_path / "along.csv", tmp_path / "cross.csv"
    command = ["line-profile", source, "--points", "0,0;1,0", "--cross-at", 0, "--csv", along]
    both = [*command, "--cross-csv", cross]
    cross.write_bytes(b"old cross")
    assert "--overwrite" in run_cli(*both, exit_code=1)
    assert not along.exists() and cross.read_bytes() == b"old cross"
    along.write_bytes(b"old along")
    cross.unlink()
    assert "--overwrite" in run_cli(*both, exit_code=1)
    assert not cross.exists() and along.read_bytes() == b"old along"
    for bad in (tmp_path, tmp_path / "absent" / "cross.csv"):
        run_cli(*command, "--overwrite", "--cross-csv", bad, exit_code=1)
        assert along.read_bytes() == b"old along"
        assert set(tmp_path.iterdir()) == {source, along}
    cross.write_bytes(b"old cross")
    assert run_cli(*both, "--overwrite") == ""
    assert b"# Line: 0, 0 to 1, 0\n" in along.read_bytes()
    assert b"# Line: 0, -20 to 0, 20\n" in cross.read_bytes()
    assert set(tmp_path.iterdir()) == {source, along, cross}


def test_csv_names_must_differ_even_with_overwrite(source, tmp_path):
    original = source.read_bytes()
    command = ["line-profile", source, "--points", "0,0;1,0", "--cross-at", 0, "--overwrite"]
    path = tmp_path / "profile.csv"
    sub = tmp_path / "sub"
    sub.mkdir()
    run_cli(*command, "--csv", source, exit_code=2)
    run_cli(*command, "--csv", path, "--cross-csv", source, exit_code=2)
    run_cli(*command, "--csv", path, "--cross-csv", path, exit_code=2)
    run_cli(*command, "--csv", path, "--cross-csv", sub / ".." / path.name, exit_code=2)
    assert not path.exists() and source.read_bytes() == original
    alias = tmp_path / "alias"
    alias.hardlink_to(source)
    run_cli(*command, "--cross-csv", alias, exit_code=2)
    assert alias.read_bytes() == original
    path.write_bytes(b"old")
    second = tmp_path / "second"
    second.hardlink_to(path)
    run_cli(*command, "--csv", path, "--cross-csv", second, exit_code=2)
    assert path.read_bytes() == second.read_bytes() == b"old"


@pytest.mark.skipif(os.name == "nt", reason="symbolic links can need privileges on Windows")
def test_csv_aliases_through_symlinks(source, tmp_path):
    folder = tmp_path / "alias"
    folder.symlink_to(tmp_path, target_is_directory=True)
    command = ["line-profile", source, "--points", "0,0;1,0", "--cross-at", 0, "--overwrite"]
    run_cli(*command, "--csv", tmp_path / "new", "--cross-csv", folder / "new", exit_code=2)
    link = tmp_path / "link"
    link.symlink_to(source)
    run_cli(*command, "--csv", link, exit_code=2)
    assert link.is_symlink() and not (tmp_path / "new").exists()


@pytest.mark.skipif(sys.platform != "linux", reason="uses the Linux file size limit")
@pytest.mark.parametrize("old_along, old_cross", [(False, False), (True, False), (True, True)])
def test_csv_failure_during_second_write(source, tmp_path, old_along, old_cross):
    # Limit only the child's files. The short profile fits and the long cross profile does not.
    import resource
    import signal

    def limit_file_size():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (1024, 1024))

    along, cross = tmp_path / "along.csv", tmp_path / "cross.csv"
    if old_along:
        along.write_bytes(b"old along")
    if old_cross:
        cross.write_bytes(b"old cross")
    before = {path: path.read_bytes() for path in tmp_path.iterdir()}
    result = subprocess.run(
        [os.environ["STARBENCH_TEST_CLI"], "line-profile", source, "--points", "0,0;1,0",
         "--cross-at", "1", "--cross-length", "1000", "--csv", along, "--cross-csv", cross,
         "--overwrite"], preexec_fn=limit_file_size, capture_output=True, text=True, check=False)
    assert result.returncode == 1 and "cross.csv" in result.stderr
    assert {path: path.read_bytes() for path in tmp_path.iterdir()} == before
