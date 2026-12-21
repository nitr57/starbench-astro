// SPDX-License-Identifier: GPL-3.0-or-later

// Make Master, a dialogue of the calibration window (calibration_window.h): combines a list of
// bias, dark, flat or flat-dark frames into a master file with combine_frames
// (starbench/frame_combination.h) and its options as they are: the rejection, the normalisation
// (multiplicative for flats, none for the others at first) and a master subtracted from every
// frame first (the master bias of the calibration window, for darks or flats). The master is
// written with 32-bit floating-point samples to the file chosen; the calibration window then
// takes it as its master of that kind. A master bias can be modelled as well (Superbias,
// starbench/superbias.h): the model is written next to it, named after it with _superbias, and
// the calibration window takes the model in its place.
//
// The rejection and combination run on the device of the Device menu when the work starts, as
// in the Integration window, with the same master bit for bit (combine_frames).
//
// The frames are added with the buttons (folders with their subfolders, searched on a thread of
// the pool), from the File Browser (Browse...) or dropped on the list, and Review... opens Frame
// Review on them, as in the windows of frames; Add Files and Add Folder start in the folder the
// dialogue used last, which it keeps for itself. The master file is named after its kind and
// what the header of the first frame says (master_flat_L_2026-11-13.fits) in the folder given,
// until it is chosen or typed. A master flat subtracts the master bias by default where one is
// given. The dialogue does not block the calibration window. What keeps Make from starting is
// said in the message line, and the control under the pointer says what it does in its tooltip. The
// work runs on a thread of the pool with a progress bar and Cancel in place of Make, the one
// primary button; closing the dialogue cancels it and hides it until the work has ended, so that a
// master written before the cancellation is still taken. Make asks before it replaces a file: for
// the master and for its model, each on its own, whichever exists when Make is clicked; the write
// replaces no file it did not ask about, so a file that appears while the work goes on stays, and
// that file is not written. Nothing asked carries over to the next Make. When the master is written
// but its model is cancelled or fails, the dialogue says so and the calibration window takes the
// master.

#pragma once

#include "frame_workspace.h"

#include "calibration_options.h"
#include "integration_run.h"
#include "steady_text.h"

#include <QDialog>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>

class QComboBox;
class QLabel;
class QLineEdit;
class QCheckBox;
class QListWidget;
class QProgressBar;
class QSettings;
class QPushButton;
class QSpinBox;
class QThreadPool;

namespace starbench::app {

class FrameReviewButtons;
class HelpTip;
class Log;

namespace preprocessing {
struct Frame;
} // namespace preprocessing

class MakeMasterDialog : public QDialog {
    Q_OBJECT

  public:
    void set_open_sessions(OpenSessions sessions, const QString& bias_image);
    void open_images_changed();

    /// kind is bias, dark, flat or flat_dark. bias is the calibration window's master bias,
    /// offered for subtraction from darks and flats; folder where the master goes at first;
    /// store keeps the folder the dialogue adds frames from (none: nothing is kept).
    MakeMasterDialog(calibration::Master kind, QThreadPool& pool, Log& log, const QString& bias,
                     const QString& folder, QWidget* parent = nullptr, QSettings* store = nullptr);
    ~MakeMasterDialog() override;

    MakeMasterDialog(const MakeMasterDialog&) = delete;
    MakeMasterDialog& operator=(const MakeMasterDialog&) = delete;
    MakeMasterDialog(MakeMasterDialog&&) = delete;
    MakeMasterDialog& operator=(MakeMasterDialog&&) = delete;

    [[nodiscard]] calibration::Master kind() const noexcept { return kind_; }

    /// Adds the files, and the image files in the folders, searched on a thread of the pool;
    /// files in the list already are left out.
    void add_files(const QStringList& paths);
    /// Whether folders are being searched.
    [[nodiscard]] bool reading() const noexcept { return reads_pending_ > 0; }
    [[nodiscard]] QStringList frames() const;

    [[nodiscard]] QString output_file() const;
    /// Sets the file to write.
    void set_output_file(const QString& file);

    /// Asks whether the file, which exists, may be replaced; by default a question in a message
    /// box. For tests.
    void set_replace_question(std::function<bool(const QString& file)> question) {
        replace_question_ = std::move(question);
    }
    /// Called on the work's thread with each fraction of its progress, before the progress bar
    /// hears of it: up to 0.85 the master, after that its model. For tests.
    void set_progress_hook(std::function<void(double fraction)> hook) {
        progress_hook_ = std::move(hook);
    }

    /// Where the rejection and combination run: the device source's choice when the work
    /// starts, opened from the pool; the CPU without a source.
    void set_device_source(std::function<IntegrationDevice()> source) {
        device_source_ = std::move(source);
    }

    /// Starts the combination; false, with the reason in the message line, if it cannot start.
    bool make();
    void cancel();
    [[nodiscard]] bool running() const noexcept { return running_; }

    // The parts, for tests.
    [[nodiscard]] QListWidget* frame_list() const noexcept { return list_; }
    [[nodiscard]] QComboBox* rejection_box() const noexcept { return rejection_; }
    [[nodiscard]] QComboBox* normalisation_box() const noexcept { return normalisation_; }
    [[nodiscard]] QComboBox* subtract_box() const noexcept { return subtract_; }
    /// The superbias of a master bias: none, columns, rows, or both; null for other kinds.
    [[nodiscard]] QComboBox* superbias_box() const noexcept { return superbias_; }
    [[nodiscard]] QSpinBox* superbias_layers_box() const noexcept { return superbias_layers_; }
    [[nodiscard]] QPushButton* make_button() const noexcept { return make_button_; }
    [[nodiscard]] QPushButton* cancel_button() const noexcept { return cancel_button_; }
    [[nodiscard]] SteadyText* message_label() const noexcept { return message_; }
    [[nodiscard]] HelpTip* explanation() const noexcept { return explanation_; }

  signals:
    void image_made(const std::shared_ptr<Image>& image, const QString& base);
    /// The master was written to the file.
    void made(starbench::app::calibration::Master kind, const QString& file);
    /// The work ended: done, failed or cancelled.
    void making_finished();
    /// The files and folders added so far are in the list.
    void reading_finished();

  protected:
    void closeEvent(QCloseEvent* event) override;
    void reject() override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    FrameWorkspace* workspace_ = nullptr;
    void watch_for_help(QWidget* widget, const QString& text);
    void show_explanation(const QString& text);
    void suggest_name(const preprocessing::Frame& first);
    void update_state();
    void show_message(const QString& text, bool problem);
    void choose_output();

    calibration::Master kind_;
    QThreadPool& pool_;
    Log& log_;
    QString bias_;
    QString folder_;
    QSettings* store_ = nullptr;
    int reads_pending_ = 0;
    /// Whether the master file was chosen or typed, which ends the suggestions.
    bool output_chosen_ = false;
    /// Whether the message line says why Make cannot start.
    bool reason_shown_ = false;
    bool running_ = false;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::function<IntegrationDevice()> device_source_;
    std::function<bool(const QString& file)> replace_question_;
    std::function<void(double fraction)> progress_hook_;
    /// Closed while the work ran: hidden, and closed once the work is done, so that the window
    /// still hears of a master written before the work was cancelled.
    bool close_when_done_ = false;

    QListWidget* list_ = nullptr;
    QLabel* count_ = nullptr;
    QPushButton* remove_button_ = nullptr;
    QPushButton* clear_button_ = nullptr;
    QComboBox* rejection_ = nullptr;
    QComboBox* normalisation_ = nullptr;
    QComboBox* subtract_ = nullptr;
    QComboBox* superbias_ = nullptr;
    QSpinBox* superbias_layers_ = nullptr;
    QCheckBox* sites_ = nullptr;
    QLineEdit* overscan_ = nullptr;
    QCheckBox* large_flats_ = nullptr;
    QLineEdit* output_ = nullptr;
    QPushButton* choose_button_ = nullptr;
    SteadyText* message_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPushButton* cancel_button_ = nullptr;
    QPushButton* close_button_ = nullptr;
    QPushButton* make_button_ = nullptr;
    FrameReviewButtons* review_buttons_ = nullptr;
    HelpTip* explanation_ = nullptr;
    std::vector<QWidget*> inputs_;
};

} // namespace starbench::app
