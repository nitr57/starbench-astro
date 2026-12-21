# SPDX-License-Identifier: GPL-3.0-or-later

# Runs one script of the user for Starbench (starbench/scripts.h), in the user's own Python, as a
# separate process. Starbench writes this file into a new exchange folder together with
#
#   input.npy     the image: float32, shape (channels, height, width)
#   request.json  {"kind": "starbench" or "siril", "script_name": the file's name,
#                  "script_folder": the folder of the file, "parameters": {...},
#                  "arguments": [...] (for a Siril script), "keywords": [[name, value, comment]]}
#   script.py     the exact text of the script that the user allowed
#   sirilpy/      Starbench's stand-in for Siril's Python module, for a Siril script
#
# and runs "python -u -B <folder>/starbench_runner.py <folder>". The result goes to
# <folder>/output.npy (float32, shape (channels, height, width)). What the runner tells Starbench
# are lines on standard output that begin with "starbench:"; every other line (what the script
# prints) is shown as a message of the script:
#
#   starbench:progress <fraction from 0 to 1>
#   starbench:message <text>
#   starbench:missing <name of a package>
#   starbench:error <text>
#
# The exit code is 0 when output.npy was written, 1 otherwise.

import json
import os
import sys
import traceback

PROTOCOL = "starbench:"

# Packages whose module is imported under another name.
PACKAGE_OF_MODULE = {
    "cv2": "opencv-python",
    "PIL": "pillow",
    "skimage": "scikit-image",
    "sklearn": "scikit-learn",
    "yaml": "pyyaml",
}


def say(kind, text):
    text = " ".join(str(text).split())
    sys.stdout.write(PROTOCOL + kind + " " + text + "\n")
    sys.stdout.flush()


def fail(text):
    say("error", text)
    sys.exit(1)


def where_in_script(error, script_file, script_name):
    """' (line n of <file>)' for the deepest line of the script in the error's traceback."""
    line = None
    for frame in traceback.extract_tb(error.__traceback__):
        if os.path.abspath(frame.filename) == os.path.abspath(script_file):
            line = frame.lineno
    return " (line %d of %s)" % (line, script_name) if line else ""


def report_missing(error, script_file, script_name):
    name = getattr(error, "name", None) or ""
    if name == "sirilpy" or name.startswith("sirilpy."):
        fail("%s uses %s, which Starbench's stand-in for sirilpy does not offer%s; Starbench "
             "gives Siril scripts the image's pixels and header, progress and messages only."
             % (script_name, name, where_in_script(error, script_file, script_name)))
    top = name.split(".")[0]
    say("missing", PACKAGE_OF_MODULE.get(top, top))
    sys.exit(1)


class Context:
    """What the function process of a script gets besides the image and the parameters."""

    def __init__(self, keywords):
        self._last = -1.0
        self.keywords = {}
        for name, value, _comment in keywords:
            if value is not None and name not in self.keywords:
                self.keywords[name] = value

    def progress(self, fraction):
        """Reports how much of the work is done, from 0 to 1."""
        try:
            fraction = float(fraction)
        except (TypeError, ValueError):
            return
        if fraction != fraction:
            return
        fraction = min(max(fraction, 0.0), 1.0)
        if fraction > self._last:
            self._last = fraction
            say("progress", repr(fraction))

    def message(self, text):
        """Writes a sentence into Starbench's console."""
        say("message", text)


def run_starbench_script(code, request, image, output_file, script_file, script_name, np):
    namespace = {"__name__": "starbench_script", "__file__": script_file}
    try:
        exec(code, namespace)
        function = namespace.get("process")
        if not callable(function):
            fail("%s has no function process(image, parameters, context)." % script_name)
        context = Context(request.get("keywords", []))
        result = function(image, dict(request.get("parameters", {})), context)
    except ModuleNotFoundError as error:
        report_missing(error, script_file, script_name)
    except SystemExit:
        raise
    except BaseException as error:
        traceback.print_exc()
        fail("%s: %s%s" % (type(error).__name__, error,
                           where_in_script(error, script_file, script_name)))
    if result is None:
        fail("The function process of %s gave nothing back; it must return the image."
             % script_name)
    result = np.asarray(result)
    if result.ndim == 2 and image.shape[0] == 1:
        result = result[np.newaxis]
    if result.shape != image.shape:
        fail("The function process of %s gave back an array of shape %s; it must have the shape "
             "of the image it got, %s (channels, height, width)."
             % (script_name, tuple(result.shape), tuple(image.shape)))
    if result.dtype.kind not in "fiub":
        fail("The function process of %s gave back values of the type %s; it must give numbers."
             % (script_name, result.dtype))
    np.save(output_file, np.ascontiguousarray(result, dtype=np.float32))


def run_siril_script(code, request, output_file, script_file, script_name):
    sys.argv = [script_file] + [str(argument) for argument in request.get("arguments", [])]
    namespace = {"__name__": "__main__", "__file__": script_file}
    try:
        exec(code, namespace)
    except SystemExit as end:
        if end.code not in (None, 0) and not os.path.exists(output_file):
            fail("%s ended with exit code %s without giving an image back." % (script_name,
                                                                                end.code))
    except ModuleNotFoundError as error:
        report_missing(error, script_file, script_name)
    except BaseException as error:
        traceback.print_exc()
        fail("%s: %s%s" % (type(error).__name__, error,
                           where_in_script(error, script_file, script_name)))
    if not os.path.exists(output_file):
        fail("%s ended without giving an image back: it did not call set_image_pixeldata."
             % script_name)


def main():
    if len(sys.argv) != 2:
        fail("The runner of Starbench was started without its folder.")
    folder = sys.argv[1]
    # Python put the folder of this file first on the module path: it holds only what Starbench
    # wrote. The script's own folder comes last, for modules of its own beside it.
    with open(os.path.join(folder, "request.json"), encoding="utf-8") as file:
        request = json.load(file)
    script_file = os.path.join(folder, "script.py")
    script_name = request.get("script_name", "The script")
    if request.get("script_folder"):
        sys.path.append(request["script_folder"])
    os.environ["STARBENCH_SCRIPT_FOLDER"] = folder
    try:
        import numpy as np
    except ImportError:
        say("missing", "numpy")
        sys.exit(1)
    with open(script_file, encoding="utf-8") as file:
        source = file.read()
    try:
        code = compile(source, script_file, "exec")
    except SyntaxError as error:
        fail("%s cannot be read by this Python: %s (line %s of %s)."
             % (script_name, error.msg, error.lineno, script_name))
    output_file = os.path.join(folder, "output.npy")
    if request.get("kind") == "siril":
        run_siril_script(code, request, output_file, script_file, script_name)
    else:
        image = np.load(os.path.join(folder, "input.npy"), mmap_mode="c")
        run_starbench_script(code, request, image, output_file, script_file, script_name, np)


if __name__ == "__main__":
    main()
