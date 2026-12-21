# SPDX-License-Identifier: GPL-3.0-or-later

"""Starbench's stand-in for sirilpy, Siril's Python module.

Starbench writes this file as sirilpy/__init__.py beside a script that imports sirilpy, so that a
script written for Siril runs in Starbench as a process (see starbench/scripts.h). Its names and
the forms of its data follow the published interface of sirilpy 1.1 (Siril's Python module,
GPL-3.0-or-later, (c) Team free-astro, https://siril.readthedocs.io/en/latest/Python-API.html);
no code of sirilpy is taken. It serves the image that Starbench hands the script (its pixels,
header keywords and statistics), progress and log messages, and takes the pixels the script
sets. Every other call is refused by its name: a method with SirilError, a Siril command with
CommandError. It never installs a package and never reaches the network.

Differences from Siril that a script can notice: the image is always 32-bit floating point (the
pixels are float32), its rows are in Starbench's order, top row first, there is no sequence, no
selection and no file name, and undo_save_state does nothing, since Starbench records the whole
run as one step of its history.
"""

import enum
import json
import os
import re
import sys

import numpy as np

__version__ = "1.1.15"
__author__ = "Starbench (stand-in for sirilpy)"
__license__ = "GPL-3.0-or-later"

# The Siril version that the command "requires" compares with.
SIRIL_VERSION = "1.4.2"

_PROTOCOL = "starbench:"


def _say(kind, text):
    text = " ".join(str(text).split())
    sys.stdout.write(_PROTOCOL + kind + " " + text + "\n")
    sys.stdout.flush()


def _refusal(name):
    return ("Starbench gives Siril scripts the image's pixels and header, progress and messages; "
            "%s is not among them." % name)


class SirilError(Exception):
    def __init__(self, message="An error occurred"):
        super().__init__(message)


class SirilConnectionError(SirilError):
    pass


class SharedMemoryError(SirilError):
    pass


class DataError(SirilError):
    pass


class NoImageError(SirilError):
    pass


class NoSequenceError(SirilError):
    pass


class ProcessingThreadBusyError(SirilError):
    pass


class ImageDialogOpenError(SirilError):
    pass


class MouseModeError(SirilError):
    pass


class CommandStatus(enum.IntFlag):
    CMD_OK = 0
    CMD_NOT_FOUND = 1
    CMD_NO_WAIT = 2
    CMD_NO_CWD = 4
    CMD_NOT_SCRIPTABLE = 8
    CMD_WRONG_N_ARG = 16
    CMD_ARG_ERROR = 32
    CMD_SELECTION_ERROR = 64
    CMD_GENERIC_ERROR = 128


class CommandError(SirilError):
    def __init__(self, message="Command execution failed",
                 status_code=CommandStatus.CMD_GENERIC_ERROR):
        super().__init__(message)
        self.status_code = status_code


class LogColor(enum.IntEnum):
    DEFAULT = 0
    RED = 1
    SALMON = 2
    GREEN = 3
    BLUE = 4
    ORANGE = 5


class BitpixType(enum.IntEnum):
    BYTE_IMG = 8
    SHORT_IMG = 16
    USHORT_IMG = 20
    LONG_IMG = 32
    FLOAT_IMG = -32
    DOUBLE_IMG = -64


class SirilVport(enum.IntEnum):
    RED = 0
    MONO = 0
    GREEN = 1
    BLUE = 2
    RGB = 3


# Header keywords and the fields of FKeywords that hold them.
_KEYWORD_FIELDS = {
    "OBJECT": "object", "FILTER": "filter", "INSTRUME": "instrume", "TELESCOP": "telescop",
    "OBSERVER": "observer", "BAYERPAT": "bayer_pattern", "ROWORDER": "row_order",
    "PROGRAM": "program", "IMAGETYP": "image_type", "FOCNAME": "focname",
    "EXPTIME": "exposure", "EXPOSURE": "exposure", "LIVETIME": "livetime",
    "STACKCNT": "stackcnt", "FOCALLEN": "focal_length", "XPIXSZ": "pixel_size_x",
    "YPIXSZ": "pixel_size_y", "XBINNING": "binning_x", "YBINNING": "binning_y",
    "CCD-TEMP": "ccd_temp", "SET-TEMP": "set_temp", "GAIN": "gain", "OFFSET": "offset",
    "AIRMASS": "airmass", "ISOSPEED": "iso_speed", "APERTURE": "aperture",
    "CVF": "cvf", "FOCUSPOS": "focuspos", "FOCUSSZ": "focussz", "FOCTEMP": "foctemp",
    "CENTALT": "centalt", "CENTAZ": "centaz", "SITELAT": "sitelat", "SITELONG": "sitelong",
    "SITEELEV": "siteelev", "OBJCTRA": "objctra", "OBJCTDEC": "objctdec", "RA": "ra",
    "DEC": "dec", "PLTSOLVD": "pltsolvd", "DATE": "date", "DATE-OBS": "date_obs",
    "XBAYROFF": "bayer_xoffset", "YBAYROFF": "bayer_yoffset", "EXPSTART": "expstart",
    "EXPEND": "expend",
}


class FKeywords:
    """The header keywords that Siril knows by name; None where the image has none."""

    _fields = sorted(set(_KEYWORD_FIELDS.values()) | {
        "bscale", "bzero", "lo", "hi", "flo", "fhi", "data_max", "data_min", "filename",
        "sitelat_str", "sitelong_str", "flength", "pltsolvd_comment"})

    def __init__(self, **values):
        for field in self._fields:
            setattr(self, field, values.get(field))

    def __repr__(self):
        shown = ", ".join("%s=%r" % (f, getattr(self, f)) for f in self._fields
                          if getattr(self, f) is not None)
        return "FKeywords(%s)" % shown


class ImageStats:
    """Statistics of one channel, computed by the stand-in with numpy."""

    def __init__(self, **values):
        for field in ("total", "ngoodpix", "mean", "median", "sigma", "avgDev", "mad",
                      "sqrtbwmv", "location", "scale", "min", "max", "normValue", "bgnoise"):
            setattr(self, field, values.get(field))


def _channel_stats(plane):
    values = np.asarray(plane, dtype=np.float64).ravel()
    finite = values[np.isfinite(values)]
    if finite.size == 0:
        return ImageStats(total=int(values.size), ngoodpix=0)
    median = float(np.median(finite))
    deviation = np.abs(finite - median)
    mad = float(np.median(deviation))
    return ImageStats(total=int(values.size), ngoodpix=int(np.count_nonzero(finite)),
                      mean=float(finite.mean()), median=median, sigma=float(finite.std()),
                      avgDev=float(deviation.mean()), mad=mad, location=median,
                      scale=1.4826 * mad, min=float(finite.min()), max=float(finite.max()),
                      normValue=1.0)


class _Image:
    """The image Starbench handed the script, as the script has changed it so far."""

    def __init__(self, folder):
        self.folder = folder
        self.data = np.load(os.path.join(folder, "input.npy"))
        with open(os.path.join(folder, "request.json"), encoding="utf-8") as file:
            self.keywords = json.load(file).get("keywords", [])

    def shaped(self, data):
        """The pixels as Siril gives them: (height, width) for one channel."""
        return data[0] if data.shape[0] == 1 else data

    def set(self, data):
        if data.ndim == 2:
            data = data[np.newaxis]
        np.save(os.path.join(self.folder, "output.npy"), np.ascontiguousarray(data, np.float32))
        self.data = np.array(data, dtype=np.float32)


def _header_text(keywords):
    def card(name, value, comment):
        if value is None:
            text = (name.ljust(8) + " " + (comment or "")) if name else (comment or "")
            return text[:80].ljust(80)
        if isinstance(value, bool):
            shown = "T" if value else "F"
            shown = shown.rjust(20)
        elif isinstance(value, (int, float)):
            shown = repr(value).upper().rjust(20)
        else:
            shown = "'" + str(value).replace("'", "''").ljust(8) + "'"
        text = name.ljust(8) + "= " + shown + (" / " + comment if comment else "")
        return text[:80].ljust(80)
    cards = [card(name, value, comment) for name, value, comment in keywords]
    return "\n".join(cards + ["END".ljust(80)])


class FFit:
    """An image as sirilpy describes it: its pixels, header and keywords."""

    def __init__(self, data, keywords):
        self._data = data
        self.bitpix = BitpixType.FLOAT_IMG
        self.orig_bitpix = BitpixType.FLOAT_IMG
        self.keywords = keywords
        self.checksum = False
        self.header = None
        self.unknown_keys = ""
        self.history = []
        self.mini = None
        self.maxi = None
        self.neg_ratio = None
        self.top_down = True
        self.color_managed = False
        self.icc_profile = None
        self.stats = []

    @property
    def data(self):
        return self._data

    @data.setter
    def data(self, value):
        self._data = value

    @property
    def naxes(self):
        shape = self._data.shape if self._data is not None else ()
        if len(shape) == 2:
            return (shape[1], shape[0], 1)
        if len(shape) == 3:
            return (shape[2], shape[1], shape[0])
        return (0, 0, 0)

    @property
    def naxis(self):
        return 2 if self.naxes[2] == 1 else 3

    @property
    def width(self):
        return self.naxes[0]

    @property
    def height(self):
        return self.naxes[1]

    @property
    def channels(self):
        return self.naxes[2]

    def ensure_data_type(self, target_type=None):
        if self._data is None:
            return
        if target_type in (None, np.float32):
            if self._data.dtype == np.uint16:
                self._data = self._data.astype(np.float32) / np.float32(65535.0)
            else:
                self._data = self._data.astype(np.float32)
            self.bitpix = BitpixType.FLOAT_IMG
        elif target_type == np.uint16:
            data = self._data.astype(np.float64)
            if self._data.dtype != np.uint16:
                data = data * 65535.0
            self._data = np.clip(np.round(data), 0, 65535).astype(np.uint16)
            self.bitpix = BitpixType.USHORT_IMG
        else:
            raise ValueError("ensure_data_type takes np.float32 or np.uint16")

    def get_channel(self, channel):
        if self._data is None:
            raise ValueError("The image has no pixel data")
        return self._data if self._data.ndim == 2 else self._data[channel]

    def update_stats(self):
        planes = [self._data] if self._data.ndim == 2 else list(self._data)
        self.stats = [_channel_stats(plane) for plane in planes]


class _Lock:
    def __enter__(self):
        return self

    def __exit__(self, kind, value, trace):
        return False


def _version_tuple(text):
    numbers = []
    for part in re.split(r"[.\-]", str(text)):
        match = re.match(r"\d+", part)
        if match is None:
            break
        numbers.append(int(match.group(0)))
    return tuple(numbers)


def _version_meets(version, requires):
    if requires is None:
        return True
    for condition in str(requires).split(","):
        condition = condition.strip()
        match = re.match(r"(>=|<=|==|!=|>|<|~=)?\s*(.+)", condition)
        if match is None:
            raise ValueError("Invalid version specifier: %s" % condition)
        operator, wanted = match.group(1) or "==", _version_tuple(match.group(2))
        have = _version_tuple(version)
        ok = {">=": have >= wanted, "<=": have <= wanted, ">": have > wanted,
              "<": have < wanted, "==": have[:len(wanted)] == wanted,
              "!=": have[:len(wanted)] != wanted, "~=": have >= wanted}[operator]
        if not ok:
            return False
    return True


def check_module_version(requires=None):
    return _version_meets(__version__, requires)


def needs_module_version(requires=None):
    return _version_meets(__version__, requires)


# Packages whose module is imported under another name.
_MODULE_OF_PACKAGE = {
    "opencv-python": "cv2", "opencv-python-headless": "cv2", "opencv-contrib-python": "cv2",
    "pillow": "PIL", "scikit-image": "skimage", "scikit-learn": "sklearn", "pyyaml": "yaml",
}


def ensure_installed(*packages, version_constraints=None, reinstall=False):
    """Installs nothing: Starbench never installs a package. Returns whether all of them can be
    imported. A missing one is reported when the script imports it, with the command that
    installs it; a script that only tries an import (such as a GUI it does not need from
    Starbench) goes on without it."""
    import importlib.util
    names = []
    for package in packages:
        names.extend(package if isinstance(package, (list, tuple)) else [package])
    found = True
    for package in names:
        base = re.split(r"[<>=!~\[ ]", str(package), maxsplit=1)[0]
        module = _MODULE_OF_PACKAGE.get(base.lower(), base.replace("-", "_"))
        if importlib.util.find_spec(module) is None:
            found = False
    return found


def truncate_utf8(data, max_bytes):
    encoded = data.encode("utf-8") if isinstance(data, str) else bytes(data)
    return encoded[:max_bytes].decode("utf-8", errors="ignore").encode("utf-8")


def human_readable_size(bytes_size):
    size = float(bytes_size)
    for unit in ("B", "KB", "MB", "GB"):
        if size < 1024.0:
            return "%.2f %s" % (size, unit)
        size /= 1024.0
    return "%.2f TB" % size


# Starbench processes that do what a Siril command does, for the refusal of the command.
_EQUIVALENTS = {
    "autostretch": "Auto Stretch", "asinh": "Arcsinh Stretch",
    "ght": "Generalised Hyperbolic Stretch", "mtf": "Histogram Stretch",
    "rmgreen": "SCNR", "satu": "Saturation", "subsky": "Gradient Removal",
    "pm": "Pixel Math", "crop": "Crop",
    "rotate": "Rotate", "resample": "Resample", "gauss": "Gaussian Blur",
    "unsharp": "Unsharp Mask",
    "starnet": "Star Removal (StarNet)", "denoise": "Denoise (Siril)",
    "unclipstars": "Unclip Stars (Siril)", "spcc": "Spectrophotometric Colour Calibration",
    "platesolve": "Plate Solve", "split": "Split Channels", "rgbcomp": "Combine Channels",
    "neg": "Invert", "linear_match": "Linear Fit", "update_key": "Image Header",
}


class SirilInterface:
    """The connection of a script to Siril, served by Starbench for one image."""

    def __init__(self):
        folder = os.environ.get("STARBENCH_SCRIPT_FOLDER")
        if not folder:
            raise SirilConnectionError(
                "This stand-in for sirilpy runs only inside Starbench, which starts the script.")
        self._image = _Image(folder)
        self._connected = False
        self._progress = -1.0

    # Connection ------------------------------------------------------------------------------

    def connect(self):
        self._connected = True
        return True

    def disconnect(self):
        self._connected = False

    @property
    def connected(self):
        return self._connected

    @property
    def debug(self):
        return False

    def is_cli(self):
        return True

    def is_headless(self):
        return True

    # The image -------------------------------------------------------------------------------

    def is_image_loaded(self):
        return True

    def is_sequence_loaded(self):
        return False

    def image_lock(self):
        return _Lock()

    def get_image_shape(self):
        return tuple(int(n) for n in self._image.data.shape)

    def get_image_pixeldata(self, shape=None, preview=False, linked=False):
        if preview:
            raise SirilError(_refusal("get_image_pixeldata with preview=True (an 8-bit "
                                      "rendering for the screen)"))
        data = self._image.data
        if shape is not None:
            if len(shape) != 4 or any(int(n) < 0 for n in shape):
                raise ValueError("shape must be [x, y, width, height]")
            x, y, width, height = (int(n) for n in shape)
            if x + width > data.shape[2] or y + height > data.shape[1]:
                raise ValueError("The region lies outside the image")
            data = data[:, y:y + height, x:x + width]
        return np.array(self._image.shaped(data), dtype=np.float32, copy=True)

    def set_image_pixeldata(self, image_data):
        if not isinstance(image_data, np.ndarray):
            raise ValueError("image_data must be a numpy array")
        if image_data.dtype not in (np.float32, np.uint16):
            raise ValueError("image_data must be float32 or uint16, not %s" % image_data.dtype)
        data = image_data if image_data.ndim == 3 else image_data[np.newaxis]
        if image_data.ndim not in (2, 3) or data.shape != self._image.data.shape:
            raise ValueError("The image has the shape %s; Starbench takes pixels of the same "
                             "shape back, not %s"
                             % (self.get_image_shape(), tuple(image_data.shape)))
        if data.dtype == np.uint16:
            data = data.astype(np.float32) / np.float32(65535.0)
        self._image.set(data)
        return True

    def get_image(self, with_pixels=True, preview=False):
        if preview:
            raise SirilError(_refusal("get_image with preview=True"))
        data = self.get_image_pixeldata() if with_pixels else None
        fit = FFit(data, self.get_image_keywords())
        fit.header = self.get_image_fits_header()
        fit.history = self.get_image_history()
        if data is not None:
            fit.mini = float(np.nanmin(data))
            fit.maxi = float(np.nanmax(data))
        return fit

    def get_image_fits_header(self, return_as="str"):
        if return_as == "dict":
            return {name: value for name, value, _comment in self._image.keywords
                    if value is not None}
        return _header_text(self._image.keywords)

    def get_image_keywords(self):
        values = {}
        for name, value, _comment in self._image.keywords:
            field = _KEYWORD_FIELDS.get(name)
            if field is not None and value is not None and field not in values:
                values[field] = value
        return FKeywords(**values)

    def get_image_history(self):
        return [comment for name, _value, comment in self._image.keywords if name == "HISTORY"]

    def get_image_unknown_keys(self):
        return ""

    def get_image_stats(self, channel):
        data = self._image.data
        if not 0 <= int(channel) < data.shape[0]:
            raise ValueError("The image has no channel %s" % channel)
        return _channel_stats(data[int(channel)])

    def undo_save_state(self, my_string):
        # Starbench records the whole run of the script as one step of its history.
        return True

    # Messages and progress -------------------------------------------------------------------

    def log(self, my_string, color=LogColor.DEFAULT):
        _say("message", my_string)
        return True

    def log_bold(self, my_string):
        return self.log(my_string)

    def log_info(self, my_string):
        return self.log(my_string)

    def log_status(self, my_string):
        return self.log(my_string)

    def log_warning(self, my_string):
        return self.log(my_string)

    def log_error(self, my_string):
        return self.log(my_string)

    def update_progress(self, message, progress):
        try:
            fraction = float(progress)
        except (TypeError, ValueError):
            return
        if 0.0 <= fraction <= 1.0 and fraction > self._progress:
            self._progress = fraction
            _say("progress", repr(fraction))

    def reset_progress(self):
        pass

    def info_messagebox(self, my_string, modal=False):
        return self.log(my_string)

    def warning_messagebox(self, my_string, modal=False):
        return self.log(my_string)

    def error_messagebox(self, my_string, modal=False):
        return self.log(my_string)

    # Commands --------------------------------------------------------------------------------

    def cmd(self, *args):
        line = " ".join(str(argument) for argument in args).strip()
        words = line.split()
        if not words:
            raise CommandError("An empty command", CommandStatus.CMD_NOT_FOUND)
        name = words[0]
        if name == "requires":
            if len(words) >= 2 and _version_tuple(words[1]) > _version_tuple(SIRIL_VERSION):
                raise CommandError("The script requires Siril %s; Starbench serves it as Siril "
                                   "%s." % (words[1], SIRIL_VERSION), CommandStatus.CMD_ARG_ERROR)
            return
        message = "Siril's command %s is not available in Starbench: %s" % (
            name, _refusal("running Siril's commands"))
        if name in _EQUIVALENTS:
            message += " Starbench's process %s does what it does; apply it before or after " \
                       "the script." % _EQUIVALENTS[name]
        _say("message", message)
        raise CommandError(message, CommandStatus.CMD_NOT_FOUND)

    def __getattr__(self, name):
        if name.startswith("_"):
            raise AttributeError(name)

        def refused(*args, **kwargs):
            raise SirilError(_refusal("SirilInterface." + name))
        return refused


def __getattr__(name):
    raise AttributeError("sirilpy.%s: %s" % (name, _refusal("sirilpy." + name)))
