// SPDX-License-Identifier: GPL-3.0-or-later

// A small view of the kernel of Convolution in its form (parameter_form.h), below the choice of
// the kernel: a square picture of the weights and a line with the kernel's size, drawn from what
// the computation uses (starbench::convolution_kernel, starbench/convolution_kernel.h).
//
// The picture. The kernel lies as it lies on the image, row 0 at the top. Each weight is a cell
// on the field's colour, the more of the text colour the larger it is, scaled to the largest
// magnitude; a negative weight is a cell of the accent colour with a bar across it, so that
// negative and positive weights differ by shape as well as by hue. The centre cell is framed
// where the cells are large enough. A kernel larger than the picture has pixels is drawn from
// weights some taps apart (ConvolutionKernel::stride), computed without the others, so that a
// shape that reaches 1024 pixels is drawn from about as many weights as the picture has pixels,
// at every step of a slider.
//
// The line says the size in pixels, and for Kernel Image the size and channels of the kernel
// image (only its size: the kernel is made from its samples when the step runs, and the step's
// message gives the centre and the background). Where the settings give no kernel (a mistake in
// the matrix, a shape that reaches too far) the picture is empty and the line says so; the
// process window's problem line gives the reason. The line is a SteadyText of two lines, the
// picture of a fixed size, so that nothing moves while the settings change.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <QString>
#include <QWidget>

#include <cstddef>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace starbench::app {

class SteadyText;

class KernelView : public QWidget {
    Q_OBJECT

  public:
    /// The open image of a name, or null: the kernel image's size comes from it.
    using ImageSource = std::function<std::shared_ptr<const Image>(const QString& name)>;

    /// The side of the picture, in pixels.
    static constexpr int picture_side = 96;

    /// Whether a form of the process shows the view (Convolution).
    [[nodiscard]] static bool shown_for(const ProcessDeclaration& declaration);
    /// The parameter below whose row the view stands.
    static constexpr std::string_view after_parameter = "kernel";

    /// A view named "kernel_view"; its picture is named "kernel_picture", its line
    /// "kernel_size".
    explicit KernelView(QWidget* parent = nullptr);

    /// Shows the kernel of the parameters.
    void show_parameters(const ParameterSet& parameters);
    /// Where the kernel image's size comes from; none by default.
    void set_image_source(ImageSource source);

    /// What the picture shows: samples of the kernel, columns x rows, row after row from the
    /// top, and the taps between them; no samples where it shows none.
    [[nodiscard]] const std::vector<double>& samples() const noexcept { return samples_; }
    [[nodiscard]] std::size_t columns() const noexcept { return columns_; }
    [[nodiscard]] std::size_t rows() const noexcept { return rows_; }
    [[nodiscard]] std::size_t stride() const noexcept { return stride_; }
    [[nodiscard]] QWidget* picture() const noexcept { return picture_; }
    [[nodiscard]] SteadyText* size_line() const noexcept { return size_; }

  private:
    class Picture;

    void clear_samples();

    QWidget* picture_;
    SteadyText* size_;
    ImageSource image_source_;
    std::vector<double> samples_;
    std::size_t columns_ = 0;
    std::size_t rows_ = 0;
    std::size_t centre_column_ = 0;
    std::size_t centre_row_ = 0;
    std::size_t stride_ = 1;
};

} // namespace starbench::app
