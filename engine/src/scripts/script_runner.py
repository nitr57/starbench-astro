# SPDX-License-Identifier: GPL-3.0-or-later

# Runs one script of the user for Starbench (starbench/scripts.h), in the user's own Python, as a
# separate process. Starbench writes this file into a new exchange folder together with
#
#   input.npy     the image: float32, shape (channels, height, width)
#   request.json  {"kind": "starbench" or "siril", "script_name": the file's name,
#                  "script_folder": the folder of the file, "modules": [[name, file, text], ...],
#                  "parameters": {...},
#                  "arguments": [...] (for a Siril script), "keywords": [[name, value, comment]]}
#   script.py     the exact text of the script that the user allowed
#   module_0.txt, ...   the exact texts of the modules of the script's folder that the user allowed
#                 with it, named in "modules"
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

import importlib.machinery
import importlib.util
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


# What ScriptFolder refused in this process.
REFUSED = []


def tell_refused(error=""):
    """Says what was refused and is not part of the error, such as an import that the script
    tried and did without."""
    for text in REFUSED:
        if text not in error:
            say("message", text)
    REFUSED.clear()


def fail(text):
    tell_refused(text)
    say("error", text)
    sys.exit(1)


class ShownModule(importlib.machinery.SourceFileLoader):
    """Loads a module of the script's folder from the text that the user allowed, never from the
    file, which may have changed since, or from a compiled copy of it (__pycache__)."""

    # The code of the modules loaded, by which ScriptFolder.audit knows it.
    loaded = []

    def __init__(self, name, path, text_file):
        super().__init__(name, path)
        self.text_file = text_file

    def get_source(self, fullname):
        # A text is read as UTF-8 whatever encoding it declares, as it was shown. One that is not
        # UTF-8 differs from what was shown only in letters outside ASCII.
        try:
            with open(self.text_file, encoding="utf-8-sig") as file:
                return file.read()
        except UnicodeDecodeError:
            with open(self.text_file, encoding="latin-1") as file:
                return file.read()

    def get_code(self, fullname):
        code = compile(self.get_source(fullname), self.path, "exec", dont_inherit=True)
        self.loaded.append(code)
        return code


class ScriptFolder:
    """Finds the modules of the script's folder, after those of Python and its packages, and lets
    only those run that the user allowed with the script."""

    def __init__(self, folder, request):
        self.folder = request["script_folder"]
        self.script_name = request.get("script_name", "The script")
        self.places = self.forms(self.folder)
        try:
            self.identity = os.stat(self.folder)
        except OSError:
            # Removed since the script was allowed.
            self.identity = None
        # Whether a folder lies in the script folder, by the folder's path.
        self.known = {}
        # An environment of Python that lies in the folder is the user's Python, no module.
        self.python = [form for prefix in (sys.prefix, sys.exec_prefix, sys.base_prefix,
                                           sys.base_exec_prefix)
                       for form in self.forms(prefix) if self.below(form, self.places)]
        self.names = {}
        self.files = {}
        for name, file, text in request.get("modules", []):
            entry = (file, os.path.join(folder, text))
            self.names[name] = entry
            for form in self.forms(file):
                self.files[form] = entry

    @staticmethod
    def forms(path):
        """The path as it is written and as it is after its links are followed."""
        return {os.path.normcase(os.path.abspath(path)), os.path.normcase(os.path.realpath(path))}

    @staticmethod
    def below(form, folders):
        return any(form.startswith(folder.rstrip(os.sep) + os.sep) for folder in folders)

    def holds(self, path):
        forms = self.forms(path)
        if any(self.below(form, self.places) and not self.below(form, self.python)
               for form in forms):
            return True
        return not any(self.below(form, self.python) for form in forms) and self.inside(path)

    def inside(self, path):
        """Whether a folder above the path is the script folder under another name, such as one
        in other letters of a file system that does not tell them apart."""
        if self.identity is None:
            return False
        folder = os.path.dirname(os.path.realpath(path))
        if folder not in self.known:
            here, found = folder, False
            while not found:
                try:
                    found = os.path.samestat(os.stat(here), self.identity)
                except OSError:
                    pass
                here, below = os.path.dirname(here), here
                if here == below:
                    break
            self.known[folder] = found
        return self.known[folder]

    def entry(self, path):
        """The module of the request that the file is; None for any other file."""
        found = next((self.files[form] for form in self.forms(path) if form in self.files), None)
        if found is None:
            for entry in self.names.values():
                try:
                    if os.path.samefile(path, entry[0]):
                        return entry
                except OSError:
                    pass
        return found

    def import_name(self, name, path):
        """The name by which a plain import finds the file from the script folder."""
        within = os.path.relpath(os.path.realpath(path), os.path.realpath(self.folder))
        parts = os.path.splitext(within)[0].split(os.sep)
        if parts[-1] == "__init__":
            parts.pop()
        return ".".join(parts) if parts and all(p.isidentifier() for p in parts) else name

    def refuse(self, name, path):
        if self.entry(path) is not None:
            text = ("%s: the file %s of the script folder was shown when the script was allowed, "
                    "but the script loads it by its path, where it can have changed since. Load it "
                    "with a plain statement instead: \"import %s\"."
                    % (self.script_name, path, self.import_name(name, path)))
        elif path.endswith(".py"):
            text = ("%s: the file %s of the script folder was not shown when the script was "
                    "allowed, so it does not run. Name it in the script in a plain statement, "
                    "\"import %s\", and Starbench shows it and asks again. A file larger than 1 MiB "
                    "is not taken, nor what goes beyond 500 modules or 16 MiB for one script."
                    % (self.script_name, path, self.import_name(name, path)))
        else:
            text = ("%s: %s in the script folder is no Python text that Starbench can show, so it "
                    "does not run. Install it as a package of your Python instead."
                    % (self.script_name, path))
        if __name__ == "__main__":
            REFUSED.append(text)
        else:
            say("message", text)
        raise ImportError(text, name=name, path=path)

    def shown(self, name, path):
        entry = self.entry(path)
        if entry is None:
            self.refuse(name, path)
        package = os.path.basename(path) == "__init__.py"
        return importlib.util.spec_from_file_location(
            name, path, loader=ShownModule(name, path, entry[1]),
            submodule_search_locations=[os.path.dirname(path)] if package else None)

    def find_spec(self, name, path=None, target=None):
        # First in sys.meta_path, so that no other finder brings a file of the folder, whatever
        # leads it there (a change of sys.path, the path of a package).
        bare_folder = None
        for finder in list(sys.meta_path):
            if finder is self or not hasattr(finder, "find_spec"):
                continue
            spec = finder.find_spec(name, path, target)
            if spec is None:
                continue
            if spec.has_location:
                return self.shown(name, spec.origin) if self.holds(spec.origin) else spec
            if spec.origin is not None or spec.submodule_search_locations is None:
                return spec
            # A folder without __init__.py runs nothing itself, and gives way to a module.
            bare_folder = spec
            break
        if path is None:
            spec = importlib.machinery.PathFinder.find_spec(name, [self.folder])
            if spec is not None and spec.has_location:
                return self.shown(name, spec.origin)
            bare_folder = bare_folder or spec
        if bare_folder is None and name in self.names:
            # Removed since it was allowed.
            return self.shown(name, self.names[name][0])
        return bare_folder

    def audit(self, event, arguments):
        # Python tells of every code object before it runs and of every compiled module before it
        # is loaded: a file of the folder that comes around the import system
        # (importlib.util.spec_from_file_location, runpy) ends here.
        if event == "exec":
            path = arguments[0].co_filename
            if path.startswith("<") and path.endswith(">") and not os.path.exists(path):
                # Made from a string (eval, a dataclass): no file, wherever the script stands.
                return
            if any(arguments[0] is code for code in ShownModule.loaded):
                return
        elif event == "import" and arguments[1]:
            path = arguments[1]
        else:
            return
        if self.holds(path):
            self.refuse(os.path.splitext(os.path.basename(path))[0], path)


def read_request(folder):
    with open(os.path.join(folder, "request.json"), encoding="utf-8") as file:
        return json.load(file)


def guard_script_folder(folder, request):
    if request.get("script_folder"):
        guard = ScriptFolder(folder, request)
        sys.meta_path.insert(0, guard)
        sys.addaudithook(guard.audit)
        order_paths_of_children(guard)


def order_paths_of_children(guard):
    """Puts the script folder last on the module path that multiprocessing hands to a process it
    starts: that process loads modules of Python before it reads this file, and with a script
    that puts its folder first it would take them from there. A server that forks its processes
    reads this file before the modules that the script names for it."""
    import multiprocessing.spawn as spawn
    given = spawn.get_preparation_data

    def prepared(name):
        server = getattr(sys.modules.get("multiprocessing.forkserver"), "_forkserver", None)
        preload = getattr(server, "_preload_modules", None)
        if preload and "__main__" not in preload:
            server._preload_modules = ["__main__"] + list(preload)
        data = given(name)
        places = data.get("sys_path")
        if places:
            within = [place for place in places if guard.holds(os.path.join(place, "module"))]
            data["sys_path"] = [place for place in places if place not in within] + within
        return data

    spawn.get_preparation_data = prepared


def error_text(error):
    text = str(error)
    return text if text in REFUSED else "%s: %s" % (type(error).__name__, text)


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
        fail("%s%s" % (error_text(error), where_in_script(error, script_file, script_name)))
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
        fail("%s%s" % (error_text(error), where_in_script(error, script_file, script_name)))
    if not os.path.exists(output_file):
        fail("%s ended without giving an image back: it did not call set_image_pixeldata."
             % script_name)


def main():
    if len(sys.argv) != 2:
        fail("The runner of Starbench was started without its folder.")
    folder = sys.argv[1]
    # Python put the folder of this file first on the module path: it holds only what Starbench
    # wrote. The script's own folder is not on it: ScriptFolder finds the modules there.
    request = read_request(folder)
    script_file = os.path.join(folder, "script.py")
    script_name = request.get("script_name", "The script")
    guard_script_folder(folder, request)
    # A Python that the script starts, as multiprocessing does, would put the current folder first
    # on its module path, before anything guards it. Known to Python from 3.11 on.
    os.environ["PYTHONSAFEPATH"] = "1"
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
    tell_refused()


if __name__ == "__main__":
    main()
elif __name__ == "__mp_main__":
    # A process that multiprocessing starts anew for the script reads this file again.
    here = os.path.dirname(os.path.abspath(__file__))
    guard_script_folder(here, read_request(here))
