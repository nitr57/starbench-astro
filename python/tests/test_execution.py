# SPDX-License-Identifier: GPL-3.0-or-later

"""Execution options: progress reports, cancellation by an exception from the callback,
KeyboardInterrupt, thread counts and the checks of the options."""

import textwrap

import numpy as np
import pytest

import starbench
from support import builtin_processes, make_image, run_python, settings_for


class Stop(Exception):
    pass


def long_image():
    """An image large enough that arcsinh_stretch on one thread takes well over 0.1 seconds, so
    that progress is reported between 0 and 1."""
    return make_image(channels=3, height=3000, width=3000, seed=7)


def test_progress_rises_from_0_to_1():
    image = starbench.Image(long_image())
    fractions = []
    starbench.arcsinh_stretch(image, threads=1, progress=fractions.append)
    assert fractions[0] == 0.0
    assert fractions[-1] == 1.0
    assert fractions == sorted(fractions)
    assert all(isinstance(f, float) for f in fractions)
    assert any(0.0 < f < 1.0 for f in fractions), fractions
    assert fractions.count(1.0) == 1


def test_progress_of_every_process_ends_at_1():
    for declaration in builtin_processes():
        fractions = []
        starbench.apply(starbench.Image(make_image()), declaration, progress=fractions.append,
                        **settings_for(declaration.identifier))
        assert fractions[0] == 0.0 and fractions[-1] == 1.0, declaration.identifier


def test_an_exception_from_the_callback_cancels_and_leaves_the_image_untouched():
    samples = long_image()
    image = starbench.Image(samples)
    view = image.samples
    seen = []

    def progress(fraction):
        seen.append(fraction)
        if 0.0 < fraction < 1.0:
            raise Stop("stop here")

    with pytest.raises(Stop, match="stop here"):
        starbench.arcsinh_stretch(image, threads=1, progress=progress)
    assert seen[-1] < 1.0
    np.testing.assert_array_equal(image.samples, samples)
    np.testing.assert_array_equal(view, samples)
    # The image is usable afterwards.
    starbench.arcsinh_stretch(image)
    assert not np.array_equal(image.samples, samples)


def test_an_exception_at_0_stops_before_the_process():
    samples = make_image()
    image = starbench.Image(samples)

    def progress(fraction):
        raise Stop(fraction)

    with pytest.raises(Stop):
        starbench.midtone_stretch(image, midtone=0.1, progress=progress)
    np.testing.assert_array_equal(image.samples, samples)


def test_an_exception_at_1_is_raised_after_the_process_completed():
    samples = make_image()
    image = starbench.Image(samples)
    expected = image.copy()
    starbench.midtone_stretch(expected, midtone=0.1)

    def progress(fraction):
        if fraction == 1.0:
            raise Stop

    with pytest.raises(Stop):
        starbench.midtone_stretch(image, midtone=0.1, progress=progress)
    np.testing.assert_array_equal(image.samples, expected.samples)


def test_a_callback_that_uses_the_image_gets_a_runtime_error():
    samples = make_image()
    image = starbench.Image(samples)

    def progress(fraction):
        image.samples  # noqa: B018

    with pytest.raises(RuntimeError, match="progress callback must not use the image"):
        starbench.midtone_stretch(image, midtone=0.1, progress=progress)
    np.testing.assert_array_equal(image.samples, samples)


def test_a_callback_may_use_other_images():
    other = starbench.Image(make_image())
    image = starbench.Image(make_image())
    widths = []
    starbench.midtone_stretch(image, midtone=0.1,
                              progress=lambda fraction: widths.append(other.width))
    assert widths and set(widths) == {53}


def test_keyboard_interrupt_cancels_the_process():
    # The image is either untouched (interrupted inside the process, nearly always) or holds
    # the complete result of the last process (interrupted between two of them).
    code = textwrap.dedent("""
        import _thread, threading, time
        import numpy as np
        import starbench
        rng = np.random.default_rng(1)
        image = starbench.Image(rng.random((3, 3000, 3000), dtype=np.float32))
        view = image.samples
        before = image.copy()
        started = time.monotonic()
        threading.Timer(0.3, _thread.interrupt_main).start()
        try:
            for _ in range(200):
                before = image.copy()
                starbench.arcsinh_stretch(image, threads=1)
        except KeyboardInterrupt:
            elapsed = time.monotonic() - started
            after = before.copy()
            starbench.arcsinh_stretch(after, threads=1)
            untouched = np.array_equal(image.samples, before.samples)
            assert untouched or np.array_equal(image.samples, after.samples)
            assert np.array_equal(view, image.samples)
            print("interrupted after", round(elapsed, 2), "s,",
                  "inside" if untouched else "between", "processes")
        else:
            print("not interrupted")
    """)
    result = run_python(code)
    assert result.returncode == 0, result.stderr
    assert result.stdout.startswith("interrupted after"), result.stdout
    assert float(result.stdout.split()[2]) < 5


def test_execution_options_are_checked():
    image = starbench.Image(make_image())
    with pytest.raises(ValueError, match="threads"):
        starbench.midtone_stretch(image, threads=-1)
    with pytest.raises(ValueError, match="threads"):
        starbench.midtone_stretch(image, threads=2**40)
    with pytest.raises(ValueError, match="threads"):
        starbench.midtone_stretch(image, threads=2**70)
    for value in (1.5, True, "2", None):
        with pytest.raises(TypeError, match="threads must be an int"):
            starbench.midtone_stretch(image, threads=value)
    with pytest.raises(TypeError, match="progress must be None or a callable"):
        starbench.midtone_stretch(image, progress=1)
    with pytest.raises(ValueError, match="max_tile_pixels"):
        starbench.midtone_stretch(image, max_tile_pixels=-5)
    with pytest.raises(TypeError, match="device must be None or a starbench.GpuDevice"):
        starbench.midtone_stretch(image, device="gpu")
    starbench.midtone_stretch(image, threads=np.int64(2), max_tile_pixels=np.uint32(1000))
