# SPDX-License-Identifier: GPL-3.0-or-later

"""Processes: their declarations, applying them by identifier, and the function of each process.

The function of each process is generated here from its declaration: its signature (the image,
then the parameters as keyword-only arguments with their defaults, then the execution options)
and its docstring. Nothing in this module knows about a particular process; a process added to
the engine appears in Python without any code here.
"""

import collections.abc
import inspect
import operator
import textwrap

from . import _engine

#: The keyword arguments every process takes besides its parameters. No parameter of any process
#: may have one of these names, nor the name "image" (the tests check the declarations).
EXECUTION_OPTIONS = ("device", "threads", "progress", "max_tile_pixels", "gpu_accuracy")

_DECLARATIONS = tuple(_engine.process_declarations())
_BY_IDENTIFIER = {declaration.identifier: declaration for declaration in _DECLARATIONS}

#: The annotation of a parameter of each type in the signatures of the functions.
_ANNOTATIONS = {
    "boolean": bool, "integer": int, "real": float, "choice": str,
    "point_list": collections.abc.Sequence[tuple[float, float]], "text": str,
}
_TYPE_NAMES = {"boolean": "bool", "integer": "int", "real": "float", "choice": "str",
               "point_list": "sequence of (x, y)", "text": "str"}

_WIDTH = 76


def processes():
    """The declarations of all processes, as a tuple of ProcessDeclaration.

    The order is that of the engine's process list. Each process also has a function of the
    same name in the package, such as starbench.midtone_stretch.
    """
    return _DECLARATIONS


def process(identifier):
    """The ProcessDeclaration of the process with the given identifier.

    Raises KeyError if there is no such process.
    """
    try:
        return _BY_IDENTIFIER[identifier]
    except (KeyError, TypeError):
        raise KeyError(
            f"no process {identifier!r}; starbench.processes() lists them") from None


def _whole_number(name, value):
    if isinstance(value, bool) or not hasattr(type(value), "__index__"):
        raise TypeError(f"{name} must be an int, not {type(value).__qualname__}")
    number = operator.index(value)
    if not -(2**63) <= number < 2**63:
        raise ValueError(f"{name} is out of range: {number}")
    return number


def apply(image, process, /, *, device=None, threads=0, progress=None, max_tile_pixels=0,
          gpu_accuracy="reference", **parameters):
    """Applies a process to an image, in place, and returns None.

    process is the identifier of the process, such as "midtone_stretch", or its
    ProcessDeclaration. The parameters are given as keyword arguments; those not given keep
    their defaults. starbench.apply(image, "midtone_stretch", midtone=0.2) does the same as
    starbench.midtone_stretch(image, midtone=0.2).

    Execution options:
        device: a GpuDevice to run the process on, if the process has a GPU implementation
            (ProcessDeclaration.gpu_tolerance is not None); None runs it on the CPU. A process
            without a GPU implementation runs on the CPU in either case. A failure of the device
            raises GpuError; the process is not run on the CPU instead. Only where the device
            runs out of memory does the CPU compute the result, with a UserWarning.
        threads: the number of CPU threads to use; 0 uses one per processor core. The result
            does not depend on it.
        progress: None or a callable that receives the fraction done, a float from 0 to 1: 0
            before the process starts, values in between at most every 0.1 seconds, and 1 once
            the image holds the result. It is called on the calling thread. An exception raised
            by it stops the process, leaves the image as it was and is raised to the caller (an
            exception at 1 is raised as well, but the image then holds the result).
        max_tile_pixels: on a GPU device, the largest number of pixels processed at once; 0
            chooses it from the device's memory.
        gpu_accuracy: on a GPU device, "reference" (the default) gives the result described
            by gpu_tolerance; "fast" runs the fast variant of a process that has one
            (ProcessDeclaration.fast_gpu_tolerance is not None), in 32-bit floating point
            within that tolerance of the CPU's result, as Starbench's previews do. A process
            without a fast variant runs with the reference either way.

    The image is changed only when the process completes: a process that raises an exception,
    such as KeyboardInterrupt on Ctrl-C, leaves it exactly as it was. A background model of
    gradient_removal that may hold light of an object, and each caution of halo_removal, comes
    as a UserWarning once the image holds the result (an error raised from it under a warnings
    filter "error" leaves the result in the image); so do the samples outside 0 to 1 that a
    bridge limited before its tool saw them (rc_astro_*, starnet_star_removal,
    deepsnr_noise_reduction) and those that the expression of pixel_math gave, with their counts.

    Raises KeyError for an unknown process, ParameterError for an unknown parameter or a value
    that is not allowed, ProcessError if the process fails and GpuError if the device fails.
    """
    if isinstance(process, _engine.ProcessDeclaration):
        identifier = process.identifier
    elif isinstance(process, str):
        identifier = process
    else:
        raise TypeError("process must be the identifier of a process (a str) or a "
                        f"ProcessDeclaration, not {type(process).__qualname__}")
    _engine.apply(image, identifier, parameters, device, _whole_number("threads", threads),
                  progress, _whole_number("max_tile_pixels", max_tile_pixels), gpu_accuracy)


# --- Generated functions ---------------------------------------------------------------------

def _paragraphs(text, indent=""):
    """Text whose paragraphs are separated by an empty line, wrapped and indented; words with a
    hyphen ("dual-band", "H-alpha") stay whole."""
    return "\n\n".join(
        textwrap.fill(" ".join(paragraph.split()), _WIDTH, initial_indent=indent,
                      subsequent_indent=indent, break_on_hyphens=False)
        for paragraph in text.split("\n\n") if paragraph.strip())


def _parameter_text(parameter):
    lines = [f"{parameter.identifier} : {_TYPE_NAMES[parameter.type]}, "
             f"default {parameter.default!r}"]
    text = f"{parameter.label}. {parameter.help}"
    if parameter.type in ("integer", "real"):
        unit = f" {parameter.unit}" if parameter.unit else ""
        if parameter.minimum_positive:
            text += (f" Allowed: 0 or a real number from {parameter.minimum_positive!r}{unit}"
                     f" to {parameter.maximum!r}{unit}.")
        else:
            text += f" Allowed: {parameter.minimum!r} to {parameter.maximum!r}{unit}."
    elif parameter.type == "point_list":
        text += (f" Allowed: {parameter.minimum_count} to {parameter.maximum_count} points (x, y),"
                 f" x from {parameter.x_range[0]!r} to {parameter.x_range[1]!r} and increasing"
                 f" from point to point, y from {parameter.y_range[0]!r} to"
                 f" {parameter.y_range[1]!r}.")
    elif parameter.type == "text":
        text += f" At most {parameter.maximum_length} bytes of UTF-8."
    if parameter.examples:
        text += " " + " ".join(f"Example: {example!r}." for example in parameter.examples)
    if parameter.group:
        text += f" Group: {parameter.group}."
    if parameter.advanced:
        text += " Advanced: most users can leave it at its default."
    lines.append(_paragraphs(text, "    "))
    if parameter.type == "choice":
        for option in parameter.choices:
            lines.append(_paragraphs(f"{option.identifier!r}: {option.label}. {option.help}",
                                     "    - ").replace("\n    - ", "\n      "))
    return "\n".join(lines)


_OPTIONS_TEXT = """\
device : GpuDevice or None, default None
    {device}
threads : int, default 0
    Number of CPU threads; 0 uses one per processor core. The result does not
    depend on it.
progress : callable or None, default None
    Called with the fraction done (0, values in between at most every 0.1
    seconds, and 1 once the image holds the result) on the calling thread. An
    exception raised by it stops the process and leaves the image unchanged.
max_tile_pixels : int, default 0
    On a GPU device, the largest number of pixels processed at once; 0 chooses
    it from the device's memory.
gpu_accuracy : str, default "reference"
{accuracy}"""


def _docstring(declaration):
    gpu = declaration.gpu_tolerance
    fast = declaration.fast_gpu_tolerance
    if gpu is None and fast is not None:
        runs = ('The reference runs on the CPU. With a GPU device and gpu_accuracy="fast", '
                'the process can use the fast GPU variant.')
        device = 'A GpuDevice for gpu_accuracy="fast", or None for the CPU.'
    elif gpu is None:
        runs = "It runs on the CPU."
        device = "Ignored: the process has no GPU implementation and runs on the CPU."
    elif gpu == 0:
        runs = ("It runs on a GPU device if one is given; the result then equals the CPU's bit "
                "for bit.")
    else:
        runs = (f"It runs on a GPU device if one is given; the result then differs from the "
                f"CPU's by at most {gpu!r} per sample.")
    if gpu is not None:
        device = ("A GpuDevice to run the process on, or None for the CPU. A failure of the "
                  "device raises GpuError; the process is not run on the CPU instead. Only where "
                  "the device runs out of memory does the CPU compute the result, with a "
                  "UserWarning.")
    size = ("The image keeps its size." if declaration.keeps_size
            else "The result may have another size than the image.")
    if declaration.makes_selection:
        size = ("The result is a selection: the image keeps its width and height and gets one "
                "channel of weights from 0 to 1 (1 selected, 0 not).")
    if not declaration.keeps_linearity:
        linearity = "The result counts as a stretched image, not as linear data."
    elif declaration.linearity_depends_on_settings:
        linearity = ("A linear image stays linear, except with the settings named above, with "
                     "which the result counts as a stretched image.")
    else:
        linearity = "A linear image stays linear."
    parts = [
        _paragraphs(declaration.summary),
        _paragraphs(f"{declaration.label} ({declaration.identifier}). "
                    f"{declaration.description}"),
        *(_paragraphs(f"{credit}.") for credit in declaration.credits),
        _paragraphs(f"Changes the image in place and returns None; on an exception the image "
                    f"is left exactly as it was, except for a UserWarning (such as Gradient "
                    f"Removal's about its background model, or about samples outside 0 to 1), "
                    f"which comes once the image holds the result, also when a warnings filter "
                    f"\"error\" raises it. "
                    f"{size} {linearity} {runs}"),
        "Parameters\n----------\nimage : Image\n    The image to process.",
    ]
    parts[-1] += "".join("\n" + _parameter_text(p) for p in declaration.parameters)
    if fast is None:
        accuracy = "Ignored: the process has no fast GPU variant."
    elif gpu is None:
        accuracy = ('"reference" for the CPU or "fast" for the 32-bit GPU variant if a device '
                    f'is given. Its tolerance for samples from 0 to 1 is {fast!r}.')
    else:
        accuracy = (f"On a GPU device, \"reference\" or \"fast\": the fast variant, in 32-bit "
                    f"floating point, within {fast!r} of the CPU's result per sample for samples "
                    f"from 0 to 1.")
    device_text = textwrap.fill(device, _WIDTH, subsequent_indent="    ")
    accuracy_text = textwrap.fill(accuracy, _WIDTH, initial_indent="    ",
                                  subsequent_indent="    ")
    parts.append("Execution options\n-----------------\n"
                 + _OPTIONS_TEXT.format(device=device_text, accuracy=accuracy_text))
    parts.append("Raises\n------\nParameterError\n    A parameter value that is not allowed, or "
                  "an unknown parameter.\nProcessError\n    The process failed."
                  + ("\nGpuError\n    The GPU device failed."
                     if gpu is not None or fast is not None else ""))
    return "\n\n".join(parts) + "\n"


def _signature(declaration):
    parameters = [inspect.Parameter("image", inspect.Parameter.POSITIONAL_ONLY,
                                    annotation=_engine.Image)]
    for parameter in declaration.parameters:
        parameters.append(inspect.Parameter(parameter.identifier, inspect.Parameter.KEYWORD_ONLY,
                                            default=parameter.default,
                                            annotation=_ANNOTATIONS[parameter.type]))
    keyword = inspect.Parameter.KEYWORD_ONLY
    parameters += [
        inspect.Parameter("device", keyword, default=None,
                          annotation=_engine.GpuDevice | None),
        inspect.Parameter("threads", keyword, default=0, annotation=int),
        inspect.Parameter("progress", keyword, default=None,
                          annotation=collections.abc.Callable[[float], object] | None),
        inspect.Parameter("max_tile_pixels", keyword, default=0, annotation=int),
        inspect.Parameter("gpu_accuracy", keyword, default="reference", annotation=str),
    ]
    return inspect.Signature(parameters, return_annotation=None)


def _function(declaration):
    identifier = declaration.identifier

    def function(image, /, **arguments):
        apply(image, identifier, **arguments)

    function.__name__ = identifier
    function.__qualname__ = identifier
    function.__module__ = "starbench"
    function.__doc__ = _docstring(declaration)
    function.__signature__ = _signature(declaration)
    return function


def process_functions():
    """The generated function of every process, as a dict from identifier to function."""
    return {declaration.identifier: _function(declaration) for declaration in _DECLARATIONS}
