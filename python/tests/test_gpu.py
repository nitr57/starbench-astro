# SPDX-License-Identifier: GPL-3.0-or-later

"""GPU devices: the device list, opening and closing devices, processes on every device within
their tolerance (with the validation layer, which must report nothing), the interpreter's
shutdown with devices still open, and builds without GPU support."""

import textwrap
import threading

import numpy as np
import pytest

import starbench
from support import (builtin_processes, device_indices, gpu_support, make_image,
                     run_python, settings_for, validation_mode)

GPU_PROCESSES = [d for d in builtin_processes() if d.gpu_tolerance is not None]
CPU_PROCESSES = [d for d in builtin_processes() if d.gpu_tolerance is None]


def test_device_list():
    devices = starbench.gpu_devices()
    assert len(devices) == len(devices.devices)
    assert [info.name for info in devices] == [info.name for info in devices.devices]
    for index, info in enumerate(devices):
        assert info.index == index
        assert devices[index].name == info.name
        assert devices[-len(devices) + index].index == index
        assert info.name and info.driver_name
        assert info.kind in ("discrete", "integrated", "virtual", "software", "other")
        assert info.max_buffer_size > 0 and info.max_buffer_size % 4 == 0
        assert len(info.max_work_groups) == 3 and min(info.max_work_groups) >= 65535
        assert isinstance(info.float64, bool)
        assert repr(info).startswith(f"<starbench.GpuDeviceInfo {index}: {info.name}, ")
    with pytest.raises(IndexError):
        devices[len(devices)]
    if len(devices):
        assert devices.problem == ""
        assert devices.automatic_choice is not None
    else:
        assert devices.problem
        assert devices.automatic_choice is None
        assert repr(devices) == f"<starbench.GpuDeviceList no usable device: {devices.problem}>"
    assert isinstance(devices.unusable, tuple)


@pytest.mark.skipif(gpu_support(), reason="the build has GPU support")
def test_build_without_gpu_support():
    devices = starbench.gpu_devices()
    assert len(devices) == 0
    assert "STARBENCH_WITH_VULKAN=OFF" in devices.problem
    with pytest.raises(starbench.GpuError, match="STARBENCH_WITH_VULKAN=OFF") as error:
        starbench.open_gpu_device()
    assert isinstance(error.value, RuntimeError)
    with pytest.raises(starbench.GpuError):
        starbench.open_gpu_device(0, validation="if_available")


def test_open_gpu_device_checks_its_arguments():
    with pytest.raises(ValueError, match="validation 'sometimes'"):
        starbench.open_gpu_device(validation="sometimes")
    with pytest.raises(ValueError, match="0 or more"):
        starbench.open_gpu_device(-1)
    with pytest.raises(starbench.GpuError):
        starbench.open_gpu_device(len(starbench.gpu_devices()))


@pytest.mark.parametrize("declaration", GPU_PROCESSES, ids=lambda d: d.identifier)
def test_processes_on_every_device_agree_with_the_cpu(gpu_devices_under_test, declaration):
    samples = make_image(height=300, width=401)
    samples[0, 5, 5] = np.nan
    samples[1, 6, 6] = 1.5
    settings = settings_for(declaration.identifier)
    reference = starbench.Image(samples)
    starbench.apply(reference, declaration, **settings)
    for device in gpu_devices_under_test:
        for max_tile_pixels in (0, 10_000):
            image = starbench.Image(samples)
            view = image.samples
            fractions = []
            starbench.apply(image, declaration, device=device, max_tile_pixels=max_tile_pixels,
                            progress=fractions.append, **settings)
            assert fractions[0] == 0.0 and fractions[-1] == 1.0
            result = image.samples
            assert np.shares_memory(view, result)
            assert np.array_equal(np.isnan(result), np.isnan(reference.samples))
            difference = np.nan_to_num(np.abs(result.astype(np.float64)
                                              - reference.samples.astype(np.float64)))
            assert difference.max() <= declaration.gpu_tolerance, device.name
            # The generated function passes the device on as well.
            by_function = starbench.Image(samples)
            getattr(starbench, declaration.identifier)(by_function, device=device,
                                                       max_tile_pixels=max_tile_pixels, **settings)
            np.testing.assert_array_equal(by_function.samples, result)


def test_fast_variants_are_asked_for_and_kept_as_they_came_out(gpu_devices_under_test):
    fast_processes = [d.identifier for d in builtin_processes()
                      if d.fast_gpu_tolerance is not None]
    assert "masked_stretch" in fast_processes
    declaration = starbench.process("masked_stretch")
    samples = make_image(height=120, width=161)
    settings = dict(settings_for("masked_stretch"), steps=300)
    reference = starbench.Image(samples)
    starbench.masked_stretch(reference, **settings)
    with pytest.raises(ValueError, match="gpu_accuracy"):
        starbench.masked_stretch(starbench.Image(samples), gpu_accuracy="exact", **settings)
    for device in gpu_devices_under_test:
        # By default the GPU gives the CPU's result.
        exact = starbench.Image(samples)
        starbench.masked_stretch(exact, device=device, **settings)
        np.testing.assert_array_equal(exact.samples, reference.samples)
        fast = starbench.Image(samples)
        starbench.apply(fast, "masked_stretch", device=device, gpu_accuracy="fast", **settings)
        difference = np.abs(fast.samples.astype(np.float64)
                            - reference.samples.astype(np.float64))
        assert difference.max() <= declaration.fast_gpu_tolerance, device.name
        # A document keeps the fast step as it came out and gives it back on undo and redo.
        document = starbench.Document(starbench.Image(samples))
        document.apply("masked_stretch", device=device, gpu_accuracy="fast", **settings)
        np.testing.assert_array_equal(document.render(), fast.samples)
        document.apply("midtone_stretch", midtone=0.4)
        after = np.array(document.render())
        document.undo()
        document.undo()
        document.redo()
        np.testing.assert_array_equal(document.render(), fast.samples)
        document.redo()
        np.testing.assert_array_equal(document.render(), after)


def test_adjustment_layers_render_with_a_fast_variant_that_may_be_kept(gpu_devices_under_test):
    samples = make_image(height=120, width=161)
    settings = dict(settings_for("masked_stretch"), steps=300)
    blur = dict(settings_for("gaussian_blur"), radius=4.0)
    reference = starbench.Image(samples)
    starbench.masked_stretch(reference, **settings)
    document = starbench.Document(starbench.Image(samples))
    with pytest.raises(ValueError, match="gpu_accuracy"):
        document.render(gpu_accuracy="exact")
    document.add_adjustment_layer("masked_stretch", **settings)
    np.testing.assert_array_equal(document.render(), reference.samples)
    for device in gpu_devices_under_test:
        # The layer gets what the step gets with the fast variant, and the reference otherwise.
        fast = starbench.Image(samples)
        starbench.apply(fast, "masked_stretch", device=device, gpu_accuracy="fast", **settings)
        np.testing.assert_array_equal(document.render(device=device, gpu_accuracy="fast"),
                                      fast.samples)
        np.testing.assert_array_equal(
            document.flattened_image(device=device, gpu_accuracy="fast").samples, fast.samples)
        np.testing.assert_array_equal(document.render(device=device), reference.samples)
        np.testing.assert_array_equal(document.render(gpu_accuracy="fast"), reference.samples)
        # A fast variant that may not be kept is not used for a layer.
        blurred = starbench.Document(starbench.Image(samples))
        blurred.add_adjustment_layer("gaussian_blur", **blur)
        np.testing.assert_array_equal(blurred.render(device=device, gpu_accuracy="fast"),
                                      blurred.render())
        # Flattened with the variant: the picture a render with it shows.
        flattening = starbench.Document(starbench.Image(samples))
        layer = flattening.add_adjustment_layer("masked_stretch", **settings)
        flattening.flatten_adjustment_layer(layer, device=device, gpu_accuracy="fast")
        np.testing.assert_array_equal(flattening.render(), fast.samples)


@pytest.mark.parametrize("declaration", CPU_PROCESSES, ids=lambda d: d.identifier)
def test_processes_without_gpu_implementation_run_on_the_cpu(gpu_devices_under_test,
                                                             declaration):
    samples = make_image()
    settings = settings_for(declaration.identifier)
    reference = starbench.Image(samples)
    starbench.apply(reference, declaration, **settings)
    for device in gpu_devices_under_test:
        image = starbench.Image(samples)
        starbench.apply(image, declaration, device=device, **settings)
        np.testing.assert_array_equal(image.samples, reference.samples)


def test_device_object(gpu_devices_under_test):
    for device in gpu_devices_under_test:
        info = starbench.gpu_devices()[device.index]
        assert device.name == info.name == device.info.name
        assert device.validation_enabled or validation_mode() == "if_available"
        assert not device.closed
        assert repr(device).startswith(f"<starbench.GpuDevice {device.index}: {device.name}")


def test_close_and_context_manager():
    index = device_indices()[0]
    with starbench.open_gpu_device(index, validation=validation_mode()) as device:
        assert not device.closed
        image = starbench.Image(make_image())
        starbench.midtone_stretch(image, midtone=0.2, device=device)
    assert device.closed
    assert repr(device).endswith(", closed>")
    device.close()
    with pytest.raises(ValueError, match="has been closed"):
        starbench.midtone_stretch(image, device=device)
    assert device.validation_messages == []


def test_automatic_choice():
    device_indices()
    devices = starbench.gpu_devices()
    device = starbench.open_gpu_device()
    try:
        assert device.index == devices.automatic_choice
    finally:
        device.close()


def test_a_device_closed_by_another_thread_during_a_process():
    index = device_indices()[0]
    device = starbench.open_gpu_device(index, validation=validation_mode())
    image = starbench.Image(make_image(height=1000, width=1000))
    reference = image.copy()
    starbench.midtone_stretch(reference, midtone=0.2)
    closed = threading.Event()

    def progress(fraction):
        if fraction == 0.0:
            threading.Thread(target=lambda: (device.close(), closed.set())).start()

    starbench.midtone_stretch(image, midtone=0.2, device=device, progress=progress)
    closed.wait()
    assert device.closed
    difference = np.abs(image.samples.astype(np.float64) - reference.samples)
    assert difference.max() <= 5e-7
    assert device.validation_messages == []


@pytest.mark.parametrize("daemon_thread", [False, True])
def test_interpreter_shutdown_with_an_open_device(daemon_thread):
    """The device is left open, possibly in use by a daemon thread, when the interpreter ends;
    the process must neither crash nor hang, and the validation layer must report nothing. The
    handler registered with atexit before the package is imported runs after the package's own,
    which closes the device."""
    for index in device_indices():
        code = textwrap.dedent(f"""
            import atexit
            import threading
            messages = []
            atexit.register(lambda: print("validation messages:", messages[0]()))

            import numpy as np
            import starbench
            device = starbench.open_gpu_device({index}, validation={validation_mode()!r})
            messages.append(lambda: device.validation_messages)
            image = starbench.Image(np.random.default_rng(1).random((3, 1000, 1000),
                                                                     dtype=np.float32))
            starbench.auto_stretch(image, device=device)
            started = threading.Event()

            def work():
                try:
                    while True:
                        started.set()
                        starbench.midtone_stretch(image, midtone=0.3, device=device)
                except RuntimeError:
                    pass

            if {daemon_thread}:
                threading.Thread(target=work, daemon=True).start()
                started.wait()
            print("exiting")
        """)
        result = run_python(code, timeout=120)
        assert result.returncode == 0, result.stderr
        assert result.stdout == "exiting\nvalidation messages: []\n", result.stdout
        assert result.stderr == ""
