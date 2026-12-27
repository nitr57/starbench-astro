# SPDX-License-Identifier: GPL-3.0-or-later

"""Processes: declarations, the generated functions, applying by identifier, results equal to
those of the command-line program and to independent numpy formulas, parameter errors."""

import ast
import collections.abc
import inspect
import os
import pathlib
import re
import subprocess
import warnings

import numpy as np
import pytest

import starbench
from support import builtin_processes, cli_value, make_image, run_cli, settings_for

PROCESSES = starbench.processes()
IDENTIFIERS = [declaration.identifier for declaration in PROCESSES]
SOURCES = pathlib.Path(__file__).resolve().parent.parent


def example_value(parameter):
    """A value other than the default, within the allowed range."""
    if parameter.type == "boolean":
        return not parameter.default
    if parameter.type in ("point_list", "text"):
        # A text the process settles itself (kept_curves of dual_band_separation) has none.
        return parameter.examples[0] if parameter.examples else parameter.default
    if parameter.type == "choice":
        identifiers = [option.identifier for option in parameter.choices]
        return identifiers[(identifiers.index(parameter.default) + 1) % len(identifiers)]
    if parameter.type == "integer":
        if parameter.default + parameter.step <= parameter.maximum:
            return parameter.default + parameter.step
        return parameter.default - parameter.step
    if parameter.default < parameter.maximum:
        return parameter.default + (parameter.maximum - parameter.default) * 0.1
    return parameter.default - (parameter.default - parameter.minimum) * 0.1


def parameter_sets(declaration):
    """The defaults, each parameter changed on its own, and all of them changed together."""
    sets = [{}]
    sets += [{p.identifier: example_value(p)} for p in declaration.parameters]
    if len(declaration.parameters) > 1:
        sets.append({p.identifier: example_value(p) for p in declaration.parameters})
    return sets


CASES = [(declaration.identifier, parameters) for declaration in builtin_processes()
         for parameters in parameter_sets(declaration)]


def case_id(case):
    return case if isinstance(case, str) else ",".join(f"{k}={v!r}" for k, v in case.items())


# --- Declarations and generated functions ---------------------------------------------------

def test_there_are_processes_with_unique_identifiers():
    assert len(PROCESSES) > 0
    assert len(set(IDENTIFIERS)) == len(IDENTIFIERS)
    assert isinstance(PROCESSES, tuple)
    assert starbench.processes() == PROCESSES


def test_process_by_identifier():
    for declaration in PROCESSES:
        assert starbench.process(declaration.identifier) is declaration
    with pytest.raises(KeyError, match="no process 'no_such_process'"):
        starbench.process("no_such_process")


@pytest.mark.parametrize("declaration", PROCESSES, ids=IDENTIFIERS)
def test_no_parameter_collides_with_an_argument_of_the_functions(declaration):
    reserved = set(starbench.EXECUTION_OPTIONS) | {"image"}
    names = [p.identifier for p in declaration.parameters]
    assert not reserved & set(names)
    assert len(set(names)) == len(names)
    assert declaration.identifier.isidentifier()
    assert all(name.isidentifier() for name in names)


def check_condition(declaration, condition):
    """A condition of use names a choice with some of its options or a boolean."""
    governing = declaration.parameter(condition["parameter"])
    if governing.type == "choice":
        assert condition["options"]
        assert set(condition["options"]) <= {option.identifier for option in governing.choices}
    else:
        assert governing.type == "boolean" and type(condition["on"]) is bool
    assert set(condition) <= {"parameter", "options", "on", "all", "any"}
    for each in condition.get("all", ()) + condition.get("any", ()):
        check_condition(declaration, each)


def test_the_condition_of_use_of_a_parameter():
    convolution = starbench.process("convolution")
    assert convolution.parameter("matrix").used_when == {"parameter": "kernel",
                                                         "options": ("matrix",)}
    assert convolution.parameter("kernel").used_when is None
    borders = starbench.process("annotate").parameter("constellations").used_when
    assert borders == {"parameter": "constellation_borders", "on": True,
                       "any": ({"parameter": "constellation_names", "on": True},)}


@pytest.mark.parametrize("declaration", PROCESSES, ids=IDENTIFIERS)
def test_declaration_fields(declaration):
    assert declaration.label and declaration.summary and declaration.description
    assert isinstance(declaration.keeps_size, bool)
    assert declaration.every_layer is (declaration.identifier == "convert_to_srgb")
    assert isinstance(declaration.keeps_linearity, bool)
    assert declaration.repeatable is (declaration.external_tool is None)
    # 0 means the GPU result is the CPU result bit for bit.
    assert declaration.gpu_tolerance is None or declaration.gpu_tolerance >= 0
    assert repr(declaration).startswith(f"<starbench.ProcessDeclaration "
                                        f"{declaration.identifier}: ")
    for parameter in declaration.parameters:
        assert declaration.parameter(parameter.identifier).identifier == parameter.identifier
        assert type(parameter.default) is {"boolean": bool, "integer": int, "real": float,
                                           "choice": str, "point_list": tuple,
                                           "text": str}[parameter.type]
        numeric = parameter.type in ("integer", "real")
        for field in ("minimum", "maximum", "step", "scale", "unit"):
            assert (getattr(parameter, field) is not None) == numeric
        assert (parameter.minimum_positive is not None) == (parameter.type == "real")
        if numeric:
            assert parameter.minimum <= parameter.default <= parameter.maximum
            assert parameter.scale in ("linear", "logarithmic")
        assert (parameter.decimals is not None) == (parameter.type in ("real", "point_list"))
        assert (parameter.choices is not None) == (parameter.type == "choice")
        points = parameter.type == "point_list"
        for field in ("minimum_count", "maximum_count", "x_range", "y_range"):
            assert (getattr(parameter, field) is not None) == points
        assert (parameter.maximum_length is not None) == (parameter.type == "text")
        assert (parameter.examples is not None) == (parameter.type in ("point_list", "text"))
        if points:
            assert parameter.minimum_count <= len(parameter.default) <= parameter.maximum_count
            for point in parameter.default:
                assert type(point) is tuple and len(point) == 2
                assert all(type(coordinate) is float for coordinate in point)
        if parameter.used_when is not None:
            check_condition(declaration, parameter.used_when)
        assert type(parameter.group) is str
        assert parameter.group == parameter.group.strip()
        assert repr(parameter).startswith(f"<starbench.ParameterDeclaration "
                                          f"{parameter.identifier}: {parameter.type}, default ")
    groups = {parameter.group for parameter in declaration.parameters}
    assert type(declaration.folded_groups) is tuple
    assert all(group and group in groups for group in declaration.folded_groups)
    with pytest.raises(KeyError):
        declaration.parameter("no_such_parameter")


@pytest.mark.parametrize("declaration", PROCESSES, ids=IDENTIFIERS)
def test_every_process_has_a_function_with_the_declared_signature(declaration):
    function = getattr(starbench, declaration.identifier)
    assert declaration.identifier in starbench.__all__
    assert function.__name__ == declaration.identifier
    assert function.__module__ == "starbench"
    signature = inspect.signature(function)
    parameters = list(signature.parameters.values())
    assert parameters[0].name == "image"
    assert parameters[0].kind is inspect.Parameter.POSITIONAL_ONLY
    assert parameters[0].annotation is starbench.Image
    declared = parameters[1:1 + len(declaration.parameters)]
    for parameter, signature_parameter in zip(declaration.parameters, declared):
        assert signature_parameter.name == parameter.identifier
        assert signature_parameter.kind is inspect.Parameter.KEYWORD_ONLY
        assert signature_parameter.default == parameter.default
        assert type(signature_parameter.default) is type(parameter.default)
        assert signature_parameter.annotation == {
            "boolean": bool, "integer": int, "real": float, "choice": str, "text": str,
            "point_list": collections.abc.Sequence[tuple[float, float]]}[parameter.type]
    options = parameters[1 + len(declaration.parameters):]
    assert tuple(p.name for p in options) == starbench.EXECUTION_OPTIONS
    assert all(p.kind is inspect.Parameter.KEYWORD_ONLY for p in options)
    assert [p.default for p in options] == [None, 0, None, 0, "reference"]
    assert signature.return_annotation is None


@pytest.mark.parametrize("declaration", PROCESSES, ids=IDENTIFIERS)
def test_docstrings_come_from_the_declaration(declaration):
    doc = getattr(starbench, declaration.identifier).__doc__
    flat = " ".join(doc.split())
    assert flat.startswith(" ".join(declaration.summary.split()))
    assert f"{declaration.label} ({declaration.identifier})" in flat
    assert " ".join(declaration.description.split()[:8]) in flat
    for parameter in declaration.parameters:
        assert f"\n{parameter.identifier} : " in doc
        assert " ".join(parameter.help.split()[:6]) in flat
        if parameter.group:
            assert f"Group: {parameter.group}." in flat
    for option in starbench.EXECUTION_OPTIONS:
        assert f"\n{option} : " in doc
    if declaration.gpu_tolerance is None and declaration.fast_gpu_tolerance is not None:
        assert 'gpu_accuracy="fast"' in flat
        assert "no GPU implementation" not in flat
        assert "\nGpuError\n" in doc
    assert all(len(line) <= 79 for line in doc.splitlines())


def test_credits_of_a_process_and_in_its_docstring():
    credits = starbench.process("star_stretch").credits
    assert len(credits) == 2
    assert credits[1].part == "colour settings"
    credit = credits[0]
    assert isinstance(credit, starbench.Credit)
    assert credit.kind == "method"
    assert credit.work == "Star Stretch"
    assert credit.program == "Seti Astro Suite Pro"
    assert credit.author == "Franklin Marek"
    assert credit.licence == "GPL-3.0"
    assert credit.address == "https://github.com/setiastro/setiastrosuitepro"
    assert credit.part == ""
    assert credit.text == "Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek"
    assert str(credit) == (
        "Method: Star Stretch of Seti Astro Suite Pro, Franklin Marek "
        "(GPL-3.0, https://github.com/setiastro/setiastrosuitepro)"
    )
    assert "Star Stretch" in repr(credit)
    flat = " ".join(starbench.star_stretch.__doc__.split())
    assert f"{credit}." in flat
    # Most have none, and their docstrings say nothing of it.
    assert starbench.process("midtone_stretch").credits == ()
    # The frame functions name the code and the method they take up.
    for function in (starbench.debayer_frames, starbench.debayer_image):
        assert "Code: RCD of librtprocess" in function.__doc__
        assert "Code: VNG of librtprocess" in function.__doc__
    for function in (starbench.cosmetic_correct_frames, starbench.cosmetic_correct_image,
                     starbench.calibrate_frames):
        assert "Cosmetic Correction of Seti Astro Suite Pro" in function.__doc__


def python_code_names(text):
    """Names and string values used as code in Python source: no docstrings, no comments."""
    tree = ast.parse(text)
    docstrings = set()
    for node in ast.walk(tree):
        if isinstance(node, (ast.Module, ast.FunctionDef, ast.ClassDef)):
            body = node.body
            if body and isinstance(body[0], ast.Expr) and isinstance(body[0].value, ast.Constant):
                docstrings.add(id(body[0].value))
    names = set()
    for node in ast.walk(tree):
        if isinstance(node, ast.Name):
            names.add(node.id)
        elif isinstance(node, ast.Attribute):
            names.add(node.attr)
        elif isinstance(node, ast.Constant) and isinstance(node.value, str):
            if id(node) not in docstrings:
                names.update(re.findall(r"\w+", node.value))
    return names


def cpp_code_names(text):
    """Identifiers used as code in C++ source, and string literals that are exactly one word:
    comments and the words of longer texts (documentation) are left out."""
    text = re.sub(r"//[^\n]*", "", text)
    literals = re.findall(r'"((?:[^"\\\n]|\\.)*)"', text)
    code = re.sub(r'"((?:[^"\\\n]|\\.)*)"', " ", text)
    return set(re.findall(r"\w+", code)) | {l for l in literals if re.fullmatch(r"\w+", l)}


def test_the_functions_are_generated_not_written():
    """Every process function is the same generated code, and no code of the package names a
    process (documentation may use one as an example): a new process needs no Python code."""
    codes = {getattr(starbench, i).__code__ for i in IDENTIFIERS}
    assert len(codes) == 1
    python_files = list((SOURCES / "starbench").glob("*.py"))
    cpp_files = list((SOURCES / "src").glob("*.cpp")) + list((SOURCES / "src").glob("*.h"))
    assert python_files and cpp_files
    for path in python_files + cpp_files:
        text = path.read_text(encoding="utf-8")
        names = python_code_names(text) if path.suffix == ".py" else cpp_code_names(text)
        assert not names & set(IDENTIFIERS), path


# --- Applying ------------------------------------------------------------------------------

def warned_by(call):
    """Calls call() and returns what it returned and the messages of the warnings it gave."""
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter("always")
        returned = call()
    return returned, [str(warning.message) for warning in caught]


# The warnings of a process (a result of pixel_math outside 0 to 1, for one) are tested on their
# own; here only the results count, and that each way of calling gives the same warnings.
@pytest.mark.filterwarnings("ignore::UserWarning")
@pytest.mark.parametrize("identifier,parameters", CASES, ids=[
    f"{i}[{case_id(p) or 'defaults'}]" for i, p in CASES])
def test_function_and_apply_give_the_result_of_the_command_line_program(tmp_path, identifier,
                                                                         parameters):
    parameters = {**settings_for(identifier), **parameters}
    samples = make_image()
    samples[1, 5, 5] = np.nan
    image = starbench.Image(samples)
    image.keywords = [("OBJECT", "test")]
    source = tmp_path / "source.fits"
    starbench.save_image(image, source)

    options = []
    for name, value in parameters.items():
        options += [f"--{name.replace('_', '-')}", cli_value(value)]
    target = tmp_path / "result.fits"

    # A combination that the process's own check refuses (such as all parameters changed
    # together) is refused alike by the function, apply and the command-line program; so is one
    # that it refuses for this image before it starts (a position outside it).
    try:
        warned_by(lambda: getattr(starbench, identifier)(image.copy(), **parameters))
    except starbench.ParameterError as error:
        assert error.parameter is None, error
        for call in (lambda: starbench.apply(image.copy(), identifier, **parameters),
                     lambda: starbench.apply(image.copy(), starbench.process(identifier),
                                             **parameters)):
            with pytest.raises(starbench.ParameterError, match=re.escape(error.problem)):
                call()
        message = run_cli("apply", identifier, source, target, *options, exit_code=2)
        assert error.problem in message
        assert not target.exists()
        return
    except starbench.ProcessError as error:
        unchanged = image.copy()
        for call in (lambda: starbench.apply(unchanged, identifier, **parameters),
                     lambda: starbench.apply(unchanged, starbench.process(identifier),
                                             **parameters)):
            with pytest.raises(starbench.ProcessError, match=re.escape(str(error))):
                call()
        np.testing.assert_array_equal(unchanged.samples, image.samples)
        message = run_cli("apply", identifier, source, target, *options, exit_code=1)
        assert str(error) in message
        assert not target.exists()
        return

    run_cli("apply", identifier, source, target, *options)
    # As stored: a result far above 1 (Convolution without Keep brightness) would otherwise be
    # read as data numbers and divided by 65535.
    expected = starbench.load_image(target, as_stored=True)

    # A process that warns about this image (Halo Removal with a reach beyond it) warns alike
    # whichever way it is applied.
    by_function = image.copy()
    returned, warned = warned_by(lambda: getattr(starbench, identifier)(by_function, **parameters))
    assert returned is None
    by_identifier = image.copy()
    assert warned_by(lambda: starbench.apply(by_identifier, identifier, **parameters)) == (
        None, warned)
    by_declaration = image.copy()
    assert warned_by(lambda: starbench.apply(by_declaration, starbench.process(identifier),
                                             **parameters))[1] == warned
    for result in (by_function, by_identifier, by_declaration):
        np.testing.assert_array_equal(result.samples, expected.samples)
        assert result.keywords == expected.keywords


def test_result_does_not_depend_on_the_number_of_threads():
    for declaration in builtin_processes():
        samples = make_image(height=300, width=200)
        settings = settings_for(declaration.identifier, height=300, width=200)
        reference = starbench.Image(samples)
        starbench.apply(reference, declaration, threads=1, **settings)
        for threads in (0, 3):
            image = starbench.Image(samples)
            starbench.apply(image, declaration, threads=threads, **settings)
            np.testing.assert_array_equal(image.samples, reference.samples)


def test_numpy_scalars_and_ints_are_accepted_for_parameters():
    a = starbench.Image(make_image())
    b = a.copy()
    starbench.midtone_stretch(a, black_point=0, midtone=0.25)
    starbench.midtone_stretch(b, black_point=np.float32(0.0), midtone=np.float64(0.25))
    np.testing.assert_array_equal(a.samples, b.samples)
    c = starbench.Image(make_image())
    d = c.copy()
    starbench.arcsinh_stretch(c, keep_colour=False)
    starbench.arcsinh_stretch(d, keep_colour=np.bool_(False))
    np.testing.assert_array_equal(c.samples, d.samples)


# --- Results against numpy --------------------------------------------------------------------

def mtf(values, black, midtone, white):
    """The midtone transfer function with black and white point, in double precision."""
    x = np.clip((values - black) / (white - black), 0.0, 1.0)
    return ((midtone - 1.0) * x) / ((2.0 * midtone - 1.0) * x - midtone)


def assert_close_to_reference(result, reference):
    """Each sample within 2 units in the last place of float32 of the double reference."""
    reference = np.asarray(reference, dtype=np.float64)
    assert np.array_equal(np.isnan(result), np.isnan(reference))
    # Only the samples that are numbers: the spacing of NaN is a warning with some C libraries.
    numbers = ~np.isnan(reference)
    expected = reference[numbers]
    tolerance = 2 * np.spacing(np.abs(expected).astype(np.float32)).astype(np.float64)
    difference = np.abs(result[numbers].astype(np.float64) - expected)
    assert np.all(difference <= tolerance), difference.max()


@pytest.mark.parametrize("black,midtone,white", [(0.0, 0.5, 1.0), (0.05, 0.1, 1.0),
                                                 (0.02, 0.8, 0.6), (0.0, 0.0001, 0.9)])
def test_midtone_stretch_matches_the_formula(black, midtone, white):
    samples = make_image()
    samples[0, 0, :4] = [np.nan, -0.5, 1.5, black]
    image = starbench.Image(samples)
    starbench.midtone_stretch(image, black_point=black, midtone=midtone, white_point=white)
    assert_close_to_reference(image.samples, mtf(samples.astype(np.float64), black, midtone,
                                                 white))


def auto_stretch_reference(samples, target=0.25, linked=True, clipping=2.8):
    values = samples.astype(np.float64)
    medians, blacks = [], []
    for channel in values:
        finite = channel[np.isfinite(channel)]
        median = np.median(finite)
        mad = np.median(np.abs(finite - median))
        medians.append(median)
        blacks.append(max(0.0, median - clipping * 1.4826 * mad) if mad > 0 else 0.0)

    def settings(median, black):
        if median >= target:
            return 0.0, 0.5
        x = (median - black) / (1.0 - black)
        return black, x * (1 - target) / (x * (1 - target) + target * (1 - x))

    if linked:
        common = settings(np.mean(medians), min(blacks))
        per_channel = [common] * len(values)
    else:
        per_channel = [settings(m, b) for m, b in zip(medians, blacks)]
    return np.stack([mtf(channel, black, midtone, 1.0)
                     for channel, (black, midtone) in zip(values, per_channel)])


@pytest.mark.parametrize("linked", [True, False])
@pytest.mark.parametrize("target,clipping", [(0.25, 2.8), (0.1, 1.0), (0.5, 10.0)])
def test_auto_stretch_matches_the_formula(linked, target, clipping):
    samples = make_image(height=40, width=50)
    samples[1] *= 0.5
    image = starbench.Image(samples)
    starbench.auto_stretch(image, background_target=target, link_channels=linked,
                           shadow_clipping=clipping)
    assert_close_to_reference(image.samples,
                              auto_stretch_reference(samples, target, linked, clipping))


def test_auto_stretch_leaves_an_image_brighter_than_the_target_unchanged():
    samples = np.clip(make_image() + 0.5, 0, 1)
    image = starbench.Image(samples)
    starbench.auto_stretch(image)
    np.testing.assert_array_equal(image.samples, samples)


def test_balanced_stretch_maps_the_sky_and_keeps_empty_borders():
    image = starbench.Image(np.array([[[0, 0, 0, 0.01, 0.02, 0.75]]], dtype=np.float32))
    starbench.balanced_stretch(image, target_median=0.25, auto_white=True)
    np.testing.assert_array_equal(image.samples[0, 0, [0, 1, 2, 4, 5]], [0, 0, 0, 0.25, 1])


def arcsinh_reference(samples, strength, black, keep_colour):
    values = samples.astype(np.float64)
    x = np.maximum((values - black) / (1.0 - black), 0.0)
    if not keep_colour or values.shape[0] == 1:
        return np.arcsinh(strength * np.minimum(x, 1.0)) / np.arcsinh(strength)
    intensity = np.nanmean(x, axis=0)
    with np.errstate(divide="ignore", invalid="ignore"):
        factor = np.where(intensity > 0,
                          np.arcsinh(strength * intensity) / (intensity * np.arcsinh(strength)),
                          0.0)
        x = x * factor
        largest = np.nanmax(x, axis=0)
        return np.where(largest > 1.0, x / largest, x)


@pytest.mark.parametrize("keep_colour", [True, False])
@pytest.mark.parametrize("strength,black", [(100.0, 0.0), (0.001, 0.0), (5000.0, 0.05),
                                            (1.0, 0.5)])
@pytest.mark.parametrize("channels", [1, 3])
def test_arcsinh_stretch_matches_the_formula(keep_colour, strength, black, channels):
    samples = make_image(channels=channels)
    samples[0, 0, :3] = [np.nan, 1.5, -0.2]
    samples[-1, 1, 1] = 4.0
    image = starbench.Image(samples)
    starbench.arcsinh_stretch(image, strength=strength, black_point=black,
                              keep_colour=keep_colour)
    assert_close_to_reference(image.samples,
                              arcsinh_reference(samples, strength, black, keep_colour))


def hyperbolic_reference(x, stretch, b, sp, lp, hp):
    """The curve of generalised_hyperbolic_stretch per channel, in double precision, from the
    equations of D. Payne and M. Cranfield as tests/generalised_hyperbolic_stretch_test.cpp
    states them."""
    d = np.expm1(stretch)

    def base(t):
        if b > 0:
            return 1.0 - (1.0 + b * d * t) ** (-1.0 / b)
        if b == 0:
            return -np.expm1(-d * t)
        beta = -b
        if beta == 1:
            return np.log1p(d * t)
        return ((1.0 + beta * d * t) ** ((beta - 1.0) / beta) - 1.0) / (beta - 1.0)

    def slope(t):
        if b >= 0:
            return d * (1.0 + b * d * t) ** (-(1.0 + b) / b) if b > 0 else d * np.exp(-d * t)
        return d * (1.0 + -b * d * t) ** (1.0 / b)

    def raw(v):
        v = np.asarray(v, dtype=np.float64)
        with np.errstate(invalid="ignore"):
            return np.select(
                [v > hp, v >= sp, v >= lp],
                [base(hp - sp) + slope(hp - sp) * (v - hp), base(np.maximum(v - sp, 0.0)),
                 -base(np.maximum(sp - v, 0.0))],
                -base(sp - lp) + slope(sp - lp) * (v - lp))

    with np.errstate(invalid="ignore"):
        return np.where(np.isnan(x), np.nan, (raw(x) - raw(0.0)) / (raw(1.0) - raw(0.0)))


@pytest.mark.parametrize("stretch,b,sp,lp,hp", [
    (3.0, 0.0, 0.1, 0.0, 1.0), (5.0, 2.0, 0.05, 0.01, 0.9), (2.0, -1.0, 0.3, 0.1, 0.8),
    (4.0, -0.5, 0.0, 0.0, 1.0), (1.0, 8.0, 0.5, 0.2, 0.7)])
@pytest.mark.parametrize("channels", [1, 3])
def test_generalised_hyperbolic_stretch_matches_the_formula(stretch, b, sp, lp, hp, channels):
    samples = make_image(channels=channels)
    samples[0, 0, :3] = [np.nan, 1.5, -0.2]
    image = starbench.Image(samples)
    starbench.generalised_hyperbolic_stretch(
        image, stretch_factor=stretch, local_intensity=b, symmetry_point=sp,
        shadow_protection=lp, highlight_protection=hp)
    assert_close_to_reference(image.samples,
                              hyperbolic_reference(samples.astype(np.float64), stretch, b, sp,
                                                   lp, hp))
    # The inverse undoes the stretch: stretched again, the samples come back to the stretched
    # ones (the other way round a flat part of the curve may lose digits a float cannot hold).
    stretched = image.samples.copy()
    arguments = dict(stretch_factor=stretch, local_intensity=b, symmetry_point=sp,
                     shadow_protection=lp, highlight_protection=hp)
    starbench.generalised_hyperbolic_stretch(image, inverse=True, **arguments)
    starbench.generalised_hyperbolic_stretch(image, **arguments)
    np.testing.assert_allclose(image.samples, stretched, rtol=0, atol=1e-6)


def test_generalised_hyperbolic_stretch_leaves_the_image_by_default():
    samples = make_image(channels=3)
    image = starbench.Image(samples)
    starbench.generalised_hyperbolic_stretch(image)
    np.testing.assert_array_equal(image.samples, samples)
    with pytest.raises(starbench.ParameterError, match="shadow protection"):
        starbench.generalised_hyperbolic_stretch(image, symmetry_point=0.1,
                                                 shadow_protection=0.2)


def curve_reference(x, curve, stretch, sp, lp, hp):
    """The other curves of generalised_hyperbolic_stretch per channel, in double precision: the
    base functions of the midtone transfer, arcsinh and power law curves as the engine's tests
    state them, built like the generalised hyperbolic curve."""
    d = np.expm1(stretch)
    base, slope = {
        "midtone_transfer": (lambda t: (2.0 * d + 1.0) * t / (1.0 + 2.0 * d * t),
                             lambda t: (2.0 * d + 1.0) / (1.0 + 2.0 * d * t) ** 2),
        "arcsinh": (lambda t: np.arcsinh(d * t), lambda t: d / np.sqrt(1.0 + (d * t) ** 2)),
        "power_law": (lambda t: 1.0 - (1.0 - t) ** (1.0 + d),
                      lambda t: (1.0 + d) * (1.0 - t) ** d),
    }[curve]

    def raw(v):
        v = np.asarray(v, dtype=np.float64)
        with np.errstate(invalid="ignore"):
            return np.select(
                [v > hp, v >= sp, v >= lp],
                [base(hp - sp) + slope(hp - sp) * (v - hp),
                 base(np.clip(v - sp, 0.0, hp - sp)), -base(np.clip(sp - v, 0.0, sp - lp))],
                -base(sp - lp) + slope(sp - lp) * (v - lp))

    with np.errstate(invalid="ignore"):
        return np.where(np.isnan(x), np.nan, (raw(x) - raw(0.0)) / (raw(1.0) - raw(0.0)))


@pytest.mark.parametrize("curve", ["midtone_transfer", "arcsinh", "power_law"])
@pytest.mark.parametrize("stretch,sp,lp,hp", [(3.0, 0.1, 0.0, 1.0), (2.0, 0.3, 0.1, 0.8)])
def test_generalised_hyperbolic_stretch_curves_match_their_formulas(curve, stretch, sp, lp, hp):
    samples = make_image(channels=3)
    image = starbench.Image(samples)
    # The local intensity belongs to the generalised hyperbolic curve and changes nothing here.
    starbench.generalised_hyperbolic_stretch(
        image, curve=curve, stretch_factor=stretch, local_intensity=4.0, symmetry_point=sp,
        shadow_protection=lp, highlight_protection=hp)
    assert_close_to_reference(image.samples,
                              curve_reference(samples.astype(np.float64), curve, stretch, sp, lp,
                                              hp))


def test_generalised_hyperbolic_stretch_linear_curve_sets_a_black_point():
    samples = make_image(channels=3)
    samples[0, 0, :3] = [np.nan, 1.5, -0.2]
    image = starbench.Image(samples)
    # The parameters of the other curves change nothing.
    starbench.generalised_hyperbolic_stretch(image, curve="linear", black_point=0.25,
                                             stretch_factor=5.0, symmetry_point=0.5)
    wide = samples.astype(np.float64)
    with np.errstate(invalid="ignore"):
        expected = np.where(np.isnan(wide), np.nan, np.maximum((wide - 0.25) / 0.75, 0.0))
    assert_close_to_reference(image.samples, expected)


# --- Errors ----------------------------------------------------------------------------------

def check_untouched(image, samples, view):
    np.testing.assert_array_equal(image.samples, samples)
    np.testing.assert_array_equal(view, samples)


@pytest.mark.parametrize("arguments,parameter,message", [
    ({"midtone": 1.5}, "midtone", "1.5 is outside the allowed range"),
    ({"midtone": "0.5"}, "midtone", "expects a number"),
    ({"midtone": True}, "midtone", "expects a number"),
    ({"midtone": None}, "midtone", "expects a number"),
    ({"midtone": 1j}, "midtone", "expects a number"),
    ({"midtone": float("nan")}, "midtone", "must be a finite number"),
    ({"midtone": 10**400}, "midtone", "is outside the allowed range 0.0001 to 0.9999"),
    ({"brightness": 0.5}, "brightness", "no such parameter in midtone_stretch"),
    ({"black_point": 0.6, "white_point": 0.5}, None, "black point"),
])
def test_parameter_errors(arguments, parameter, message):
    samples = make_image()
    image = starbench.Image(samples)
    view = image.samples
    for call in (lambda: starbench.midtone_stretch(image, **arguments),
                 lambda: starbench.apply(image, "midtone_stretch", **arguments)):
        with pytest.raises(starbench.ParameterError, match=re.escape(message)) as error:
            call()
        assert isinstance(error.value, ValueError)
        assert error.value.parameter == parameter
        assert error.value.problem and error.value.problem in str(error.value)
        check_untouched(image, samples, view)


def test_boolean_parameters_take_only_booleans():
    image = starbench.Image(make_image())
    for value in (1, 0, "true", None, 1.0):
        with pytest.raises(starbench.ParameterError, match="expects True or False") as error:
            starbench.arcsinh_stretch(image, keep_colour=value)
        assert error.value.parameter == "keep_colour"


def test_unknown_process():
    image = starbench.Image(make_image())
    with pytest.raises(KeyError, match="no process 'no_such_process'"):
        starbench.apply(image, "no_such_process")
    with pytest.raises(TypeError, match="identifier of a process"):
        starbench.apply(image, 5)
    with pytest.raises(AttributeError):
        starbench.no_such_process  # noqa: B018


def test_image_argument_is_checked():
    with pytest.raises(TypeError, match="expects a starbench.Image"):
        starbench.midtone_stretch(make_image())
    with pytest.raises(TypeError):
        starbench.midtone_stretch(image=starbench.Image(make_image()))
    with pytest.raises(TypeError):
        starbench.midtone_stretch(starbench.Image(make_image()), 0.5)


def test_a_failed_process_leaves_the_image_untouched():
    samples = np.zeros((3, 10, 10), dtype=np.float32)
    image = starbench.Image(samples)
    image.keywords = [("OBJECT", "dark")]
    view = image.samples
    with pytest.raises(starbench.ProcessError, match="Auto Stretch") as error:
        starbench.auto_stretch(image)
    assert isinstance(error.value, RuntimeError)
    check_untouched(image, samples, view)
    assert image.keywords == [starbench.Keyword("OBJECT", "dark")]

    nan_image = starbench.Image(np.full((2, 3), np.nan))
    with pytest.raises(starbench.ProcessError, match="no pixel value"):
        starbench.auto_stretch(nan_image)
    assert np.all(np.isnan(nan_image.samples))


def filled_nebula(seed=3):
    """A nebula that fills most of the frame, with three patches of dark sky, on a gradient with
    noise of 0.002: a polynomial background model holds the nebula."""
    rng = np.random.default_rng(seed)
    v, u = np.mgrid[0:200, 0:300].astype(np.float64)
    u = (u + 0.5) / 150.0 - 1.0
    v = (v + 0.5) / 100.0 - 1.0
    free = np.zeros_like(u)
    for pu, pv, size in ((-0.55, -0.45, 0.32), (0.5, 0.35, 0.3), (0.05, 0.7, 0.22)):
        r = np.hypot(u - pu, (v - pv) * 2.0 / 3.0) / size
        free = np.maximum(free, 1.0 / (1.0 + r ** 8))
    nebula = 0.05 * (1.0 - free) * (1.0 + 0.2 * np.cos(2.5 * u + 1.0) * np.cos(2.0 * v))
    samples = 0.1 + 0.02 * u + 0.01 * v * v + nebula + rng.normal(0.0, 0.002, u.shape)
    return samples.astype(np.float32)


def test_a_warning_of_a_process_comes_as_a_user_warning_after_the_result():
    samples = filled_nebula()
    expected = starbench.Image(samples.copy())
    with pytest.warns(UserWarning) as caught:
        starbench.gradient_removal(expected)
    assert len(caught) == 1
    text = str(caught[0].message)
    assert text.startswith("Gradient Removal: the background model of the image may hold light "
                           "of an object")
    assert re.search(r"lie \d+\.\d noise widths \([0-9.e-]+\) below the model", text)
    assert "Gradient Removal by Reference" in text

    # The check changes no pixel: the corrected image is the image less the correction layer,
    # which the process gives as a result of its own (in float64, rounded once, as the blend
    # mode Subtract computes it).
    correction = starbench.Image(samples.copy())
    with pytest.warns(UserWarning):
        starbench.gradient_removal(correction, result="correction")
    subtracted = (samples.astype(np.float64) - correction.samples.astype(np.float64))
    np.testing.assert_array_equal(expected.samples, subtracted.astype(np.float32))

    # apply and the function alike: raised as an error, the warning leaves the result in the
    # image, as the docstring of the function says.
    for run in (lambda image: starbench.apply(image, "gradient_removal"),
                starbench.gradient_removal):
        image = starbench.Image(samples.copy())
        with pytest.raises(UserWarning, match="may hold light of an object"):
            run(image)
        np.testing.assert_array_equal(image.samples, expected.samples)
    assert "also when a warnings filter \"error\" raises it" in " ".join(
        starbench.gradient_removal.__doc__.split())

    # A plain sky gives no warning (warnings are errors in these tests).
    starbench.gradient_removal(starbench.Image(make_image()))


def halo_frame(seed=5):
    """A star at (100.3, 90.8) with a power-law halo on a sky of 0.05 with noise of 0.001, and the
    halo alone."""
    rng = np.random.default_rng(seed)
    v, u = np.mgrid[0:180, 0:200].astype(np.float64)
    r = np.hypot(u + 0.5 - 100.3, v + 0.5 - 90.8)
    halo = 0.4 * (1.0 + (r / 8.0) ** 2) ** -1.3
    core = 0.4 * np.exp(-0.5 * r * r / 2.25)
    samples = 0.05 + halo + core + rng.normal(0.0, 0.001, r.shape)
    return samples.astype(np.float32), halo, r


def test_halo_removal_takes_the_halo_and_warns_as_the_engine_does():
    samples, halo, r = halo_frame()
    image = starbench.Image(samples.copy())
    starbench.halo_removal(image, x=100.3, y=90.8, reach=70)
    # What is left within the reach is the halo beyond it, which the background takes: its level
    # at the reach.
    within = (r > 20) & (r < 60)
    left = image.samples.reshape(samples.shape).astype(np.float64) - (samples - halo)
    beyond = 0.4 * (1.0 + (70.0 / 8.0) ** 2) ** -1.3
    assert abs(left[within].mean() - beyond) < 0.0003
    # Without a star at the position: the halo is measured about it, with a UserWarning.
    other = starbench.Image(samples.copy())
    with pytest.warns(UserWarning, match="no star stands out at the position"):
        starbench.apply(other, "halo_removal", x=30, y=30, reach=20)
    # The position is not set by default, and one outside the image is refused: the image stays.
    with pytest.raises(starbench.ParameterError, match="needs the star's position"):
        starbench.halo_removal(other)
    kept = other.samples.copy()
    with pytest.raises(starbench.ProcessError, match="lies outside the image of 200 x 180"):
        starbench.halo_removal(other, x=250, y=30)
    np.testing.assert_array_equal(other.samples, kept)


def two_halo_frame(seed=6):
    """Two saturated stars with power-law halos 60 pixels apart, at (110.3, 120.6) and
    (170.4, 118.2), on a sky of 0.05 with noise of 0.001, and the halos alone."""
    rng = np.random.default_rng(seed)
    v, u = np.mgrid[0:240, 0:280].astype(np.float64)
    samples = 0.05 + rng.normal(0.0, 0.001, u.shape)
    halos = np.zeros(u.shape)
    for x, y, amplitude in ((110.3, 120.6, 0.4), (170.4, 118.2, 0.25)):
        r = np.hypot(u + 0.5 - x, v + 0.5 - y)
        halos += amplitude * (1.0 + (r / 8.0) ** 2) ** -1.3
        samples += 2.0 * np.exp(-0.5 * r * r / 2.25)
    samples = np.minimum(samples + halos, 0.6)
    return samples.astype(np.float32), halos


def test_remove_halo_gives_what_it_found_per_star():
    samples, _ = two_halo_frame()
    image = starbench.Image(samples.copy())
    found = starbench.remove_halo(image, x=110.3, y=120.6, more_stars="170.4, 118.2",
                                  star_shape="shared", reach=90, apply=False)
    # apply=False leaves the image as it was.
    np.testing.assert_array_equal(image.samples.reshape(samples.shape), samples)
    stars = found["stars"]
    assert [s["index"] for s in stars] == [0, 1]
    assert [s["order"] for s in stars] == [0, 1]
    assert all(s["measured"] and s["saturated"] for s in stars)
    assert abs(stars[1]["x"] - 170.4) < 0.5 and abs(stars[1]["y"] - 118.2) < 0.5
    assert stars[1]["same_as"] is None
    assert stars[0]["rings"] and set(stars[0]["rings"][0]) >= {"radius", "median", "model"}
    assert stars[0]["channels"][0]["channel"] == "the image"
    assert 2 <= found["passes"] <= 4 and found["settled"]
    assert found["shape"]["used"] and found["shape"]["stars"] == [0, 1]
    assert stars[0]["alpha"] == stars[1]["alpha"] == found["shape"]["alpha"][0]
    assert any(m.startswith("Halo Removal, star 2 at 170.4, 118.2: ") for m in found["messages"])
    # The result is that of the process.
    starbench.remove_halo(image, x=110.3, y=120.6, more_stars="170.4, 118.2", reach=90)
    expected = starbench.Image(samples.copy())
    starbench.halo_removal(expected, x=110.3, y=120.6, more_stars="170.4, 118.2", reach=90)
    np.testing.assert_array_equal(image.samples, expected.samples)
    # The cautions are returned, not raised; a list that is not one is refused.
    edge = starbench.remove_halo(starbench.Image(samples.copy()), x=110.3, y=120.6,
                                 more_stars="170.4, 118.2", reach=200)
    assert sum("crosses the edge" in w for w in edge["warnings"]) == 2
    assert edge["stars"][1]["warnings"][0].startswith("Halo Removal, star 2 at 170.4, 118.2: ")
    with pytest.raises(starbench.ParameterError, match="More stars"):
        starbench.remove_halo(image, x=110.3, y=120.6, more_stars="170.4")


def test_propose_halo_stars_finds_the_stars_with_a_halo():
    samples, halos = two_halo_frame()
    proposal = starbench.propose_halo_stars(starbench.Image(samples))
    assert [(round(s["x"]), round(s["y"])) for s in proposal] == [(110, 121), (170, 118)]
    assert all(s["saturated"] and s["level"] >= 10 for s in proposal)
    assert len(starbench.propose_halo_stars(starbench.Image(samples), most=1)) == 1
    # The stars without their halos: none worth removing.
    assert starbench.propose_halo_stars(starbench.Image((samples - halos).astype(np.float32))) == []
    with pytest.raises(ValueError, match="most must be from 1 to 16"):
        starbench.propose_halo_stars(starbench.Image(samples), most=0)


def test_cli_removes_several_halos_and_says_what_it_found_per_star(tmp_path):
    program = os.environ.get("STARBENCH_TEST_CLI")
    if not program:
        pytest.skip("STARBENCH_TEST_CLI is not set (run the tests through ctest)")
    samples, _ = two_halo_frame()
    starbench.save_image(starbench.Image(samples), tmp_path / "in.fits")
    result = subprocess.run([program, "apply", "halo_removal", str(tmp_path / "in.fits"),
                             str(tmp_path / "out.fits"), "--x", "110.3", "--y", "120.6",
                             "--more-stars", "170.4, 118.2", "--reach", "200"],
                            capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stderr
    assert result.stdout == ""
    # What each star gave, as messages and cautions on the error stream.
    assert "Halo Removal, star 1 at 110.3, 120.6: " in result.stderr
    assert "Halo Removal, star 2 at 170.4, 118.2: " in result.stderr
    assert "starbench-cli: warning: Halo Removal, star 2 at 170.4, 118.2: the reach" in \
        result.stderr
    expected = starbench.Image(samples.copy())
    with warnings.catch_warnings():
        warnings.simplefilter("ignore", UserWarning)
        starbench.halo_removal(expected, x=110.3, y=120.6, more_stars="170.4, 118.2", reach=200)
    np.testing.assert_array_equal(starbench.load_image(tmp_path / "out.fits").samples,
                                  expected.samples)


def test_document_apply_warns_as_apply_does():
    # Halo Removal with a reach beyond the frame (the edge, and no sky to fit), the check of
    # Gradient Removal's background model (also when the model is kept), and a result of Pixel
    # Math outside 0 to 1: the same UserWarnings from Document.apply as from starbench.apply.
    halo, _, _ = halo_frame()
    nebula = filled_nebula()
    cases = [(halo, "halo_removal", {"x": 100.3, "y": 90.8, "reach": 5000}, 2),
             (nebula, "gradient_removal", {}, 1),
             (make_image(), "pixel_math", {"expression": "v * 2 - 0.75"}, 1)]
    for samples, identifier, parameters, count in cases:
        _, expected = warned_by(
            lambda: starbench.apply(starbench.Image(samples.copy()), identifier, **parameters))
        assert len(expected) >= count, (identifier, expected)
        document = starbench.Document(samples.copy())
        _, given = warned_by(lambda: document.apply(identifier, **parameters))
        assert given == expected, identifier
    document = starbench.Document(nebula.copy())
    model, given = warned_by(lambda: document.apply("gradient_removal",
                                                     keep_model="separate_image"))
    assert isinstance(model, starbench.Image)
    assert len(given) == 1 and "may hold light of an object" in given[0]


# --- Point lists, texts and linearity --------------------------------------------------------

def test_processes_say_whether_a_linear_image_stays_linear():
    expected = {"adaptive_histogram_equalisation": True, "annotate": False,
                "arcsinh_stretch": False, "auto_stretch": False,
                "balanced_stretch": False, "brightness_selection": False,
                "colour_balance": True, "convert_to_srgb": False, "convolution": True,
                "crop": True, "curves": False,
                "dark_structure_enhancement": False, "detail_preserving_stretch": False,
                "dynamic_range_compression": False, "faint_stars": True,
                "generalised_hyperbolic_stretch": False,
                "gradient_removal": True, "green_cast_removal": True, "halo_removal": True,
                "invert": False,
                "masked_stretch": False, "midtone_stretch": False, "morphological_filter": False,
                "multiscale_detail": True, "neutral_background": True, "pixel_math": False, "resample": True,
                "rotate": True, "saturation": True, "star_selection": False,
                "star_stretch": False, "statistical_stretch": False}
    for identifier, linear in expected.items():
        assert starbench.process(identifier).keeps_linearity is linear
    # Faint Stars keeps linearity only at Amount 1 with Image, the adaptive histogram
    # equalisation only with the neutral Contrast Limit 1 or Amount 0.
    assert starbench.process("faint_stars").linearity_depends_on_settings
    assert starbench.process("adaptive_histogram_equalisation").linearity_depends_on_settings
    # Convolution keeps linearity except with Absolute and Rescaled: its docstring does not say
    # that a linear image stays linear without that exception.
    assert starbench.process("convolution").linearity_depends_on_settings
    assert not starbench.process("crop").linearity_depends_on_settings
    flat = " ".join(starbench.convolution.__doc__.split())
    assert "A linear image stays linear, except with the settings named above" in flat
    assert "A linear image stays linear." not in flat


def test_processes_say_whether_they_are_pointwise():
    pointwise = {
        "curves",
        "midtone_stretch",
        "star_stretch",
        "arcsinh_stretch",
        "generalised_hyperbolic_stretch",
        "colour_balance",
        "green_cast_removal",
        "saturation",
        "colour_ranges",
        "invert",
        # Pointwise while the expression uses no position, size, statistics or other image.
        "pixel_math",
    }
    for declaration in PROCESSES:
        assert declaration.pointwise is (declaration.identifier in pointwise)
        if declaration.pointwise:
            assert declaration.keeps_size and not declaration.makes_selection


# --- Selections -----------------------------------------------------------------------------

SELECTIONS = ["brightness_selection", "star_selection"]


def test_processes_say_whether_they_make_a_selection():
    for declaration in PROCESSES:
        assert isinstance(declaration.makes_selection, bool)
        assert declaration.makes_selection is (declaration.identifier in SELECTIONS)
        if declaration.makes_selection:
            assert declaration.keeps_size
            assert "one channel of weights" in getattr(starbench, declaration.identifier).__doc__


@pytest.mark.parametrize("identifier", SELECTIONS)
@pytest.mark.parametrize("channels", [1, 3])
def test_selection_processes_give_one_channel_of_weights(identifier, channels):
    # A sky of 0.1 with noise of 0.01 and one star: a Gaussian of FWHM 3 pixels with its peak
    # 50 noise widths above the sky.
    rng = np.random.default_rng(3)
    samples = 0.1 + 0.01 * rng.standard_normal((channels, 40, 56))
    yy, xx = np.mgrid[0:40, 0:56]
    samples += 0.5 * np.exp(-((xx - 20.3) ** 2 + (yy - 17.6) ** 2) / (2 * 1.274 ** 2))
    image = starbench.Image(samples.astype(np.float32))
    starbench.apply(image, identifier)
    assert image.samples.shape == (1, 40, 56)
    assert image.samples.dtype == np.float32
    assert np.all(np.isfinite(image.samples))
    assert image.samples.min() >= 0.0 and image.samples.max() <= 1.0
    if identifier == "star_selection":
        assert image.samples[0, 18, 20] == 1.0
        assert image.samples[0, 2, 50] == 0.0

    # The generated function gives the same.
    other = starbench.Image(samples.astype(np.float32))
    getattr(starbench, identifier)(other)
    assert np.array_equal(other.samples, image.samples)


@pytest.mark.parametrize("points", [
    [(0.1, 0.0), (0.9, 1.0)],
    ((0.1, 0), (0.9, 1)),
    [[0.1, 0.0], [0.9, 1.0]],
    np.array([[0.1, 0.0], [0.9, 1.0]]),
    [(np.float64(0.1), np.int64(0)), (0.9, np.float64(1))],
])
def test_curves_takes_points_as_any_sequence_of_pairs(points):
    samples = make_image()
    image = starbench.Image(samples)
    starbench.curves(image, points=points)
    # Two points: the straight line between them, level outside.
    v = samples.astype(np.float64)
    expected = np.clip((v - 0.1) / 0.8, 0.0, 1.0).astype(np.float32)
    np.testing.assert_allclose(image.samples, expected, rtol=0, atol=1e-6)


def test_curves_in_the_colour_mode_keeps_the_ratios_of_the_channels():
    samples = make_image() * np.float32(0.5)
    image = starbench.Image(samples)
    starbench.curves(image, points=[(0, 0), (0.2, 0.3), (1, 1)], acts_on="luminance")
    weights = np.array([0.2126, 0.7152, 0.0722])[:, None, None]
    before = (samples.astype(np.float64) * weights).sum(axis=0)
    after = (image.samples.astype(np.float64) * weights).sum(axis=0)
    assert np.all(after >= before - 1e-6)
    np.testing.assert_allclose(image.samples[0] / image.samples[1], samples[0] / samples[1],
                               rtol=1e-5)


def test_curves_offers_the_rounded_curve_of_akima():
    # Akima is the default: a call without the shape takes it.
    assert starbench.process("curves").parameter("interpolation").default == "akima"
    samples = np.array([[0.125, 0.375, 0.625, 0.875]], dtype=np.float32)
    points = [(0, 0), (0.25, 0.5), (0.75, 0.5), (1, 1)]
    # Monotone: level between the two level points.
    monotone = starbench.Image(samples)
    starbench.curves(monotone, points=points, interpolation="monotone")
    assert monotone.samples.ravel()[1] == 0.5 and monotone.samples.ravel()[2] == 0.5
    unnamed = starbench.Image(samples)
    starbench.curves(unnamed, points=points)
    np.testing.assert_array_equal(unnamed.samples.ravel(),
                                  np.array([0.3125, 0.546875, 0.453125, 0.6875], np.float32))
    # Akima's slopes 3, 1, 1, 3 (worked out in the engine's tests): the curve swings beyond the
    # level points between them.
    rounded = starbench.Image(samples)
    starbench.curves(rounded, points=points, interpolation="akima")
    np.testing.assert_array_equal(rounded.samples.ravel(),
                                  np.array([0.3125, 0.546875, 0.453125, 0.6875], np.float32))
    with pytest.raises(starbench.ParameterError):
        starbench.curves(rounded, points=points, interpolation="rounded")


def test_curves_offers_the_cubic_spline_and_straight_lines():
    samples = np.array([[0.125, 0.375, 0.625, 0.875]], dtype=np.float32)
    points = [(0, 0), (0.25, 0.5), (0.75, 0.5), (1, 1)]
    # The natural spline's slopes are 2.5, 1, 1, 2.5 (its tridiagonal system solved by hand).
    spline = starbench.Image(samples)
    starbench.curves(spline, points=points, interpolation="spline")
    np.testing.assert_allclose(spline.samples.ravel(), [0.296875, 0.546875, 0.453125, 0.703125],
                               atol=1e-6)
    linear = starbench.Image(samples)
    starbench.curves(linear, points=points, interpolation="linear")
    np.testing.assert_allclose(linear.samples.ravel(), [0.25, 0.5, 0.5, 0.75], atol=1e-6)


def test_curves_acts_on_the_colour_axes_hue_and_saturation():
    colour = np.array([[[0.8]], [[0.4]], [[0.2]]], dtype=np.float32)
    for acts_on in ("lab_a", "lab_b", "hue", "saturation", "relative_chroma"):
        image = starbench.Image(colour.copy())
        starbench.curves(image, points=[(0, 0), (0.5, 0.6), (1, 1)], acts_on=acts_on)
        assert not np.array_equal(image.samples, colour)
        with pytest.raises(starbench.ProcessError, match="three channels"):
            starbench.curves(starbench.Image(np.full((1, 1), 0.5, np.float32)),
                             points=[(0, 0), (0.5, 0.6), (1, 1)], acts_on=acts_on)


def test_curves_applies_several_curves_in_one_call():
    samples = make_image() * np.float32(0.8)
    rgb = [(0, 0), (0.4, 0.55), (1, 1)]
    lightness = [(0, 0), (0.5, 0.45), (1, 1)]
    relative = [(0, 0), (0.2, 0.3), (1, 1)]
    together = starbench.Image(samples)
    starbench.curves(together, points=rgb, points_lightness=lightness,
                     points_relative_chroma=relative)
    # The single curves one after another, in the order of application: RGB, L*, then the
    # relative chroma.
    one_by_one = starbench.Image(samples)
    starbench.curves(one_by_one, points=rgb)
    starbench.curves(one_by_one, points_lightness=lightness)
    starbench.curves(one_by_one, points_relative_chroma=relative)
    np.testing.assert_array_equal(together.samples, one_by_one.samples)
    # The form of one curve with acts_on means that target's list.
    old_form = starbench.Image(samples)
    starbench.curves(old_form, points=lightness, acts_on="lightness")
    new_form = starbench.Image(samples)
    starbench.curves(new_form, points_lightness=lightness)
    np.testing.assert_array_equal(old_form.samples, new_form.samples)
    with pytest.raises(starbench.ParameterError, match="points_lightness"):
        starbench.curves(starbench.Image(samples), points=rgb, acts_on="lightness",
                         points_lightness=lightness)


def test_dynamic_range_compression_keeps_the_median_and_mixes_with_the_amount():
    assert callable(starbench.dynamic_range_compression)
    y, x = np.mgrid[0:96, 0:96]
    core = 0.15 + 0.8 * np.exp(-((x - 48.0) ** 2 + (y - 48.0) ** 2) / (2 * 15.0 ** 2))
    core += 0.01 * np.cos(2 * np.pi * x / 6.0)
    samples = np.stack([core, core * 0.98, core * 0.96]).astype(np.float32)
    image = starbench.Image(samples)
    starbench.dynamic_range_compression(image, layers=5, iterations=1, inverted_iterations=True,
                                        overdrive=0.0, lightness_mask=False,
                                        midtones="automatic", midtones_balance=0.5, amount=1.0,
                                        colour="rgb", preserve_hue=False, threads=2)
    # The automatic midtones balance brings the median of all channels back.
    assert abs(np.median(image.samples) - np.median(samples)) < 1e-5
    assert np.all((image.samples >= 0) & (image.samples <= 1))
    assert not np.array_equal(image.samples, samples)
    # Without the balance the image comes out darker.
    dark = starbench.Image(samples)
    starbench.dynamic_range_compression(dark, layers=5, midtones="none")
    assert dark.samples.mean() < samples.mean() - 0.1
    for colour in ("lightness", "intensity"):
        treated = starbench.Image(samples)
        starbench.dynamic_range_compression(treated, layers=5, colour=colour)
        assert np.all((treated.samples >= 0) & (treated.samples <= 1))
    unchanged = starbench.Image(samples)
    starbench.dynamic_range_compression(unchanged, amount=0)
    np.testing.assert_array_equal(unchanged.samples, samples)
    flat = starbench.Image(np.full((1, 20, 30), 0.4, dtype=np.float32))
    starbench.dynamic_range_compression(flat)
    np.testing.assert_array_equal(flat.samples, 0)
    # The broad ringing correction adds its whole value to the black of a flat image.
    lifted = starbench.Image(np.full((1, 20, 30), 0.4, dtype=np.float32))
    starbench.dynamic_range_compression(lifted, fine_ringing=0.02, broad_ringing=0.25)
    np.testing.assert_array_equal(lifted.samples, np.float32(0.25))
    corrected = starbench.Image(samples)
    starbench.dynamic_range_compression(corrected, layers=5, fine_ringing=0.3, broad_ringing=0.5)
    assert np.all((corrected.samples >= 0) & (corrected.samples <= 1))
    # The median smoothing: wavelets are the default, medians give another result, the median
    # still brought back, and the same with any number of threads.
    wavelets = starbench.Image(samples)
    starbench.dynamic_range_compression(wavelets, layers=5, smoothing="wavelet")
    np.testing.assert_array_equal(wavelets.samples, treated_with(samples, layers=5))
    medians = starbench.Image(samples)
    starbench.dynamic_range_compression(medians, layers=5, smoothing="median", threads=1)
    assert not np.array_equal(medians.samples, wavelets.samples)
    assert abs(np.median(medians.samples) - np.median(samples)) < 1e-5
    again = starbench.Image(samples)
    starbench.dynamic_range_compression(again, layers=5, smoothing="median", threads=3)
    np.testing.assert_array_equal(again.samples, medians.samples)


def treated_with(samples, **settings):
    image = starbench.Image(samples)
    starbench.dynamic_range_compression(image, **settings)
    return image.samples


def test_dark_structure_enhancement_deepens_a_lane_and_brightens_nothing():
    y, x = np.mgrid[0:80, 0:120]
    lane = 1.0 - 0.4 * np.exp(-0.5 * ((y - 40.0) / 2.5) ** 2)
    rng = np.random.default_rng(3)
    plane = 0.5 * lane + rng.normal(0.0, 0.005, lane.shape)
    samples = np.stack([plane, plane * 0.8, plane * 0.6]).astype(np.float32)
    image = starbench.Image(samples)
    starbench.dark_structure_enhancement(image, smallest_scale=4, largest_scale=32, threads=2)
    assert np.all(image.samples <= samples)
    assert np.all(image.samples >= 0)
    # The lane's middle row is darkened by more than a tenth, the colour kept.
    assert image.samples[0, 40].mean() < 0.9 * samples[0, 40].mean()
    np.testing.assert_allclose(image.samples[1] / image.samples[0], samples[1] / samples[0],
                               rtol=1e-5)
    mask = starbench.Image(samples)
    starbench.dark_structure_enhancement(mask, largest_scale=32, result="structure_mask")
    np.testing.assert_allclose(mask.samples[0], 1.0 - image.samples[0] / samples[0], atol=1e-6)
    with pytest.raises(starbench.ParameterError, match="must not be above the largest scale"):
        starbench.dark_structure_enhancement(starbench.Image(samples), smallest_scale=64,
                                             largest_scale=8)


def numpy_convolution(plane, kernel, centre):
    """The convolution of plane with kernel (rows top down) in double, mirrored borders without
    repeating the edge, the kernel's tap centre = (row, column) on the pixel."""
    rows, columns = kernel.shape
    cy, cx = centre
    pad = max(rows, columns)
    padded = np.pad(plane.astype(np.float64), pad, mode="reflect")
    result = np.zeros(plane.shape)
    height, width = plane.shape
    for j in range(rows):
        for i in range(columns):
            # Convolution: the tap (j, i) takes the sample (y + cy - j, x + cx - i).
            y0 = pad + cy - j
            x0 = pad + cx - i
            result += kernel[j, i] * padded[y0:y0 + height, x0:x0 + width]
    return result


def test_convolution_with_a_matrix_matches_numpy():
    samples = make_image(channels=3, seed=41)
    matrix = np.array([[1.0, 2.0, 0.5], [-1.0, 3.0, 0.0], [0.25, 1.0, 2.0]])
    image = starbench.Image(samples.copy())
    starbench.convolution(image, kernel="matrix", matrix="1 2 0.5; -1 3 0; 0.25 1 2",
                          keep_brightness=False)
    for c in range(3):
        expected = numpy_convolution(samples[c], matrix, (1, 1))
        np.testing.assert_allclose(image.samples[c], expected, rtol=1e-6, atol=1e-6)
    # Keep brightness divides by the sum; the absolute value of a high-pass is not negative.
    kept = starbench.Image(samples.copy())
    starbench.convolution(kept, kernel="matrix", matrix="1 2 0.5; -1 3 0; 0.25 1 2")
    np.testing.assert_allclose(kept.samples, image.samples / matrix.sum(), rtol=1e-5, atol=1e-6)
    edges = starbench.Image(samples.copy())
    starbench.apply(edges, "convolution", kernel="matrix", matrix="-1 0 1; -2 0 2; -1 0 1",
                    result="absolute")
    assert edges.samples.min() >= 0 and edges.samples.max() > 0
    # A decimal comma is refused where it stands.
    with pytest.raises(starbench.ParameterError, match="character 4"):
        starbench.convolution(starbench.Image(samples.copy()), kernel="matrix",
                              matrix="1 0,5 1")


def test_convolution_with_a_kernel_given_as_an_image(tmp_path, gpu_devices_under_test):
    samples = make_image(channels=3, seed=43)
    weights = np.array([[1.0, 2.0, 0.5], [0.0, 3.0, 0.0], [0.25, 1.0, 2.0]], dtype=np.float32)
    # The weights as they are, the middle pixel the centre: the matrix with the same numbers.
    image = starbench.Image(samples.copy())
    assert starbench.convolve_with_image(image, starbench.Image(weights[np.newaxis]),
                                         kernel_centre="image_centre", remove_background=False,
                                         keep_brightness=False) is None
    for c in range(3):
        expected = numpy_convolution(samples[c], weights.astype(np.float64), (1, 1))
        np.testing.assert_allclose(image.samples[c], expected, rtol=1e-6, atol=1e-6)
    # An array serves as well, and a view of the samples shows the result.
    again = starbench.Image(samples.copy())
    view = again.samples
    starbench.convolve_with_image(again, weights, kernel_centre="image_centre",
                                  remove_background=False, keep_brightness=False, threads=1)
    assert view.tobytes() == image.samples.tobytes()
    # The image as its own kernel is read before it changes.
    itself = starbench.Image(weights[np.newaxis].copy())
    starbench.convolve_with_image(itself, itself)
    # The defaults are those of the process: the same bits as the command line, on every device.
    star = np.full((9, 11), 0.1, dtype=np.float32)
    star[3:6, 4:8] += np.array([[0.1, 0.4, 0.3, 0.1], [0.3, 1.0, 0.6, 0.1],
                                [0.1, 0.4, 0.2, 0.0]], dtype=np.float32)
    starbench.save_image(starbench.Image(samples), tmp_path / "in.fits")
    starbench.save_image(starbench.Image(star[np.newaxis]), tmp_path / "star.fits")
    run_cli("apply", "convolution", tmp_path / "in.fits", tmp_path / "out.fits",
            "--kernel", "image", "--kernel-image", tmp_path / "star.fits")
    expected = starbench.load_image(tmp_path / "out.fits").samples
    for device in (None, *gpu_devices_under_test):
        blurred = starbench.Image(samples.copy())
        starbench.convolve_with_image(blurred, star, device=device)
        assert blurred.samples.tobytes() == expected.tobytes()


def test_convolution_names_the_function_that_takes_a_kernel_image():
    samples = make_image(channels=3, seed=44)
    image = starbench.Image(samples.copy())
    with pytest.raises(starbench.ProcessError, match="starbench.convolve_with_image"):
        starbench.convolution(image, kernel="image", kernel_image="star")
    help_text = next(p.help for p in starbench.process("convolution").parameters
                     if p.identifier == "kernel_image")
    assert "starbench.convolve_with_image" in help_text
    # What does not fit is refused with the messages of the process, and the image stays.
    with pytest.raises(starbench.ProcessError, match="channels"):
        starbench.convolve_with_image(image, np.ones((2, 3, 3), dtype=np.float32))
    with pytest.raises(starbench.ParameterError, match="kernel_centre"):
        starbench.convolve_with_image(image, np.ones((3, 3), dtype=np.float32),
                                      kernel_centre="corner")
    with pytest.raises(TypeError):
        starbench.convolve_with_image(image, "star.fits")
    assert image.samples.tobytes() == samples.tobytes()
    # A result that counts another way takes the flux calibration out and says so.
    image.keywords = [starbench.Keyword("PHOTZP", 21.0, "made up")]
    with pytest.warns(UserWarning, match="flux calibration"):
        starbench.convolve_with_image(image, make_image(channels=1, height=5, width=5),
                                      result="absolute")
    assert image.keywords == []


def test_convolution_with_shape_2_is_gaussian_blur():
    samples = make_image(channels=3, seed=42)
    blurred = starbench.Image(samples.copy())
    starbench.gaussian_blur(blurred, radius=2.5)
    convolved = starbench.Image(samples.copy())
    starbench.convolution(convolved, radius=2.5, shape=2.0, aspect_ratio=1.0)
    assert np.array_equal(convolved.samples, blurred.samples)


@pytest.mark.parametrize("points,message", [
    ([(0, 0)], "the list has 1 point; it needs at least 2 points"),
    ([(0, 0), (0, 1), (1, 1)], "point 2 (x = 0) must lie to the right of point 1 (x = 0)"),
    ([(0, 0), (2, 1)], "point 2: x = 2 is outside the allowed range 0 to 1"),
    ([(0, 0), (1, float("nan"))], "point 2: y must be a finite number"),
    ([(0, 0, 0), (1, 1)], "point 1 is (0, 0, 0), not a pair of numbers (x, y)"),
    ([(True, 0), (1, 1)], "point 1 is (True, 0), not a pair of numbers (x, y)"),
    ([(0, 0), ("1", 1)], "point 2 is ('1', 1), not a pair of numbers (x, y)"),
    ([(0, 0)] * 17, "the list has 17 points; at most 16 points are allowed"),
    ("0,0; 1,1", "expects a sequence of (x, y) pairs of numbers"),
    (5, "expects a sequence of (x, y) pairs of numbers"),
    (None, "expects a sequence of (x, y) pairs of numbers"),
])
def test_curves_point_errors(points, message):
    samples = make_image()
    image = starbench.Image(samples)
    view = image.samples
    with pytest.raises(starbench.ParameterError, match=re.escape(message)) as error:
        starbench.curves(image, points=points)
    assert error.value.parameter == "points"
    check_untouched(image, samples, view)


@pytest.mark.parametrize("text,formula", [
    ("v", lambda v, r, g, b, x, y: v),
    ("max(0, v - 0.01) * 1.2", lambda v, r, g, b, x, y: np.maximum(0, v - 0.01) * 1.2),
    ("if(r > 0.1, r, (r + g + b) / 3)",
     lambda v, r, g, b, x, y: np.where(r > 0.1, r, (r + g + b) / 3)),
    ("x + 100 * y", lambda v, r, g, b, x, y: x + 100 * y),
    ("asinh(50 * v) / asinh(50)", lambda v, r, g, b, x, y: np.arcsinh(50 * v) / np.arcsinh(50)),
    ("v ^ 2 - sqrt(v) * 0.5", lambda v, r, g, b, x, y: v ** 2 - np.sqrt(v) * 0.5),
    ("clamp(v * 4, 0.2, 0.9)", lambda v, r, g, b, x, y: np.clip(v * 4, 0.2, 0.9)),
])
def test_pixel_math_matches_numpy(text, formula):
    samples = make_image()
    image = starbench.Image(samples)
    s = samples.astype(np.float64)
    channels, height, width = s.shape
    y, x = np.mgrid[0:height, 0:width].astype(np.float64)
    expected = np.stack([formula(s[c], s[0], s[1], s[2], x, y) for c in range(channels)])
    # A result outside 0 to 1 comes with a warning, one within it without (warnings are errors
    # in these tests).
    if np.any((expected.astype(np.float32) < 0) | (expected.astype(np.float32) > 1)):
        with pytest.warns(UserWarning, match="Pixel Math: the expression gave samples outside 0 "
                                             "to 1"):
            starbench.pixel_math(image, expression=text)
    else:
        starbench.pixel_math(image, expression=text)
    np.testing.assert_allclose(image.samples, expected.astype(np.float32), rtol=1e-6, atol=1e-7)


def test_pixel_math_uses_the_statistics_of_each_channel():
    samples = make_image()
    samples[1, 3, 4] = np.nan
    image = starbench.Image(samples)
    with pytest.warns(UserWarning, match="above 1"):
        starbench.pixel_math(image,
                             expression="v / highest(v) - median(v) + by_channel(1, 2, 3)")
    s = samples.astype(np.float64)
    for c in range(3):
        expected = s[c] / np.nanmax(s[c]) - np.nanmedian(s[c]) + (c + 1)
        np.testing.assert_allclose(image.samples[c], expected.astype(np.float32), rtol=1e-6)
    assert np.isnan(image.samples[1, 3, 4])


def test_pixel_math_errors():
    samples = make_image()
    image = starbench.Image(samples)
    view = image.samples
    with pytest.raises(starbench.ParameterError,
                       match=re.escape("The expression has a mistake at character 3: a single "
                                       "'=' is not an operator; write == to compare.")):
        starbench.pixel_math(image, expression="v = 1")
    with pytest.raises(starbench.ParameterError, match="expects a str"):
        starbench.pixel_math(image, expression=1.5)
    with pytest.raises(starbench.ParameterError, match="the text is too long"):
        starbench.pixel_math(image, expression="v" * 4001)
    with pytest.raises(starbench.ParameterError, match="control character"):
        starbench.pixel_math(image, expression="v\x00")
    # Text other than ASCII: positions count characters.
    with pytest.raises(starbench.ParameterError, match="at character 3: the character '−'"):
        starbench.pixel_math(image, expression="v − 1")
    check_untouched(image, samples, view)

    mono = make_image(channels=1)
    mono_image = starbench.Image(mono)
    with pytest.raises(starbench.ProcessError,
                       match=re.escape("at character 5, g needs a colour image with 3 channels, "
                                       "but this image has 1 channel")):
        starbench.pixel_math(mono_image, expression="v + g")
    np.testing.assert_array_equal(mono_image.samples, mono)


def test_pixel_math_says_what_its_result_holds_outside_0_to_1():
    samples = np.full((1, 4, 5), 0.25, dtype=np.float32)
    samples[0, 1, 2] = 0.75
    samples[0, 2, 3] = np.nan
    for run in (lambda image, text: starbench.pixel_math(image, expression=text),
                lambda image, text: starbench.apply(image, "pixel_math", expression=text)):
        image = starbench.Image(samples.copy())
        with pytest.warns(UserWarning) as caught:
            run(image, "v * 2 - 0.75 + 0 / (v - 0.75)")
        texts = [str(warning.message) for warning in caught]
        assert len(texts) == 2
        # 0.25 * 2 - 0.75 is below 0 in 18 samples; 0.75 gives 0 / 0, which the expression made;
        # the NaN of the input is its own.
        assert texts[0].startswith("Pixel Math: the expression gave samples outside 0 to 1, "
                                   "counted over the whole image before any selection or mask: "
                                   "18 samples below 0 (the lowest -0.25).")
        assert "clamp(..., 0, 1)" in texts[0]
        assert texts[1].startswith("Pixel Math: the expression gave 1 sample without a value "
                                   "where the samples it names had values")
        # The result is kept as it is.
        assert image.samples[0, 0, 0] == np.float32(-0.25)
        assert np.isnan(image.samples[0, 1, 2]) and np.isnan(image.samples[0, 2, 3])
    # Raised as an error, the warning leaves the result in the image.
    image = starbench.Image(samples.copy())
    with pytest.raises(UserWarning, match=r"1 sample above 1 \(the highest 3\)"):
        starbench.pixel_math(image, expression="if(v > 0.5, 3, v)")
    assert image.samples[0, 1, 2] == np.float32(3.0)
    # Within 0 to 1: no warning.
    starbench.pixel_math(starbench.Image(samples.copy()), expression="clamp(v * 2, 0, 1)")


LUMINANCE_WEIGHTS = (0.2126, 0.7152, 0.0722)


def colourful_image(seed):
    """Random pixels from -0.2 to 1.2 in every channel, so that all hues and some values outside
    0 to 1 occur."""
    rng = np.random.default_rng(seed)
    return (rng.random((3, 41, 59)) * 1.4 - 0.2).astype(np.float32)


def luminance_of(samples):
    r, g, b = samples.astype(np.float64)
    return LUMINANCE_WEIGHTS[0] * r + LUMINANCE_WEIGHTS[1] * g + LUMINANCE_WEIGHTS[2] * b


@pytest.mark.parametrize("amount", [0.0, 0.6, 1.8, 4.0])
def test_saturation_matches_the_formula(amount):
    samples = colourful_image(7)
    image = starbench.Image(samples)
    starbench.saturation(image, amount=amount, shadow_limit=0.0, shadow_fade=0.0,
                         protect_highlights=False, keep_in_range=False)
    # Every pixel brighter than black: Y + k (c - Y) with k = 1 + (amount - 1), in double
    # precision, rounded once; the others stay as they are.
    y = luminance_of(samples)
    k = 1.0 + (amount - 1.0) * 1.0
    expected = (y + k * (samples.astype(np.float64) - y)).astype(np.float32)
    expected = np.where(y > 0.0, expected, samples)
    np.testing.assert_array_equal(image.samples, expected)
    # The luminance stays within the rounding of the results.
    changed = y > 0.0
    largest = np.abs(image.samples.astype(np.float64)).max(axis=0)
    assert np.all(np.abs(luminance_of(image.samples) - y)[changed]
                  <= 2.0 ** -24 * largest[changed] + 1e-15)


def test_saturation_changes_only_the_chosen_hues():
    # A strong red, a pale red and the opposite hue, cyan (one pixel per column).
    samples = np.array([[0.7, 0.7, 0.3], [0.35, 0.5, 0.6], [0.35, 0.5, 0.6]],
                       dtype=np.float32).reshape(3, 1, 3)
    image = starbench.Image(samples)
    starbench.saturation(image, amount=2.0, hue_centre=0.0, hue_width=90.0, shadow_limit=0.0,
                         shadow_fade=0.0, keep_in_range=False)
    result = image.samples[:, 0, :]
    assert not np.array_equal(result[:, 0], samples[:, 0, 0])
    assert not np.array_equal(result[:, 1], samples[:, 0, 1])
    np.testing.assert_array_equal(result[:, 2], samples[:, 0, 2])


@pytest.mark.parametrize("reference", ["average", "maximum"])
@pytest.mark.parametrize("keep", ["off", "shift", "scale"])
@pytest.mark.parametrize("amount", [0.0, 0.4, 1.0])
def test_green_cast_removal_matches_the_formula(reference, keep, amount):
    samples = colourful_image(8)
    image = starbench.Image(samples)
    starbench.green_cast_removal(image, amount=amount, reference=reference, keep_luminance=keep)

    r, g, b = samples.astype(np.float64)
    m = (r + b) * 0.5 if reference == "average" else np.maximum(r, b)
    excess = g - m
    d = amount * excess
    changed = (excess > 0.0) & (d != 0.0)
    lowered = g - d
    out = np.stack([r, lowered, b])
    shift = LUMINANCE_WEIGHTS[1] * d
    shifted = np.stack([r + shift, lowered + shift, b + shift])
    if keep == "shift":
        out = shifted
    elif keep == "scale":
        before = luminance_of(samples)
        after = luminance_of(np.stack([r, lowered, b]))
        with np.errstate(divide="ignore", invalid="ignore"):
            scaled = np.stack([r, lowered, b]) * (before / after)
        out = np.where(after > 0.0, scaled, shifted)
    expected = np.where(changed, out.astype(np.float32), samples)
    np.testing.assert_array_equal(image.samples, expected)
    # No pixel ends with more green than its reference beyond the rounding of the result.
    if amount == 1.0 and keep == "off":
        assert np.all(image.samples[1].astype(np.float64)[changed]
                      <= m[changed] + 2.0 ** -23 * np.abs(m[changed]) + 1e-30)


@pytest.mark.parametrize("colour", ["red", "green", "blue"])
@pytest.mark.parametrize("method", ["additive_mask", "maximum_mask"])
def test_scnr_masks_match_the_formula(colour, method):
    # The colour c times (1 - amount) (1 - w) plus w c, with the mask w from the other two (in
    # the order of the image) limited to 0 to 1, and the luminance given back as grey by the
    # weight of the removed colour.
    samples = colourful_image(9)
    image = starbench.Image(samples)
    starbench.green_cast_removal(image, colour=colour, amount=0.6, reference=method,
                                 preserve_lightness=True, keep_luminance="shift")

    c = {"red": 0, "green": 1, "blue": 2}[colour]
    first, second = [i for i in range(3) if i != c]
    values = samples.astype(np.float64)
    a, b, v = values[first], values[second], values[c]
    mask = np.clip(a + b if method == "additive_mask" else np.maximum(a, b), 0.0, 1.0)
    lowered = v * (1.0 - 0.6) * (1.0 - mask) + mask * v
    shift = LUMINANCE_WEIGHTS[c] * (v - lowered)
    out = values.copy()
    out[c] = lowered
    expected = np.where(lowered != v, (out + shift).astype(np.float32), samples)
    np.testing.assert_array_equal(image.samples, expected)


# --- Invert -----------------------------------------------------------------------------------

@pytest.mark.parametrize("channels", [1, 3, 4])
def test_invert_matches_the_formula(channels):
    # 1 - v in double precision, rounded once, for every channel; nothing is clipped, NaN stays
    # and infinities turn their sign.
    rng = np.random.default_rng(5)
    samples = rng.uniform(-0.5, 1.5, size=(channels, 9, 11)).astype(np.float32)
    samples[0, 0, :4] = [np.nan, np.inf, -np.inf, 1.0]
    image = starbench.Image(samples)
    assert starbench.invert(image) is None
    with np.errstate(invalid="ignore"):
        expected = (1.0 - samples.astype(np.float64)).astype(np.float32)
    np.testing.assert_array_equal(image.samples, expected)
    assert np.isnan(image.samples[0, 0, 0])
    assert image.samples[0, 0, 1] == -np.inf and image.samples[0, 0, 2] == np.inf
    assert image.samples[0, 0, 3] == 0.0


def test_invert_twice_gives_back_the_values_from_one_half_to_one():
    # 1 - v is a float there, so the second inversion undoes the first bit for bit.
    samples = np.linspace(0.5, 1.0, 4097, dtype=np.float32).reshape(1, 17, 241)
    image = starbench.Image(samples)
    starbench.invert(image)
    starbench.invert(image)
    np.testing.assert_array_equal(image.samples, samples)
    assert not starbench.process("invert").parameters


# --- Statistical Stretch: what its black points clip --------------------------------------------

def clipping_reference(samples, mode, clipping):
    """The black points of statistical_stretch and what each clips, counted with numpy: the sky
    is the median of the finite samples above 0, the noise width 1.4826 times its distance to the
    median of those at or below it, the black point that many widths below the sky but not below
    the darkest sample; clipped are the finite samples above 0 at or below it."""
    def sky(values):
        values = values[np.isfinite(values) & (values > 0)].astype(np.float64)
        median = np.median(values)
        width = 1.4826 * (median - np.median(values[values <= median]))
        black = max(values.min(), median - clipping * width) if width > 0 else 0.0
        return black, values

    def point(subject, black, planes):
        counted = sum(int(np.count_nonzero(np.isfinite(p) & (p > 0))) for p in planes)
        clipped = sum(int(np.count_nonzero(np.isfinite(p) & (p > 0) & (p <= black)))
                      for p in planes)
        return subject, clipped, counted

    channels = samples.shape[0]
    if mode == "each" and channels > 1:
        names = ["red", "green", "blue"] if channels == 3 else [
            f"channel {c + 1}" for c in range(channels)]
        return [point(names[c], sky(samples[c])[0], [samples[c]]) for c in range(channels)]
    black = min(sky(samples[c])[0] for c in range(channels))
    points = [point("image" if channels == 1 else "linked", black, list(samples))]
    if mode == "luminance" and channels >= 3:
        rgb = samples[:3].astype(np.float64)
        luminance = (0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]).astype(np.float32)
        points.append(point("luminance", sky(luminance)[0], [luminance]))
    return points


@pytest.mark.parametrize("channels", [1, 3, 4])
@pytest.mark.parametrize("mode", ["each", "linked", "luminance"])
@pytest.mark.parametrize("clipping", [0.5, 2.0, 5.0])
def test_statistical_stretch_clipping_counts_what_the_black_points_clip(channels, mode,
                                                                        clipping):
    samples = make_image(channels=channels, height=41, width=59, seed=channels)
    samples[:, :, :3] = 0.0
    samples[0, 4, 4] = np.nan
    samples[-1, 6, 6] = -0.2
    image = starbench.Image(samples)
    points = starbench.statistical_stretch_clipping(image, shadow_clipping=clipping,
                                                    channels=mode)
    expected = clipping_reference(samples, mode, clipping)
    assert [(p["subject"], p["clipped"], p["counted"]) for p in points] == expected
    for point in points:
        assert point["share"] == point["clipped"] / point["counted"]
        assert point["black_point"] >= 0.0
    # The image stays as it was.
    np.testing.assert_array_equal(image.samples, samples)


def test_statistical_stretch_clipping_takes_the_defaults_and_refuses_as_the_process():
    samples = make_image(channels=1)
    defaults = starbench.statistical_stretch_clipping(starbench.Image(samples))
    assert defaults == starbench.statistical_stretch_clipping(starbench.Image(samples),
                                                              shadow_clipping=5.0)
    assert starbench.process("statistical_stretch").parameters[1].default == 5.0
    with pytest.raises(starbench.ParameterError):
        starbench.statistical_stretch_clipping(starbench.Image(samples), shadow_clipping=20.0)
    with pytest.raises(starbench.ParameterError):
        starbench.statistical_stretch_clipping(starbench.Image(samples), strength=1.0)
    with pytest.raises(starbench.ProcessError, match="no sample above 0"):
        starbench.statistical_stretch_clipping(starbench.Image(np.zeros((1, 8, 8), np.float32)))


def test_the_command_line_reports_what_the_black_points_clip(tmp_path):
    cli = os.environ.get("STARBENCH_TEST_CLI")
    if not cli:
        pytest.skip("STARBENCH_TEST_CLI is not set (run the tests through ctest)")
    samples = make_image(channels=3)
    source = tmp_path / "source.fits"
    starbench.save_image(starbench.Image(samples), source)
    result = subprocess.run([cli, "apply", "statistical_stretch", str(source),
                             str(tmp_path / "result.fits")],
                            capture_output=True, text=True, check=False)
    assert result.returncode == 0, result.stderr
    for subject, clipped, counted in clipping_reference(samples, "each", 5.0):
        assert f"the {subject} channel: sky " in result.stderr
        if clipped == 0:
            assert "the black point clips nothing." in result.stderr
        else:
            assert (f"the black point clips {clipped} of the {counted} samples above 0 ("
                    in result.stderr)


def test_display_stretch_settings_are_settings_of_auto_stretch():
    # The defaults of the app's automatic display stretch, and its stronger settings.
    assert starbench.display_stretch_settings() == {
        "background_target": 0.25, "shadow_clipping": 2.8, "link_channels": True}
    strong = starbench.display_stretch_settings(strong=True)
    assert strong == {"background_target": 0.4, "shadow_clipping": 2.0, "link_channels": True}
    # They are parameters of auto_stretch, which gives the picture a window shows with them.
    image = starbench.Image(make_image(channels=1))
    starbench.apply(image, "auto_stretch", **strong)
    assert abs(float(np.median(np.asarray(image.samples))) - 0.4) < 0.02
    # The display stretch itself is no process.
    with pytest.raises(KeyError):
        starbench.process("display_stretch")
    assert "display_stretch" not in [each.identifier for each in starbench.processes()]


def test_detail_preserving_stretch_settings_are_what_the_process_reports(tmp_path):
    samples = make_image(channels=3)
    image = starbench.Image(samples)
    settings = starbench.detail_preserving_stretch_settings(image, background_target=0.2)
    # The image stays as it was.
    np.testing.assert_array_equal(image.samples, samples)
    assert len(settings["offsets"]) == 3
    assert min(settings["offsets"]) == 0.0
    assert 0.0 <= settings["black_point"] < settings["sky"] < 1.0
    assert 0.0 < settings["midtone"] < 0.5
    assert settings["knee"] > 0.0
    assert settings["unchanged"] is False
    assert any("black point" in note for note in settings["notes"])
    # The defaults, and the parameters checked as the process checks them.
    assert settings != starbench.detail_preserving_stretch_settings(image)
    with pytest.raises(starbench.ParameterError):
        starbench.detail_preserving_stretch_settings(image, highlight_protection=2.0)
    with pytest.raises(starbench.ParameterError):
        starbench.detail_preserving_stretch_settings(image, strength=1.0)
    with pytest.raises(starbench.ProcessError, match="no sample above 0"):
        starbench.detail_preserving_stretch_settings(
            starbench.Image(np.zeros((1, 8, 8), np.float32)))
    # The process brings the sky (the median of the brightness) to the target.
    starbench.detail_preserving_stretch(image, background_target=0.2)
    result = np.asarray(image.samples)
    luminance = 0.2126 * result[0] + 0.7152 * result[1] + 0.0722 * result[2]
    assert abs(float(np.median(luminance)) - 0.2) < 0.01
    # The command line says what it measured.
    cli = os.environ.get("STARBENCH_TEST_CLI")
    if not cli:
        pytest.skip("STARBENCH_TEST_CLI is not set (run the tests through ctest)")
    source = tmp_path / "source.fits"
    starbench.save_image(starbench.Image(samples), source)
    run = subprocess.run([cli, "apply", "detail_preserving_stretch", str(source),
                          str(tmp_path / "result.fits"), "--background-target", "0.2"],
                         capture_output=True, text=True, check=False)
    assert run.returncode == 0, run.stderr
    for note in settings["notes"]:
        assert note in run.stderr
