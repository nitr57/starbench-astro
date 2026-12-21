// SPDX-License-Identifier: GPL-3.0-or-later

#include "kernel_view.h"

#include "file_io.h"
#include "form_layout.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/convolution_kernel.h>

#include <QHBoxLayout>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

/// Cells at least this large get the frame of the centre.
constexpr int framed_cell = 6;
/// Cells at least this large get the bar across a negative weight.
constexpr int barred_cell = 4;

} // namespace

/// The picture of the weights.
class KernelView::Picture : public QWidget {
  public:
    explicit Picture(const KernelView& view, QWidget* parent) : QWidget(parent), view_(view) {
        setFixedSize(picture_side, picture_side);
    }

  protected:
    void paintEvent(QPaintEvent* event) override;

  private:
    const KernelView& view_;
};

void KernelView::Picture::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    const QColor field = field_colour();
    painter.fillRect(rect(), field);
    painter.setPen(QPen(quiet_border_colour(), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    const std::vector<double>& samples = view_.samples_;
    if (samples.empty()) {
        return;
    }
    const auto columns = static_cast<int>(view_.columns_);
    const auto rows = static_cast<int>(view_.rows_);
    // Inside the border.
    const int room = picture_side - 2;
    const int cell = std::max(1, room / std::max(columns, rows));
    const int left = 1 + (room - cell * columns) / 2;
    const int top = 1 + (room - cell * rows) / 2;
    double largest = 0.0;
    for (const double w : samples) {
        largest = std::max(largest, std::abs(w));
    }
    if (largest <= 0.0) {
        return;
    }
    const QColor ink = text_colour();
    const QColor negative = accent_colour();
    for (int j = 0; j < rows; ++j) {
        for (int i = 0; i < columns; ++i) {
            const double w =
                samples[static_cast<std::size_t>(j) * view_.columns_ + static_cast<std::size_t>(i)];
            const double share = std::abs(w) / largest;
            if (share == 0.0) {
                continue;
            }
            const QRect place(left + i * cell, top + j * cell, cell, cell);
            const QColor fill = mix(w < 0.0 ? negative : ink, field, share);
            painter.fillRect(place, fill);
            if (w < 0.0 && cell >= barred_cell) {
                // A bar across, a minus sign, in what stands out on the fill.
                const QColor bar =
                    contrast_ratio(field, fill) >= contrast_ratio(ink, fill) ? field : ink;
                const int thickness = std::max(1, cell / 6);
                painter.fillRect(QRect(place.left() + cell / 4,
                                       place.top() + (cell - thickness) / 2, cell - 2 * (cell / 4),
                                       thickness),
                                 bar);
            }
        }
    }
    if (cell >= framed_cell) {
        painter.setPen(QPen(focus_colour(), 1.0));
        painter.drawRect(QRectF(left + static_cast<int>(view_.centre_column_) * cell,
                                top + static_cast<int>(view_.centre_row_) * cell, cell, cell)
                             .adjusted(0.5, 0.5, -0.5, -0.5));
    }
}

bool KernelView::shown_for(const ProcessDeclaration& declaration) {
    return declaration.identifier == convolution_process_identifier;
}

KernelView::KernelView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("kernel_view"));
    picture_ = new Picture(*this, this);
    picture_->setObjectName(QStringLiteral("kernel_picture"));
    size_ = new SteadyText(this);
    size_->setObjectName(QStringLiteral("kernel_size"));
    size_->set_least_lines(2);
    size_->set_most_lines(2);
    size_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    auto* row = new QHBoxLayout(this);
    form_layout::set_row(*row);
    row->addWidget(picture_, 0, Qt::AlignTop);
    row->addWidget(size_, 1, Qt::AlignVCenter);
}

void KernelView::set_image_source(ImageSource source) { image_source_ = std::move(source); }

void KernelView::clear_samples() {
    samples_.clear();
    columns_ = 0;
    rows_ = 0;
    centre_column_ = 0;
    centre_row_ = 0;
    stride_ = 1;
}

void KernelView::show_parameters(const ParameterSet& parameters) {
    clear_samples();
    QString line;
    if (parameters.choice("kernel") == "image") {
        const QString name = to_qstring(parameters.text("kernel_image"));
        const std::shared_ptr<const Image> image =
            name.isEmpty() || !image_source_ ? nullptr : image_source_(name);
        if (name.isEmpty()) {
            line = tr("Kernel image: none chosen.");
        } else if (image == nullptr) {
            line = tr("Kernel image: its size shows while it is open.");
        } else if (image->channels() == 1) {
            line = tr("Kernel image: %1 × %2 pixels, one channel.")
                       .arg(image->width())
                       .arg(image->height());
        } else {
            line = tr("Kernel image: %1 × %2 pixels, %3 channels.")
                       .arg(image->width())
                       .arg(image->height())
                       .arg(image->channels());
        }
    } else {
        try {
            ConvolutionKernel kernel =
                convolution_kernel(parameters, static_cast<std::size_t>(picture_side - 2));
            samples_ = std::move(kernel.weights);
            columns_ = kernel.columns;
            rows_ = kernel.rows;
            centre_column_ = kernel.centre_column;
            centre_row_ = kernel.centre_row;
            stride_ = kernel.stride;
            line = stride_ == 1 ? tr("Kernel: %1 × %2 pixels.").arg(kernel.width).arg(kernel.height)
                                : tr("Kernel: %1 × %2 pixels, drawn from a weight every %3 pixels.")
                                      .arg(kernel.width)
                                      .arg(kernel.height)
                                      .arg(stride_);
        } catch (const ProcessError&) {
            // The problem line of the window says why.
            line = tr("No kernel: the settings have a problem.");
        }
    }
    size_->setText(line);
    picture_->update();
}

} // namespace starbench::app
