# SPDX-License-Identifier: GPL-3.0-or-later

"""Documents: layers, masks, blend modes, the selection, processes on a document, the history with
undo and redo, its storage, and the lifetimes of what a document hands out. Results are compared
with the same work done through the plain process functions and with numpy formulas."""

import gc
import inspect
import re
import textwrap
import threading

import numpy as np
import pytest

import starbench
from support import make_image, run_python

D = starbench.DocumentError


# The parameters of midtone_stretch for channels each by themselves and for the single channels'
# own stretches, at their defaults.
CHANNELS_TOGETHER = {"channels_apart": False,
                     "green_black_point": 0.0, "green_midtone": 0.5, "green_white_point": 1.0,
                     "blue_black_point": 0.0, "blue_midtone": 0.5, "blue_white_point": 1.0,
                     **{f"{point}_{colour}": value
                        for colour in ("red", "green", "blue")
                        for point, value in (("black_point", 0.0), ("midtone", 0.5),
                                             ("white_point", 1.0))}}


def document_of(samples=None, **arguments):
    return starbench.Document(make_image() if samples is None else samples, **arguments)


def mix(below, above, weight):
    """The engine's mixing rule for finite samples: in double precision, rounded once."""
    below = np.asarray(below, dtype=np.float64)
    above = np.asarray(above, dtype=np.float64)
    return (below + (above - below) * np.asarray(weight, dtype=np.float64)).astype(np.float32)


def processed(samples, identifier, **parameters):
    """The samples after a plain process function, as a new array."""
    image = starbench.Image(samples)
    starbench.apply(image, identifier, **parameters)
    return image.samples.copy()


def state(document):
    """Everything about a document that undo and redo restore, as plain values."""
    layers = []
    for layer in document.layers:
        layers.append((layer.id, layer.name, layer.kind, layer.parent, layer.visible,
                       layer.opacity, layer.blend_mode, layer.clipped, layer.process,
                       layer.parameters,
                       None if layer.pixels is None else layer.pixels.copy(),
                       None if layer.mask is None else layer.mask.copy()))
    selection = document.selection
    return {
        "shape": document.shape,
        "layers": layers,
        "selection": None if selection is None else (selection.samples.copy(), selection.inverted,
                                                     selection.enabled),
        "keywords": document.keywords,
        "icc_profile": document.icc_profile,
        "active": (document.active_layer, document.mask_selected),
    }


def assert_same_state(a, b):
    assert a.keys() == b.keys()
    for key in a:
        if key == "layers":
            assert len(a[key]) == len(b[key])
            for left, right in zip(a[key], b[key]):
                assert left[:10] == right[:10]
                for x, y in zip(left[10:], right[10:]):
                    assert (x is None) == (y is None)
                    if x is not None:
                        np.testing.assert_array_equal(x, y)
        elif key == "selection":
            assert (a[key] is None) == (b[key] is None)
            if a[key] is not None:
                np.testing.assert_array_equal(a[key][0], b[key][0])
                assert a[key][1:] == b[key][1:]
        else:
            assert a[key] == b[key], key


# --- Making a document ------------------------------------------------------------------------

def test_a_document_from_an_image_copies_samples_and_metadata():
    samples = make_image()
    image = starbench.Image(samples)
    image.keywords = [("OBJECT", "M31", "the object"), ("EXPTIME", 120.0)]
    image.icc_profile = b"profile"
    document = starbench.Document(image)
    assert (document.width, document.height, document.channels) == (53, 37, 3)
    assert document.shape == (3, 37, 53)
    assert document.keywords == image.keywords
    assert document.icc_profile == b"profile"
    assert document.layer_count == 1
    [layer] = document.layers
    assert layer.name == "Image" and layer.kind == "pixel"
    assert (layer.visible, layer.opacity, layer.blend_mode) == (True, 1.0, "normal")
    assert not layer.has_mask and layer.mask is None
    assert layer.process is None and layer.parameters is None
    np.testing.assert_array_equal(layer.pixels, samples)
    assert document.active_layer == layer.id and not document.mask_selected
    assert document.target == starbench.Target(layer.id, "pixels")
    assert document.selection is None
    assert document.history == [] and document.history_position == 0
    assert not document.can_undo and not document.can_redo
    # The document holds a copy: changing the image does not reach it.
    image.samples[:] = 0
    np.testing.assert_array_equal(document.layers[0].pixels, samples)
    assert repr(document) == "<starbench.Document 53x37, 3 channels, 1 layer, 0 of 0 steps applied>"


def test_a_document_from_an_array():
    mono = make_image(channels=1)[0]
    document = starbench.Document(mono)
    assert document.shape == (1, 37, 53)
    np.testing.assert_array_equal(document.layers[0].pixels[0], mono)
    integers = starbench.Document(np.full((2, 3), 7, dtype=np.uint16))
    assert np.all(integers.render() == 7)


@pytest.mark.parametrize("argument,error", [
    (np.zeros((0, 3), dtype=np.float32), ValueError),
    ("image", TypeError),
    (np.zeros((2, 2), dtype=complex), TypeError),
])
def test_a_document_needs_an_image(argument, error):
    with pytest.raises(error):
        starbench.Document(argument)
    with pytest.raises(TypeError, match="HistoryStorage"):
        starbench.Document(make_image(), history_storage="memory")


def test_metadata_changes_are_steps():
    document = document_of()
    document.keywords = [("OBJECT", "M42")]
    document.icc_profile = b"abc"
    assert [step.kind for step in document.history] == ["set_metadata"] * 2
    document.keywords = [starbench.Keyword("OBJECT", "M42")]
    assert len(document.history) == 2  # equal metadata records nothing
    document.undo()
    assert document.icc_profile == b""
    assert document.keywords == [starbench.Keyword("OBJECT", "M42")]
    document.undo()
    assert document.keywords == []
    with pytest.raises(TypeError):
        document.keywords = [5]


def test_the_display_function_travels_with_the_document():
    image = starbench.Image(make_image())
    function = starbench.DisplayFunction(m=(0.1, 0.1, 0.1, 0.5), s=(0.01, 0.01, 0.01, 0.0))
    image.display_function = function
    document = starbench.Document(image)
    assert document.display_function == function
    # Processes leave it as it is; the flattened image has it.
    document.apply("midtone_stretch", midtone=0.2)
    assert document.display_function == function
    assert document.flattened_image().display_function == function
    # Changing it is a step of the history.
    document.display_function = None
    assert document.display_function is None
    assert list(document.history)[-1].kind == "set_metadata"
    steps = len(document.history)
    document.display_function = None
    assert len(document.history) == steps
    document.undo()
    assert document.display_function == function
    with pytest.raises(TypeError):
        document.display_function = "identity"


# --- Layers -----------------------------------------------------------------------------------

def test_layers_are_added_above_the_active_layer_or_at_a_position():
    document = document_of()
    base = document.active_layer
    top = document.add_pixel_layer(make_image(seed=2), name="Stars")
    assert document.layer_ids == [base, top]
    assert document.active_layer == top
    middle = document.add_pixel_layer(starbench.Image(make_image(seed=3)), position=1)
    assert document.layer_ids == [base, middle, top]
    assert document.layer(middle).name == "Layer"
    assert document.active_layer == middle
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.3)
    assert document.layer_ids == [base, middle, curve, top]
    adjustment = document.layer(curve)
    assert adjustment.kind == "adjustment" and adjustment.name == "Histogram Stretch"
    assert adjustment.process == "midtone_stretch" and adjustment.pixels is None
    assert adjustment.parameters == {"black_point": 0.0, "midtone": 0.3, "white_point": 1.0,
                                     **CHANNELS_TOGETHER}
    bottom = document.add_adjustment_layer(starbench.process("curves"), name="Curve",
                                           position=0, points=[(0, 0.1), (1, 1)])
    assert document.layer_at(0).id == bottom
    assert document.layer(bottom).parameters["points"] == ((0.0, 0.1), (1.0, 1.0))
    assert [document.position_of(i) for i in document.layer_ids] == [0, 1, 2, 3, 4]
    assert document.layers[-1].id == top
    assert all(isinstance(i, int) for i in document.layer_ids)
    assert len(set(document.layer_ids)) == 5
    assert [step.kind for step in document.history] == ["add_layer"] * 4
    assert document.history[0].target == starbench.Target(top, "pixels")
    assert document.history[0].description == "Add the pixel layer 'Stars'"
    # The selection as the mask of the new layer, only if asked for.
    document.select_rectangle(1, 1, 4, 3)
    plain = document.add_adjustment_layer("invert")
    assert document.layer(plain).mask is None and document.selection is not None
    weights = np.array(document.selection.samples)
    masked = document.add_adjustment_layer("invert", mask_from_selection=True)
    assert document.selection is None
    assert np.array_equal(np.asarray(document.layer(masked).mask).reshape(-1),
                          weights.reshape(-1))


def test_layer_properties():
    document = document_of()
    base = document.active_layer
    top = document.add_pixel_layer(make_image(seed=2), name="Stars")
    document.rename_layer(top, "Bright stars")
    document.set_layer_visible(top, False)
    document.set_layer_opacity(top, 0.25)
    document.set_layer_blend_mode(top, "screen")
    layer = document.layer(top)
    assert (layer.name, layer.visible, layer.opacity, layer.blend_mode) == (
        "Bright stars", False, 0.25, "screen")
    assert "hidden" in repr(layer) and "screen" in repr(layer) and "0.25" in repr(layer)
    # Showing and hiding is no step.
    kinds = [step.kind for step in document.history]
    assert kinds == ["add_layer", "rename_layer", "set_opacity", "set_blend_mode"]
    # Calls that change nothing record nothing.
    document.rename_layer(top, "Bright stars")
    document.set_layer_visible(top, False)
    document.set_layer_opacity(top, 0.25)
    document.set_layer_blend_mode(top, "screen")
    assert len(document.history) == 4
    document.move_layer(top, 0)
    assert document.layer_ids == [top, base]
    document.move_layer(top, 0)
    assert len(document.history) == 5
    copy = document.duplicate_layer(base)
    assert document.layer(copy).name == "Image copy"
    assert document.layer_ids == [top, base, copy]
    assert document.active_layer == copy
    np.testing.assert_array_equal(document.layer(copy).pixels, document.layer(base).pixels)
    document.remove_layer(copy)
    assert document.layer_ids == [top, base]
    assert document.active_layer == base
    assert document.has_layer(base) and not document.has_layer(copy)
    assert not document.has_layer(-1) and not document.has_layer(2**70)


def test_stars_go_back_onto_the_starless_image_as_one_step():
    # Plain formulas, no random numbers: a smooth starless sky and a few stars on black.
    y, x = np.mgrid[0:37, 0:53].astype(np.float32)
    starless = np.stack([0.05 + 0.002 * x + 0.003 * y + 0.01 * c for c in range(3)])
    starless = starless.astype(np.float32)
    stars = np.where((7 * x + 3 * y) % 11 == 0, np.float32(0.6), np.float32(0.0))
    stars = np.stack([stars * (1.0 - 0.2 * c) for c in range(3)]).astype(np.float32)

    document = starbench.Document(starless)
    added = document.add_pixel_layer(stars, name="Stars", blend_mode="add",
                                     source="M42_stars")
    layer = document.layer(added)
    assert (layer.name, layer.blend_mode, layer.opacity) == ("Stars", "add", 1.0)
    assert [step.kind for step in document.history] == ["add_layer"]
    assert document.history[0].description == (
        "Add the pixel layer 'Stars' from 'M42_stars', blend mode Add")
    # Add: the sum, in double precision and rounded once.
    expected = (starless.astype(np.float64) + stars.astype(np.float64)).astype(np.float32)
    np.testing.assert_array_equal(document.render(), expected)
    # One undo takes the layer away with its mode.
    document.undo()
    assert document.layer_count == 1
    np.testing.assert_array_equal(document.render(), starless)
    document.redo()
    assert document.layer(added).blend_mode == "add"

    # Screen, for stretched data: s + b - s b; at half opacity mixed by the engine's rule.
    screened = starbench.Document(starless)
    top = screened.add_pixel_layer(stars, blend_mode="screen", opacity=0.5)
    assert screened.layer(top).name == "Layer" and screened.layer(top).opacity == 0.5
    assert screened.history[0].description == (
        "Add the pixel layer 'Layer', blend mode Screen, opacity 0.5")
    b = starless.astype(np.float64)
    s = stars.astype(np.float64)
    blended = (b + s - b * s).astype(np.float32)
    np.testing.assert_array_equal(screened.render(), mix(starless, blended, 0.5))

    # A grey stars image goes onto a colour one repeated in every channel, as the docstring says.
    grey = starbench.Document(starless)
    grey.add_pixel_layer(np.repeat(stars[:1], 3, axis=0), blend_mode="add")
    with pytest.raises(D, match="must have the document's size"):
        grey.add_pixel_layer(stars[:1], blend_mode="add")
    with pytest.raises(ValueError, match="no blend mode 'glow'"):
        grey.add_pixel_layer(stars, blend_mode="glow")
    with pytest.raises(D, match="opacity must be a number from 0 to 1"):
        grey.add_pixel_layer(stars, opacity=1.5)
    assert len(grey.history) == 1
    assert "starless image" in starbench.Document.add_pixel_layer.__doc__


def test_showing_and_hiding_is_no_step():
    document = document_of()
    base = document.active_layer
    top = document.add_pixel_layer(make_image(seed=2), name="Stars")
    document.set_layer_opacity(top, 0.5)
    document.apply("midtone_stretch", layer=base, midtone=0.3)
    document.undo()
    document.undo()
    assert (len(document.history), document.history_position) == (3, 1)
    document.set_layer_visible(top, False)
    assert not document.layer(top).visible
    assert (len(document.history), document.history_position) == (3, 1)
    assert document.can_redo
    np.testing.assert_array_equal(document.render(), document.layer(base).pixels)
    # Undo and redo leave the visibility as it is; the undone steps are redone.
    document.redo()
    document.redo()
    assert document.history_position == 3
    assert not document.layer(top).visible
    np.testing.assert_array_equal(document.render(), document.layer(base).pixels)
    document.undo()
    assert not document.layer(top).visible
    document.set_layer_visible(top, True)
    assert document.layer(top).visible and len(document.history) == 3
    assert "set_visibility" not in [step.kind for step in document.history]


def test_blend_modes():
    modes = starbench.blend_modes()
    assert modes == ("normal", "darken", "multiply", "colour_burn", "linear_burn", "lighten",
                     "screen", "colour_dodge", "add", "overlay", "soft_light", "hard_light",
                     "vivid_light", "linear_light", "pin_light", "difference", "exclusion",
                     "subtract", "divide", "hue", "saturation", "colour", "luminosity")
    assert starbench.blend_mode_name("soft_light") == "Soft light"
    assert starbench.blend_mode_name("colour_dodge") == "Colour dodge"
    assert all(starbench.blend_mode_name(mode) for mode in modes)
    with pytest.raises(ValueError, match="no blend mode 'glow'"):
        starbench.blend_mode_name("glow")
    document = document_of()
    with pytest.raises(ValueError, match="'normal', 'darken', 'multiply'"):
        document.set_layer_blend_mode(document.active_layer, "glow")
    with pytest.raises(TypeError):
        document.set_layer_blend_mode(document.active_layer, 1)
    assert document.history == []
    # Every mode is set and read back by its identifier, as one step named by the mode's name.
    top = document.add_pixel_layer(make_image(seed=2))
    for mode in modes[1:]:
        document.set_layer_blend_mode(top, mode)
        assert document.layer(top).blend_mode == mode
        assert document.history[-1].description.endswith(starbench.blend_mode_name(mode))
    added = document.add_pixel_layer(make_image(seed=3), blend_mode="vivid_light")
    assert document.layer(added).blend_mode == "vivid_light"


def test_masks():
    document = document_of()
    layer = document.active_layer
    mask = np.linspace(0, 1, 37 * 53, dtype=np.float32).reshape(37, 53)
    document.set_layer_mask(layer, mask)
    snapshot = document.layer(layer)
    assert snapshot.has_mask
    assert snapshot.mask.shape == (1, 37, 53)
    np.testing.assert_array_equal(snapshot.mask[0], mask)
    # An Image of shape (1, height, width) works too.
    document.set_layer_mask(layer, starbench.Image(mask[None] * np.float32(0.5)))
    np.testing.assert_array_equal(document.layer(layer).mask[0], mask * np.float32(0.5))
    document.set_active_layer(layer, mask=True)
    assert document.mask_selected
    assert document.target == starbench.Target(layer, "mask")
    document.remove_layer_mask(layer)
    assert not document.layer(layer).has_mask and document.layer(layer).mask is None
    assert not document.mask_selected
    assert [step.kind for step in document.history] == ["set_mask", "set_mask", "remove_mask"]
    with pytest.raises(D, match="has no mask"):
        document.remove_layer_mask(layer)
    with pytest.raises(D, match="no mask"):
        document.set_active_layer(layer, mask=True)


def test_mask_from_another_image():
    document = document_of()
    layer = document.active_layer
    # The grey of a colour image, as the program makes a mask from another open image.
    y, x = np.mgrid[0:37, 0:53].astype(np.float32)
    other = np.stack([x / 53, y / 37, (x + y) / 90]).astype(np.float32)
    weights = starbench.grey_weights(starbench.Image(other))
    document.set_layer_mask(layer, weights, source="Lum")
    np.testing.assert_array_equal(document.layer(layer).mask, weights.samples)
    assert document.history[-1].description == "Add a mask from 'Lum' to the layer 'Image'"
    document.set_layer_mask(layer, np.full((37, 53), 0.5), source="Stars")
    assert document.history[-1].description == (
        "Replace the mask of the layer 'Image' with one from 'Stars'")
    assert [step.kind for step in document.history] == ["set_mask", "set_mask"]
    document.undo()
    np.testing.assert_array_equal(document.layer(layer).mask, weights.samples)


def test_mask_switched_off_and_on():
    document = document_of()
    base = document.active_layer
    top = document.add_pixel_layer(make_image(seed=2), name="Stars")
    document.set_layer_opacity(top, 0.5)
    mask = np.linspace(0, 1, 37 * 53, dtype=np.float32).reshape(37, 53)
    document.set_layer_mask(top, mask)
    assert document.layer(top).mask_enabled and document.layer(base).mask_enabled
    masked = document.render()
    bare = document.copy()
    bare.remove_layer_mask(top)
    document.apply("midtone_stretch", layer=base, midtone=0.3)
    document.undo()
    steps = (len(document.history), document.history_position)

    # Off: rendered exactly as without the mask, which the layer keeps; no step.
    document.set_layer_mask_enabled(top, False)
    layer = document.layer(top)
    assert not layer.mask_enabled and layer.has_mask
    np.testing.assert_array_equal(layer.mask[0], mask)
    assert "mask off" in repr(layer)
    np.testing.assert_array_equal(document.render(), bare.render())
    assert (len(document.history), document.history_position) == steps
    assert document.can_redo
    document.set_layer_mask_enabled(top, False)
    assert (len(document.history), document.history_position) == steps

    # The eraser on the pixels is refused; on the mask it paints as on any mask.
    path = [(5.0, 5.0), (30.0, 20.0)]
    with pytest.raises(D, match="switched off"):
        document.erase_stroke(path, layer=top)
    assert document.erase_stroke(path, layer=top, mask=True) is True
    assert not document.layer(top).mask_enabled
    document.undo()

    # Undo and redo leave the switch as it is; on again, the picture with the mask.
    document.redo()
    assert not document.layer(top).mask_enabled
    document.undo()
    document.set_layer_mask_enabled(top, True)
    assert document.layer(top).mask_enabled and "mask off" not in repr(document.layer(top))
    np.testing.assert_array_equal(document.render(), masked)
    with pytest.raises(D, match="has no mask"):
        document.set_layer_mask_enabled(base, False)


@pytest.mark.parametrize("mask,message", [
    (np.full((37, 53), 1.5), "values from 0 to 1"),
    (np.full((37, 53), np.nan), "values from 0 to 1"),
    (np.zeros((36, 53)), "is 53 x 36 pixels with 1 channel"),
    (np.zeros((2, 37, 53)), "2 channels"),
])
def test_mask_errors(mask, message):
    document = document_of()
    with pytest.raises(D, match=message):
        document.set_layer_mask(document.active_layer, mask)
    assert document.history == [] and not document.layers[0].has_mask


def test_adjustment_parameters():
    document = document_of()
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.3, black_point=0.01)
    document.set_adjustment_parameters(curve, midtone=0.2)
    # Parameters that are not given take their defaults, as for the process functions.
    assert document.layer(curve).parameters == {"black_point": 0.0, "midtone": 0.2,
                                                "white_point": 1.0, **CHANNELS_TOGETHER}
    parameters = document.layer(curve).parameters
    document.set_adjustment_parameters(curve, **parameters)
    assert len(document.history) == 2  # equal parameters record nothing
    document.set_adjustment_parameters(curve, **{**parameters, "white_point": 0.9})
    assert document.layer(curve).parameters["white_point"] == 0.9
    assert document.history[-1].kind == "set_adjustment_parameters"
    with pytest.raises(D, match="is a pixel layer"):
        document.set_adjustment_parameters(document.layers[0], midtone=0.2)
    with pytest.raises(starbench.ParameterError, match="outside the allowed range"):
        document.set_adjustment_parameters(curve, midtone=2.0)
    with pytest.raises(starbench.ParameterError, match="no such parameter"):
        document.set_adjustment_parameters(curve, radius=2.0)
    assert len(document.history) == 3


@pytest.mark.parametrize("process,error,message", [
    ("crop", starbench.ProcessError, "image size"),
    ("star_selection", starbench.ProcessError, "makes a selection"),
    ("no_such_process", KeyError, "no process 'no_such_process'"),
])
def test_processes_that_cannot_be_adjustment_layers(process, error, message):
    document = document_of()
    with pytest.raises(error, match=message):
        document.add_adjustment_layer(process)
    assert document.layer_count == 1 and document.history == []


def test_layer_errors():
    document = document_of()
    only = document.active_layer
    with pytest.raises(D, match="no layer with identifier 99"):
        document.layer(99)
    with pytest.raises(D, match="no layer with identifier -1"):
        document.rename_layer(-1, "x")
    with pytest.raises(TypeError, match="identifier"):
        document.layer("Image")
    with pytest.raises(TypeError, match="identifier"):
        document.layer(True)
    with pytest.raises(D, match="pixel layer"):
        document.remove_layer(only)
    with pytest.raises(D, match="is 53 x 36 pixels with 3 channels"):
        document.add_pixel_layer(np.zeros((3, 36, 53)))
    with pytest.raises(D, match="with 1 channel, but"):
        document.add_pixel_layer(np.zeros((37, 53)))
    with pytest.raises(D, match="Position 3"):
        document.add_pixel_layer(make_image(), position=3)
    with pytest.raises(D, match="Position -1"):
        document.add_pixel_layer(make_image(), position=-1)
    with pytest.raises(D, match="no layer at position 1"):
        document.layer_at(1)
    with pytest.raises(D, match="Position -1"):
        document.layer_at(-1)
    with pytest.raises(D, match="Position"):
        document.move_layer(only, 1)
    with pytest.raises(D, match="opacity"):
        document.set_layer_opacity(only, 1.5)
    with pytest.raises(D, match="opacity"):
        document.set_layer_opacity(only, float("nan"))
    assert document.history == [] and document.layer_count == 1
    assert issubclass(D, RuntimeError)


# --- Processes on a document ------------------------------------------------------------------

def test_apply_by_the_target_rule_equals_the_process_function():
    samples = make_image()
    document = document_of(samples)
    document.apply("midtone_stretch", midtone=0.2)
    expected = processed(samples, "midtone_stretch", midtone=0.2)
    np.testing.assert_array_equal(document.layers[0].pixels, expected)
    np.testing.assert_array_equal(document.render(), expected)
    [step] = document.history
    assert step.kind == "process" and step.process == "midtone_stretch"
    assert step.parameters == {"black_point": 0.0, "midtone": 0.2, "white_point": 1.0,
                               **CHANNELS_TOGETHER}
    assert step.target == starbench.Target(document.active_layer, "pixels")
    assert step.replayable and not step.on_selection and step.selection_combination is None
    assert step.description == "Histogram Stretch on 'Image'"
    # By declaration as well.
    document.apply(starbench.process("gaussian_blur"), radius=1.5)
    np.testing.assert_array_equal(document.render(),
                                  processed(expected, "gaussian_blur", radius=1.5))


def test_apply_on_an_adjustment_layer_acts_on_the_pixel_layer_below():
    samples = make_image()
    document = document_of(samples)
    base = document.active_layer
    curve = document.add_adjustment_layer("midtone_stretch")
    assert document.target == starbench.Target(base, "pixels")
    document.apply("gaussian_blur", radius=1.0)
    np.testing.assert_array_equal(document.layer(base).pixels,
                                  processed(samples, "gaussian_blur", radius=1.0))
    assert document.layer(curve).pixels is None


def test_apply_to_all_layers_is_one_step():
    samples = make_image()
    stars = make_image(seed=5)
    document = document_of(samples)
    base = document.active_layer
    top = document.add_pixel_layer(stars)
    document.add_adjustment_layer("invert")
    document.apply("auto_stretch", all_layers=True)
    # Each layer measured and stretched by itself; the adjustment layer is left as it is.
    np.testing.assert_array_equal(document.layer(base).pixels, processed(samples, "auto_stretch"))
    np.testing.assert_array_equal(document.layer(top).pixels, processed(stars, "auto_stretch"))
    step = document.history[-1]
    assert step.all_layers and step.target is None
    assert step.description.startswith("Auto Stretch on all 2 layers")
    document.undo()
    np.testing.assert_array_equal(document.layer(base).pixels, samples)
    np.testing.assert_array_equal(document.layer(top).pixels, stars)
    with pytest.raises(ValueError, match="all_layers"):
        document.apply("auto_stretch", all_layers=True, layer=base)
    with pytest.raises(starbench.ProcessError, match="every layer"):
        document.apply("crop", all_layers=True)


def test_apply_to_a_named_layer_or_mask():
    samples = make_image()
    stars = make_image(seed=5)
    document = document_of(samples)
    base = document.active_layer
    top = document.add_pixel_layer(stars)
    document.apply("arcsinh_stretch", layer=base, strength=10.0)
    np.testing.assert_array_equal(document.layer(base).pixels,
                                  processed(samples, "arcsinh_stretch", strength=10.0))
    np.testing.assert_array_equal(document.layer(top).pixels, stars)
    mask = np.full((37, 53), 0.5, dtype=np.float32)
    mask[10:20, 10:30] = 1.0
    document.set_layer_mask(top, mask)
    document.apply("gaussian_blur", layer=document.layer(top), mask=True, radius=2.0)
    np.testing.assert_array_equal(document.layer(top).mask,
                                  processed(mask, "gaussian_blur", radius=2.0))
    assert document.history[-1].target == starbench.Target(top, "mask")
    with pytest.raises(ValueError, match="mask=True needs the layer"):
        document.apply("gaussian_blur", mask=True)
    with pytest.raises(D, match="has no mask"):
        document.apply("gaussian_blur", layer=base, mask=True)
    curve = document.add_adjustment_layer("midtone_stretch")
    with pytest.raises(D):
        document.apply("gaussian_blur", layer=curve)


def test_apply_keeping_the_background_as_an_image_or_a_layer():
    samples = make_image(height=90, width=120)
    corrected = processed(samples, "gradient_removal")
    background = processed(samples, "gradient_removal", result="background")
    document = document_of(samples)
    assert document.apply("gradient_removal") is None
    assert document.history[-1].kept_model == "none"
    # As an image of its own: the result of Result: Background model, and the image corrected.
    document = document_of(samples)
    model = document.apply("gradient_removal", keep_model="separate_image")
    np.testing.assert_array_equal(model.samples, background)
    np.testing.assert_array_equal(document.render(), corrected)
    assert document.history[-1].kept_model == "separate_image"
    # As a layer that corrects: the pixels stay, the composite is the corrected image.
    document = document_of(samples)
    base = document.active_layer
    assert document.apply("gradient_removal", keep_model="layer", correction="divide") is None
    [step] = document.history
    assert step.kind == "process" and step.kept_model == "layer"
    assert step.description.startswith("Gradient Removal on 'Image' as the layer 'Background'")
    layer = document.layers[1]
    assert layer.name == "Background" and layer.blend_mode == "divide"
    np.testing.assert_array_equal(document.layer(base).pixels, samples)
    np.testing.assert_array_equal(document.render(),
                                  processed(samples, "gradient_removal", correction="divide"))
    np.testing.assert_array_equal(
        layer.pixels, processed(samples, "gradient_removal", correction="divide",
                                result="correction"))
    document.undo()
    assert len(document.layers) == 1
    with pytest.raises(ValueError, match="keep_model must be"):
        document.apply("gradient_removal", keep_model="beside")
    with pytest.raises(ValueError, match="target rule"):
        document.apply("gradient_removal", layer=base, keep_model="layer")
    with pytest.raises(D, match="keeps no model"):
        document.apply("gradient_removal", keep_model="layer", result="background")


def test_apply_through_a_selection_mixes_by_the_weights():
    samples = make_image()
    weights = np.random.default_rng(4).random((37, 53)).astype(np.float32)
    weights[0, :3] = [0.0, 1.0, 0.5]
    document = document_of(samples)
    document.set_selection(weights)
    document.apply("midtone_stretch", midtone=0.1)
    full = processed(samples, "midtone_stretch", midtone=0.1)
    result = document.layers[0].pixels
    np.testing.assert_array_equal(result, mix(samples, full, weights[None]))
    np.testing.assert_array_equal(result[:, 0, 0], samples[:, 0, 0])
    np.testing.assert_array_equal(result[:, 0, 1], full[:, 0, 1])
    # Switched off, the selection does not limit the process; inverted, it acts elsewhere.
    document.set_selection_enabled(False)
    assert document.selection.enabled is False
    document.apply("midtone_stretch", midtone=0.4)
    np.testing.assert_array_equal(document.layers[0].pixels,
                                  processed(result, "midtone_stretch", midtone=0.4))
    assert [s.kind for s in document.history] == ["set_selection", "process", "switch_selection",
                                                  "process"]


def test_a_process_that_changes_the_size_acts_on_the_whole_image():
    samples = make_image()
    document = document_of(samples)
    base = document.active_layer
    top = document.add_pixel_layer(make_image(seed=9))
    mask = np.random.default_rng(2).random((37, 53)).astype(np.float32)
    document.set_layer_mask(top, mask)
    weights = np.random.default_rng(3).random((37, 53)).astype(np.float32)
    document.set_selection(weights)
    document.invert_selection()
    document.apply("crop", left=5, top=4, width=20, height=10)
    assert document.shape == (3, 10, 20)
    assert document.layer_ids == [base, top]
    np.testing.assert_array_equal(document.layer(base).pixels,
                                  processed(samples, "crop", left=5, top=4, width=20, height=10))
    np.testing.assert_array_equal(document.layer(top).mask[0], mask[4:14, 5:25])
    selection = document.selection
    np.testing.assert_array_equal(selection.samples[0], weights[4:14, 5:25])
    assert selection.inverted
    step = document.history[-1]
    assert step.kind == "whole_image_process" and step.target is None
    assert step.description == "Crop on the whole image"
    with pytest.raises(starbench.ProcessError):
        document.apply("crop", layer=base, width=5, height=5)
    document.undo()
    assert document.shape == (3, 37, 53)
    np.testing.assert_array_equal(document.layer(base).pixels, samples)


def test_a_failed_process_leaves_the_document_as_it_was():
    document = starbench.Document(np.zeros((3, 10, 10), dtype=np.float32))
    document.add_adjustment_layer("midtone_stretch")
    before = state(document)
    history = len(document.history)
    with pytest.raises(starbench.ProcessError, match="Auto Stretch"):
        document.apply("auto_stretch")
    with pytest.raises(starbench.ParameterError) as error:
        document.apply("midtone_stretch", midtone=5.0)
    assert error.value.parameter == "midtone"
    with pytest.raises(starbench.ParameterError, match="no such parameter"):
        document.apply("midtone_stretch", layer_name="x")
    with pytest.raises(KeyError, match="no process"):
        document.apply("no_such_process")
    with pytest.raises(TypeError, match="identifier of a process"):
        document.apply(5)
    with pytest.raises(ValueError, match="threads"):
        document.apply("midtone_stretch", threads=-1)
    with pytest.raises(ValueError, match="max_tile_pixels"):
        document.apply("midtone_stretch", max_tile_pixels=-1)
    with pytest.raises(TypeError, match="progress"):
        document.apply("midtone_stretch", progress=5)
    with pytest.raises(TypeError, match="GpuDevice"):
        document.apply("midtone_stretch", device="gpu")
    assert len(document.history) == history
    assert_same_state(state(document), before)


def test_no_process_parameter_takes_the_name_of_a_document_argument():
    reserved = {"layer", "mask", "name", "position", "combination", "process"}
    reserved |= set(starbench.EXECUTION_OPTIONS)
    for declaration in starbench.processes():
        assert not reserved & {p.identifier for p in declaration.parameters}, \
            declaration.identifier


# --- Flattening -------------------------------------------------------------------------------

def test_an_adjustment_layer_renders_as_the_process_on_what_lies_below():
    samples = make_image()
    document = document_of(samples)
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.15)
    stretched = processed(samples, "midtone_stretch", midtone=0.15)
    np.testing.assert_array_equal(document.render(), stretched)
    document.set_layer_opacity(curve, 0.3)
    np.testing.assert_array_equal(document.render(), mix(samples, stretched, 0.3))
    mask = np.random.default_rng(7).random((37, 53)).astype(np.float32)
    document.set_layer_mask(curve, mask)
    weight = np.float64(0.3) * mask.astype(np.float64)
    np.testing.assert_array_equal(document.render(), mix(samples, stretched, weight[None]))
    document.set_layer_visible(curve, False)
    np.testing.assert_array_equal(document.render(), samples)
    # The document's sequence, done by hand with process functions and numpy.
    document.set_layer_visible(curve, True)
    document.remove_layer_mask(curve)
    document.set_layer_opacity(curve, 1.0)
    document.set_adjustment_parameters(curve, midtone=0.3)
    blur = document.add_adjustment_layer("gaussian_blur", radius=1.0)
    document.set_layer_opacity(blur, 0.5)
    first = processed(samples, "midtone_stretch", midtone=0.3)
    second = processed(first, "gaussian_blur", radius=1.0)
    np.testing.assert_array_equal(document.render(), mix(first, second, 0.5))


def colour_dodge(b, s):
    """Colour dodge by the formula of layer.h: b / (1 - s) kept between min(0, b) and max(1, b);
    for s >= 1 max(1, b) where b > 0 and b otherwise; b = 0 stays."""
    black, white = np.minimum(0.0, b), np.maximum(1.0, b)
    with np.errstate(divide="ignore", invalid="ignore"):
        quotient = np.clip(b / (1.0 - s), black, white)
    pole = np.where(b > 0.0, white, b)
    return np.where(b == 0.0, b, np.where(s >= 1.0, pole, quotient))


def colour_burn(b, s):
    """Colour burn by the formula of layer.h: (b - (1 - s)) / s kept between min(0, b) and
    max(1, b); for s <= 0 min(0, b) where b < 1 and b otherwise; b = 1 stays."""
    black, white = np.minimum(0.0, b), np.maximum(1.0, b)
    with np.errstate(divide="ignore", invalid="ignore"):
        quotient = np.clip((b - (1.0 - s)) / s, black, white)
    pole = np.where(b < 1.0, black, b)
    return np.where(b == 1.0, b, np.where(s <= 0.0, pole, quotient))


def pin_light(b, s):
    """Pin light by the formula of layer.h: b kept between min(0, b) + d and max(1, b) + d with
    d = (2 s - 1) (max(1, b) - min(0, b))."""
    black, white = np.minimum(0.0, b), np.maximum(1.0, b)
    shift = (2.0 * s - 1.0) * (white - black)
    return np.clip(b, black + shift, white + shift)


@pytest.mark.parametrize("mode,formula", [
    ("normal", lambda b, s: s),
    ("multiply", lambda b, s: b * s),
    ("screen", lambda b, s: b + s - b * s),
    ("add", lambda b, s: b + s),
    ("subtract", lambda b, s: b - s),
    ("divide", lambda b, s: b / s),
    ("difference", lambda b, s: np.abs(b - s)),
    ("darken", lambda b, s: np.minimum(b, s)),
    ("lighten", lambda b, s: np.maximum(b, s)),
    ("exclusion", lambda b, s: (b + s) - 2.0 * b * s),
    ("linear_burn", lambda b, s: b + (s - 1.0)),
    ("linear_light", lambda b, s: b + (2.0 * s - 1.0)),
    ("colour_dodge", lambda b, s: colour_dodge(b, s)),
    ("colour_burn", lambda b, s: colour_burn(b, s)),
    ("vivid_light", lambda b, s: np.where(s <= 0.5, colour_burn(b, 2.0 * s),
                                          colour_dodge(b, 2.0 * s - 1.0))),
    ("pin_light", lambda b, s: pin_light(b, s)),
])
def test_blend_modes_of_pixel_layers_match_their_formulas(mode, formula):
    below = make_image(seed=1)
    above = make_image(seed=2)
    document = document_of(below)
    top = document.add_pixel_layer(above)
    document.set_layer_blend_mode(top, mode)
    assert document.history[-1].kind == "set_blend_mode" or mode == "normal"
    blended = formula(below.astype(np.float64), above.astype(np.float64)).astype(np.float32)
    np.testing.assert_array_equal(document.render(), blended)
    document.set_layer_opacity(top, 0.4)
    np.testing.assert_array_equal(document.render(), mix(below, blended, 0.4))


def test_render_returns_a_read_only_view_and_uses_its_cache():
    samples = make_image()
    document = document_of(samples)
    composite = document.render()
    assert composite.dtype == np.float32 and composite.shape == (3, 37, 53)
    assert not composite.flags.writeable
    with pytest.raises(ValueError):
        composite[0, 0, 0] = 1.0
    with pytest.raises(ValueError):
        composite.flags.writeable = True
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.2)
    document.set_layer_opacity(curve, 0.5)
    document.render()
    statistics = document.last_render_statistics
    assert (statistics.computed_layers, statistics.processed_layers) == (1, 1)
    assert statistics.device_layers == 0  # no device given
    document.render()
    statistics = document.last_render_statistics
    assert (statistics.computed_layers, statistics.reused_layers) == (0, 1)
    assert statistics.processed_layers == 0
    assert "reused_layers=1" in repr(statistics)
    assert document.render_cache_memory > 0
    assert document.render_cache_limit == 2 << 30
    document.render_cache_limit = 0
    assert document.render_cache_memory == 0
    with pytest.raises(ValueError):
        document.render_cache_limit = -1
    document.render_cache_limit = 1 << 30
    document.render()
    document.drop_render_cache()
    assert document.render_cache_memory == 0
    assert [s.kind for s in document.history] == ["add_layer", "set_opacity"]
    # The first composite was the layer's own samples; it keeps them.
    np.testing.assert_array_equal(composite, samples)


def test_showing_a_layer_again_computes_nothing():
    samples = make_image()
    document = document_of(samples)
    lower = document.add_adjustment_layer("midtone_stretch", midtone=0.2)
    upper = document.add_adjustment_layer("midtone_stretch", midtone=0.4)
    shown = document.render().copy()
    document.set_layer_visible(upper, False)
    hidden = document.render().copy()
    assert document.last_render_statistics.computed_layers == 0
    document.set_layer_visible(upper, True)
    np.testing.assert_array_equal(document.render(), shown)
    assert document.last_render_statistics.computed_layers == 0
    # In the middle, only the layer above it is computed.
    document.set_layer_visible(lower, False)
    document.render()
    assert document.last_render_statistics.computed_layers == 1
    document.set_layer_visible(lower, True)
    np.testing.assert_array_equal(document.render(), shown)
    statistics = document.last_render_statistics
    assert (statistics.computed_layers, statistics.processed_layers) == (1, 1)
    assert not np.array_equal(hidden, shown)


def test_flattened_image_has_the_metadata():
    image = starbench.Image(make_image())
    image.keywords = [("OBJECT", "M31")]
    document = starbench.Document(image)
    document.add_adjustment_layer("midtone_stretch", midtone=0.2)
    flat = document.flattened_image()
    assert isinstance(flat, starbench.Image)
    assert flat.keywords == image.keywords
    np.testing.assert_array_equal(flat.samples,
                                  processed(image.samples, "midtone_stretch", midtone=0.2))
    flat.samples[:] = 0  # an independent image
    assert np.any(document.render() != 0)


# --- Selection --------------------------------------------------------------------------------

def test_set_get_invert_and_clear_the_selection():
    document = document_of()
    weights = np.random.default_rng(1).random((37, 53)).astype(np.float32)
    document.set_selection(weights)
    selection = document.selection
    assert isinstance(selection, starbench.Selection)
    assert selection.samples.shape == (1, 37, 53) and not selection.samples.flags.writeable
    np.testing.assert_array_equal(selection.weights[0], weights)
    assert selection.weights.flags.writeable
    assert selection.weight(3, 2) == pytest.approx(float(weights[2, 3]), abs=0)
    with pytest.raises(IndexError):
        selection.weight(53, 0)
    assert not selection.inverted and selection.enabled
    document.invert_selection()
    inverted = document.selection
    assert inverted.inverted
    np.testing.assert_array_equal(inverted.samples[0], weights)
    np.testing.assert_array_equal(inverted.weights[0],
                                  (1.0 - weights.astype(np.float64)).astype(np.float32))
    assert inverted.weight(3, 2) == 1.0 - float(weights[2, 3])
    document.invert_selection()
    np.testing.assert_array_equal(document.selection.weights[0], weights)
    document.set_selection(starbench.Image(weights[None]), description="From another image")
    assert document.history[-1].description == "From another image"
    document.clear_selection()
    assert document.selection is None
    document.clear_selection()  # nothing to clear: no step
    assert [s.kind for s in document.history] == ["set_selection", "invert_selection",
                                                  "invert_selection", "set_selection",
                                                  "clear_selection"]
    # Snapshots keep their values.
    np.testing.assert_array_equal(selection.samples[0], weights)
    assert inverted.inverted


@pytest.mark.parametrize("weights,message", [
    (np.full((37, 53), -0.1), "values from 0 to 1"),
    (np.full((37, 53), np.nan), "values from 0 to 1"),
    (np.zeros((37, 52)), "52 x 37 pixels"),
    (np.zeros((3, 37, 53)), "3 channels"),
])
def test_selection_errors(weights, message):
    document = document_of()
    with pytest.raises(D, match=message):
        document.set_selection(weights)
    for change in (document.invert_selection, lambda: document.set_selection_enabled(False),
                   lambda: document.feather_selection(2.0)):
        with pytest.raises(D, match="no selection|There is no selection"):
            change()
    assert document.history == [] and document.selection is None


def test_shape_selections():
    document = starbench.Document(np.zeros((1, 6, 8), dtype=np.float32))
    document.select_rectangle(1.5, 1, 3.25, 3)
    expected = np.zeros((6, 8), dtype=np.float32)
    expected[1:3, 1] = 0.5
    expected[1:3, 2] = 1.0
    expected[1:3, 3] = 0.25
    np.testing.assert_array_equal(document.selection.samples[0], expected)
    assert document.history[-1].description == "Rectangle selection"
    assert document.history[-1].kind == "set_selection"
    assert not document.history[-1].replayable
    # Corners in any order, and add: w + (1 - w) r.
    document.select_rectangle(4, 3, 2, 1, combination="add")
    other = np.zeros((6, 8), dtype=np.float32)
    other[1:3, 2:4] = 1.0
    np.testing.assert_array_equal(document.selection.samples[0],
                                  mix(expected, 1.0, other))
    document.select_ellipse(0, 0, 8, 6, combination="intersect")
    assert document.history[-1].description == "Intersect the selection with an ellipse"
    document.select_polygon([(0, 0), (8, 0), (8, 6)], combination="subtract")
    document.select_lasso(np.array([[0, 0], [8, 0], [8, 6], [0, 6]]), feather=1.0)
    np.testing.assert_allclose(document.selection.samples[0], 1.0, atol=1e-6)
    assert document.history[-1].description == "Lasso selection (feather 1 px)"
    # A shape outside the image selects nothing.
    document.select_rectangle(100, 100, 200, 200)
    assert np.all(document.selection.samples == 0)


@pytest.mark.parametrize("call,error,message", [
    (lambda d: d.select_rectangle(0, 0, float("inf"), 2), D, "coordinate inf; coordinates"),
    (lambda d: d.select_rectangle(0, 0, 2e9, 2), D, "-1e9 to 1e9"),
    (lambda d: d.select_rectangle(0, 0, 2, 2, feather=0.1), D, "feather|0.3"),
    (lambda d: d.select_rectangle(0, 0, 2, 2, combination="union"), ValueError, "combination"),
    (lambda d: d.select_polygon([(0, 0), (1, 1, 1)]), TypeError, "point 2"),
    (lambda d: d.select_polygon([(0, 0), (True, 1)]), TypeError, "point 2"),
    (lambda d: d.select_polygon("0,0 1,1"), TypeError, "sequence"),
    (lambda d: d.select_lasso([(0, 0), (10**400, 1), (2, 2)]), D, "coordinate inf"),
])
def test_shape_selection_errors(call, error, message):
    document = document_of()
    with pytest.raises(error, match=message):
        call(document)
    assert document.history == [] and document.selection is None


def test_feather_grow_and_shrink_equal_the_processes_on_the_weights():
    weights = np.zeros((37, 53), dtype=np.float32)
    weights[10:25, 15:40] = 1.0
    weights[12, 17] = 0.5
    document = document_of()
    document.set_selection(weights)
    document.feather_selection(2.0)
    feathered = processed(weights, "gaussian_blur", radius=2.0)
    np.testing.assert_array_equal(document.selection.samples, feathered)
    assert document.history[-1].description == "Feather the selection (radius 2 px)"
    assert document.history[-1].on_selection and document.history[-1].replayable
    assert document.history[-1].kind == "process_on_selection"
    document.grow_selection(1.5)
    grown = processed(feathered, "morphological_filter", operation="dilate", radius=1.5)
    np.testing.assert_array_equal(document.selection.samples, grown)
    document.shrink_selection(1.5)
    shrunk = processed(grown, "morphological_filter", operation="erode", radius=1.5)
    np.testing.assert_array_equal(document.selection.samples, shrunk)
    document.apply_to_selection("gaussian_blur", radius=1.0)
    np.testing.assert_array_equal(document.selection.samples,
                                  processed(shrunk, "gaussian_blur", radius=1.0))
    # An inverted selection: the process acts on what is selected, and the result is not
    # inverted.
    document.invert_selection()
    before = document.selection.weights
    document.apply_to_selection("gaussian_blur", radius=1.0)
    assert not document.selection.inverted
    np.testing.assert_array_equal(document.selection.samples,
                                  processed(before, "gaussian_blur", radius=1.0))
    with pytest.raises(starbench.ParameterError, match="0.3 to 5000"):
        document.feather_selection(0.1)


def test_feather_beyond_radius_100_and_grow_and_shrink_up_to_100():
    # A single selected pixel on a line of 4096: the feathered weights are the Gaussian Blur of
    # the selection, within 0..1, and 0 beyond the reach of 4 radii.
    weights = np.zeros((1, 4096), dtype=np.float32)
    weights[0, 100] = 1.0
    for radius in (101.0, 5000.0):
        document = document_of(np.ones((1, 4096), dtype=np.float32))
        document.set_selection(weights)
        document.feather_selection(radius)
        feathered = document.selection.samples
        np.testing.assert_array_equal(feathered, processed(weights, "gaussian_blur",
                                                           radius=radius))
        assert feathered.min() >= 0.0 and feathered.max() <= 1.0
        if radius == 101.0:
            assert not feathered[0, 100 + 405:].any()
    # A feathered rectangle equals its coverage blurred and limited to 0..1.
    document = document_of(np.ones((40, 600), dtype=np.float32))
    document.select_rectangle(10, 5, 20, 30, feather=101.0)
    coverage = np.zeros((40, 600), dtype=np.float32)
    coverage[5:30, 10:20] = 1.0
    np.testing.assert_array_equal(
        document.selection.samples,
        np.clip(processed(coverage, "gaussian_blur", radius=101.0), 0.0, 1.0))
    assert not document.selection.samples[:, 20 + 404:].any()
    document.select_rectangle(10, 5, 20, 30, feather=5000.0)
    with pytest.raises(starbench.ParameterError, match="0.3 to 5000"):
        document.feather_selection(5000.5)
    with pytest.raises(starbench.ParameterError):
        document.grow_selection(100.5)
    with pytest.raises(starbench.ParameterError):
        document.shrink_selection(100.5)
    document.grow_selection(100.0)


def test_select_by_a_process_on_the_composite():
    samples = make_image()
    document = document_of(samples)
    document.add_adjustment_layer("midtone_stretch", midtone=0.2)
    document.select("brightness_selection", lower=0.3, upper=1.0, brightness="samples")
    composite = document.render()
    expected = processed(composite, "brightness_selection", lower=0.3, upper=1.0,
                         brightness="samples")
    np.testing.assert_array_equal(document.selection.samples, expected)
    step = document.history[-1]
    assert step.kind == "select_by_process" and step.selection_combination == "replace"
    assert step.process == "brightness_selection" and step.parameters["lower"] == 0.3
    first = document.selection.samples.copy()
    document.select("brightness_selection", combination="intersect", lower=0.1, upper=0.6,
                    brightness="samples")
    second = processed(composite, "brightness_selection", lower=0.1, upper=0.6,
                       brightness="samples")
    np.testing.assert_array_equal(document.selection.samples, mix(first, 0.0,
                                                                  1.0 - second.astype(np.float64)))
    assert document.history[-1].selection_combination == "intersect"
    with pytest.raises(starbench.ProcessError, match="selection"):
        document.select("midtone_stretch")
    with pytest.raises(ValueError, match="combination"):
        document.select("star_selection", combination="xor")


def test_selection_mask_image_and_selection_image():
    samples = make_image()
    image = starbench.Image(samples)
    image.keywords = [("OBJECT", "M31", "the object")]
    document = starbench.Document(image)
    mask = document.selection_mask_image("brightness_selection", name="M31", lower=0.3,
                                         upper=1.0, brightness="samples")
    assert isinstance(mask, starbench.Image) and mask.shape == (1, 37, 53)
    assert document.selection is None and len(document.history) == 0
    keywords = [(keyword.name, keyword.value, keyword.comment) for keyword in mask.keywords]
    assert ("OBJECT", "M31", "the object") in keywords
    assert ("HISTORY", None,
            "Starbench brightness_selection: the selection of M31 as a mask image") in keywords
    document.select("brightness_selection", lower=0.3, upper=1.0, brightness="samples")
    np.testing.assert_array_equal(mask.samples, document.selection.samples)
    document.feather_selection(2.0)
    document.invert_selection()
    weights = document.selection_image(name="M31")
    np.testing.assert_array_equal(
        weights.samples[0],
        (1.0 - document.selection.samples[0].astype(np.float64)).astype(np.float32))
    other = document_of(samples)
    other.set_selection(starbench.grey_weights(weights))
    np.testing.assert_array_equal(other.selection.samples, weights.samples)
    with pytest.raises(starbench.ProcessError, match="selection"):
        document.selection_mask_image("midtone_stretch")
    with pytest.raises(starbench.DocumentError, match="no selection"):
        other.clear_selection()
        other.selection_image()


def test_grey_weights():
    samples = make_image()
    samples[0, 0, 0] = 2.0
    samples[1, 0, 1] = np.nan
    weights = starbench.grey_weights(starbench.Image(samples))
    assert isinstance(weights, starbench.Image) and weights.shape == (1, 37, 53)
    s = samples.astype(np.float64)
    luminance = 0.2126 * s[0] + 0.7152 * s[1] + 0.0722 * s[2]
    expected = np.clip(np.nan_to_num(luminance, nan=0.0), 0.0, 1.0)
    np.testing.assert_allclose(weights.samples[0], expected, rtol=0, atol=1e-7)
    document = document_of()
    document.set_selection(weights)
    np.testing.assert_array_equal(document.selection.samples, weights.samples)
    with pytest.raises(TypeError):
        starbench.grey_weights(samples)


# --- History ----------------------------------------------------------------------------------

def test_undo_and_redo_restore_every_state_exactly():
    document = document_of()
    states = [state(document)]
    base = document.active_layer

    def step(change):
        change()
        states.append(state(document))

    step(lambda: document.apply("midtone_stretch", midtone=0.3))
    top = document.add_pixel_layer(make_image(seed=4), name="Top")
    states.append(state(document))
    step(lambda: document.set_layer_mask(top, np.full((37, 53), 0.5)))
    step(lambda: document.set_layer_blend_mode(top, "screen"))
    step(lambda: document.select_ellipse(5, 5, 40, 30, feather=1.0))
    step(lambda: document.apply("gaussian_blur", radius=1.0))
    step(lambda: document.add_adjustment_layer("curves", points=[(0, 0.05), (1, 1)]))
    step(lambda: document.apply("crop", left=2, top=3, width=30, height=20))
    step(lambda: document.move_layer(base, 2))
    step(lambda: document.remove_layer(top))
    count = len(states) - 1
    assert len(document.history) == count == document.history_position
    for position in range(count, 0, -1):
        assert document.can_undo
        document.undo()
        assert document.history_position == position - 1
        assert_same_state(state(document), states[position - 1])
    assert not document.can_undo and document.can_redo
    with pytest.raises(D, match="nothing to undo"):
        document.undo()
    for position in range(1, count + 1):
        document.redo()
        assert_same_state(state(document), states[position])
    assert not document.can_redo
    with pytest.raises(D, match="nothing to redo"):
        document.redo()
    for position in (3, 0, count, 5, 5):
        assert document.can_move_to(position)
        document.move_to(position)
        assert document.history_position == position
        assert_same_state(state(document), states[position])
    assert len(document.history) == count
    assert not document.can_move_to(count + 1) and not document.can_move_to(-1)
    with pytest.raises(D):
        document.move_to(count + 1)
    with pytest.raises(D):
        document.move_to(-1)
    info = document.state_info(0)
    assert info.location == "memory" and info.disk_bytes == 0
    assert "memory" in repr(info)
    with pytest.raises(D):
        document.state_info(count + 1)
    # A new step after an undo discards the undone steps.
    document.apply("midtone_stretch", midtone=0.6)
    assert len(document.history) == 6 and document.history_position == 6
    assert not document.can_redo


def test_the_active_layer_is_not_a_step_but_undo_restores_it():
    document = document_of()
    base = document.active_layer
    top = document.add_pixel_layer(make_image(seed=2))
    document.set_active_layer(base)
    assert document.active_layer == base
    assert len(document.history) == 1
    document.set_layer_opacity(top, 0.5)
    document.set_active_layer(top)
    document.undo()
    assert document.active_layer == base


def test_history_steps():
    document = document_of()
    base = document.active_layer
    document.apply("midtone_stretch", midtone=0.3)
    document.rename_layer(base, "Galaxy")
    document.select_rectangle(0, 0, 10, 10)
    steps = document.history
    assert all(isinstance(step, starbench.HistoryStep) for step in steps)
    assert [step.kind for step in steps] == ["process", "rename_layer", "set_selection"]
    assert [step.target for step in steps] == [starbench.Target(base), starbench.Target(base),
                                               None]
    assert steps[1].process is None and steps[1].parameters is None
    assert not steps[1].replayable
    assert "Galaxy" in steps[1].description
    assert repr(steps[0]).startswith("<starbench.HistoryStep process: ")
    target = starbench.Target(document.layers[0], "mask")
    assert (target.layer, target.part) == (base, "mask")
    assert repr(target) == f"Target({base}, 'mask')"
    assert len({starbench.Target(base), starbench.Target(base, "pixels")}) == 1
    with pytest.raises(ValueError, match="'pixels' or 'mask'"):
        starbench.Target(base, "alpha")


def test_copies_are_independent():
    document = document_of()
    document.apply("midtone_stretch", midtone=0.3)
    copy = document.copy()
    copy.apply("gaussian_blur", radius=1.0)
    copy.add_pixel_layer(make_image(seed=3))
    assert len(document.history) == 1 and document.layer_count == 1
    assert len(copy.history) == 3 and copy.layer_count == 2
    assert copy.layer_ids[0] == document.layer_ids[0]
    copy.undo()
    copy.undo()
    copy.undo()
    document.undo()
    np.testing.assert_array_equal(copy.render(), document.render())
    import copy as copy_module
    assert copy_module.copy(document).history_position == 0
    assert copy_module.deepcopy(document).layer_count == 1


def test_a_copy_takes_the_history_along_or_leaves_it():
    document = document_of()
    document.apply("midtone_stretch", midtone=0.3)
    document.apply("gaussian_blur", radius=1.0)
    document.undo()
    full = document.copy()
    assert len(full.history) == 2 and full.history_position == 1
    full.redo()
    assert full.history_position == 2 and document.history_position == 1
    import copy as copy_module
    assert copy_module.copy(document).history_position == 1
    # Without the history: the current state with all it holds, as the only state.
    top = document.add_pixel_layer(make_image(seed=3))
    document.set_layer_mask(top, np.linspace(0, 1, 37 * 53, dtype=np.float32).reshape(37, 53))
    document.set_active_layer(top, mask=True)
    document.set_selection(np.full((37, 53), 0.25, dtype=np.float32))
    document.keywords = [("OBJECT", "M42")]
    before = state(document)
    bare = document.copy(history=False)
    assert len(bare.history) == 0 and bare.history_position == 0
    assert_same_state(state(bare), before)
    assert bare.mask_selected and bare.target == starbench.Target(top, "mask")
    np.testing.assert_array_equal(bare.render(), document.render())
    # Independent: a step on the copy leaves the original as it was, and the copy's undo stops
    # at the state it was copied in.
    bare.apply("midtone_stretch", midtone=0.4)
    bare.remove_layer(top)
    assert_same_state(state(document), before)
    bare.undo()
    bare.undo()
    assert_same_state(state(bare), before)
    with pytest.raises(starbench.DocumentError, match="nothing to undo"):
        bare.undo()


# --- Lifetimes --------------------------------------------------------------------------------

def test_snapshots_do_not_change_with_the_document():
    samples = make_image()
    document = document_of(samples)
    layer = document.layers[0]
    pixels = layer.pixels
    document.apply("midtone_stretch", midtone=0.2)
    document.rename_layer(layer, "Renamed")
    assert layer.name == "Image"
    np.testing.assert_array_equal(layer.pixels, samples)
    np.testing.assert_array_equal(pixels, samples)
    assert not pixels.flags.writeable
    with pytest.raises(ValueError):
        pixels.flags.writeable = True
    # The snapshot still names the layer, as it is now.
    assert document.layer(layer).name == "Renamed"
    np.testing.assert_array_equal(document.layer(layer).pixels,
                                  processed(samples, "midtone_stretch", midtone=0.2))


def test_arrays_stay_valid_after_undo_and_after_the_document_is_gone():
    samples = make_image()
    document = document_of(samples)
    document.apply("midtone_stretch", midtone=0.2)
    stretched = document.layers[0].pixels
    expected = stretched.copy()
    mask_values = np.full((37, 53), 0.25, dtype=np.float32)
    document.set_layer_mask(document.active_layer, mask_values)
    document.set_selection(mask_values)
    snapshot = document.layers[0]
    selection = document.selection
    composite = document.render()
    history = document.history
    document.undo()
    document.undo()
    document.undo()
    np.testing.assert_array_equal(stretched, expected)
    np.testing.assert_array_equal(document.layers[0].pixels, samples)
    del document
    gc.collect()
    np.testing.assert_array_equal(stretched, expected)
    np.testing.assert_array_equal(snapshot.pixels, expected)
    np.testing.assert_array_equal(snapshot.mask[0], mask_values)
    np.testing.assert_array_equal(selection.samples[0], mask_values)
    np.testing.assert_array_equal(selection.weights[0], mask_values)
    assert composite.shape == (3, 37, 53) and np.all(np.isfinite(composite))
    assert [step.kind for step in history] == ["process", "set_mask", "set_selection"]
    assert history[1].target.part == "mask"


def test_identifiers_of_removed_layers_stay_unknown():
    document = document_of()
    top = document.add_pixel_layer(make_image(seed=2))
    snapshot = document.layer(top)
    document.remove_layer(top)
    with pytest.raises(D, match="no layer with identifier"):
        document.rename_layer(snapshot, "again")
    added = document.add_pixel_layer(make_image(seed=3))
    assert added != top
    document.undo()
    document.undo()
    assert document.layer(snapshot).id == top  # undo brings the layer back with its identifier


def test_images_given_to_a_document_are_copied():
    document = document_of()
    pixels = make_image(seed=2)
    mask = np.full((37, 53), 0.5, dtype=np.float32)
    weights = np.full((37, 53), 0.25, dtype=np.float32)
    image = starbench.Image(pixels)
    top = document.add_pixel_layer(image)
    document.set_layer_mask(top, mask)
    document.set_selection(weights)
    image.samples[:] = 0
    pixels[:] = 0
    mask[:] = 0
    weights[:] = 0
    assert np.all(document.layer(top).pixels != 0)
    assert np.all(document.layer(top).mask == 0.5)
    assert np.all(document.selection.samples == 0.25)


# --- Progress, threads and shutdown -----------------------------------------------------------

def test_progress_and_cancellation():
    document = document_of(make_image(height=600, width=800))
    reports = []
    document.apply("gaussian_blur", radius=5.0, progress=reports.append)
    assert reports[0] == 0.0 and reports[-1] == 1.0
    assert reports == sorted(reports)
    slow = document.add_adjustment_layer("morphological_filter", radius=30.0)
    history = len(document.history)
    before = state(document)

    class Stop(Exception):
        pass

    def stop(fraction):
        if 0 < fraction < 1:
            raise Stop

    with pytest.raises(Stop):
        document.apply("morphological_filter", layer=document.layers[0], radius=30.0,
                       threads=1, progress=stop)
    with pytest.raises(Stop):
        document.render(threads=1, progress=stop)
    assert len(document.history) == history
    assert_same_state(state(document), before)
    assert document.has_layer(slow)

    def uses_the_document(fraction):
        document.layer_count  # noqa: B018

    with pytest.raises(RuntimeError, match="busy in this thread"):
        document.apply("midtone_stretch", layer=document.layers[0],
                       progress=uses_the_document)
    assert len(document.history) == history
    reports = []
    document.undo(progress=reports.append)
    assert reports[0] == 0.0 and reports[-1] == 1.0


def test_two_threads_work_on_different_documents_and_share_one():
    sources = [make_image(height=200, width=300, seed=s) for s in (1, 2)]
    expected = []
    for samples in sources:
        document = starbench.Document(samples)
        for _ in range(3):
            document.apply("gaussian_blur", radius=1.0)
        expected.append(document.render().copy())
    results = [None, None]
    errors = []
    shared = starbench.Document(sources[0])

    def work(index):
        try:
            document = starbench.Document(sources[index])
            for _ in range(3):
                document.apply("gaussian_blur", radius=1.0)
                shared.apply("midtone_stretch", midtone=0.5)
                shared.layers  # noqa: B018
            results[index] = document.render().copy()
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
    assert len(shared.history) == 6


def test_shutdown_with_a_daemon_thread_in_a_document():
    code = textwrap.dedent("""
        import threading
        import numpy as np
        import starbench
        document = starbench.Document(np.random.default_rng(1).random((3, 1500, 1500),
                                                                       dtype=np.float32))
        started = threading.Event()

        def work():
            try:
                while True:
                    started.set()
                    document.apply("gaussian_blur", radius=10.0, threads=1)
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


# --- History storage --------------------------------------------------------------------------

def test_history_storage_settings():
    shared = starbench.HistoryStorage.shared()
    assert shared == starbench.HistoryStorage.shared()
    assert document_of().history_storage == shared
    storage = starbench.HistoryStorage(memory_budget=1 << 20, recompute_limit=2.0)
    assert storage != shared
    assert (storage.memory_budget, storage.recompute_limit) == (1 << 20, 2.0)
    assert storage.directory is None
    assert storage.disk_budget == 16 << 30
    copy_of_handle = document_of(history_storage=storage).history_storage
    assert copy_of_handle == storage
    copy_of_handle.memory_budget = 1 << 21
    assert storage.memory_budget == 1 << 21
    for name, value, error in [("memory_budget", -1, ValueError), ("memory_budget", 1.5, TypeError),
                               ("disk_budget", True, TypeError),
                               ("recompute_limit", -1.0, ValueError),
                               ("recompute_limit", float("nan"), ValueError)]:
        with pytest.raises(error):
            setattr(storage, name, value)
        with pytest.raises(error):
            starbench.HistoryStorage(**{name: value})
    usage = storage.usage
    assert usage.disk == 0 and not usage.disk_usable and usage.process_directory is None
    assert storage.take_events() == []
    storage.wait_until_idle()
    assert "memory_budget=2097152" in repr(storage)


def test_history_storage_on_disk_and_recomputed(tmp_path):
    storage = starbench.HistoryStorage(memory_budget=0, directory=tmp_path, recompute_limit=60.0)
    assert storage.directory == tmp_path
    samples = make_image(height=100, width=120)
    document = starbench.Document(samples, history_storage=storage)
    states = [state(document)]
    for midtone in (0.3, 0.4):
        document.apply("midtone_stretch", midtone=midtone)
        states.append(state(document))
    storage.wait_until_idle()
    # The image the document was made from came from outside: it goes to disk. The first
    # stretch can be recomputed from it.
    assert document.state_info(0).location == "disk"
    assert document.state_info(0).disk_bytes == samples.nbytes
    assert document.state_info(1).location == "recomputed"
    assert document.state_info(2).location == "memory"
    assert document.history_disk == samples.nbytes == storage.usage.disk
    assert storage.usage.disk_usable
    assert storage.usage.process_directory.parent == tmp_path
    assert [event.kind for event in storage.take_events()] == ["disk_in_use"]
    for position in (1, 0, 2):
        document.move_to(position)
        assert_same_state(state(document), states[position])
    del document
    gc.collect()
    storage.wait_until_idle()
    assert storage.usage.disk == 0


def test_without_a_directory_older_states_can_become_unavailable():
    storage = starbench.HistoryStorage(memory_budget=0)
    document = starbench.Document(make_image(), history_storage=storage)
    document.apply("midtone_stretch", midtone=0.3)
    storage.wait_until_idle()
    assert document.state_info(0).location == "unavailable"
    assert not document.can_undo and not document.can_move_to(0)
    with pytest.raises(D):
        document.undo()
    assert document.history_position == 1
    assert document.history_memory == 0


# --- GPU --------------------------------------------------------------------------------------

def test_processes_and_render_on_a_gpu_device(gpu_devices_under_test):
    samples = make_image(height=120, width=160)
    reference = starbench.Document(samples)
    reference.apply("gaussian_blur", radius=2.0)
    curve = reference.add_adjustment_layer("unsharp_mask", radius=1.5)
    cpu = reference.render().copy()
    for device in gpu_devices_under_test:
        document = starbench.Document(samples)
        document.apply("gaussian_blur", radius=2.0, device=device)
        np.testing.assert_array_equal(document.layers[0].pixels,
                                      reference.layers[0].pixels)  # tolerance 0
        document.add_adjustment_layer("unsharp_mask", radius=1.5)
        np.testing.assert_array_equal(document.render(device=device), cpu)
        assert document.last_render_statistics.device_layers == 1
        assert reference.layer(curve).process == "unsharp_mask"


# --- Interface --------------------------------------------------------------------------------

def test_the_package_exports_the_document_interface():
    names = ["Document", "DocumentError", "Layer", "Selection", "Target", "HistoryStep",
             "HistoryStorage", "HistoryUsage", "HistoryEvent", "StateInfo", "RenderStatistics",
             "blend_modes", "blend_mode_name", "grey_weights"]
    for name in names:
        assert name in starbench.__all__
        assert getattr(starbench, name).__module__ == "starbench"
    assert starbench.Document.__module__ == "starbench"


def test_everything_has_a_docstring():
    classes = [starbench.Document, starbench.Layer, starbench.Selection, starbench.Target,
               starbench.HistoryStep, starbench.HistoryStorage, starbench.HistoryUsage,
               starbench.HistoryEvent, starbench.StateInfo, starbench.RenderStatistics]
    for cls in classes:
        assert cls.__doc__ and len(cls.__doc__) > 40, cls
        for name, member in vars(cls).items():
            if name.startswith("_"):
                continue
            doc = inspect.getdoc(member) or ""
            # pybind11 puts the signature first; there must be text beyond it.
            text = re.sub(r"^\w+\(.*?\)( -> .*)?\n*", "", doc)
            assert text.strip(), f"{cls.__name__}.{name}"
    for function in (starbench.blend_modes, starbench.blend_mode_name, starbench.grey_weights):
        assert len(function.__doc__) > 80
    assert issubclass(starbench.DocumentError, RuntimeError)
    assert starbench.DocumentError.__doc__


def test_the_example_in_the_docstring_of_the_package_runs():
    text = starbench.__doc__.split("\nDocuments.")[1].split("\nLayers are named")[0]
    code = textwrap.dedent("\n".join(line for line in text.splitlines()
                                     if line.startswith("    ")))
    namespace = {"starbench": starbench,
                 "image": starbench.Image(make_image(height=300, width=400))}
    exec(code, namespace)  # noqa: S102
    document = namespace["document"]
    assert [step.kind for step in document.history] == ["add_layer", "set_opacity",
                                                        "set_selection", "process"]
    assert document.history_position == 3
    assert isinstance(namespace["result"], starbench.Image)


def test_flattening_and_merging_keep_the_picture():
    document = document_of()
    bottom = document.active_layer
    upper = document.add_pixel_layer(document.layers[0].pixels * 0.5, name="Half")
    document.set_layer_opacity(upper, 0.4)
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.3)
    before = document.render().copy()

    assert document.flatten_problem(upper) is not None
    assert document.flatten_problem(curve) is None
    with pytest.raises(D, match="is a pixel layer"):
        document.flatten_adjustment_layer(upper)
    into = document.flatten_adjustment_layer(curve)
    assert into == bottom and document.active_layer == bottom
    assert document.layer_ids == [bottom]
    assert document.history[-1].kind == "flatten_adjustment_layer"
    np.testing.assert_array_equal(document.render(), before)
    document.undo()
    assert document.layer_ids == [bottom, upper, curve]

    assert document.merge_down_problem(bottom) is not None
    with pytest.raises(D, match="bottom layer"):
        document.merge_down(bottom)
    assert document.merge_down(upper) == bottom
    assert document.layer_ids == [bottom, curve]
    assert document.history[-1].kind == "merge_down"
    np.testing.assert_array_equal(document.render(), before)

    assert document.flatten_image(threads=1) == bottom
    assert document.layer_ids == [bottom]
    assert document.history[-1].kind == "flatten_image"
    np.testing.assert_array_equal(document.render(), before)
    steps = len(document.history)
    document.flatten_image()
    assert len(document.history) == steps  # a single plain layer records nothing
    while document.can_undo:
        document.undo()
    assert document.layer_ids == [bottom]


def test_several_layers_at_once():
    document = document_of()
    image = document.active_layer
    stars = document.add_pixel_layer(document.layers[0].pixels * 0.5, name="Stars")
    document.set_layer_blend_mode(stars, "screen")
    curve = document.add_adjustment_layer("midtone_stretch", name="Curve", midtone=0.3, clipped=True)
    top = document.add_pixel_layer(document.layers[0].pixels * 0.1, name="Top")
    document.set_layer_opacity(top, 0.5)
    steps = len(document.history)

    # In any order, as identifiers or layers; a layer brings those clipped to it.
    copies = document.duplicate_layers([stars, document.layer(image)])
    names = [layer.name for layer in document.layers]
    assert names == ["Image", "Stars", "Curve", "Image copy", "Stars copy", "Curve", "Top"]
    assert [document.layer(copy).name for copy in copies] == ["Image copy", "Stars copy", "Curve"]
    assert document.active_layer == copies[1]
    assert document.history[-1].description == (
        "Duplicate the layers 'Image' and 'Stars' and the layers clipped to them"
    )

    before = document.render().copy()
    assert document.merge_layers_problem([stars, top]) is not None
    with pytest.raises(D, match="lies between"):
        document.merge_layers([stars, top])
    assert document.merge_layers_problem(copies) is None
    assert document.merge_layers(copies, threads=1) == copies[0]
    assert document.layer_ids == [image, stars, curve, copies[0], top]
    assert document.history[-1].kind == "merge_down"
    np.testing.assert_array_equal(document.render(), before)

    group = document.group_layers((copies[0], top), name="Both")
    assert document.children(group) == [copies[0], top]
    np.testing.assert_array_equal(document.render(), before)
    document.remove_layers({group, stars, curve})
    assert document.layer_ids == [image]
    assert len(document.history) == steps + 4
    for _ in range(4):
        document.undo()
    assert document.layer_ids == [image, stars, curve, top]

    for function in (document.remove_layers, document.duplicate_layers, document.group_layers,
                     document.merge_layers, document.merge_layers_problem):
        with pytest.raises(D, match="No layer is named"):
            function([])
        with pytest.raises(D):
            function([image, 2**70])
        with pytest.raises(TypeError):
            function([image, "Stars"])
    assert len(document.history) == steps + 4


def test_groups():
    document = document_of()
    base = document.active_layer
    half = document.add_pixel_layer(document.layers[0].pixels * 0.5, name="Half")
    document.set_layer_opacity(half, 0.5)
    group = document.add_group(name="Glow")
    assert document.active_layer == group
    assert document.layer(group).kind == "group" and document.layer(group).parent == 0
    assert document.layer(group).pixels is None and document.layer(group).process is None
    assert document.children(group) == []
    lift = document.add_adjustment_layer("midtone_stretch", midtone=0.3, name="Lift")
    assert document.layer(lift).parent == 0  # above the group, beside it
    document.move_layer(lift, 0, group=group)
    assert document.layer(lift).parent == group
    assert document.children() == [base, half, group]
    assert document.children(group) == [lift]
    assert document.layer_ids == [base, half, lift, group]
    assert document.history[-1].kind == "move_layer"
    assert document.history[-1].description == "Move the layer 'Lift' into the group 'Glow'"

    # A clear group changes nothing; one with an opacity mixes with what lies below it.
    with_group = document.render().copy()
    below = document.copy()
    below.remove_layer(group)
    under = below.render().copy()
    ungrouped = document.copy()
    ungrouped.ungroup(group)
    np.testing.assert_array_equal(ungrouped.render(), with_group)
    assert ungrouped.history[-1].kind == "ungroup"
    document.set_layer_opacity(group, 0.25)
    np.testing.assert_array_equal(document.render(), mix(under, with_group, 0.25))
    mask = np.linspace(0, 1, 37 * 53, dtype=np.float32).reshape(37, 53)
    document.set_layer_mask(group, mask)
    np.testing.assert_array_equal(document.render(), mix(under, with_group, 0.25 * mask))
    document.set_layer_visible(group, False)
    np.testing.assert_array_equal(document.render(), under)
    document.set_layer_visible(group, True)
    with pytest.raises(D, match="no blend mode of its own"):
        document.set_layer_blend_mode(group, "screen")

    # Grouping, nesting, duplicating, moving, merging; undo takes each back.
    before = state(document)
    inner = document.group_layer(lift, name="Inner")
    assert document.layer(inner).parent == group and document.layer(lift).parent == inner
    assert document.history[-1].kind == "group_layer"
    copy = document.duplicate_layer(group)
    assert document.layer(copy).name == "Glow copy" and len(document.children(copy)) == 1
    [inner_copy] = document.children(copy)
    assert document.layer(inner_copy).kind == "group" and inner_copy != inner
    document.remove_layer(copy)
    document.move_layer(group, 0)
    assert document.children() == [group, base, half]
    with pytest.raises(D, match="into itself"):
        document.move_layer(group, 0, group=inner)
    with pytest.raises(D, match="outside the group"):
        document.move_layer(lift, 1)
    for _ in range(4):  # move, remove, duplicate, group
        document.undo()
    assert_same_state(state(document), before)
    picture = document.render().copy()
    merged = document.merge_group(group, threads=1)
    assert merged == group and document.layer(group).kind == "pixel"
    assert document.layer(group).opacity == 0.25 and document.layer(group).has_mask
    assert document.history[-1].kind == "merge_group"
    np.testing.assert_array_equal(document.render(), picture)
    document.undo()
    assert_same_state(state(document), before)
    with pytest.raises(D, match="is not a group"):
        document.merge_group(base)
    with pytest.raises(D, match="is not a group"):
        document.children(base)
    with pytest.raises(D, match="is not a group"):
        document.ungroup(base)
    # Painting on a group is refused; its mask takes paint.
    with pytest.raises(D, match="is a group and has no pixels"):
        document.paint_stroke([(10.0, 10.0)], 0.5, layer=group)
    assert document.paint_stroke([(10.0, 10.0)], 0.5, layer=group, mask=True)
    # Flattening the image drops the groups.
    picture = document.render().copy()
    assert document.flatten_image() == base
    assert document.layer(base).parent == 0
    np.testing.assert_array_equal(document.render(), picture)


def test_clipping():
    document = document_of()
    below = document.layers[0].pixels.copy()
    base = document.add_pixel_layer(below * 0.5 + 0.25, name="Base", opacity=0.5)
    assert not document.layer(base).clipped
    tint = document.add_pixel_layer(below * 0.25, name="Tint", opacity=0.75, clipped=True)
    assert document.history[-1].description == (
        "Add the pixel layer 'Tint', opacity 0.75, clipped to 'Base'")
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.3, name="Curve",
                                          clipped=True)
    assert document.layer(tint).clipped and document.layer(curve).clipped
    assert repr(document.layer(tint)).endswith(", opacity 0.75, clipped>")
    assert document.clip_base(tint) == base and document.clip_base(curve) == base
    assert document.clip_base(base) is None
    assert document.clipped_layers(base) == [tint, curve]
    assert document.clipped_layers(tint) == []

    # The unit: the content starts from the base's samples, each clipped layer acts on it, and
    # the base mixes it in by its opacity.
    content = mix(document.layer(base).pixels, document.layer(tint).pixels, 0.75)
    content = processed(content, "midtone_stretch", midtone=0.3)
    np.testing.assert_array_equal(document.render(), mix(below, content, 0.5))
    # A hidden base gives what lies below it.
    document.set_layer_visible(base, False)
    np.testing.assert_array_equal(document.render(), below)
    document.set_layer_visible(base, True)

    # Clipping and releasing are steps; undo takes them back.
    before = state(document)
    document.set_layer_clipped(tint, False)
    assert document.history[-1].kind == "release_layer"
    assert document.history[-1].description == "Release the layer 'Tint' from 'Base'"
    assert not document.layer(tint).clipped and document.clip_base(curve) == tint
    document.undo()
    assert_same_state(state(document), before)
    document.redo()
    document.set_layer_clipped(tint, True)
    assert document.history[-1].kind == "clip_layer"
    assert document.history[-1].description == "Clip the layer 'Tint' to 'Base'"

    # Refusals.
    image = document.layers[0].id
    assert "is the bottom layer" in document.clip_problem(image)
    assert document.clip_problem(tint) is None
    with pytest.raises(D, match="is the bottom layer"):
        document.set_layer_clipped(image, True)
    group = document.add_group(name="Group")
    with pytest.raises(D, match="cannot be clipped"):
        document.set_layer_clipped(group, True)
    with pytest.raises(D, match="is a group"):
        document.add_pixel_layer(below, name="Over group", clipped=True)
    document.undo()

    # Merging a clipped layer into its base keeps the picture and the base's opacity.
    picture = document.render().copy()
    assert document.merge_down(tint) == base
    assert document.clip_base(curve) == base
    assert document.merge_down(curve) == base
    assert document.layer(base).opacity == 0.5 and document.clipped_layers(base) == []
    np.testing.assert_allclose(document.render(), picture, rtol=0, atol=0)


def test_brush_and_eraser_strokes():
    document = document_of()
    bottom = document.active_layer
    below = document.render().copy()
    upper = document.add_pixel_layer(np.zeros_like(below), name="Paint")
    path = [(10.0, 18.5), (40.0, 18.5)]

    assert document.paint_stroke(path, 0.75, diameter=9, hardness=1.0) is True
    assert document.history[-1].kind == "paint"
    assert document.history[-1].description == "Brush stroke on 'Paint'"
    painted = document.layer(upper).pixels
    np.testing.assert_array_equal(painted[:, 18, 12:39], np.float32(0.75))
    np.testing.assert_array_equal(painted[:, 2, :], 0.0)
    document.undo()

    assert document.paint_stroke(path, [0.1, 0.2, 0.3], diameter=9, hardness=1.0, opacity=0.5)
    np.testing.assert_allclose(document.layer(upper).pixels[:, 18, 25], [0.05, 0.1, 0.15],
                               rtol=1e-6)
    steps = len(document.history)
    assert document.paint_stroke([(-500.0, -500.0)], 1.0) is False  # outside the image
    assert len(document.history) == steps

    assert document.erase_stroke(path, diameter=9, hardness=1.0) is True
    assert document.history[-1].description == "Eraser stroke on 'Paint' (adds a mask)"
    mask = document.layer(upper).mask
    assert mask[0, 18, 25] == 0.0 and mask[0, 2, 2] == 1.0
    np.testing.assert_array_equal(document.render()[:, 18, 12:39], below[:, 18, 12:39])
    assert document.paint_stroke([(25.0, 18.5)], 1.0, layer=upper, mask=True, diameter=5,
                                 hardness=1.0)
    assert document.layer(upper).mask[0, 18, 25] == 1.0

    with pytest.raises(D, match="bottom"):
        document.erase_stroke(path, layer=bottom)
    with pytest.raises(D):
        document.paint_stroke(path, [0.1, 0.2], layer=upper)
    with pytest.raises(D):
        document.paint_stroke(path, 0.5, diameter=0.0)
    with pytest.raises(TypeError, match="value must be a number"):
        document.paint_stroke(path, "white")
    with pytest.raises(ValueError, match="mask=True needs the layer"):
        document.erase_stroke(path, mask=True)
    assert len(document.history) == steps + 2


def test_clone_strokes():
    samples = make_image(height=40, width=60)
    document = document_of(samples)
    bottom = document.active_layer
    path = [(10.0, 18.5), (30.0, 18.5)]

    # A hard brush at opacity 1 copies the pixels at (x + 12, y - 5) as they are, taken from
    # before the stroke.
    assert document.clone_stroke(path, (12, -5), diameter=9, hardness=1.0) is True
    assert document.history[-1].kind == "paint"
    assert (document.history[-1].description
            == "Clone stroke on 'Image' from itself, offset (12, -5)")
    assert document.history[-1].target.layer == bottom
    cloned = document.layer(bottom).pixels
    np.testing.assert_array_equal(cloned[:, 16:21, 10:31], samples[:, 11:16, 22:43])
    np.testing.assert_array_equal(cloned[:, :12, :], samples[:, :12, :])
    document.undo()
    np.testing.assert_array_equal(document.layer(bottom).pixels, samples)

    # At opacity 0.5 the source is mixed in by the rule; numpy integers are whole numbers too.
    assert document.clone_stroke(path, (np.int64(12), -5), diameter=9, hardness=1.0,
                                 opacity=0.5, threads=1)
    np.testing.assert_array_equal(document.layer(bottom).pixels[:, 18, 20],
                                  mix(samples[:, 18, 20], samples[:, 13, 32], 0.5))
    document.undo()

    # From the image: the composite up to and including the layer, without the layers above.
    upper = document.add_pixel_layer(np.zeros_like(samples), name="Retouch")
    document.set_layer_opacity(upper, 0.5)
    document.add_adjustment_layer("midtone_stretch", midtone=0.3)
    composite = mix(samples, 0.0, 0.5)
    assert document.clone_stroke(path, (12, -5), source="image", layer=upper, diameter=9,
                                 hardness=1.0)
    assert (document.history[-1].description
            == "Clone stroke on 'Retouch' from the image, offset (12, -5)")
    np.testing.assert_array_equal(document.layer(upper).pixels[:, 16:21, 10:31],
                                  composite[:, 11:16, 22:43])
    assert document.clone_stroke(path, (12, -5), source="layer", layer=upper, diameter=9)
    np.testing.assert_array_equal(document.layer(upper).pixels[:, 2, :], 0.0)

    # Where the source lies outside the image nothing is painted, and no step is made.
    steps = len(document.history)
    assert document.clone_stroke(path, (-1000, 0), layer=upper) is False
    assert document.clone_stroke(path, (0, 40), source="image", layer=upper) is False
    assert len(document.history) == steps

    with pytest.raises(TypeError, match="offset must be a pair"):
        document.clone_stroke(path, (1.5, 0), layer=upper)
    with pytest.raises(TypeError, match="offset must be a pair"):
        document.clone_stroke(path, "ab", layer=upper)
    with pytest.raises(TypeError, match="offset must be a pair"):
        document.clone_stroke(path, (True, 0), layer=upper)
    with pytest.raises(ValueError, match="not a sequence of 3 items"):
        document.clone_stroke(path, (1, 2, 3), layer=upper)
    with pytest.raises(ValueError, match="source must be 'layer' or 'image'"):
        document.clone_stroke(path, (1, 2), source="sky", layer=upper)
    with pytest.raises(D, match="offset"):
        document.clone_stroke(path, (2_000_000_000, 0), layer=upper)
    with pytest.raises(ValueError, match="from -1e9 to 1e9"):
        document.clone_stroke(path, (2**70, 0), layer=upper)
    with pytest.raises(D, match="diameter"):
        document.clone_stroke(path, (1, 2), layer=upper, diameter=0.0)
    document.set_layer_mask(upper, np.ones((1, 40, 60), dtype=np.float32))
    document.set_active_layer(upper, mask=True)
    with pytest.raises(D, match="not a mask"):
        document.clone_stroke(path, (1, 2))
    assert len(document.history) == steps + 1


def test_gradients():
    document = starbench.Document(np.zeros((3, 10, 20), dtype=np.float32))
    layer = document.active_layer
    # Linear along x through the pixel centres: pixel x gets x / 19.
    assert document.paint_gradient((0.5, 3.0), (19.5, 3.0), 0.0, 1.0) is True
    assert document.history[-1].kind == "gradient"
    assert document.history[-1].description == "Linear gradient on 'Image'"
    expected = np.float32(np.arange(20) / 19.0)
    np.testing.assert_allclose(document.layer(layer).pixels[1, 7], expected, rtol=0, atol=1e-7)
    np.testing.assert_array_equal(document.layer(layer).pixels[:, 0, :],
                                  document.layer(layer).pixels[:, 9, :])
    document.undo()

    # Radial, smooth, at half opacity, one value per channel: constant beyond the circle.
    assert document.paint_gradient((10, 5), (15, 5), [1.0, 0.8, 0.6], 0.0, shape="radial",
                                   smooth=True, opacity=0.5)
    assert document.history[-1].description == "Radial gradient on 'Image'"
    pixels = document.layer(layer).pixels
    np.testing.assert_array_equal(pixels[:, 0, 0], 0.0)
    centre = np.hypot(0.5, 0.5) / 5.0
    smooth = centre * centre * (3.0 - 2.0 * centre)
    np.testing.assert_allclose(pixels[:, 5, 10],
                               0.5 * (1.0 - smooth) * np.array([1.0, 0.8, 0.6]), rtol=1e-6)

    # Through a selection, the selection's weights mix it in.
    weights = np.zeros((10, 20), dtype=np.float32)
    weights[:, 10:] = 0.25
    document.set_selection(weights)
    before = document.layer(layer).pixels.copy()
    assert document.paint_gradient((0, 0), (20, 0), 1.0, 1.0)
    np.testing.assert_array_equal(document.layer(layer).pixels[:, :, :10], before[:, :, :10])
    np.testing.assert_allclose(document.layer(layer).pixels[:, :, 10:],
                               mix(before[:, :, 10:], 1.0, 0.25), rtol=1e-6)
    # A selection that excludes every pixel: nothing painted, no step.
    document.set_selection(np.zeros((10, 20), dtype=np.float32))
    steps = len(document.history)
    assert document.paint_gradient((0, 0), (20, 0), 1.0, 1.0) is False
    assert len(document.history) == steps
    document.clear_selection()

    # On a mask, white to black.
    document.set_layer_mask(layer, np.ones((10, 20), dtype=np.float32))
    assert document.paint_gradient((0, 0), (0, 10), 1.0, 0.0, layer=layer, mask=True)
    assert document.history[-1].description == "Linear gradient on the mask of 'Image'"
    mask = document.layer(layer).mask
    assert mask[0, 0, 5] > mask[0, 9, 5]

    steps = len(document.history)
    with pytest.raises(D, match="same point"):
        document.paint_gradient((1, 1), (1, 1), 0.0, 1.0)
    with pytest.raises(D):
        document.paint_gradient((0, 0), (5, 5), [0.1, 0.2], 1.0, layer=layer)
    with pytest.raises(D):
        document.paint_gradient((0, 0), (5, 5), 0.0, 2.0, layer=layer, mask=True)
    with pytest.raises(ValueError, match="shape must be 'linear' or 'radial'"):
        document.paint_gradient((0, 0), (5, 5), 0.0, 1.0, shape="conical")
    with pytest.raises(TypeError, match="end must be a pair"):
        document.paint_gradient((0, 0), "5,5", 0.0, 1.0)
    with pytest.raises(ValueError, match="mask=True needs the layer"):
        document.paint_gradient((0, 0), (5, 5), 0.0, 1.0, mask=True)
    assert len(document.history) == steps


def test_fills():
    document = starbench.Document(np.zeros((3, 6, 8), dtype=np.float32))
    layer = document.active_layer
    assert document.fill([0.2, 0.4, 0.6]) is True
    assert document.history[-1].kind == "fill"
    assert document.history[-1].description == "Fill 'Image'"
    np.testing.assert_array_equal(document.layer(layer).pixels[:, 3, 4],
                                  np.float32([0.2, 0.4, 0.6]))
    document.select_rectangle(0, 0, 4, 6)
    assert document.fill(1.0, opacity=0.5)
    pixels = document.layer(layer).pixels
    np.testing.assert_allclose(pixels[:, 2, 1], mix([0.2, 0.4, 0.6], 1.0, 0.5), rtol=1e-6)
    np.testing.assert_array_equal(pixels[:, 2, 6], np.float32([0.2, 0.4, 0.6]))
    document.clear_selection()
    document.set_layer_mask(layer, np.ones((6, 8), dtype=np.float32))
    assert document.fill(0.25, layer=layer, mask=True)
    assert document.history[-1].description == "Fill the mask of 'Image'"
    np.testing.assert_array_equal(document.layer(layer).mask, 0.25)
    steps = len(document.history)
    with pytest.raises(D):
        document.fill(0.5, opacity=1.5)
    with pytest.raises(D):
        document.fill([0.1, 0.2], layer=layer)
    with pytest.raises(TypeError, match="value must be a number"):
        document.fill("white")
    assert len(document.history) == steps
    document.undo()
    np.testing.assert_array_equal(document.layer(layer).mask, 1.0)


def test_transform_layer():
    below = make_image(seed=1)
    above = make_image(seed=2)
    channels, height, width = above.shape
    document = document_of(below)
    top = document.add_pixel_layer(above, name="Stars")
    # A move by whole pixels copies the samples; the layer stops covering where it left.
    assert document.transform_layer(top, dx=3, dy=-2) is True
    step = document.history[-1]
    assert step.kind == "transform_layer"
    assert step.description == "Move the layer 'Stars' by (3, -2)"
    moved = document.layer(top)
    expected = np.zeros_like(above)
    expected[:, :height - 2, 3:] = above[:, 2:, :width - 3]
    np.testing.assert_array_equal(moved.pixels, expected)
    coverage = np.zeros((1, height, width), dtype=np.float32)
    coverage[:, :height - 2, 3:] = 1.0
    np.testing.assert_array_equal(moved.mask, coverage)
    # The composite shows the layer below where the moved layer left.
    np.testing.assert_array_equal(document.render()[:, :, :3], below[:, :, :3])
    document.undo()
    np.testing.assert_array_equal(document.layer(top).pixels, above)
    assert document.layer(top).mask is None

    # A flip of the active layer, about the centre: exact, and it covers everything.
    assert document.transform_layer(scale_x=-1.0)
    assert document.history[-1].description == "Flip the layer 'Stars' horizontally"
    np.testing.assert_array_equal(document.layer(top).pixels, above[:, :, ::-1])
    assert document.layer(top).mask is None
    document.undo()

    # Half a pixel to the right, bilinear: the mean of two neighbours inside.
    assert document.transform_layer(top, dx=0.5, interpolation="bilinear")
    pixels = document.layer(top).pixels
    a = above.astype(np.float64)
    np.testing.assert_array_equal(pixels[:, :, 1:],
                                  (0.5 * a[:, :, :-1] + 0.5 * a[:, :, 1:]).astype(np.float32))
    np.testing.assert_array_equal(document.layer(top).mask[0, :, 0], 0.5)
    document.undo()

    # Turned and scaled about a pivot, with the default Lanczos-3: within the samples' range.
    star = np.full((1, 40, 40), 0.1, dtype=np.float32)
    star[0, 20, 20] = 1.0
    single = starbench.Document(star)
    assert single.transform_layer(rotation=30.0, scale_x=0.8, scale_y=0.8, pivot=(18.5, 21.0))
    assert single.history[-1].description == (
        "Transform the layer 'Image' (scale 80 %, rotation 30\u00b0)")
    inner = single.layer(single.active_layer).pixels[0, 12:28, 12:28]
    assert inner.min() >= np.float32(0.1)
    assert inner.max() <= 1.0
    # A transform that moves nothing records nothing.
    steps = len(document.history)
    assert document.transform_layer(top, rotation=360.0) is False
    assert len(document.history) == steps

    with pytest.raises(D, match="scale"):
        document.transform_layer(top, scale_x=0.0)
    with pytest.raises(D, match="finite"):
        document.transform_layer(top, dx=float("nan"))
    with pytest.raises(ValueError, match="interpolation must be"):
        document.transform_layer(top, dx=1.0, interpolation="cubic")
    with pytest.raises(TypeError, match="pivot must be a pair"):
        document.transform_layer(top, rotation=10.0, pivot=3.0)
    curve = document.add_adjustment_layer("midtone_stretch", midtone=0.3)
    with pytest.raises(D, match="without a mask"):
        document.transform_layer(curve, dx=1.0)
    document.set_layer_mask(curve, np.ones((height, width), dtype=np.float32))
    steps = len(document.history)
    assert document.transform_layer(curve, dy=1.0)
    assert document.history[-1].target.part == "mask"
    np.testing.assert_array_equal(document.layer(curve).mask[0, 0], 0.0)
    assert len(document.history) == steps + 1


def test_select_similar():
    samples = np.full((1, 12, 30), 0.05, dtype=np.float32)
    samples[0, 2:6, 2:8] = 0.6
    samples[0, 7:11, 20:28] = 0.62
    samples[0, 0, 29] = np.nan
    document = starbench.Document(samples)
    document.select_similar(3, 3, measure="samples", smoothing=0)
    step = document.history[-1]
    assert step.kind == "set_selection" and not step.replayable
    assert step.description == "Select similar to (3, 3) (tolerance 0.1, sample values)"
    expected = np.zeros((12, 30), dtype=np.float32)
    expected[2:6, 2:8] = 1.0
    np.testing.assert_array_equal(document.selection.samples[0], expected)
    # Everywhere: both squares.
    document.select_similar(3.7, 3.2, measure="samples", contiguous=False, smoothing=0)
    expected[7:11, 20:28] = 1.0
    np.testing.assert_array_equal(document.selection.samples[0], expected)
    # Subtract the background with a soft edge, as shown: the squares stay selected.
    document.select_similar(15, 1, tolerance=0.05, softness=0.05, combination="subtract",
                            smoothing=0)
    assert document.history[-1].description.startswith("Subtract similar to (15, 1) from")
    assert document.selection.samples[0, 3, 3] == 1.0
    assert document.selection.samples[0, 0, 15] == 0.0

    steps = len(document.history)
    with pytest.raises(D, match="outside the image"):
        document.select_similar(30, 5)
    with pytest.raises(D, match="has a value"):
        document.select_similar(29.5, 0.5)
    with pytest.raises(D):
        document.select_similar(3, 3, tolerance=1.5)
    with pytest.raises(ValueError, match="measure must be 'as_shown' or 'samples'"):
        document.select_similar(3, 3, measure="stretched")
    with pytest.raises(ValueError, match="combination"):
        document.select_similar(3, 3, combination="xor")
    with pytest.raises(D, match="smoothing is 30 px, but it must be from 0 to 25 px"):
        document.select_similar(3, 3, smoothing=30)
    with pytest.raises(D, match="smoothing"):
        document.select_similar(3, 3, smoothing=-1)
    assert len(document.history) == steps


def test_select_similar_smoothing():
    # The default smooths by 2 pixels and says so in the history.
    assert "smoothing" in starbench.Document.select_similar.__doc__
    rng = np.random.default_rng(5)
    samples = (0.2 + 0.05 * rng.standard_normal((3, 60, 80))).astype(np.float32)
    samples[:, 20:40, 30:50] += 0.3
    samples[:, 5, 7] = np.nan
    document = starbench.Document(samples)
    document.select_similar(10.5, 50.5, measure="samples", tolerance=0.05)
    assert document.history[-1].description == (
        "Select similar to (10, 50) (tolerance 0.05, sample values, smoothing 2 px)"
    )
    smoothed = document.selection.samples[0].copy()
    # The smoothing is the Gaussian blur of the same radius, bit for bit.
    blurred = processed(samples, "gaussian_blur", radius=2.0)
    plain = starbench.Document(blurred)
    plain.select_similar(10.5, 50.5, measure="samples", tolerance=0.05, smoothing=0)
    np.testing.assert_array_equal(smoothed, plain.selection.samples[0])
    # The background around the square, without the square and the pixel without a value;
    # without smoothing the noise breaks the region up.
    assert smoothed[30, 40] == 0.0 and smoothed[5, 7] == 0.0
    assert smoothed.mean() > 0.8
    document.select_similar(10.5, 50.5, measure="samples", tolerance=0.05, smoothing=0)
    assert document.selection.samples[0].mean() < 0.1
    document.select_similar(10.5, 50.5, measure="samples", tolerance=0.05, smoothing=4.5)
    assert document.history[-1].description.endswith("sample values, smoothing 4.5 px)")


# --- Projects ---------------------------------------------------------------------------------


def test_a_project_keeps_the_layers_and_reads_as_its_picture(tmp_path):
    if "xisf" not in starbench.available_formats():
        pytest.skip("XISF is not part of this build")
    samples = make_image()
    samples[0, 0, 0] = np.nan
    samples[0, 0, 1] = 3.5
    document = document_of(samples)
    document.keywords = [("OBJECT", "test", "")]
    top = document.add_pixel_layer(make_image(seed=2), name="Stars & <dust>")
    document.set_layer_blend_mode(top, "screen")
    document.set_layer_opacity(top, 0.4)
    document.set_layer_mask(top, np.full(samples.shape[1:], 0.5, dtype=np.float32))
    document.add_adjustment_layer("midtone_stretch", midtone=0.3)
    weights = np.zeros(samples.shape[1:], dtype=np.float32)
    weights[2:5, 3:7] = 1.0
    document.set_selection(weights)
    path = tmp_path / "work.xisf"
    starbench.save_project(document, path)

    read = starbench.read_project(path)
    assert len(read.history) == 0
    assert_same_state(state(read), state(document))
    # load_image reads the composite without loading the project layers.
    picture = starbench.load_image(path)
    np.testing.assert_array_equal(picture.samples, document.flattened_image().samples)
    assert [image["id"] for image in starbench.list_images(path)] == ["composite"]
    # A plain XISF file is no project.
    starbench.save_image(picture, tmp_path / "plain.xisf")
    with pytest.raises(starbench.ImageIoError, match="not a Starbench project"):
        starbench.read_project(tmp_path / "plain.xisf")


def test_a_project_with_a_changed_picture_warns(tmp_path):
    if "xisf" not in starbench.available_formats():
        pytest.skip("XISF is not part of this build")
    path = tmp_path / "work.xisf"
    starbench.save_project(document_of(), path)
    data = bytearray(path.read_bytes())
    at = int(re.search(rb'location="attachment:(\d+):', data).group(1))
    data[at:at + 4] = np.float32(0.75).tobytes()
    path.write_bytes(bytes(data))
    with pytest.warns(UserWarning, match="changed"):
        read = starbench.read_project(path)
    assert read.layer_count == 1


def test_a_project_with_checksums_reports_damage(tmp_path):
    if "xisf" not in starbench.available_formats():
        pytest.skip("XISF is not part of this build")
    path = tmp_path / "work.xisf"
    starbench.save_project(document_of(), path)
    assert b"checksum=" not in path.read_bytes()
    starbench.save_project(document_of(), path, checksums=True)
    data = bytearray(path.read_bytes())
    # The composite and the pixels of the layer.
    assert data.count(b' checksum="sha-256:') == 2
    assert starbench.read_project(path).layer_count == 1
    at = int(re.search(rb'<sb:Pixels [^>]*location="attachment:(\d+):', data).group(1))
    data[at] ^= 1
    path.write_bytes(bytes(data))
    with pytest.raises(starbench.ImageIoError, match="does not match its checksum"):
        starbench.read_project(path)


def test_a_project_of_a_newer_starbench_warns_or_is_refused(tmp_path):
    if "xisf" not in starbench.available_formats():
        pytest.skip("XISF is not part of this build")
    document = document_of()
    document.set_selection(np.ones((document.height, document.width), dtype=np.float32))
    path = tmp_path / "work.xisf"
    starbench.save_project(document, path)
    saved = path.read_bytes()
    # A newer minor format that this version may read.
    assert saved.count(b'<sb:Project format="1.1"') == 1
    path.write_bytes(saved.replace(b'<sb:Project format="1.1"', b'<sb:Project format="1.9"'))
    with pytest.warns(UserWarning, match="newer format"):
        read = starbench.read_project(path)
    assert_same_state(state(read), state(document))
    # A step of a kind it does not know.
    assert saved.count(b'<sb:Step kind="12"') == 1
    path.write_bytes(saved.replace(b'<sb:Step kind="12"', b'<sb:Step kind="99"'))
    with pytest.raises(starbench.ImageIoError, match="unknown kind 99"):
        starbench.read_project(path)
    assert starbench.load_image(path).shape == document.render().shape
