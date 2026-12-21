# SPDX-License-Identifier: GPL-3.0-or-later

# /// script
# requires-python = ">=3.9"
# dependencies = ["numpy", "scipy"]
#
# [tool.starbench]
# api = 1
# label = "Local Contrast Boost"
# summary = "Lifts fine structure: adds the difference to a blurred copy, most where it is flat."
# keeps_linearity = false
#
# [[tool.starbench.parameters]]
# identifier = "radius"
# label = "Radius"
# kind = "real"
# default = 8.0
# minimum = 1.0
# maximum = 64.0
# step = 0.5
# unit = "px"
# help = "Size of the structures that are lifted: about the radius of the blur."
#
# [[tool.starbench.parameters]]
# identifier = "amount"
# label = "Amount"
# kind = "real"
# default = 0.5
# minimum = 0.0
# maximum = 3.0
# help = "How strongly the structure is lifted; 0 leaves the image as it is."
#
# [[tool.starbench.parameters]]
# identifier = "weighting"
# label = "Weighting"
# kind = "choice"
# default = "contrast"
# help = "Where the structure is lifted most."
#
# [[tool.starbench.parameters.options]]
# identifier = "contrast"
# label = "By local contrast"
# help = "Lifts more where the image is flat, less at edges that are strong already."
#
# [[tool.starbench.parameters.options]]
# identifier = "even"
# label = "Evenly"
# help = "Lifts every place by the same amount, as an unsharp mask does."
# ///

import numpy as np
from scipy.ndimage import gaussian_filter


def process(image, parameters, context):
    radius = parameters["radius"]
    amount = parameters["amount"]
    result = np.empty_like(image)
    for channel in range(image.shape[0]):
        context.progress(channel / image.shape[0])
        plane = image[channel]
        detail = plane - gaussian_filter(plane, radius)
        if parameters["weighting"] == "contrast":
            contrast = np.sqrt(gaussian_filter(detail * detail, radius))
            weight = 1.0 - contrast / (contrast.max() + 1e-12)
        else:
            weight = 1.0
        result[channel] = plane + amount * weight * detail
    context.message(f"Lifted structures of about {radius:g} px by {amount:g}.")
    return result
