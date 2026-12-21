// SPDX-License-Identifier: GPL-3.0-or-later

// What the windows that measure the stars of an image share (Star Measurement,
// star_measurement_window.h, and Aberration Inspector, aberration_inspector_window.h): the image
// followed or pinned, the profile fitted, and the measurement (starbench/star_field.h) in the
// background. They are information tools: they change nothing in the image and make no step of
// the history, and are listed in the group Information as Statistics is.
//
// Which image. The window follows the active image; its image box pins another open image
// instead. When a pinned image is closed, the window follows the active image again and says so.
// The image measured is the document's render (ImageSession::image), as every process sees it.
//
// Threads. The stars are measured on a thread of the global pool, never on the GUI thread. A
// change of the image (a step, undo, redo, a layer shown or hidden), of the options or of the
// image followed starts a new measurement after a short pause and cancels the one running; a
// result not of the newest request is never shown. While it measures, what is shown is dimmed
// and a small indicator turns; nothing changes size or place. Nothing is measured while the
// window is hidden.

#pragma once

#include <starbench/image.h>
#include <starbench/star_field.h>

#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QComboBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QSettings;
class QVBoxLayout;

namespace starbench::app {

class BusyIndicator;
class ImageSession;

/// The profiles the windows offer.
enum class StarFieldProfile {
    /// A Moffat profile with its exponent fitted per star: the closest for most real stars.
    moffat,
    /// A Moffat profile with beta 4.
    moffat_beta_4,
    gaussian,
};

class StarFieldWindow : public QWidget {
    Q_OBJECT

  public:
    /// What one measurement measures.
    struct Request {
        std::shared_ptr<const Image> image;
        StarFieldOptions options;
        /// The scale of the document's header (the render does not carry the header).
        std::optional<ImagePixelScale> scale;
    };
    struct Result {
        StarFieldReport report;
        std::optional<ImagePixelScale> scale;
    };
    /// Measures and calls done afterwards on the GUI thread with the result, or with none and why
    /// (none and an empty text when cancelled). cancel asks it to stop. The window's default
    /// measures on the global pool; tests replace it to decide when each one ends.
    using Computation =
        std::function<void(Request request, std::shared_ptr<std::atomic<bool>> cancel,
                           std::function<void(std::optional<Result>, QString problem)> done)>;

    ~StarFieldWindow() override;

    StarFieldWindow(const StarFieldWindow&) = delete;
    StarFieldWindow& operator=(const StarFieldWindow&) = delete;
    StarFieldWindow(StarFieldWindow&&) = delete;
    StarFieldWindow& operator=(StarFieldWindow&&) = delete;

    /// The session of the active image, or null; followed unless another is pinned.
    void set_active_session(ImageSession* session);
    /// Pins the session (null: follows the active image again).
    void pin(ImageSession* session);
    /// The open images changed: the image box lists them again.
    void refresh_images();
    /// The session measured: the pinned one, or the active one.
    [[nodiscard]] ImageSession* session() const;
    [[nodiscard]] ImageSession* pinned() const { return pinned_.data(); }

    void set_profile(StarFieldProfile profile);
    [[nodiscard]] StarFieldProfile profile() const;

    /// Replaces how the stars are measured (for tests).
    void set_computation(Computation computation);
    /// Looks at once whether to measure, instead of a moment after a change (for tests).
    void update_now();
    /// Measures again after a short pause if anything changed.
    void schedule();

    /// The result shown, or null; and the image it is of.
    [[nodiscard]] const Result* result() const { return shown_ ? &shown_->result : nullptr; }
    [[nodiscard]] std::shared_ptr<const Image> result_image() const;
    /// A number that grows with each result shown, 0 while none is.
    [[nodiscard]] std::uint64_t result_number() const noexcept {
        return shown_ ? shown_number_ : 0;
    }
    /// Whether a newer measurement is running, so that what is shown is dimmed.
    [[nodiscard]] bool stale() const noexcept { return running_; }

    // The parts and the state of the window, for tests.
    [[nodiscard]] bool computing() const noexcept { return running_; }
    [[nodiscard]] std::size_t computations_started() const noexcept { return started_; }
    [[nodiscard]] QComboBox* image_box() const noexcept { return image_box_; }
    [[nodiscard]] QComboBox* profile_box() const noexcept { return profile_box_; }
    [[nodiscard]] QLabel* status_label() const noexcept { return status_; }
    [[nodiscard]] BusyIndicator* busy_indicator() const noexcept { return busy_; }

  signals:
    /// The size the window needs changed.
    void size_hint_changed();

  protected:
    /// name is the prefix of the object names and the settings group.
    StarFieldWindow(std::function<std::vector<ImageSession*>()> open_sessions, QSettings& store,
                    const QString& name, QWidget* parent);

    /// The grid of the choices (image and profile in rows 0 and 1; more may follow), the
    /// window's layout, and the row at the bottom after the status.
    [[nodiscard]] QGridLayout& choices() const { return *choices_; }
    [[nodiscard]] QVBoxLayout& outer() const { return *outer_; }
    [[nodiscard]] QHBoxLayout& bottom() const { return *bottom_; }
    [[nodiscard]] QSettings& store() const { return store_; }
    [[nodiscard]] const QString& name() const { return name_; }

    /// Lists the images and shows the empty state: called at the end of the constructor of the
    /// window that derives from this one, once its parts are there.
    void begin();
    /// Adds the window's own options to a request.
    virtual void complete_request(Request& request) const;
    /// Whether a change of the window's own options asks for a new measurement.
    [[nodiscard]] virtual bool same_options(const Request& a, const Request& b) const;
    /// What is shown changed: a result came, went, or became stale.
    virtual void shown_changed() = 0;
    /// The text of the status while a result is shown.
    [[nodiscard]] virtual QString result_status() const;
    void set_status(const QString& text, bool problem = false);

    void showEvent(QShowEvent* event) override;

  private:
    struct Shown {
        Request request;
        Result result;
    };

    void connect_session();
    [[nodiscard]] std::optional<Request> current_request() const;
    void start(Request request);
    void finished(std::uint64_t sequence, std::optional<Result> result, const QString& problem);
    void cancel_running();
    void forget();
    void update_busy();

    std::function<std::vector<ImageSession*>()> open_sessions_;
    QSettings& store_;
    QString name_;
    QPointer<ImageSession> active_;
    QPointer<ImageSession> pinned_;
    bool pinning_ = false;
    QString note_;
    QPointer<ImageSession> watched_;
    std::vector<QMetaObject::Connection> connections_;
    std::vector<QPointer<ImageSession>> listed_;
    Computation computation_;
    QTimer update_timer_;

    QVBoxLayout* outer_;
    QGridLayout* choices_;
    QHBoxLayout* bottom_;
    QComboBox* image_box_;
    QComboBox* profile_box_;
    BusyIndicator* busy_;
    QLabel* status_;

    std::optional<Shown> shown_;
    std::optional<Request> requested_;
    std::uint64_t sequence_ = 0;
    bool running_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::size_t started_ = 0;
    std::uint64_t shown_number_ = 0;
};

/// A number as the windows write it: in the C locale with the decimals given; a dash for NaN.
[[nodiscard]] QString star_number_text(double value, int decimals);

/// A field of a CSV file: in quotes, its quotes doubled, if it holds a comma, a quote or a line
/// break.
[[nodiscard]] QString star_csv_field(const QString& text);

} // namespace starbench::app
