// SPDX-License-Identifier: GPL-3.0-or-later

// Aberration Inspector: a window that shows the stars of the corners, the edges and the centre of
// an image side by side, and says what their sizes and shapes tell about the optics. It changes
// nothing in the image (star_field_window.h for the image followed and the threads).
//
// The mosaic (starbench/star_field.h, make_mosaic) holds 3 x 3 or 5 x 5 crops of a chosen size
// from evenly spaced places of the image, the first and last at its edges, each shown at the
// zoom chosen and with the display stretch the image window shows (display_transfers gives it);
// each crop is labelled with the median FWHM and eccentricity of the stars used inside it. New
// Image opens the mosaic as a new image.
//
// The evaluation (evaluate_star_field) fits FWHM over the field: a plane for a tilt, with the
// direction in which the stars grow and the fitted FWHM at the corners; a term that grows with
// the distance from the centre for field curvature; and of the elongations a direction shared
// by every star (tracking, wind, flexure) and a pattern along or across the radius (the spacing
// of a flattener or corrector, or off-axis aberrations). The verdict says what is notable in
// words with the figures, or that nothing is. One frame in focus cannot tell on which side of
// the focus a part of the field lies; the help line says so.

#pragma once

#include "star_field_window.h"

#include <starbench/display.h>

#include <QString>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace starbench::app {

class MosaicView;

/// The figures of the evaluation, in their order.
enum class AberrationFigure {
    centre,
    corners,
    tilt,
    curvature,
    two_sides,
    shared_elongation,
    radial_elongation,
};
inline constexpr std::size_t aberration_figure_count = 7;

/// The zooms the window offers: each crop reduced or magnified.
enum class AberrationZoom { quarter, half, whole, double_size, triple, quadruple };

class AberrationInspectorWindow : public StarFieldWindow {
    Q_OBJECT

  public:
    /// The display transfers of the session's image as its window shows it now; empty for the
    /// samples as they are.
    using DisplayTransfers = std::function<std::vector<DisplayTransfer>(ImageSession* session)>;

    AberrationInspectorWindow(std::function<std::vector<ImageSession*>()> open_sessions,
                              QSettings& store, QWidget* parent = nullptr);
    ~AberrationInspectorWindow() override;

    AberrationInspectorWindow(const AberrationInspectorWindow&) = delete;
    AberrationInspectorWindow& operator=(const AberrationInspectorWindow&) = delete;
    AberrationInspectorWindow(AberrationInspectorWindow&&) = delete;
    AberrationInspectorWindow& operator=(AberrationInspectorWindow&&) = delete;

    void set_display_transfers(DisplayTransfers transfers);
    /// The display stretch of the image may have changed: the mosaic is made again if it did.
    void display_changed();

    void set_grid(std::size_t grid);
    [[nodiscard]] std::size_t grid() const;
    void set_crop(std::size_t crop);
    [[nodiscard]] std::size_t crop() const;
    void set_zoom(AberrationZoom zoom);
    [[nodiscard]] AberrationZoom zoom() const;

    /// The mosaic shown, if any, and the labels of its crops as shown.
    [[nodiscard]] const Mosaic* mosaic() const { return mosaic_ ? &*mosaic_ : nullptr; }
    [[nodiscard]] std::vector<QString> crop_labels() const;
    /// The verdict as shown, and a figure's value.
    [[nodiscard]] QString verdict_text() const;
    [[nodiscard]] QString figure_text(AberrationFigure figure) const;
    /// Whether a mosaic is being made.
    [[nodiscard]] bool making_mosaic() const noexcept { return mosaic_cancel_ != nullptr; }

    // The parts, for tests.
    [[nodiscard]] QPushButton* new_image_button() const noexcept { return new_image_; }
    [[nodiscard]] QWidget* mosaic_view() const;

  signals:
    /// The user asked for the mosaic as a new image, named after the image measured.
    void new_image_requested(const Image& mosaic, const QString& name, const QString& english);

  protected:
    void complete_request(Request& request) const override;
    [[nodiscard]] bool same_options(const Request& a, const Request& b) const override;
    void shown_changed() override;
    [[nodiscard]] QString result_status() const override;

  private:
    void options_changed();
    void make_mosaic_now();
    void update_figures();
    void update_labels();
    [[nodiscard]] QString verdict() const;
    [[nodiscard]] MosaicOptions mosaic_options() const;

    DisplayTransfers display_transfers_;
    QComboBox* grid_box_;
    QSpinBox* crop_box_;
    QComboBox* zoom_box_;
    MosaicView* view_;
    std::array<QLabel*, aberration_figure_count> figures_{};
    QPlainTextEdit* verdict_;
    QPushButton* new_image_;

    /// The mosaic shown and what it was made of.
    std::optional<Mosaic> mosaic_;
    std::shared_ptr<const Image> mosaic_image_;
    std::vector<DisplayTransfer> mosaic_transfers_;
    MosaicOptions mosaic_made_;
    std::shared_ptr<std::atomic<bool>> mosaic_cancel_;
    std::uint64_t mosaic_run_ = 0;
};

} // namespace starbench::app
