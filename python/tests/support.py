# SPDX-License-Identifier: GPL-3.0-or-later

"""Shared helpers of the Python tests.

The tests run against the package in the build directory (ctest puts it on PYTHONPATH). The
environment says what the build contains: STARBENCH_TEST_FORMATS (the file formats, such as
"fits,xisf,tiff"), STARBENCH_TEST_GPU_SUPPORT (1 or 0) and STARBENCH_TEST_CLI (the command-line
program, for comparisons), STARBENCH_TEST_FAKE_TOOL (the fake external tool of the C++ tests).
GPU tests run on every usable device; without one they are skipped,
unless STARBENCH_REQUIRE_GPU=1, which makes that a failure. STARBENCH_REQUIRE_VALIDATION=1
requires the Vulkan validation layer, which is otherwise used if it is installed.
"""

import os
import subprocess
import sys

import numpy as np
import pytest

import starbench


def environment_flag(name):
    return os.environ.get(name) == "1"


def built_formats():
    """The file formats the build is expected to contain."""
    value = os.environ.get("STARBENCH_TEST_FORMATS")
    if value is None:
        return starbench.available_formats()
    return tuple(value.split(","))


def gpu_support():
    value = os.environ.get("STARBENCH_TEST_GPU_SUPPORT")
    if value is None:
        return not starbench.gpu_devices().problem.startswith("This build")
    return value == "1"


EXTENSIONS = {"fits": ".fits", "xisf": ".xisf", "tiff": ".tif"}


def builtin_processes():
    """The processes of Starbench itself that run on any image at their defaults: all but the
    bridges to external tools, which need their program and are tested with the fake tool in
    test_external.py, the processes that ask the star catalogue, which need a solved image
    and a catalogue and are tested in test_colour_calibration.py, those that act on every layer
    (convert_to_srgb), which need an image with a colour profile and are tested in
    test_colour_profile.py, and those that read another image, which need it and are tested in
    test_linear_fit.py and test_channels.py. pixel_math stays: its expression reads
    another image only where it names one, which its default and first example do not
    (test_channels.py tests it with images). convolution stays too: it reads another image only
    with the kernel Image, which is not its default."""
    return tuple(d for d in starbench.processes()
                 if d.external_tool is None and not d.uses_catalogue and not d.every_layer
                 and (not d.uses_images or d.identifier in ("pixel_math", "convolution")))


def make_image(channels=3, height=37, width=53, seed=1):
    """An image with a sky-like background and some bright spots, samples within 0 to 1."""
    rng = np.random.default_rng(seed)
    samples = rng.normal(0.08, 0.01, size=(channels, height, width))
    samples += rng.random((channels, height, width)) ** 40
    samples[:, height // 2, width // 3] = 1.0
    for c in range(channels):
        samples[c] *= 1.0 - 0.1 * c
    return np.clip(samples, 0.0, 1.0).astype(np.float32)


def settings_for(identifier, height=37, width=53):
    """Settings that a process needs for make_image (of this height and width) beyond its
    defaults: the sky of make_image (0.08 in red) lies above Masked Stretch's default Ceiling of
    0.05, which it refuses; Halo Removal asks for the position of a star, which is not set by
    default: the bright spot of make_image, with a reach that stays inside the image."""
    if identifier == "masked_stretch":
        return {"background_ceiling": 0.2}
    if identifier == "halo_removal":
        return {"x": width // 3 + 0.5, "y": height // 2 + 0.5, "reach": 12.0}
    return {}


def run_cli(*arguments, exit_code=0):
    """Runs the command-line program and checks its exit code; skips the test if the program is
    not known. Returns the standard output, or for a nonzero exit code the standard error."""
    program = os.environ.get("STARBENCH_TEST_CLI")
    if not program:
        pytest.skip("STARBENCH_TEST_CLI is not set (run the tests through ctest)")
    result = subprocess.run([program, *map(str, arguments)], capture_output=True, text=True,
                            check=False)
    assert result.returncode == exit_code, result.stderr
    return result.stdout if exit_code == 0 else result.stderr


def cli_value(value):
    """A parameter value as the command-line program takes it: choices as their identifier,
    texts as they are, point lists as x,y pairs separated by ';'."""
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, str):
        return value
    if isinstance(value, (tuple, list)):
        return "; ".join(f"{float(x)!r},{float(y)!r}" for x, y in value)
    return repr(value)


def accept_licence(tool):
    """Records the acceptance of a tool's licence agreement as it is now, as the user would, in
    the file of the test run (conftest.py); for a tool whose program is set."""
    starbench.accept_external_tool_licence(
        tool, fingerprint=starbench.external_tool_agreement(tool).fingerprint)


def run_python(code, timeout=120):
    """Runs code in a new interpreter with the environment of the tests."""
    return subprocess.run([sys.executable, "-c", code], capture_output=True, text=True,
                          timeout=timeout, check=False)


def device_indices():
    devices = starbench.gpu_devices()
    if not devices.devices:
        message = f"no usable GPU device: {devices.problem}"
        if environment_flag("STARBENCH_REQUIRE_GPU"):
            pytest.fail(f"STARBENCH_REQUIRE_GPU=1, but there is {message}")
        pytest.skip(message)
    return [info.index for info in devices]


def validation_mode():
    return "required" if environment_flag("STARBENCH_REQUIRE_VALIDATION") else "if_available"
