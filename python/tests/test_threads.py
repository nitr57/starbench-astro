# SPDX-License-Identifier: GPL-3.0-or-later

"""Several Python threads using the engine: the GIL is released, different images are processed
at the same time, operations on one image are serialised, and the interpreter's shutdown waits
for daemon threads that are still in the engine."""

import textwrap
import threading
import time

import numpy as np

import starbench
from support import make_image, run_python


def test_two_threads_process_different_images_at_the_same_time():
    sources = [make_image(height=400, width=500, seed=s) for s in (1, 2)]
    expected = []
    for samples in sources:
        image = starbench.Image(samples)
        for _ in range(5):
            starbench.arcsinh_stretch(image, strength=2.0)
            starbench.auto_stretch(image)
        expected.append(image.samples.copy())

    results = [None, None]
    errors = []
    barrier = threading.Barrier(2)

    def work(index):
        try:
            image = starbench.Image(sources[index])
            barrier.wait()
            for _ in range(5):
                starbench.arcsinh_stretch(image, strength=2.0)
                starbench.auto_stretch(image)
                starbench.image_statistics(image)
            results[index] = image.copy().samples
        except Exception as error:  # noqa: BLE001
            errors.append(error)

    threads = [threading.Thread(target=work, args=(i,)) for i in range(2)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    assert errors == []
    for result, reference in zip(results, expected):
        np.testing.assert_array_equal(result, reference)


def test_the_gil_is_released_while_the_engine_works():
    image = starbench.Image(make_image(height=1500, width=2000))
    done = threading.Event()

    def work():
        starbench.arcsinh_stretch(image, threads=1)
        done.set()

    thread = threading.Thread(target=work)
    thread.start()
    iterations = 0
    while not done.is_set():
        iterations += 1
    thread.join()
    assert iterations > 1000


def test_operations_on_one_image_from_two_threads_are_serialised():
    samples = make_image(height=300, width=400)
    image = starbench.Image(samples)
    expected = starbench.Image(samples)
    for _ in range(20):
        starbench.midtone_stretch(expected, midtone=0.4)

    def work():
        for _ in range(10):
            starbench.midtone_stretch(image, midtone=0.4)
            assert image.shape == (3, 300, 400)

    threads = [threading.Thread(target=work) for _ in range(2)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    np.testing.assert_array_equal(image.samples, expected.samples)


def test_a_view_can_be_read_while_another_thread_processes_the_image():
    image = starbench.Image(make_image(height=1000, width=1000))
    view = image.samples
    stop = threading.Event()

    def work():
        while not stop.is_set():
            starbench.midtone_stretch(image, midtone=0.5)

    thread = threading.Thread(target=work)
    thread.start()
    deadline = time.monotonic() + 0.5
    while time.monotonic() < deadline:
        assert view.shape == (3, 1000, 1000)
        float(view[0, 500, 500])
    stop.set()
    thread.join()


def test_shutdown_with_a_daemon_thread_in_the_engine():
    code = textwrap.dedent("""
        import threading
        import numpy as np
        import starbench
        image = starbench.Image(np.random.default_rng(1).random((3, 2000, 2000),
                                                                  dtype=np.float32))
        started = threading.Event()

        def work():
            # The shutdown cancels the running process (ProcessError) and refuses new ones
            # (RuntimeError).
            try:
                while True:
                    started.set()
                    starbench.arcsinh_stretch(image, threads=1)
            except RuntimeError:
                pass

        threading.Thread(target=work, daemon=True).start()
        started.wait()
        print("exiting")
    """)
    result = run_python(code, timeout=60)
    assert result.returncode == 0, result.stderr
    assert result.stdout == "exiting\n"
    assert result.stderr == ""


def test_engine_calls_after_shutdown_are_refused():
    code = textwrap.dedent("""
        import numpy as np
        import starbench
        image = starbench.Image(np.zeros((2, 2), dtype=np.float32))
        starbench._engine._shut_down()
        try:
            starbench.midtone_stretch(image)
        except RuntimeError as error:
            print(error)
    """)
    result = run_python(code)
    assert result.returncode == 0, result.stderr
    assert "shutting down" in result.stdout
