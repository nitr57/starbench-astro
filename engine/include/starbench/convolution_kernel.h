// SPDX-License-Identifier: GPL-3.0-or-later

// The kernel of the process "convolution" (find_process) as its computation uses it, for a
// program that shows it, and the reading of the text of its matrix, for an editor that has to
// read the text as the process reads it. The kernels and their rules are described in the header
// comment of processes/convolution_kernel.h and in docs/architecture.md, section "Convolution".

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view convolution_process_identifier = "convolution";

/// The most rows and the most columns of a matrix.
inline constexpr std::size_t convolution_matrix_largest_side = 15;

/// A matrix read from its text: rows x columns weights, row after row, the top row first.
struct ConvolutionMatrix {
    std::size_t rows = 0;
    std::size_t columns = 0;
    std::vector<double> weights;
};

/// Why the text of a matrix is refused: the message of the process's check (such as "The matrix
/// has a mistake at character 4: ..."), and the byte offset of the mistake in the text (its
/// length for a mistake at its end).
struct ConvolutionMatrixMistake {
    std::string message;
    std::size_t offset = 0;
};

/// Reads the text of the parameter "matrix" as the process does: the same matrix, or the same
/// mistake at the same place as its check gives.
[[nodiscard]] std::variant<ConvolutionMatrix, ConvolutionMatrixMistake>
read_convolution_matrix(std::string_view text);

/// The kernel of a parameter set, or samples of it at taps stride apart.
struct ConvolutionKernel {
    /// The taps of the whole kernel and its centre, column and row.
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t centre_x = 0;
    std::size_t centre_y = 0;
    /// How many taps apart the samples are: 1 where the samples are the kernel's weights.
    std::size_t stride = 1;
    /// The samples, columns x rows, row after row, the top row first, and the sample of the
    /// centre. Column i is the tap centre_x + (i - centre_column) stride.
    std::size_t columns = 0;
    std::size_t rows = 0;
    std::size_t centre_column = 0;
    std::size_t centre_row = 0;
    std::vector<double> weights;

    /// The sample of column i and row j.
    [[nodiscard]] double at(std::size_t i, std::size_t j) const { return weights[j * columns + i]; }
};

/// The kernel that the computation uses for these parameters with Kernel Shape or Matrix, also
/// for the Gaussian it computes as two passes (its weights as one two-dimensional kernel). With
/// most_samples 0, or where every tap fits, the weights of the kernel as the process computes
/// with them (stride 1). A shape with more taps along a side than most_samples (at least 3) is
/// sampled at the smallest stride that fits: the weights there up to a factor common to all of
/// them (the division by the sum, which needs every tap), without computing the others. A
/// matrix is never sampled. Throws ParameterError for parameters of another process or ones
/// that fail its check, ProcessError for Kernel Image, whose kernel is known only from the
/// image.
[[nodiscard]] ConvolutionKernel convolution_kernel(const ParameterSet& parameters,
                                                   std::size_t most_samples = 0);

} // namespace starbench
