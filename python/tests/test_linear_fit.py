# SPDX-License-Identifier: GPL-3.0-or-later

"""Linear Fit from Python: fit_to_reference finds the line of each channel again, applies it or
only fits, gives parameters that repeat the result without the reference, fits to a channel of
the image itself and to the luminance of a colour reference, and refuses what it cannot fit; the
lines it gives run on the GPU devices as on the CPU; the process function alone has no
reference and says where to get one; the command line reads the reference from a file."""

import numpy as np
import pytest

import starbench
from support import make_image, run_cli


def lines_of(field, offsets, scales):
    """The image whose channel c is (field - offsets[c]) / scales[c]."""
    return np.stack([(field[c] - offsets[c]) / scales[c] for c in range(field.shape[0])])


def test_the_lines_are_found_again_and_applied():
    field = make_image(channels=3, seed=2)
    offsets, scales = (0.01, -0.004, 0.02), (2.5, 0.8, 1.7)
    image = starbench.Image(lines_of(field, offsets, scales).astype(np.float32))
    reference = starbench.Image(field.astype(np.float32))
    assert starbench.process("linear_fit").uses_images

    result = starbench.fit_to_reference(image, reference)
    assert len(result["channels"]) == 3
    for channel, offset, scale in zip(result["channels"], offsets, scales):
        assert channel["scale"] == pytest.approx(scale, rel=1e-4)
        assert channel["offset"] == pytest.approx(offset, abs=1e-5)
        assert channel["pairs"] <= channel["pixels"] == 37 * 53
        assert not channel["unchanged"]
    assert not result["reference_luminance"]
    assert any("fitted to reference" in message for message in result["messages"])
    np.testing.assert_allclose(image.samples, field, atol=1e-5)

    # The parameters repeat the result bit for bit, without the reference.
    parameters = result["parameters"]
    assert parameters["functions"] == "given"
    again = starbench.Image(lines_of(field, offsets, scales).astype(np.float32))
    starbench.linear_fit(again, **parameters)
    assert again.samples.tobytes() == image.samples.tobytes()


def test_the_lines_on_every_gpu_device_as_on_the_cpu(gpu_devices_under_test):
    field = make_image(channels=3, seed=5)
    samples = lines_of(field, (0.01, 0.0, -0.01), (2.0, 1.5, 0.5)).astype(np.float32)
    samples[1, 4, 4] = np.nan
    parameters = starbench.fit_to_reference(starbench.Image(samples), field,
                                            apply=False)["parameters"]
    on_cpu = starbench.Image(samples)
    starbench.linear_fit(on_cpu, **parameters)
    tolerance = starbench.process("linear_fit").gpu_tolerance
    for device in gpu_devices_under_test:
        image = starbench.Image(samples)
        starbench.linear_fit(image, device=device, **parameters)
        assert np.array_equal(np.isnan(image.samples), np.isnan(on_cpu.samples))
        difference = np.nan_to_num(np.abs(image.samples - on_cpu.samples))
        assert difference.max() <= tolerance, device.name


def test_apply_false_only_fits_and_the_process_alone_has_no_reference():
    field = make_image(channels=1, seed=3)
    samples = lines_of(field, (0.0,), (2.0,)).astype(np.float32)
    image = starbench.Image(samples)
    result = starbench.fit_to_reference(image, field, apply=False, high_limit=0.9)
    assert result["channels"][0]["scale"] == pytest.approx(2.0, rel=1e-4)
    assert image.samples.tobytes() == samples.tobytes()
    with pytest.raises(starbench.ProcessError, match="fit_to_reference"):
        starbench.linear_fit(image, reference="Ha")
    assert image.samples.tobytes() == samples.tobytes()


def test_a_channel_of_the_image_and_the_luminance_of_a_colour_reference():
    field = make_image(channels=1, seed=4)[0]
    image = starbench.Image(np.stack([(field - 0.01) / 1.5, field, field / 0.6]).astype(np.float32))
    green = image.samples[1].copy()
    result = starbench.fit_to_reference(image, "green")
    assert result["channels"][1]["unchanged"]
    assert result["channels"][0]["scale"] == pytest.approx(1.5, rel=1e-4)
    assert result["channels"][2]["scale"] == pytest.approx(0.6, rel=1e-4)
    assert image.samples[1].tobytes() == green.tobytes()

    colour = make_image(channels=3, seed=5).astype(np.float32)
    luminance = 0.2126 * colour[0] + 0.7152 * colour[1] + 0.0722 * colour[2]
    grey = starbench.Image(((luminance - 0.002) / 3.0)[np.newaxis].astype(np.float32))
    result = starbench.fit_to_reference(grey, starbench.Image(colour))
    assert result["reference_luminance"]
    assert result["channels"][0]["scale"] == pytest.approx(3.0, rel=1e-4)


def test_what_cannot_be_fitted_is_refused():
    image = starbench.Image(make_image(channels=3, seed=6))
    with pytest.raises(starbench.ProcessError, match="Register"):
        starbench.fit_to_reference(image, make_image(channels=3, width=50, seed=6))
    with pytest.raises(starbench.ProcessError, match="split"):
        starbench.fit_to_reference(image, make_image(channels=1, seed=6))
    with pytest.raises(starbench.ParameterError, match="below High limit"):
        starbench.fit_to_reference(image, image, low_limit=0.5, high_limit=0.4)
    with pytest.raises(ValueError, match="red"):
        starbench.fit_to_reference(image, "alpha")


def test_the_command_line_reads_the_reference_from_a_file(tmp_path):
    field = make_image(channels=3, seed=7).astype(np.float32)
    starbench.save_image(starbench.Image(field), tmp_path / "reference.fits")
    starbench.save_image(starbench.Image((field / 2.0).astype(np.float32)), tmp_path / "in.fits")
    output = run_cli("apply", "linear_fit", tmp_path / "in.fits", tmp_path / "out.fits",
                     "--reference", tmp_path / "reference.fits")
    assert output == ""
    result = starbench.load_image(tmp_path / "out.fits")
    np.testing.assert_allclose(result.samples, field, atol=1e-5)
