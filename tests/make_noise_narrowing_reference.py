# SPDX-License-Identifier: GPL-3.0-or-later

"""The factors c_J of the noise estimate (engine/src/multiscale/noise_estimate.h, point 3).

For white Gaussian noise the layers of the starlet transform at one sample are normal numbers
w_j whose covariances follow from the B3-spline filter. With z_j = w_j / (sigma e_j), c_J is the
root of E[z_1^2 | |z_1| < 3, ..., |z_J| < 3]: two integrals of the normal density over a box,
taken here by Gauss-Legendre quadrature in all J variables. Needs NumPy; takes about a second.
Run, from the top of the repository,

    python3 -I tests/make_noise_narrowing_reference.py

It prints c_2, c_3 and c_4 and compares them with the seven digits in noise_estimate.cpp (exit
status 1 if they differ).
"""

import re
import sys
from pathlib import Path

import numpy as np

K = 3.0
SOURCE = Path(__file__).resolve().parents[1] / "engine/src/multiscale/noise_estimate.cpp"


def correlations(layers):
    """The correlations of the first layers w_1 .. w_J of white noise at one sample."""
    size = 129
    smooth = np.zeros((layers + 1, size))
    smooth[0, size // 2] = 1.0
    for j in range(layers):
        kernel = np.zeros(4 * 2**j + 1)
        kernel[:: 2**j] = np.array([1.0, 4.0, 6.0, 4.0, 1.0]) / 16.0
        smooth[j + 1] = np.convolve(smooth[j], kernel, mode="same")
    # The planes are smoothed along rows and columns: a sum over the plane is a square of one
    # over a line. w_j = c_j-1 - c_j.
    planes = (smooth @ smooth.T) ** 2
    step = np.eye(layers, layers + 1) - np.eye(layers, layers + 1, 1)
    covariance = step @ planes @ step.T
    widths = np.sqrt(np.diag(covariance))
    return covariance / np.outer(widths, widths)


def narrowing(layers, nodes):
    """c_J by the quadrature with that many nodes per variable."""
    inverse = np.linalg.inv(correlations(layers))
    x, weight = np.polynomial.legendre.leggauss(nodes)
    grid = np.meshgrid(*[K * x] * layers, indexing="ij", sparse=True)
    exponent = sum(inverse[a, b] * grid[a] * grid[b] for a in range(layers) for b in range(layers))
    mass = np.exp(-0.5 * exponent)
    for _ in range(layers - 1):
        mass = mass @ weight
    return np.sqrt(np.sum(weight * (K * x) ** 2 * mass) / np.sum(weight * mass))


def main():
    values = [narrowing(layers, 48) for layers in (2, 3, 4)]
    coarser = [narrowing(layers, 40) for layers in (2, 3, 4)]
    for layers, value, other in zip((2, 3, 4), values, coarser):
        print(f"c_{layers} = {value:.10f} (with 40 nodes: {other:.10f})")
    found = re.search(r"narrowing\{([^}]*)\}", SOURCE.read_text(encoding="utf-8"))
    if found is None:
        print(f"no factors found in {SOURCE.name}")
        return 1
    ours = [float(part) for part in found.group(1).split(",")]
    equal = ours == [round(float(value), 7) for value in values]
    print(f"{SOURCE.name}: {ours}, {'the same' if equal else 'NOT the same'}")
    return 0 if equal else 1


if __name__ == "__main__":
    sys.exit(main())
