// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/removed_part.h>

#include "process/float_result.h"
#include "process/parallel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace starbench {

namespace {

/// Samples per block of the parallel loop. The split depends only on the image size.
constexpr std::size_t block_samples = std::size_t{1} << 18U;

} // namespace

Image removed_part(const Image& before, const Image& after, RemovedPartForm form,
                   const ExecutionContext& context) {
    if (before.width() != after.width() || before.height() != after.height() ||
        before.channels() != after.channels()) {
        throw ProcessError("The part a process took out of an image needs the image before and "
                           "after it in the same size.");
    }
    Image part = after;
    const std::span<const float> was = before.samples();
    const std::span<const float> is = after.samples();
    const std::span<float> out = part.samples();
    detail::parallel_for(out.size(), block_samples, context,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t index = begin; index < end; ++index) {
                                 const auto b = static_cast<double>(was[index]);
                                 const auto a = static_cast<double>(is[index]);
                                 double value = 0.0;
                                 if (b > a) { // false for NaN on either side
                                     if (form == RemovedPartForm::added) {
                                         value = b - a;
                                     } else if (std::isinf(a)) {
                                         value = 1.0; // a is -inf: the limit of the quotient
                                     } else if (a < 1.0) {
                                         value = std::min((b - a) / (1.0 - a), 1.0);
                                     }
                                 }
                                 out[index] = detail::float_result(value);
                             }
                         });
    return part;
}

} // namespace starbench
