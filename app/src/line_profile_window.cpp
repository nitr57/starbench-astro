// SPDX-License-Identifier: GPL-3.0-or-later

#include "line_profile_window.h"

#include "background.h"
#include "file_dialogs.h"
#include "form_layout.h"
#include "image_picking.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "line_profile_plot.h"
#include "mcp_tools.h"
#include "numbers.h"
#include "selection_tools.h"
#include "small_widgets.h"
#include "spacing.h"
#include "steady_text.h"
#include "style.h"
#include "transform_window.h"

#include <starbench/world_coordinates.h>

#include <QApplication>
#include <QChildEvent>
#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QThreadPool>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <variant>

namespace starbench::app {

namespace {

/// How long the window waits after a change of the image for more that come with it, in ms.
constexpr int coalesce_interval = 30;
/// How long a computation takes at the least before the old curve is dimmed, in ms.
constexpr int noticeable_time = 250;
/// How far the pointer moves, in widget pixels, before a press draws a line, as the selection
/// tools count it.
constexpr double drawn_distance = 3.0;
/// Half the size of the marks of the ends and of the ring at the sample read, in widget pixels;
/// with their outline they lie within the reach of the line.
constexpr double end_mark = 4.0;
constexpr double read_ring = 4.5;
/// From this magnitude on, and below the other, values are written in scientific notation.
constexpr double largest_fixed = 1.0e5;
constexpr double smallest_fixed = 1.0e-4;

/// The place of an axis's choice in the box of units.
constexpr int pixels_index = 0;
constexpr int arcseconds_index = 1;

QString value_text(double value) {
    if (!std::isfinite(value)) {
        return QStringLiteral("–");
    }
    const double size = std::abs(value);
    const bool fixed = value == 0.0 || (size >= smallest_fixed && size < largest_fixed);
    return number_locale().toString(value, fixed ? 'f' : 'e', fixed ? 6 : 4);
}

QString length_text(double length) { return number_locale().toString(length, 'f', 1); }

/// What a control does, after why it cannot do it now, if it cannot.
void explain(QWidget& widget, const QString& missing, const QString& text) {
    const QString tip = missing.isEmpty() ? text : missing + QLatin1Char(' ') + text;
    widget.setToolTip(tip);
    widget.setStatusTip(tip);
}

/// Whether a tool of the view has a shape in progress that goes on between the presses.
bool shape_in_progress(const ImageView& view) {
    const auto* tool = view.findChild<ShapeTool*>();
    return tool != nullptr && tool->drawing();
}

/// The part of the line from a to b that lies in a rectangle, if any does.
std::optional<QLineF> clipped(QPointF a, QPointF b, const QRectF& room) {
    double first = 0.0;
    double last = 1.0;
    const QPointF along = b - a;
    const auto cut = [&](double from, double step, double low, double high) {
        if (step == 0.0) {
            return from >= low && from <= high;
        }
        const double one = (low - from) / step;
        const double other = (high - from) / step;
        first = std::max(first, std::min(one, other));
        last = std::min(last, std::max(one, other));
        return first <= last;
    };
    if (!cut(a.x(), along.x(), room.left(), room.right()) ||
        !cut(a.y(), along.y(), room.top(), room.bottom())) {
        return std::nullopt;
    }
    return QLineF(a + first * along, a + last * along);
}

/// The width across the line. Up to 1 the engine reads the line itself, so the arrows and the wheel
/// stop at 1 on their way down, and from below lead to it.
class WidthBox final : public DecimalSpinBox {
  public:
    using DecimalSpinBox::DecimalSpinBox;

    void stepBy(int steps) override {
        interpretText();
        const double before = value();
        if (steps < 0 && before <= 1.0) {
            return;
        }
        const double after =
            steps > 0 && before < 1.0 ? static_cast<double>(steps) : before + steps * singleStep();
        setValue(std::max(1.0, after));
        selectAll();
    }

  protected:
    [[nodiscard]] StepEnabled stepEnabled() const override {
        StepEnabled enabled = DecimalSpinBox::stepEnabled();
        enabled.setFlag(StepDownEnabled, enabled.testFlag(StepDownEnabled) && value() > 1.0);
        return enabled;
    }
};

} // namespace

// --- The line on the image ----------------------------------------------------------------------

/// The line on the image: a child of the view of the image measured, over the image. Its mask is
/// the band around the line that belongs to the line, or the whole view while a line is drawn, so
/// that everything else on the image, the frames and marks of other windows included, gets its
/// events as without it. It stays above those frames, or it would get no press within them.
class LineProfileOverlay final : public PickingOverlay {
  public:
    LineProfileOverlay(LineProfileWindow& window, ImageView& view)
        : PickingOverlay(view), window_(window) {
        setObjectName(QStringLiteral("line_profile_overlay"));
        connect(&view, &ImageView::view_changed, this, &LineProfileOverlay::refresh);
        for (QObject* child : view.children()) {
            watch(child);
        }
        others_changed();
    }

    using PickingOverlay::view;

    [[nodiscard]] bool picking() const override { return window_.drawing(); }
    void stop_picking() override { window_.set_drawing(false); }

    /// The line, the state or the view changed.
    void refresh() {
        set_takes_clicks(window_.drawing() && !window_.waiting());
        setMask(window_.overlay_region());
        update();
        show_cursor();
    }

    /// Whether a button is down that the image or its tool got from here. The middle one only
    /// pans.
    [[nodiscard]] bool left_a_press() const { return (left_ & ~Qt::MiddleButton) != 0; }
    /// The program went to the background: a release elsewhere is not seen.
    void forget_presses() { left_ = Qt::NoButton; }

    void show_cursor() {
        if (panning_ || window_.space_ || shape_in_progress(view())) {
            unsetCursor();
        } else if (window_.dragging() ? window_.drag_->draws : window_.drawing()) {
            setCursor(Qt::CrossCursor);
        } else if (window_.hovered_ == ProfileGrip::whole) {
            setCursor(Qt::SizeAllCursor);
        } else if (window_.hovered_ != ProfileGrip::none) {
            setCursor(Qt::PointingHandCursor);
        } else {
            unsetCursor();
        }
    }

  protected:
    void others_changed() override {
        // A click for another window's pick is the pick's, also on the line.
        const bool picked = another_takes_clicks();
        setAttribute(Qt::WA_TransparentForMouseEvents, picked);
        if (picked && window_.drawing() && window_.overlay_ == this) {
            // It came to this image while picking: only one of them at a time.
            window_.set_drawing(false);
        }
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == &view()) {
            PickingOverlay::eventFilter(watched, event);
            if (event->type() == QEvent::Resize) {
                refresh();
            } else if (event->type() == QEvent::ChildAdded) {
                watch(static_cast<QChildEvent*>(event)->child());
                window_.update_timer_.start();
            } else if (event->type() == QEvent::ChildRemoved) {
                // Free Transform came or went.
                window_.update_timer_.start();
            }
        } else if (event->type() == QEvent::ZOrderChange) {
            raise();
        }
        return false;
    }

    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        window_.paint_line(painter);
    }

    void mousePressEvent(QMouseEvent* event) override {
        left_ &= event->buttons();
        if (event->button() == Qt::LeftButton && event->buttons() == Qt::LeftButton) {
            if (window_.space_) {
                panning_ = true;
                show_cursor();
                pan(*event);
                return;
            }
            if (window_.press(event->position())) {
                pressed_ = true;
                event->accept();
                return;
            }
        }
        left_ |= event->button();
        event->ignore();
        window_.look_again();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        // A release elsewhere is not seen.
        left_ &= event->buttons();
        if (panning_) {
            pan(*event);
            return;
        }
        if (pressed_) {
            window_.drag_to(event->position());
            // The middle button pans also during a drag.
            event->setAccepted(!event->buttons().testFlag(Qt::MiddleButton));
            return;
        }
        window_.hover(event->position());
        // The view reads the values under the pointer.
        event->ignore();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        left_ &= event->buttons();
        if (event->button() == Qt::LeftButton && panning_) {
            pan(*event);
            panning_ = false;
            show_cursor();
            return;
        }
        if (event->button() == Qt::LeftButton && pressed_) {
            // Also of a drag that Escape took back: the rest of the press is the line's.
            pressed_ = false;
            window_.release(event->position());
            event->accept();
            return;
        }
        event->ignore();
        window_.look_again();
    }

    void leaveEvent(QEvent* /*event*/) override { window_.hover(std::nullopt); }

  private:
    void watch(QObject* child) {
        if (child != this && child->isWidgetType()) {
            child->installEventFilter(this);
            // Above the new one, once it is there.
            QTimer::singleShot(0, this, &QWidget::raise);
        }
    }

    /// Hands an event of the left button with Space held to the view as one of the middle button,
    /// which pans whichever tool is chosen: the tools know of Space only while the view has the
    /// keyboard focus.
    void pan(QMouseEvent& event) {
        const auto as_middle = [](Qt::MouseButton button) {
            return button == Qt::LeftButton ? Qt::MiddleButton : button;
        };
        Qt::MouseButtons buttons = event.buttons();
        if (buttons.testFlag(Qt::LeftButton)) {
            buttons.setFlag(Qt::LeftButton, false);
            buttons.setFlag(Qt::MiddleButton);
        }
        QMouseEvent copy(event.type(), event.position(), event.scenePosition(),
                         event.globalPosition(), as_middle(event.button()), buttons,
                         event.modifiers(), event.pointingDevice());
        QCoreApplication::sendEvent(&view(), &copy);
        event.accept();
    }

    LineProfileWindow& window_;
    /// The left button went down on the line, or for a new one, and is still down.
    bool pressed_ = false;
    /// It went down with Space held.
    bool panning_ = false;
    /// The buttons that went down here for the image and are still down.
    Qt::MouseButtons left_;
};

// --- The window ---------------------------------------------------------------------------------

const char* const LineProfileWindow::settings_group = "line_profile_window";

LineProfileWindow::LineProfileWindow(std::function<std::vector<ImageSession*>()> open_sessions,
                                     QSettings& store, QWidget* parent)
    : QWidget(parent), open_sessions_(std::move(open_sessions)), store_(store) {
    setObjectName(QStringLiteral("line_profile_window"));
    setWindowTitle(tr("Line Profile"));
    computation_ = [this](Request request, std::function<void(Result, QString)> done) {
        run_in_background<Result>(
            *QThreadPool::globalInstance(), this,
            [request = std::move(request)](const std::function<void(double)>& /*progress*/) {
                LineProfileOptions options;
                options.width = request.width;
                options.spacing = 1.0;
                options.most_samples = profile_samples_maximum;
                const std::array<ProfilePoint, 2> path = request.line.path();
                return std::make_shared<const LineProfile>(
                    line_profile(*request.image, path, options));
            },
            [done = std::move(done)](Outcome<Result> outcome) {
                if (auto* result = std::get_if<Result>(&outcome)) {
                    done(std::move(*result), QString());
                    return;
                }
                done(nullptr, failure_message(std::get<Failure>(outcome)));
            });
    };
    update_timer_.setSingleShot(true);
    update_timer_.setInterval(coalesce_interval);
    connect(&update_timer_, &QTimer::timeout, this, &LineProfileWindow::refresh);
    dim_timer_.setSingleShot(true);
    dim_timer_.setInterval(noticeable_time);
    connect(&dim_timer_, &QTimer::timeout, this, [this] { set_dimmed(true); });

    store_.beginGroup(QString::fromLatin1(settings_group));
    const double width = store_.value(QStringLiteral("width"), 1.0).toDouble();
    arcseconds_ = store_.value(QStringLiteral("unit")).toString() == QLatin1String("arcsec");
    store_.endGroup();

    auto* outer = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer);

    // What is measured.
    auto* choices = new QGridLayout;
    form_layout::set_grid(*choices);
    auto* image_label = new QLabel(tr("Image"), this);
    image_box_ = new QComboBox(this);
    image_box_->setObjectName(QStringLiteral("line_profile_image"));
    // Names of any length do not change the window's width.
    image_box_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    image_box_->setMinimumContentsLength(24);
    explain(*image_box_, QString(),
            tr("The image measured: the active image, or another open image pinned "
               "here."));
    image_label->setBuddy(image_box_);
    choices->addWidget(image_label, 0, 0);
    choices->addWidget(image_box_, 0, 1);

    // The line.
    auto* line_label = new QLabel(tr("Line"), this);
    choices->addWidget(line_label, 1, 0);
    auto* line_row = new QHBoxLayout;
    form_layout::set_row(*line_row);
    draw_ = new QPushButton(tr("Draw on Image"), this);
    draw_->setObjectName(QStringLiteral("line_profile_draw"));
    draw_->setCheckable(true);
    set_button_look(*draw_, ButtonLook::normal);
    line_row->addWidget(draw_);
    line_row->addStretch(1);
    choices->addLayout(line_row, 1, 1);
    auto* ends_row = new QHBoxLayout;
    form_layout::set_row(*ends_row);
    const QString where = tr("In pixels of the image from its top left corner; the centre of the "
                             "first pixel is at 0.5, 0.5. An end may lie outside the image, by at "
                             "most its width or height; there are no values there.");
    const std::array<std::pair<QString, const char*>, 4> ends{{
        {tr("Start x"), "line_profile_start_x"},
        {tr("Start y"), "line_profile_start_y"},
        {tr("End x"), "line_profile_end_x"},
        {tr("End y"), "line_profile_end_y"},
    }};
    for (std::size_t i = 0; i < ends.size(); ++i) {
        auto* field = new DecimalSpinBox(this);
        field->setObjectName(QString::fromLatin1(ends[i].second));
        field->setDecimals(1);
        // As wide as the coordinates of a large image need, whatever the image.
        field->setRange(-99999.9, 99999.9);
        field->setSingleStep(1.0);
        explain(*field, QString(), where);
        auto* label = new QLabel(ends[i].first, this);
        label->setBuddy(field);
        if (i > 0) {
            ends_row->addSpacing(spacing::tight);
        }
        ends_row->addWidget(label);
        ends_row->addWidget(field);
        fields_[i] = field;
        connect(field, &QDoubleSpinBox::valueChanged, this, &LineProfileWindow::field_edited);
    }
    form_layout::set_one_width(fields_);
    for (DecimalSpinBox* field : fields_) {
        field->setFixedWidth(field->minimumWidth());
    }
    ends_row->addStretch(1);
    choices->addLayout(ends_row, 2, 1);

    // The options.
    auto* width_label = new QLabel(tr("Width"), this);
    width_ = new WidthBox(this);
    width_->setObjectName(QStringLiteral("line_profile_width"));
    width_->setDecimals(2);
    width_->setRange(McpTools::smallest_profile_step, profile_width_maximum);
    width_->setSingleStep(1.0);
    width_->setSuffix(tr(" px"));
    width_->setValue(width);
    explain(*width_, QString(),
            tr("The width across the line, in pixels: each value is the mean of the points "
               "across it, one pixel apart or closer. A wider line has less noise, and "
               "blurs what does not run at right angles to it. Up to 1, the line itself is "
               "read."));
    width_label->setBuddy(width_);
    choices->addWidget(width_label, 3, 0);
    auto* options_row = new QHBoxLayout;
    form_layout::set_row(*options_row);
    options_row->addWidget(width_);
    options_row->addSpacing(spacing::tight);
    auto* unit_label = new QLabel(tr("Distance in"), this);
    unit_ = new QComboBox(this);
    unit_->setObjectName(QStringLiteral("line_profile_unit"));
    unit_->addItem(tr("Pixels"));
    unit_->addItem(tr("Arcseconds"));
    unit_label->setBuddy(unit_);
    options_row->addWidget(unit_label);
    options_row->addWidget(unit_);
    options_row->addStretch(1);
    choices->addLayout(options_row, 3, 1);
    outer->addLayout(choices);
    outer->addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    // The plot and what is read off it.
    plot_ = new LineProfilePlot(this);
    outer->addWidget(plot_, 1);
    readout_ = new SteadyText(this);
    readout_->setObjectName(QStringLiteral("line_profile_readout"));
    readout_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    outer->addWidget(readout_);
    status_ = new SteadyText(this);
    status_->setObjectName(QStringLiteral("line_profile_status"));
    status_->set_least_lines(2);
    outer->addWidget(status_);

    // The commands.
    auto* bottom = new QHBoxLayout;
    form_layout::set_row(*bottom);
    busy_ = new BusyIndicator(this);
    busy_->setObjectName(QStringLiteral("line_profile_busy"));
    copy_ = new QPushButton(tr("Copy"), this);
    copy_->setObjectName(QStringLiteral("line_profile_copy"));
    save_ = new QPushButton(tr("Save as CSV..."), this);
    save_->setObjectName(QStringLiteral("line_profile_save"));
    bottom->addWidget(busy_);
    bottom->addStretch(1);
    bottom->addWidget(copy_);
    bottom->addWidget(save_);
    outer->addLayout(bottom);

    escape_ = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape_->setContext(Qt::WidgetWithChildrenShortcut);
    escape_->setEnabled(false);
    connect(escape_, &QShortcut::activated, this, [this] {
        // With the focus in this window Escape is no tool's, whatever is in progress on the image.
        if (!cancel_drag()) {
            set_drawing(false);
        }
    });

    connect(image_box_, &QComboBox::activated, this, [this](int index) {
        const auto listed = static_cast<std::size_t>(index - 1);
        pin(index > 0 && listed < listed_.size() ? listed_[listed].data() : nullptr);
    });
    connect(draw_, &QPushButton::toggled, this, &LineProfileWindow::set_drawing);
    connect(width_, &QDoubleSpinBox::valueChanged, this, [this] {
        store_options();
        message_.clear();
        refresh();
    });
    connect(unit_, &QComboBox::activated, this,
            [this](int index) { set_arcseconds(index == arcseconds_index); });
    connect(plot_, &LineProfilePlot::marker_changed, this, [this] {
        update_readout();
        if (overlay_ != nullptr) {
            overlay_->update();
        }
    });
    connect(copy_, &QPushButton::clicked, this, &LineProfileWindow::copy_table);
    connect(save_, &QPushButton::clicked, this, &LineProfileWindow::choose_csv_file);

    refresh_images();
    refresh();
}

LineProfileWindow::~LineProfileWindow() {
    set_watching_keys(false);
    if (filtered_ != nullptr) {
        filtered_->removeEventFilter(this);
    }
    drawing_ = false;
    delete overlay_.data();
    // The parts of the window are destroyed after its members; what they signal on the way must
    // not reach the window any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

// --- The image followed ------------------------------------------------------------------------

ImageSession* LineProfileWindow::session() const {
    return pinning_ ? pinned_.data() : active_.data();
}

void LineProfileWindow::set_active_session(ImageSession* session) {
    if (session == active_.data() && (pinning_ || session == watched_.data())) {
        return;
    }
    active_ = session;
    connect_session();
    refresh_images();
}

void LineProfileWindow::pin(ImageSession* session) {
    pinned_ = session;
    pinning_ = session != nullptr;
    connect_session();
    refresh_images();
}

void LineProfileWindow::refresh_images() {
    const QSignalBlocker blocker(image_box_);
    image_box_->clear();
    listed_.clear();
    const ImageSession* active = active_.data();
    image_box_->addItem(active != nullptr ? tr("Active image: %1").arg(active->name())
                                          : tr("Active image"));
    int current = 0;
    for (ImageSession* open : open_sessions_ ? open_sessions_() : std::vector<ImageSession*>{}) {
        listed_.emplace_back(open);
        image_box_->addItem(open->name());
        // The box lists the images anew when one is renamed or closed, whichever is measured.
        connect(open, &ImageSession::name_changed, this, &LineProfileWindow::refresh_images,
                Qt::UniqueConnection);
        connect(open, &QObject::destroyed, this, &LineProfileWindow::refresh_images,
                static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
        if (pinning_ && open == pinned_.data()) {
            current = static_cast<int>(listed_.size());
        }
    }
    image_box_->setCurrentIndex(current);
}

void LineProfileWindow::connect_session() {
    ImageSession* target = session();
    if (target == watched_.data() && (target == nullptr || !connections_.empty())) {
        return;
    }
    // Drawing is for one image: on the next one another window may be picking.
    end_drawing();
    cancel_drag();
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    watched_ = target;
    message_.clear();
    // The curve of another image.
    shown_.reset();
    if (target != nullptr) {
        // A step, undo or redo, a layer shown or hidden, a preview begun or ended.
        const auto changed = [this] {
            message_.clear();
            // The line must not lie on a preview in other coordinates until the timer ends.
            if (overlay_ != nullptr) {
                overlay_->refresh();
            }
            update_timer_.start();
        };
        connections_.push_back(connect(target, &ImageSession::shown_changed, this, changed));
        connections_.push_back(connect(target, &ImageSession::history_changed, this, changed));
        connections_.push_back(
            connect(target, &ImageSession::preview_owner_changed, this, changed));
        connections_.push_back(
            connect(target, &ImageSession::name_changed, this, &LineProfileWindow::refresh_images));
        connections_.push_back(connect(target, &QObject::destroyed, this, [this] {
            connections_.clear();
            shown_.reset();
            // After the main window has dropped the image from its list.
            QTimer::singleShot(0, this, [this] {
                const bool closed = pinning_ && pinned_.isNull();
                if (closed) {
                    pinning_ = false;
                }
                connect_session();
                refresh_images();
                if (closed) {
                    set_message(tr("The pinned image was closed; the window follows the active "
                                   "image again."),
                                false);
                }
                refresh();
            });
        }));
    }
    refresh();
}

QSize LineProfileWindow::image_size() const {
    const ImageSession* target = session();
    if (target == nullptr) {
        return {};
    }
    const Document& document = target->document();
    return {static_cast<int>(document.width()), static_cast<int>(document.height())};
}

bool LineProfileWindow::full_image() const {
    const ImageSession* target = session();
    return target != nullptr && target->image() != nullptr &&
           target->image()->width() == target->document().width() &&
           target->image()->height() == target->document().height();
}

bool LineProfileWindow::waiting() const {
    const ImageSession* target = session();
    if (target == nullptr) {
        return false;
    }
    const ImageSession::Shown shown = target->shown();
    if (shown.preview && shown.size_preview && !shown.preview_failed) {
        return true;
    }
    const ImageView* view = target_view();
    return view != nullptr && transform_shown_on(*view);
}

// --- The line and the options -------------------------------------------------------------------

std::optional<ProfileLine> LineProfileWindow::line() const {
    const auto found = lines_.find(session());
    if (found != lines_.end()) {
        const QSize size = image_size();
        for (const auto& [of, line] : found->second) {
            if (of == size) {
                return line;
            }
        }
    }
    return std::nullopt;
}

bool LineProfileWindow::line_put_away() const {
    const auto found = lines_.find(session());
    return found != lines_.end() && !found->second.empty() && !line();
}

void LineProfileWindow::keep_line(const ImageSession* session, QSize size,
                                  const std::optional<ProfileLine>& line) {
    if (session == nullptr) {
        return;
    }
    if (!lines_.contains(session)) {
        connect(session, &QObject::destroyed, this,
                [this](const QObject* closed) { lines_.erase(closed); });
    }
    auto& lines = lines_[session];
    std::erase_if(lines, [size](const auto& each) { return each.first == size; });
    if (line) {
        lines.emplace_back(size, *line);
    }
}

void LineProfileWindow::set_line(const ProfileLine& line) {
    const QSize size = image_size();
    if (size.isEmpty()) {
        return;
    }
    keep_line(
        session(), size,
        ProfileLine{profile_line_point(line.start, size), profile_line_point(line.end, size)});
    message_.clear();
    refresh();
}

void LineProfileWindow::field_edited() {
    // The user takes the line in hand elsewhere.
    drag_.reset();
    set_line(ProfileLine{QPointF(fields_[0]->value(), fields_[1]->value()),
                         QPointF(fields_[2]->value(), fields_[3]->value())});
}

double LineProfileWindow::line_width() const { return width_->value(); }

void LineProfileWindow::set_line_width(double width) { width_->setValue(width); }

bool LineProfileWindow::arcseconds() const { return arcseconds_ && pixel_scale_.has_value(); }

void LineProfileWindow::set_arcseconds(bool arcseconds) {
    arcseconds_ = arcseconds;
    message_.clear();
    store_options();
    refresh();
}

void LineProfileWindow::store_options() const {
    store_.beginGroup(QString::fromLatin1(settings_group));
    store_.setValue(QStringLiteral("width"), width_->value());
    store_.setValue(QStringLiteral("unit"),
                    arcseconds_ ? QStringLiteral("arcsec") : QStringLiteral("px"));
    store_.endGroup();
}

// --- Drawing and dragging on the image ----------------------------------------------------------

ImageView* LineProfileWindow::target_view() const {
    const ImageSession* target = session();
    auto* image = target != nullptr ? qobject_cast<ImageWindow*>(target->parent()) : nullptr;
    return image != nullptr ? &image->view() : nullptr;
}

QWidget* LineProfileWindow::overlay() const { return overlay_.data(); }

void LineProfileWindow::end_drawing() {
    drawing_ = false;
    explains_drawing_ = false;
    const QSignalBlocker blocker(draw_);
    draw_->setChecked(false);
}

void LineProfileWindow::set_drawing(bool drawing) {
    if (drawing && overlay_ == nullptr) {
        // No image to draw on, or the window is not shown.
        drawing = false;
    }
    if (drawing != drawing_) {
        if (drawing) {
            // One window draws or picks on an image at a time.
            PickingOverlay::stop_others(*target_view(), overlay_);
        } else {
            cancel_drag();
        }
        drawing_ = drawing;
        explains_drawing_ = drawing;
        hovered_ = ProfileGrip::none;
    }
    const QSignalBlocker blocker(draw_);
    draw_->setChecked(drawing_);
    update_overlay();
    update_hint();
}

ProfileGrip LineProfileWindow::grip_at(QPointF position) const {
    const ImageView* view = target_view();
    const std::optional<ProfileLine> there = line();
    if (view == nullptr || !there) {
        return ProfileGrip::none;
    }
    // The overlay gets no presses beyond the reach; its mask of whole pixels may lie a little
    // beyond it.
    return profile_grip_at(
        *there, position, [view](QPointF point) { return view->widget_point_of(point); },
        profile_line_reach + 1.5);
}

bool LineProfileWindow::press(QPointF position) {
    const ImageView* view = target_view();
    if (view == nullptr || waiting() || shape_in_progress(*view)) {
        return false;
    }
    Drag drag;
    drag.press = position;
    drag.session = session();
    drag.size = image_size();
    drag.before = line();
    if (drawing_) {
        drag.draws = true;
        drag.drag.grip = ProfileGrip::end;
        drag.drag.press = view->image_point_at(position);
    } else {
        const ProfileGrip grip = grip_at(position);
        if (grip == ProfileGrip::none) {
            return false;
        }
        drag.drag = {grip, *drag.before, view->image_point_at(position)};
    }
    drag_ = drag;
    update_overlay();
    update_hint();
    return true;
}

void LineProfileWindow::drag_to(QPointF position) {
    const ImageView* view = target_view();
    if (!drag_ || view == nullptr) {
        return;
    }
    if (drag_->session != session() || drag_->size != image_size() || waiting()) {
        // The image changed under the drag.
        cancel_drag();
        return;
    }
    if (!drag_->moved && drag_->draws && QLineF(drag_->press, position).length() < drawn_distance) {
        return;
    }
    drag_->moved = true;
    const QPointF point = view->image_point_at(position);
    set_line(drag_->draws ? drawn_profile_line(drag_->drag.press, point, drag_->size)
                          : dragged_profile_line(drag_->drag, point, drag_->size));
}

void LineProfileWindow::release(QPointF position) {
    drag_to(position);
    const bool drawn = drag_ && drag_->draws && drag_->moved;
    drag_.reset();
    if (drawn) {
        set_drawing(false);
    } else {
        update_overlay();
    }
    hover(position);
}

bool LineProfileWindow::cancel_drag() {
    if (!drag_) {
        return false;
    }
    const Drag drag = *drag_;
    drag_.reset();
    // Unless the image was closed under the drag.
    if (drag.session == watched_.data()) {
        keep_line(drag.session, drag.size, drag.before);
    }
    refresh();
    return true;
}

void LineProfileWindow::hover(std::optional<QPointF> position) {
    const ImageView* view = target_view();
    const bool possible = position && !drawing_ && !drag_ && view != nullptr && !waiting() &&
                          !shape_in_progress(*view);
    hovered_ = possible ? grip_at(*position) : ProfileGrip::none;
    explains_drawing_ = position.has_value();
    if (overlay_ != nullptr) {
        overlay_->show_cursor();
    }
    update_hint();
}

void LineProfileWindow::look_again() {
    if (!drawing_) {
        return;
    }
    QTimer::singleShot(0, this, [this] {
        if (overlay_ != nullptr) {
            overlay_->show_cursor();
        }
        update_hint();
    });
}

bool LineProfileWindow::takes_escape() const {
    if (drag_) {
        return true;
    }
    return drawing_ && !waiting() && overlay_ != nullptr && !overlay_->left_a_press() &&
           !shape_in_progress(overlay_->view());
}

void LineProfileWindow::update_hint() {
    QString hint;
    const ProfileGrip grip = drag_ ? drag_->drag.grip : hovered_;
    if (overlay_ == nullptr) {
        // Nothing on the image to explain.
    } else if (waiting()) {
        if (drawing_ || line()) {
            hint = tr("Line Profile: the image is shown in other coordinates by a preview or Free "
                      "Transform; the line and Draw on Image wait until it ends.");
        }
    } else if (drawing_) {
        if (!explains_drawing_) {
            // The pointer is elsewhere, perhaps over an image that is not measured.
        } else if (shape_in_progress(overlay_->view())) {
            hint = tr("Line Profile: finish or cancel the shape in progress first, then drag to "
                      "draw the line.");
        } else {
            hint = tr("Line Profile: drag with the left button to draw the line. Esc or a click "
                      "on the button stops drawing; the wheel zooms, Space held pans.");
        }
    } else if (grip == ProfileGrip::whole) {
        hint = tr("Line Profile: drag to move the whole line. Esc takes the drag back.");
    } else if (grip != ProfileGrip::none) {
        hint = tr("Line Profile: drag to move this end of the line. Esc takes the drag back.");
    }
    if (hint != hint_) {
        hint_ = hint;
        emit hint_changed(hint);
    }
}

void LineProfileWindow::update_overlay() {
    ImageView* view = isVisible() ? target_view() : nullptr;
    if (overlay_ != nullptr && overlay_->parentWidget() != view) {
        delete overlay_.data();
    }
    if (filtered_ != nullptr && filtered_.data() != view) {
        filtered_->removeEventFilter(this);
        filtered_ = nullptr;
    }
    if (view != nullptr && overlay_ == nullptr) {
        overlay_ = new LineProfileOverlay(*this, *view);
        overlay_->show();
    }
    if (view != nullptr && (filtered_ == nullptr || drawing_ || drag_)) {
        // Installed again, the filter is the first to see Escape.
        filtered_ = view;
        view->installEventFilter(this);
    }
    if (view == nullptr) {
        hovered_ = ProfileGrip::none;
        end_drawing();
    }
    escape_->setEnabled(drawing_ || drag_);
    set_watching_keys(view != nullptr && (drawing_ || line().has_value()));
    if (overlay_ != nullptr) {
        overlay_->refresh();
    }
}

void LineProfileWindow::set_watching_keys(bool watching) {
    if (watching == watching_keys_) {
        return;
    }
    watching_keys_ = watching;
    space_ = false;
    if (watching) {
        qApp->installEventFilter(this);
    } else {
        qApp->removeEventFilter(this);
    }
}

bool LineProfileWindow::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    // The keys of the whole program: Space held pans, wherever the focus is.
    if (watching_keys_ && (type == QEvent::KeyPress || type == QEvent::KeyRelease)) {
        if (const auto* key = static_cast<QKeyEvent*>(event); key->key() == Qt::Key_Space) {
            if (!key->isAutoRepeat() && space_ != (type == QEvent::KeyPress)) {
                space_ = type == QEvent::KeyPress;
                if (overlay_ != nullptr) {
                    overlay_->show_cursor();
                }
            }
            // Space does not press the button while the window draws: it is the pan's.
            return watched == draw_ && drawing_;
        }
    }
    if (watching_keys_ && type == QEvent::ApplicationDeactivate) {
        // A release elsewhere is not seen.
        space_ = false;
        if (overlay_ != nullptr) {
            overlay_->forget_presses();
        }
        return false;
    }
    if (watched != filtered_.data() ||
        (type != QEvent::ShortcutOverride && type != QEvent::KeyPress)) {
        return QWidget::eventFilter(watched, event);
    }
    // Escape over the image is the line's only while it is drawn or dragged, and first of all a
    // tool's that has a shape in progress.
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() != Qt::Key_Escape || !takes_escape()) {
        // A key may end the shape in progress.
        look_again();
        return false;
    }
    if (type == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    if (!cancel_drag()) {
        set_drawing(false);
    }
    return true;
}

QRegion LineProfileWindow::overlay_region() const {
    // An empty mask would be none: a place outside the view stands for nothing.
    const QRegion nothing(-2, -2, 1, 1);
    const ImageView* view = target_view();
    if (view == nullptr || waiting()) {
        return nothing;
    }
    if (drawing_) {
        return QRegion(view->rect());
    }
    const std::optional<ProfileLine> there = line();
    if (!there) {
        return nothing;
    }
    const QPointF start = view->widget_point_of(there->start);
    const QPointF end = view->widget_point_of(there->end);
    constexpr double reach = profile_line_reach;
    QRegion region;
    for (const QPointF end_point : {start, end}) {
        const QRectF around(end_point.x() - reach, end_point.y() - reach, 2.0 * reach, 2.0 * reach);
        if (around.intersects(QRectF(view->rect()))) {
            region += QRegion(around.toAlignedRect(), QRegion::Ellipse);
        }
    }
    // The band around the part in sight.
    const QRectF room = QRectF(view->rect()).adjusted(-reach, -reach, reach, reach);
    const std::optional<QLineF> seen = clipped(start, end, room);
    if (const double length = QLineF(start, end).length(); seen && length > 0.0) {
        const QPointF along = (end - start) / length;
        const QPointF across = QPointF(-along.y(), along.x()) * reach;
        QPolygonF band;
        band << seen->p1() + across << seen->p2() + across << seen->p2() - across
             << seen->p1() - across;
        region += QRegion(band.toPolygon());
    }
    region &= view->rect();
    return region.isEmpty() ? nothing : region;
}

void LineProfileWindow::paint_line(QPainter& painter) const {
    const ImageView* view = target_view();
    const std::optional<ProfileLine> there = line();
    if (view == nullptr || !there || waiting()) {
        return;
    }
    const QPointF start = view->widget_point_of(there->start);
    const QPointF end = view->widget_point_of(there->end);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF room = QRectF(view->rect())
                            .adjusted(-profile_line_reach, -profile_line_reach, profile_line_reach,
                                      profile_line_reach);
    // White over black, to be seen on every image: the line, a disc at its start and a square at
    // its end.
    if (const std::optional<QLineF> seen = clipped(start, end, room)) {
        painter.setPen(QPen(Qt::black, 3.0));
        painter.drawLine(*seen);
        painter.setPen(QPen(Qt::white, 1.0));
        painter.drawLine(*seen);
    }
    painter.setPen(QPen(Qt::black, 1.5));
    painter.setBrush(Qt::white);
    painter.drawEllipse(start, end_mark, end_mark);
    painter.drawRect(
        QRectF(end.x() - end_mark, end.y() - end_mark, 2.0 * end_mark, 2.0 * end_mark));
    // The sample read off the plot, if the plot is of this line.
    const std::optional<std::size_t> read = plot_->marker();
    if (read && shown_ && shown_->request.line == *there) {
        const ProfilePoint& point = shown_->result->samples[*read].point;
        const QPointF at = view->widget_point_of(QPointF(point.x, point.y));
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(Qt::black, 4.0));
        painter.drawEllipse(at, read_ring, read_ring);
        painter.setPen(QPen(accent_colour(), 2.0));
        painter.drawEllipse(at, read_ring, read_ring);
    }
}

// --- Computing ----------------------------------------------------------------------------------

void LineProfileWindow::set_computation(Computation computation) {
    computation_ = std::move(computation);
}

void LineProfileWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refresh();
}

void LineProfileWindow::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    cancel_drag();
    refresh();
}

void LineProfileWindow::update_now() { refresh(); }

void LineProfileWindow::refresh() {
    update_timer_.stop();
    if (drag_ && (drag_->size != image_size() || waiting())) {
        // The image changed under the drag; refresh comes back here.
        cancel_drag();
        return;
    }
    update_scale();
    update_fields();
    measure();
    update_status();
    update_readout();
    update_overlay();
    update_hint();
}

std::optional<LineProfileWindow::Request> LineProfileWindow::wanted() const {
    const std::optional<ProfileLine> there = line();
    if (!isVisible() || !there || !(there->length() > 0.0) || !full_image()) {
        return std::nullopt;
    }
    return Request{session()->image(), *there, width_->value()};
}

void LineProfileWindow::measure() {
    const std::optional<Request> request = wanted();
    if (failed_ && (!request || failed_->first != *request)) {
        failed_.reset();
    }
    if (!request || failed_) {
        if (isVisible()) {
            shown_.reset();
        }
    } else if (!running_ && (!shown_ || shown_->request != *request)) {
        running_ = request;
        ++started_;
        // Counted from the first computation the curve waits for, not from each one of a drag.
        if (!dim_timer_.isActive() && !plot_->dimmed()) {
            dim_timer_.start();
        }
        computation_(*request, [window = QPointer<LineProfileWindow>(this),
                                request = *request](Result result, const QString& problem) {
            if (window != nullptr) {
                window->finished(request, std::move(result), problem);
            }
        });
    }
    if (!request || failed_ || (shown_ && shown_->request == *request)) {
        // What is shown is what is wanted, whatever an older computation still does.
        dim_timer_.stop();
        set_dimmed(false);
    }
    const Result result = profile();
    plot_->set_profile(result, shown_ ? shown_->request.image->channels() : 0);
}

void LineProfileWindow::finished(const Request& request, Result result, const QString& problem) {
    running_.reset();
    // Only what is wanted now is shown: the line, the width or the image may have changed since.
    if (const std::optional<Request> now = wanted(); now && *now == request) {
        if (result != nullptr && !result->samples.empty()) {
            shown_ = Measured{request, std::move(result)};
        } else {
            failed_ = std::pair{request, problem};
        }
    }
    // Starts the newest request that came meanwhile, if there is one.
    refresh();
}

void LineProfileWindow::set_dimmed(bool dimmed) {
    plot_->set_dimmed(dimmed);
    busy_->set_busy(dimmed);
    const bool current = shown_.has_value() && !dimmed;
    copy_->setEnabled(current);
    save_->setEnabled(current);
    const QString missing = current  ? QString()
                            : dimmed ? tr("The profile is still being measured.")
                                     : tr("There is no profile yet.");
    explain(*copy_, missing,
            tr("Copies the values along the line as a table, its columns separated by tabs."));
    explain(*save_, missing,
            tr("Saves the values along the line as a CSV file, after lines that name the image, "
               "the line and the width."));
}

// --- What is shown ------------------------------------------------------------------------------

LineProfileWindow::Result LineProfileWindow::profile() const {
    return shown_ ? shown_->result : nullptr;
}

void LineProfileWindow::update_scale() {
    pixel_scale_.reset();
    if (const ImageSession* target = session(); target != nullptr) {
        if (const auto solution = read_world_coordinates(target->document().metadata()).solution) {
            if (const double scale = solution->pixel_scale(); std::isfinite(scale) && scale > 0.0) {
                pixel_scale_ = scale;
            }
        }
    }
    const QSignalBlocker blocker(unit_);
    unit_->setCurrentIndex(arcseconds() ? arcseconds_index : pixels_index);
    unit_->setEnabled(pixel_scale_.has_value());
    const QString tip =
        pixel_scale_
            ? tr("The unit of the distance. Arcseconds use one scale for the whole image, %1 "
                 "arcsec per pixel from its astrometric solution: an approximation, since the "
                 "scale changes a little over the field.")
                  .arg(number_locale().toString(*pixel_scale_, 'g', 4))
            : tr("Arcseconds need an astrometric solution, which this image does not have: Plate "
                 "Solve finds it.");
    explain(*unit_, QString(), tip);
    plot_->set_scale(arcseconds() ? pixel_scale_ : std::nullopt);
}

void LineProfileWindow::update_fields() {
    const QSize size = image_size();
    const ProfileLine there = line().value_or(ProfileLine{});
    const std::array<double, 4> values{there.start.x(), there.start.y(), there.end.x(),
                                       there.end.y()};
    for (std::size_t i = 0; i < fields_.size(); ++i) {
        const double extent = i % 2 == 0 ? size.width() : size.height();
        const QSignalBlocker blocker(fields_[i]);
        fields_[i]->setEnabled(!size.isEmpty());
        if (!size.isEmpty()) {
            fields_[i]->setRange(-extent, 2.0 * extent);
        }
        if (fields_[i]->value() != values[i]) {
            fields_[i]->setValue(values[i]);
        }
    }
    const bool possible = !size.isEmpty() && target_view() != nullptr;
    draw_->setEnabled(possible);
    explain(*draw_, possible ? QString() : tr("There is no image to draw on."),
            tr("Draw on Image: then drag with the left button on the image to draw the line. Esc "
               "or a click on the button stops drawing; the wheel zooms and Space held pans as "
               "always. Later, drag an end of the line or the line itself to move it."));
}

void LineProfileWindow::set_message(const QString& text, bool problem) {
    message_ = text;
    message_problem_ = problem;
    update_status();
}

void LineProfileWindow::update_status() {
    const ImageSession* target = session();
    const std::optional<ProfileLine> there = line();
    const ImageSession::Shown seen = target != nullptr ? target->shown() : ImageSession::Shown{};
    // Whether the line has no value at all, and none of its samples lies on the image.
    bool none = false;
    bool outside = false;
    if (shown_) {
        const auto& samples = shown_->result->samples;
        const auto width = static_cast<double>(shown_->request.image->width());
        const auto height = static_cast<double>(shown_->request.image->height());
        none = std::all_of(samples.begin(), samples.end(),
                           [](const ProfileSample& s) { return s.count == 0; });
        outside = std::none_of(samples.begin(), samples.end(), [&](const ProfileSample& s) {
            return s.point.x >= 0.0 && s.point.y >= 0.0 && s.point.x < width && s.point.y < height;
        });
    }
    const bool drawing_waits = !there && waiting();
    QString text;
    bool problem = false;
    if (!message_.isEmpty()) {
        text = message_;
        problem = message_problem_;
    } else if (target == nullptr) {
        text = tr("No image");
    } else if (!full_image()) {
        text = tr("The image is shown reduced: the profile is measured once its full image is "
                  "ready.");
    } else if (drawing_waits) {
        text = tr("The image is shown in other coordinates by a preview or Free Transform: drawing "
                  "waits until it ends.");
    } else if (line_put_away()) {
        text = tr("The image has another size than when the line was drawn, so the line is put "
                  "away. Undo or redo to that size brings it back, or draw a new one.");
    } else if (!there) {
        text = tr("No line yet");
    } else if (!(there->length() > 0.0)) {
        text = tr("The line has no length: its ends are at the same place.");
        problem = true;
    } else if (failed_) {
        text = tr("The profile could not be computed: %1").arg(failed_->second);
        problem = true;
    } else if (waiting()) {
        text = tr("The image is shown in other coordinates by a preview or Free Transform: the "
                  "line waits until it ends. The values are those of the image.");
    } else if (none) {
        text = outside ? tr("No sample of the line lies on the image.")
                       : tr("The image holds no values along the line.");
        problem = true;
    } else if (seen.preview && !seen.preview_failed) {
        text = tr("A preview is shown: the profile is of the image, not of the preview.");
    } else if (shown_) {
        const LineProfile& profile = *shown_->result;
        text = arcseconds() ? tr("Length %1 px (%2 arcsec), %3 samples")
                                  .arg(length_text(profile.length),
                                       length_text(profile.length * *pixel_scale_))
                                  .arg(profile.samples.size())
                            : tr("Length %1 px, %2 samples")
                                  .arg(length_text(profile.length))
                                  .arg(profile.samples.size());
    }
    status_->setText(text);
    QPalette colours = status_->palette();
    colours.setColor(QPalette::WindowText, problem ? problem_colour() : secondary_text_colour());
    status_->setPalette(colours);
    plot_->set_note(
        target == nullptr ? tr("Open an image to measure along a line on it.")
        : there           ? QString()
        : drawing_waits
            ? tr("Set the ends of the line to measure along in the four fields above.")
            : tr("Press Draw on Image and drag on the image to draw the line to measure along, "
                 "or set its ends in the four fields above."));
    set_dimmed(plot_->dimmed());
}

void LineProfileWindow::update_readout() {
    const std::optional<std::size_t> read = plot_->marker();
    if (!shown_ || !read || *read >= shown_->result->samples.size()) {
        readout_->setText(shown_ ? tr("Point at the plot, or use Left and Right in it, to read "
                                      "the values.")
                                 : QString());
        return;
    }
    const ProfileSample& sample = shown_->result->samples[*read];
    QStringList parts;
    parts << (arcseconds() ? tr("%1 arcsec").arg(length_text(sample.distance * *pixel_scale_))
                           : tr("%1 px").arg(length_text(sample.distance)));
    parts << tr("x %1, y %2").arg(length_text(sample.point.x), length_text(sample.point.y));
    if (sample.count == 0) {
        parts << tr("no value");
    } else if (sample.values.size() == 3) {
        const std::array<QString, 3> letters{tr("R", "red"), tr("G", "green"), tr("B", "blue")};
        for (std::size_t c = 0; c < letters.size(); ++c) {
            parts << letters[c] + QLatin1Char(' ') + value_text(sample.values[c]);
        }
    } else {
        for (std::size_t c = 0; c < sample.values.size(); ++c) {
            const QString value = value_text(sample.values[c]);
            // Channels without a name go by their number, as in the file.
            parts << (sample.values.size() == 1 ? value
                                                : QStringLiteral("%1: %2").arg(c + 1).arg(value));
        }
    }
    readout_->setText(parts.join(QStringLiteral(" · ")));
}

// --- Copy and CSV -------------------------------------------------------------------------------

QString LineProfileWindow::tab_separated_text() const {
    if (!shown_) {
        return {};
    }
    return QString::fromUtf8(
        profile_table(*shown_->result, shown_->request.image->channels(), pixel_scale_, '\t'));
}

QByteArray LineProfileWindow::csv_text() const {
    const ImageSession* target = session();
    if (!shown_ || target == nullptr) {
        return {};
    }
    return profile_csv(*shown_->result, shown_->request.image->channels(),
                       ProfileSource{.image = target->name(),
                                     .file = QFileInfo(target->file_path()).fileName(),
                                     .line = shown_->request.line,
                                     .width = shown_->request.width,
                                     .pixel_scale = pixel_scale_});
}

bool LineProfileWindow::may_export() {
    refresh();
    const std::optional<Request> now = wanted();
    if (shown_ && now && shown_->request == *now) {
        // An earlier click that came too soon is made good.
        set_message(QString(), false);
        return true;
    }
    if (now && running_) {
        // It stays until the user does something else: the values may be there in a moment, and
        // the word must be read all the same.
        set_message(tr("The profile was still being measured, so nothing was copied or saved. Try "
                       "again."),
                    true);
    } else {
        set_message(tr("There is no profile to copy or save."), true);
    }
    return false;
}

bool LineProfileWindow::save_csv(const QString& file_path) {
    if (!may_export()) {
        return false;
    }
    const QByteArray text = csv_text();
    const QString name = QFileInfo(file_path).fileName();
    QSaveFile file(file_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        set_message(tr("%1 could not be written: %2").arg(name, file.errorString()), true);
        return false;
    }
    set_message(tr("Saved as %1.").arg(name), false);
    return true;
}

void LineProfileWindow::choose_csv_file() {
    if (!may_export()) {
        return;
    }
    const QPointer<LineProfileWindow> window(this);
    const QPointer<ImageSession> target = session();
    store_.beginGroup(QString::fromLatin1(settings_group));
    QString folder = store_.value(QStringLiteral("folder")).toString();
    store_.endGroup();
    if (folder.isEmpty() && target != nullptr && !target->file_path().isEmpty()) {
        folder = QFileInfo(target->file_path()).absolutePath();
    }
    const QString name =
        target != nullptr ? tr("%1 line profile.csv").arg(target->name()) : tr("line profile.csv");
    const QString chosen = file_dialogs::save_file(
        this, tr("Save Line Profile as CSV"),
        folder.isEmpty() ? name : folder + QLatin1Char('/') + name, tr("CSV files (*.csv)"));
    // The window may have gone while the dialog was open.
    if (window == nullptr || chosen.isEmpty()) {
        return;
    }
    store_.beginGroup(QString::fromLatin1(settings_group));
    store_.setValue(QStringLiteral("folder"), QFileInfo(chosen).absolutePath());
    store_.endGroup();
    if (target.isNull() || session() != target.data()) {
        // The name chosen is for the image there was.
        set_message(tr("The image measured is no longer the same, so nothing was saved."), true);
        return;
    }
    // The image or the line may have changed while the dialog was open.
    save_csv(chosen);
}

void LineProfileWindow::copy_table() {
    if (may_export()) {
        QGuiApplication::clipboard()->setText(tab_separated_text());
    }
}

} // namespace starbench::app
