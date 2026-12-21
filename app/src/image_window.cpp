// SPDX-License-Identifier: GPL-3.0-or-later

#include "image_window.h"

#include "display_stretch.h"
#include "icons.h"
#include "image_session.h"
#include "image_thumbnail.h"
#include "image_view.h"
#include "image_view_layout.h"
#include "plate_solve.h"
#include "source_texts.h"
#include "spacing.h"
#include "style.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDrag>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionTitleBar>
#include <QThreadPool>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

/// The number of the next window, for the data of drags.
quint64 next_serial = 1;

ImageWindow::DragRunner& drag_runner() {
    static ImageWindow::DragRunner runner;
    return runner;
}

/// Lays out the widget's children now, so that the sizes read next are the ones shown.
void settle(QWidget* widget) {
    if (widget != nullptr && widget->layout() != nullptr) {
        widget->layout()->activate();
    }
}

/// A sample value for the status line: six significant digits, which keep the detail of the
/// faint values of linear images.
QString sample_text(float value) {
    if (std::isnan(value)) {
        return QStringLiteral("NaN");
    }
    return QString::number(static_cast<double>(value), 'g', 6);
}

QString zoom_text(double scale) {
    const double percent = scale * 100.0;
    const int decimals = percent < 10.0 ? 2 : (percent < 100.0 ? 1 : 0);
    return QString::number(percent, 'f', decimals) + QStringLiteral(" %");
}

/// The words that say why a name was refused, beside a warning symbol in the colour of
/// problems, on a box of the bar colour over the image.
class RenameProblem final : public QLabel {
  public:
    explicit RenameProblem(QWidget* parent) : QLabel(parent) {
        setObjectName(QStringLiteral("image_rename_problem"));
        setTextFormat(Qt::PlainText);
        setWordWrap(true);
        QPalette colours = palette();
        colours.setColor(QPalette::WindowText, text_colour());
        setPalette(colours);
        setContentsMargins(air + symbol + air, spacing::tight, air, spacing::tight);
    }

  protected:
    void paintEvent(QPaintEvent* event) override {
        {
            QPainter painter(this);
            painter.fillRect(rect(), bar_colour());
            painter.setPen(QPen(quiet_border_colour(), 1.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
            // The symbol beside the first line of the words.
            const double top = contentsMargins().top() + (fontMetrics().height() - symbol) / 2.0;
            draw_icon(painter, Icon::warning, QRectF(air, top, symbol, symbol), problem_colour());
        }
        QLabel::paintEvent(event);
    }

  private:
    static constexpr int air = 6;
    static constexpr int symbol = 16;
};

} // namespace

ImageWindow::ImageWindow(ImageSession* session, QWidget* parent)
    : QWidget(parent), session_(session), serial_(next_serial++) {
    session_->setParent(this);
    strip_ = new ImageWindowStrip(this);
    view_ = new ImageView(*session_, this);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(strip_);
    // The view with its scroll bars (image_view_layout.h).
    view_layout_ = new ImageViewLayout(*view_, *this);
    layout->addLayout(view_layout_, 1);

    connect(strip_, &ImageWindowStrip::command_triggered, this, &ImageWindow::run);
    connect(&strip_->tab(), &ImageNameTab::rename_requested, this, &ImageWindow::start_rename);
    connect(&strip_->tab(), &ImageNameTab::drag_requested, this, &ImageWindow::start_drag);
    connect(&strip_->tab(), &ImageNameTab::menu_requested, this, &ImageWindow::show_menu);
    connect(strip_, &ImageWindowStrip::step_requested, this,
            [this](int step) { emit step_requested(step); });
    connect(view_, &ImageView::view_changed, this, &ImageWindow::update_info);
    connect(view_, &ImageView::pointer_moved, this, &ImageWindow::show_pointer);
    connect(session_, &ImageSession::shown_changed, this, [this] {
        solution_ = read_world_coordinates(session_->document().metadata()).solution;
        update_info();
        update_title();
        show_pointer(pointer_);
    });
    connect(session_, &ImageSession::busy_changed, this, &ImageWindow::update_info);
    connect(session_, &ImageSession::quick_preview_changed, this, &ImageWindow::update_info);
    connect(session_, &ImageSession::step_text_changed, this, &ImageWindow::update_info);
    connect(session_, &ImageSession::active_layer_changed, this, &ImageWindow::update_info);
    connect(session_, &ImageSession::modified_changed, this, &ImageWindow::update_title);
    connect(session_, &ImageSession::file_path_changed, this, [this] {
        update_title();
        update_name();
    });
    connect(session_, &ImageSession::name_changed, this, [this] {
        update_title();
        update_name();
        show_pointer(pointer_);
    });
    solution_ = read_world_coordinates(session_->document().metadata()).solution;
    update_title();
    update_name();
    update_info();
    show_pointer(std::nullopt);
}

ImageWindow::~ImageWindow() {
    // The view and the session are destroyed after the window's members; what they signal on the
    // way must not reach the window any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
    if (watched_ != nullptr) {
        watched_->removeEventFilter(this);
    }
    if (waited_area_ != nullptr) {
        waited_area_->removeEventFilter(this);
    }
    // The picture is a child of the floating window, which may outlive the window.
    delete thumbnail_;
}

bool ImageWindow::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::ParentChange:
        // The tab says whether the floating window is the active one.
        disconnect(activation_);
        if (QMdiSubWindow* sub = sub_window()) {
            activation_ =
                connect(sub, &QMdiSubWindow::windowStateChanged, this,
                        [this](Qt::WindowStates /*old*/, Qt::WindowStates now) {
                            strip_->tab().update();
                            // A new window that opened maximised is fitted when it
                            // is first restored.
                            if (new_corner_ && waited_area_ == nullptr &&
                                (now & (Qt::WindowMaximized | Qt::WindowMinimized)) == 0) {
                                QMetaObject::invokeMethod(this, &ImageWindow::fit_new_window,
                                                          Qt::QueuedConnection);
                            }
                        });
        }
        strip_->tab().update();
        watch_sub_window();
        // The picture for the minimised window lies in the floating window, beside this one.
        if (QMdiSubWindow* sub = sub_window();
            sub != nullptr && (thumbnail_ == nullptr || thumbnail_->parentWidget() != sub)) {
            delete thumbnail_;
            thumbnail_ = new ImageThumbnail(*session_, *view_, *QThreadPool::globalInstance(), sub);
            thumbnail_->hide();
        }
        break;
    case QEvent::Enter:
        // The pointer left the title bar for the window's contents.
        set_hovered_cell(-1);
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

// --- Minimised ----------------------------------------------------------------------------------

ImageThumbnail* ImageWindow::thumbnail() const { return thumbnail_; }

QWidget* ImageWindow::minimised_face() const { return thumbnail_; }

// --- The title bar ------------------------------------------------------------------------------

QString ImageWindow::pointer_text() const {
    QStringList texts;
    for (const TitleBarField& field : title_.readout) {
        texts << field.text;
    }
    return texts.join(QStringLiteral("  "));
}

QString ImageWindow::info_text() const {
    QStringList texts;
    for (const TitleBarCell& cell : title_.cells) {
        texts << cell.text;
    }
    return texts.join(QStringLiteral("  |  "));
}

QRect ImageWindow::title_label() const {
    QMdiSubWindow* sub = sub_window();
    // No bar (a maximised window whose bar the menu bar took), or a bar with the title.
    if (sub == nullptr || sub->isMinimized() || !isVisible() || mapTo(sub, QPoint(0, 0)).y() <= 0) {
        return {};
    }
    // The options of the bar as the floating window gives them to the style.
    QStyleOptionTitleBar option;
    option.initFrom(sub);
    option.subControls = QStyle::SC_All;
    option.titleBarFlags = sub->windowFlags();
    option.titleBarState = static_cast<int>(sub->windowState());
    const int height = sub->style()->pixelMetric(QStyle::PM_TitleBarHeight, &option, sub);
    option.rect = QRect(0, 0, sub->width(), height);
    return sub->style()->subControlRect(QStyle::CC_TitleBar, &option, QStyle::SC_TitleBarLabel,
                                        sub);
}

QStringList ImageWindow::title_cells() const {
    QStringList texts;
    const QRect label = title_label();
    if (label.isEmpty()) {
        return texts;
    }
    const TitleBarLayout layout =
        lay_out_title_bar(title_, QFontMetrics(sub_window()->font()), label);
    for (const auto& [index, rect] : layout.cells) {
        texts << title_.cells[index].text;
    }
    return texts;
}

std::optional<std::size_t> ImageWindow::title_cell_at(QPoint point) const {
    const QRect label = title_label();
    if (label.isEmpty() || !label.contains(point)) {
        return std::nullopt;
    }
    const TitleBarLayout layout =
        lay_out_title_bar(title_, QFontMetrics(sub_window()->font()), label);
    for (const auto& [index, rect] : layout.cells) {
        if (rect.contains(point)) {
            return index;
        }
    }
    return std::nullopt;
}

void ImageWindow::update_title_bar() {
    QMdiSubWindow* sub = sub_window();
    if (sub == nullptr || sub->isMinimized()) {
        return;
    }
    const int top = mapTo(sub, QPoint(0, 0)).y();
    if (top > 0) {
        sub->update(QRect(0, 0, sub->width(), top));
    }
}

void ImageWindow::watch_sub_window() {
    QMdiSubWindow* sub = sub_window();
    if (sub == watched_) {
        return;
    }
    if (watched_ != nullptr) {
        watched_->removeEventFilter(this);
    }
    watched_ = sub;
    if (sub != nullptr) {
        // The floating window follows the pointer over its bar for its buttons; the cells need
        // that too.
        sub->setMouseTracking(true);
        sub->installEventFilter(this);
    }
}

void ImageWindow::set_stretch_guide(TitleButtonGuide guide) {
    if (title_.button_guide != guide) {
        title_.button_guide = guide;
        update_title_bar();
    }
}

void ImageWindow::set_hovered_cell(int index) {
    if (title_.hovered != index) {
        title_.hovered = index;
        update_title_bar();
    }
}

bool ImageWindow::title_bar_event(QEvent* event) {
    const auto button_at = [this](QPoint point) {
        const auto cell = title_cell_at(point);
        if (!cell || !title_.cells[*cell].clickable) {
            return PressedCell::none;
        }
        return *cell == stretch_cell_ ? PressedCell::stretch : PressedCell::selection;
    };
    const auto can_toggle_selection = [this] {
        return !session_->busy() && !session_->shown().selection_preview &&
               session_->document().selection().has_value();
    };
    switch (event->type()) {
    case QEvent::ToolTip: {
        const auto* help = static_cast<QHelpEvent*>(event);
        const QRect label = title_label();
        if (label.isEmpty() || !label.contains(help->pos())) {
            return false;
        }
        const TitleBarLayout layout =
            lay_out_title_bar(title_, QFontMetrics(sub_window()->font()), label);
        QString tip;
        for (const auto& [index, rect] : layout.cells) {
            if (rect.contains(help->pos())) {
                const TitleBarCell& cell = title_.cells[index];
                tip = cell.tip.isEmpty() ? cell.text : cell.tip;
            }
        }
        if (tip.isEmpty() && layout.readout.contains(help->pos()) && layout.readout_cut) {
            tip = pointer_text();
        }
        if (tip.isEmpty()) {
            return false;
        }
        QToolTip::showText(help->globalPos(), tip, sub_window());
        return true;
    }
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const auto cell = mouse->buttons() == Qt::NoButton
                              ? title_cell_at(mouse->position().toPoint())
                              : std::nullopt;
        set_hovered_cell(cell && title_.cells[*cell].clickable ? static_cast<int>(*cell) : -1);
        return false;
    }
    case QEvent::WindowDeactivate:
        pressed_cell_ = PressedCell::none;
        [[fallthrough]];
    case QEvent::Leave:
        set_hovered_cell(-1);
        return false;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        const auto button = button_at(mouse->position().toPoint());
        pressed_cell_ = PressedCell::none;
        if (button == PressedCell::none ||
            (mouse->button() != Qt::LeftButton && mouse->button() != Qt::RightButton)) {
            return false;
        }
        // Consuming the press keeps the title bar from dragging or maximising the window.
        // Make its image active before any menu command resolves its target.
        if (QMdiSubWindow* sub = sub_window(); sub != nullptr && sub->mdiArea() != nullptr) {
            sub->mdiArea()->setActiveSubWindow(sub);
        }
        if (mouse->button() == Qt::RightButton) {
            if (button == PressedCell::stretch) {
                emit display_stretch_window_requested();
            } else {
                emit selection_menu_requested(mouse->globalPosition().toPoint());
            }
        } else if (button == PressedCell::stretch || can_toggle_selection()) {
            pressed_cell_ = button;
        }
        return true;
    }
    case QEvent::ContextMenu:
        // The right press already opened the requested menu or window.
        return button_at(static_cast<QContextMenuEvent*>(event)->pos()) != PressedCell::none;
    case QEvent::MouseButtonRelease: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton || pressed_cell_ == PressedCell::none) {
            return false;
        }
        const auto pressed = std::exchange(pressed_cell_, PressedCell::none);
        if (button_at(mouse->position().toPoint()) == pressed) {
            if (pressed == PressedCell::stretch) {
                view_->set_display_stretch(!view_->display_stretch());
            } else if (can_toggle_selection()) {
                emit selection_toggle_requested();
            }
        }
        return true;
    }
    default:
        return false;
    }
}

// --- A newly opened window ----------------------------------------------------------------------

void ImageWindow::open_whole(QPoint corner) {
    new_corner_ = corner;
    QMdiSubWindow* sub = sub_window();
    if (sub == nullptr || sub->mdiArea() == nullptr) {
        new_corner_.reset();
        view_->zoom_to_whole_ratio_fit();
        return;
    }
    QWidget* area = sub->mdiArea()->viewport();
    if (!area->isVisible()) {
        // The workspace gets its size when the main window is shown: fitted then.
        if (waited_area_ != area) {
            if (waited_area_ != nullptr) {
                waited_area_->removeEventFilter(this);
            }
            waited_area_ = area;
            area->installEventFilter(this);
        }
        return;
    }
    fit_new_window();
}

void ImageWindow::fit_new_window() {
    if (waited_area_ != nullptr) {
        waited_area_->removeEventFilter(this);
        waited_area_ = nullptr;
    }
    QMdiSubWindow* sub = sub_window();
    if (!new_corner_ || sub == nullptr || sub->mdiArea() == nullptr) {
        return;
    }
    if (sub->isMaximized() || sub->isMinimized()) {
        // The workspace shows it maximised, as the windows there are: the image fits into it at
        // a whole ratio, and the window is fitted to it when it is first restored.
        view_->zoom_to_whole_ratio_fit();
        return;
    }
    const QPoint corner = *new_corner_;
    new_corner_.reset();
    settle(sub);
    settle(this);
    // What the frame, the title bar and the strip take around the view and its bars.
    const QSize around = sub->size() - view_layout_->room();
    const QSize area = sub->mdiArea()->viewport()->size();
    const QSize room(std::max(1, area.width() - corner.x() - new_window_air - around.width()),
                     std::max(1, area.height() - corner.y() - new_window_air - around.height()));
    // The largest of 1:1, 1:2, 1:3 ... at which the whole image fits, as Zoom to Whole-Ratio Fit
    // chooses it.
    const double scale = view_->fitting_scale(QSizeF(room) * view_->devicePixelRatioF(),
                                              ImageView::Fit::whole_ratio);
    const QSize wanted = (view_->size_for(scale) + around)
                             .boundedTo(area)
                             .expandedTo(sub->minimumSizeHint())
                             .expandedTo(view_layout_->minimumSize() + around);
    QPoint position = corner;
    position.setX(std::clamp(position.x(), 0, std::max(0, area.width() - wanted.width())));
    position.setY(std::clamp(position.y(), 0, std::max(0, area.height() - wanted.height())));
    sub->setGeometry(QRect(position, wanted));
    settle(sub);
    settle(this);
    // The view hugs the image: fitting the view at a whole ratio gives the zoom chosen, and goes
    // on fitting by that rule when the window is resized, as after the command.
    view_->zoom_to_whole_ratio_fit();
}

void ImageWindow::update_name() {
    QStringList lines{session_->name()};
    if (session_->file_path().isEmpty()) {
        lines << tr("Not saved to a file yet.");
    } else {
        // Also for the name the image has from its file, which lacks the folder and extension.
        // An XISF file says whether it is a project with the layers or a flat picture.
        const QString contents = session_->file_contents_text();
        lines << (contents.isEmpty() ? tr("File: %1").arg(session_->file_text())
                                     : tr("File: %1 (%2)").arg(session_->file_text(), contents));
    }
    if (compared_) {
        lines << tr("Compared: zoom and position follow the other compared images.");
    }
    lines << tr("Double-click to rename the image. Drag the tab onto the empty workspace to make "
                "a copy of it, onto another image to add it there as a layer, onto another "
                "image's name tab to show that image as this one is shown, or onto a layer of "
                "another image in the layers panel to make it that layer's mask.");
    strip_->set_name(session_->name(), lines.join(QLatin1Char('\n')));
}

// --- View commands ------------------------------------------------------------------------------

void ImageWindow::run(ViewCommand command) {
    switch (command) {
    case ViewCommand::fit_window_to_image:
        fit_window_to_image();
        break;
    case ViewCommand::zoom_to_fit:
        zoom_to_fit();
        break;
    case ViewCommand::zoom_to_whole_ratio_fit:
        zoom_to_whole_ratio_fit();
        break;
    case ViewCommand::actual_pixels:
        zoom_actual_pixels();
        break;
    }
}

QMdiSubWindow* ImageWindow::sub_window() const {
    return qobject_cast<QMdiSubWindow*>(parentWidget());
}

std::optional<QSize> ImageWindow::room_for_view() const {
    QMdiSubWindow* sub = sub_window();
    if (sub == nullptr || sub->mdiArea() == nullptr || sub->isMaximized() || sub->isMinimized()) {
        return std::nullopt;
    }
    settle(sub);
    settle(const_cast<ImageWindow*>(this));
    // What the frame, the title bar and the strip take around the view and its bars.
    const QSize around = sub->size() - view_layout_->room();
    const QSize area = sub->mdiArea()->viewport()->size();
    return QSize(std::max(1, area.width() - around.width()),
                 std::max(1, area.height() - around.height()));
}

void ImageWindow::resize_view_to(QSize size) {
    QMdiSubWindow* sub = sub_window();
    if (sub == nullptr || sub->mdiArea() == nullptr) {
        return;
    }
    const QSize around = sub->size() - view_layout_->room();
    const QSize area = sub->mdiArea()->viewport()->size();
    const QSize wanted = (size + around)
                             .boundedTo(area)
                             .expandedTo(sub->minimumSizeHint())
                             .expandedTo(view_layout_->minimumSize() + around);
    QPoint position = sub->pos();
    position.setX(std::clamp(position.x(), 0, std::max(0, area.width() - wanted.width())));
    position.setY(std::clamp(position.y(), 0, std::max(0, area.height() - wanted.height())));
    sub->setGeometry(QRect(position, wanted));
    settle(sub);
    settle(this);
}

void ImageWindow::fit_window_to_image() {
    QMdiSubWindow* sub = sub_window();
    if (sub == nullptr || sub->mdiArea() == nullptr) {
        emit message(tr("The window does not float in the workspace: its size stays."));
        return;
    }
    if (sub->isMaximized()) {
        emit message(tr("The window is maximised and takes the whole workspace: restore it to "
                        "fit it to the image."));
        return;
    }
    if (sub->isMinimized()) {
        emit message(tr("The window is minimised: restore it to fit it to the image."));
        return;
    }
    const double scale = view_->scale();
    const QPointF centre = view_->image_point_at(QPointF(view_->width(), view_->height()) / 2.0);
    resize_view_to(view_->size_for(scale));
    // A view that fits by a rule fits the image again when the window changes; where the
    // workspace limited the window that gives another zoom, but the zoom stays as it was.
    if (view_->scale() != scale) {
        view_->set_scale_at_centre(scale);
    }
    if (view_->fit() == ImageView::Fit::none) {
        view_->center_on(centre);
    }
}

void ImageWindow::zoom_and_fit_window(bool whole_ratio) {
    const auto fit = [this, whole_ratio] {
        if (whole_ratio) {
            view_->zoom_to_whole_ratio_fit();
        } else {
            view_->zoom_to_fit();
        }
    };
    const std::optional<QSize> room = room_for_view();
    if (!room) {
        fit();
        return;
    }
    const double scale =
        view_->fitting_scale(QSizeF(*room) * view_->devicePixelRatioF(),
                             whole_ratio ? ImageView::Fit::whole_ratio : ImageView::Fit::whole);
    resize_view_to(view_->size_for(scale));
    fit();
}

void ImageWindow::zoom_to_fit() { zoom_and_fit_window(false); }

void ImageWindow::zoom_to_whole_ratio_fit() { zoom_and_fit_window(true); }

void ImageWindow::zoom_actual_pixels() { view_->zoom_actual_pixels(); }

// --- Names --------------------------------------------------------------------------------------

QString ImageWindow::rename(const QString& name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return tr("The name cannot be empty.");
    }
    if (trimmed.size() > longest_name) {
        return tr("A name has at most %1 characters.").arg(longest_name);
    }
    const bool control = std::any_of(trimmed.begin(), trimmed.end(), [](QChar c) {
        return c.category() == QChar::Other_Control || c.category() == QChar::Separator_Line ||
               c.category() == QChar::Separator_Paragraph;
    });
    if (control) {
        return tr("A name cannot hold line breaks or other control characters.");
    }
    if (name_check_) {
        const QString problem = name_check_(trimmed);
        if (!problem.isEmpty()) {
            return problem;
        }
    }
    {
        // The windows follow the new name in the user's language, also for an MCP call.
        const TranslatedTexts translated;
        session_->set_name(trimmed, trimmed != session_->default_name());
    }
    return {};
}

void ImageWindow::start_rename() {
    if (rename_field_ != nullptr) {
        rename_field_->setFocus(Qt::OtherFocusReason);
        rename_field_->selectAll();
        return;
    }
    auto* field = new QLineEdit(this);
    field->setObjectName(QStringLiteral("image_rename"));
    field->setAccessibleName(tr("Name of the image"));
    field->setMaxLength(longest_name);
    field->setText(session_->name());
    field->selectAll();
    field->setToolTip(tr("Enter takes the name; Escape keeps the old one."));
    auto* problem = new RenameProblem(this);
    problem->hide();
    rename_field_ = field;
    rename_problem_ = problem;
    field->installEventFilter(this);
    connect(field, &QLineEdit::returnPressed, this, [this] {
        if (rename_field_ == nullptr) {
            return;
        }
        const QString why = rename(rename_field_->text());
        if (why.isEmpty()) {
            finish_rename();
            return;
        }
        rename_problem_->setText(why);
        rename_problem_->show();
        place_rename_field();
    });
    connect(field, &QLineEdit::textEdited, this, [this] {
        if (rename_problem_ != nullptr) {
            rename_problem_->hide();
        }
    });
    place_rename_field();
    field->show();
    field->raise();
    field->setFocus(Qt::OtherFocusReason);
}

void ImageWindow::place_rename_field() {
    if (rename_field_ == nullptr) {
        return;
    }
    const int left = strip_->width() + 2;
    const int widest = std::max(60, width() - left - 4);
    const int wanted = rename_field_->fontMetrics().horizontalAdvance(rename_field_->text()) + 32;
    const int field_width = std::min(std::max(wanted, 180), widest);
    rename_field_->setGeometry(left, 2, field_width, rename_field_->sizeHint().height());
    if (rename_problem_ != nullptr && !rename_problem_->isHidden()) {
        const int problem_width = std::min(std::max(field_width, 240), widest);
        rename_problem_->setGeometry(left, rename_field_->geometry().bottom() + 2, problem_width,
                                     rename_problem_->heightForWidth(problem_width));
        rename_problem_->raise();
    }
}

void ImageWindow::finish_rename() {
    if (rename_field_ == nullptr) {
        return;
    }
    QLineEdit* field = rename_field_;
    rename_field_ = nullptr;
    const bool focused = field->hasFocus();
    field->removeEventFilter(this);
    field->disconnect(this);
    field->hide();
    field->deleteLater();
    if (rename_problem_ != nullptr) {
        rename_problem_->hide();
        rename_problem_->deleteLater();
        rename_problem_ = nullptr;
    }
    if (focused) {
        view_->setFocus(Qt::OtherFocusReason);
    }
}

void ImageWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    place_rename_field();
    // The strip has been laid out: the tab may have given way, or come back.
    if (!title_.values) {
        show_pointer(pointer_);
    }
}

bool ImageWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == watched_ && watched_ != nullptr && title_bar_event(event)) {
        return true;
    }
    if (watched == waited_area_ && waited_area_ != nullptr &&
        (event->type() == QEvent::Show || event->type() == QEvent::Resize) &&
        waited_area_->isVisible()) {
        // Queued: the workspace lays out its windows as it is shown.
        QMetaObject::invokeMethod(this, &ImageWindow::fit_new_window, Qt::QueuedConnection);
        waited_area_->removeEventFilter(this);
        waited_area_ = nullptr;
    }
    if (watched == rename_field_ && rename_field_ != nullptr) {
        if (event->type() == QEvent::KeyPress &&
            static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            finish_rename();
            return true;
        }
        // Leaving the field gives up, except for its own context menu.
        if (event->type() == QEvent::FocusOut &&
            static_cast<QFocusEvent*>(event)->reason() != Qt::PopupFocusReason) {
            finish_rename();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ImageWindow::show_menu(QPoint global) {
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("image_name_menu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction* rename_action = menu->addAction(tr("&Rename..."), this, &ImageWindow::start_rename);
    rename_action->setObjectName(QStringLiteral("rename_image"));
    QAction* duplicate =
        menu->addAction(tr("&Duplicate"), this, [this] { emit duplicate_requested(); });
    duplicate->setObjectName(QStringLiteral("duplicate_image"));
    QAction* with_history = menu->addAction(tr("Duplicate with Hi&story"), this,
                                            [this] { emit duplicate_with_history_requested(); });
    with_history->setObjectName(QStringLiteral("duplicate_image_with_history"));
    menu->addSeparator();
    QAction* compare = menu->addAction(tr("&Compare"));
    compare->setObjectName(QStringLiteral("compare_image"));
    compare->setCheckable(true);
    compare->setChecked(compared_);
    compare->setStatusTip(tr("Keeps this image at the zoom and position of the other compared "
                             "images (View › Compare Images)."));
    connect(compare, &QAction::toggled, this, [this](bool on) { emit compare_requested(on); });
    menu->popup(global);
}

// --- Comparing -----------------------------------------------------------------------------------

void ImageWindow::set_compared(bool compared) {
    if (compared != compared_) {
        compared_ = compared;
        strip_->set_comparing(compared);
        update_name();
    }
}

// --- Dragging the name tab -----------------------------------------------------------------------

QMimeData* ImageWindow::mime_data() const {
    auto* mime = new QMimeData;
    // The program and the window: a drop names a window of this run only.
    mime->setData(QString::fromLatin1(mime_type),
                  QByteArray::number(QCoreApplication::applicationPid()) + ' ' +
                      QByteArray::number(serial_));
    return mime;
}

ImageWindow* ImageWindow::dragged(const QMimeData& data, const std::vector<ImageWindow*>& windows) {
    const QList<QByteArray> parts = data.data(QString::fromLatin1(mime_type)).split(' ');
    if (parts.size() != 2) {
        return nullptr;
    }
    bool ok = false;
    const qint64 program = parts[0].toLongLong(&ok);
    if (!ok || program != QCoreApplication::applicationPid()) {
        return nullptr;
    }
    const quint64 serial = parts[1].toULongLong(&ok);
    if (!ok) {
        return nullptr;
    }
    const auto found = std::find_if(windows.begin(), windows.end(), [serial](ImageWindow* window) {
        return window != nullptr && window->serial_ == serial;
    });
    return found != windows.end() ? *found : nullptr;
}

void ImageWindow::set_drag_runner(DragRunner runner) { drag_runner() = std::move(runner); }

void ImageWindow::start_drag(QPoint /*at*/) {
    emit drag_started();
    ImageNameTab& tab = strip_->tab();
    auto* drag = new QDrag(&tab);
    drag->setMimeData(mime_data());
    const QPixmap picture = tab.drag_picture();
    drag->setPixmap(picture);
    // The pointer holds the picture at the start of the name.
    drag->setHotSpot(QPoint(8, static_cast<int>(picture.deviceIndependentSize().height() / 2.0)));
    // The window may be closed while the drag runs.
    const QPointer<ImageWindow> guarded(this);
    Qt::DropAction ended = Qt::IgnoreAction;
    if (drag_runner()) {
        ended = drag_runner()(*drag);
        drag->deleteLater();
    } else {
        // Escape cancels the drag; Qt deletes the drag object when the drag has ended.
        ended = drag->exec(Qt::CopyAction, Qt::CopyAction);
    }
    if (guarded != nullptr) {
        emit drag_ended(ended);
    }
}

void ImageWindow::update_title() {
    // The mark of a selection is words, as in the view and the status line.
    QString mark =
        session_->document().selection() ? QLatin1Char(' ') + tr("(selection)") : QString();
    // A project says so: saving it keeps its layers.
    if (session_->file_contents() == FileContents::project) {
        mark += QLatin1Char(' ') + tr("(project)");
    }
    setWindowTitle(session_->name() + mark + QStringLiteral("[*]"));
    setWindowModified(session_->modified());
}

void ImageWindow::update_info() {
    const auto shown = session_->shown();
    const Image& image = *shown.image;
    QString channels;
    if (image.channels() == 1) {
        channels = tr("mono");
    } else if (image.channels() == 3) {
        channels = tr("RGB");
    } else {
        channels = tr("%n channels", nullptr, static_cast<int>(image.channels()));
    }
    const DisplayStretch stretch = view_->shown_display_stretch();
    const bool preview = shown.preview_result || shown.quick;
    // A preview that changes the size says that its size is the preview's, a reduced one how
    // far it is reduced.
    const Document& document = session_->document();
    const std::shared_ptr<const QuickPreview> quick =
        shown.quick ? session_->quick_preview() : nullptr;
    QString size = QStringLiteral("%1 × %2").arg(image.width()).arg(image.height());
    if (quick && quick->grid.stride > 1) {
        size = tr("preview 1/%1 of %2 × %3")
                   .arg(quick->grid.stride)
                   .arg(document.width())
                   .arg(document.height());
    } else if (preview &&
               (image.width() != document.width() || image.height() != document.height())) {
        size = tr("preview %1 × %2 of %3 × %4")
                   .arg(image.width())
                   .arg(image.height())
                   .arg(document.width())
                   .arg(document.height());
    }
    // The cells from left to right. When the bar is too narrow, whole cells give way by their
    // rank, lowest first: whether the image is plate solved (its tooltip has the solution), the
    // colour model, the size, the display stretch, the layers, the zoom and what is going on.
    // The selection keeps its place beside the window buttons even with the overlay hidden.
    std::vector<TitleBarCell> cells;
    cells.push_back({zoom_text(view_->scale()), QStringLiteral("00.00 %"), 6, {}, 1.0});
    cells.push_back({size, {}, 2, {}, 1.0});
    cells.push_back({channels, {}, 1, {}, 1.0});
    if (solution_) {
        cells.push_back({tr("plate solved"),
                         {},
                         0,
                         solution_summary(*solution_, document.width(), document.height()),
                         1.0});
    }
    // The cell says the switch, and whether the channels are stretched each by itself, which
    // hides a colour cast; a click switches the display stretch (title_bar_event).
    stretch_cell_ = cells.size();
    cells.push_back({display_stretch_text(stretch),
                     {},
                     4,
                     display_stretch_explanation(stretch, preview),
                     1.0,
                     true,
                     TitleSelection::none,
                     stretch.on && !stretch.aside});
    if (document.layer_count() > 1) {
        // What processes act on: the active layer by the target rule.
        const auto layers = static_cast<int>(document.layer_count());
        const auto target = target_name(document);
        cells.push_back({target ? tr("%n layer(s), acting on %1", nullptr, layers).arg(*target)
                                : tr("%n layer(s), none to act on", nullptr, layers),
                         {},
                         5,
                         {},
                         1.0});
    }
    if (session_->busy()) {
        // A long text (a running step) never makes the window wider: it is cut at its start,
        // and its end, the latest news, stays.
        cells.push_back({session_->busy_text(), {}, 7, {}, 0.4});
    }
    if (shown.selection.weights) {
        TitleBarCell status;
        status.rank = 8;
        if (shown.selection_preview) {
            status.selection = TitleSelection::preview;
            status.text = tr("selection: preview");
        } else if (!shown.selection.enabled) {
            status.selection = TitleSelection::off;
            status.text = tr("selection: off");
        } else if (shown.selection.inverted) {
            status.selection = TitleSelection::inverted;
            status.text = tr("selection: on, inverted");
        } else {
            status.selection = TitleSelection::on;
            status.text = tr("selection: on");
        }
        status.clickable = true;
        status.checked = !shown.selection_preview && shown.selection.enabled;
        status.tip = status.text + QLatin1Char('\n');
        if (!shown.selection_preview && !session_->busy()) {
            status.tip += shown.selection.enabled ? tr("Click to disable the selection.")
                                                  : tr("Click to enable the selection.");
            status.tip += QLatin1Char(' ');
        }
        status.tip += tr("Right-click to open the Selection menu.");
        cells.push_back(std::move(status));
    }
    title_.cells = std::move(cells);
    if (title_.hovered >= static_cast<int>(title_.cells.size())) {
        title_.hovered = -1;
    }
    update_title_bar();
}

void ImageWindow::show_pointer(std::optional<QPoint> pixel) {
    pointer_ = pixel;
    const ImageSession::Shown shown = session_->shown();
    const Image& image = *shown.image;
    if (!pixel || static_cast<std::size_t>(pixel->x()) >= image.width() ||
        static_cast<std::size_t>(pixel->y()) >= image.height()) {
        // In a window too short for the name tab the bar names the image instead.
        title_.readout = {{strip_->tab().isHidden() ? session_->name()
                                                    : tr("Point at the image to read its values."),
                           {}}};
        title_.values = false;
        update_title_bar();
        return;
    }
    const auto x = static_cast<std::size_t>(pixel->x());
    const auto y = static_cast<std::size_t>(pixel->y());
    // Each field keeps the room of its widest value, so that the fields after it stay in place
    // while the pointer moves: the coordinates as many digits as the image is wide and high,
    // the samples six significant digits with a sign and a small exponent.
    const auto digits = [](std::size_t extent) {
        return QString(QString::number(std::max<std::size_t>(extent, 1) - 1).size(),
                       QLatin1Char('0'));
    };
    std::vector<TitleBarField> fields{
        {QStringLiteral("x %1").arg(x), QStringLiteral("x ") + digits(image.width())},
        {QStringLiteral("y %1").arg(y), QStringLiteral("y ") + digits(image.height())}};
    // The sky of the pixel's centre; not in a preview of another size, whose pixels the
    // solution does not describe.
    if (solution_ && image.width() == session_->document().width() &&
        image.height() == session_->document().height()) {
        const SkyPosition sky =
            solution_->pixel_to_sky({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
        fields.push_back({tr("RA %1").arg(right_ascension_text(sky.ra, 1)),
                          tr("RA %1").arg(QStringLiteral("00:00:00.0"))});
        fields.push_back({tr("Dec %1").arg(declination_text(sky.dec, 0)),
                          tr("Dec %1").arg(QStringLiteral("+00:00:00"))});
    }
    if (const std::shared_ptr<const QuickPreview> quick =
            shown.quick ? session_->quick_preview() : nullptr;
        quick && quick->reduced()) {
        // The sample of the reduced copy, or of layers that ran with what they measured before
        // the change, not the step's value.
        fields.push_back({tr("reduced preview"), {}});
    } else if (shown.preview_result || shown.quick) {
        fields.push_back({tr("preview"), {}});
    }
    // The values of the state shown, also where only the quick pass of a preview is shown.
    const Image values = session_->shown_samples(QRect(pixel->x(), pixel->y(), 1, 1));
    const QString least_sample = QStringLiteral("-0.000000000");
    if (image.channels() == 1) {
        fields.push_back({sample_text(values.at(0, 0, 0)), least_sample});
    } else {
        static const char* const rgb[] = {"R", "G", "B"};
        for (std::size_t c = 0; c < image.channels(); ++c) {
            const QString name =
                image.channels() == 3 ? QString::fromLatin1(rgb[c]) : QString::number(c + 1);
            fields.push_back({name + QLatin1Char(' ') + sample_text(values.at(0, 0, c)),
                              name + QLatin1Char(' ') + least_sample});
        }
    }
    if (shown.selection.weights && x < shown.selection.weights->width() &&
        y < shown.selection.weights->height()) {
        const double sample = static_cast<double>(shown.selection.weights->at(x, y, 0));
        const double weight = shown.selection.inverted ? 1.0 - sample : sample;
        fields.push_back({tr("selection %1").arg(weight, 0, 'f', 3), {}});
    }
    title_.readout = std::move(fields);
    title_.values = true;
    update_title_bar();
}

} // namespace starbench::app
