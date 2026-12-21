// SPDX-License-Identifier: GPL-3.0-or-later

#include "plate_solve_window.h"

#include "form_layout.h"
#include "help_tip.h"
#include "language.h"
#include "process_icon_handle.h"
#include "small_widgets.h"
#include "style.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFocusEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedLayout>
#include <QTimer>
#include <QVBoxLayout>

#include <starbench/frame_commands.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

QDoubleSpinBox* number_field(QWidget* parent, const char* name, double low, double high,
                             int decimals, const QString& suffix) {
    auto* field = new QDoubleSpinBox(parent);
    field->setObjectName(QString::fromLatin1(name));
    // Numbers in the C locale, as everywhere in the program.
    field->setLocale(QLocale::c());
    field->setRange(low, high);
    field->setDecimals(decimals);
    field->setSuffix(suffix);
    field->setKeyboardTracking(false);
    return field;
}

void set_text_colour(QLabel& label, const QColor& colour) {
    QPalette colours = label.palette();
    colours.setColor(QPalette::WindowText, colour);
    label.setPalette(colours);
}

/// The lines of a solution's summary (solution_summary and three more, the last of which takes
/// two at the window's width), which the place of the result holds from the start.
constexpr int summary_lines = 8;
/// The length of an image's name the line above the settings keeps room for, in characters;
/// a longer name is cut there and whole in the tooltip.
constexpr int target_name_characters = 24;

// The options of the icon's scale, and of its distortion order by the order.
constexpr const char* scale_from_image = "image";
constexpr const char* scale_pixel = "pixel_scale";
constexpr const char* scale_optics = "optics";
constexpr const char* scale_unknown = "unknown";
constexpr std::array<std::pair<int, const char*>, 5> orders{
    {{0, "none"}, {2, "order_2"}, {3, "order_3"}, {4, "order_4"}, {5, "order_5"}}};

} // namespace

const ProcessDeclaration& plate_solve_declaration() {
    static const ProcessDeclaration declaration =
        translated_command_declaration(starbench::plate_solve_declaration());
    return declaration;
}

QString plate_solve_image_note(const ProcessIcon& icon) {
    const auto given = [&](const char* key) {
        const auto found = icon.fields.find(QString::fromLatin1(key));
        return found != icon.fields.end() && !found->second.trimmed().isEmpty();
    };
    const bool centre = !given("right_ascension") && !given("declination");
    const bool scale = icon.parameters.choice("scale") == scale_from_image;
    if (centre && scale) {
        return PlateSolveWindow::tr("The centre and the scale come from the image it is applied "
                                    "to: its header keywords or its own solution.");
    }
    if (centre) {
        return PlateSolveWindow::tr("The centre comes from the image it is applied to: its "
                                    "header keywords or its own solution.");
    }
    if (scale) {
        return PlateSolveWindow::tr("The scale comes from the image it is applied to: its "
                                    "header keywords or its own solution.");
    }
    return {};
}

PlateSolveWindow::PlateSolveWindow(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("plate_solve_window"));
    setWindowTitle(tr("Plate Solve"));

    auto* outer = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer);
    // The window is never smaller than its contents need: a sub-window that holds it may be, and
    // would squeeze the rows of the settings into each other.
    outer->setSizeConstraint(QLayout::SetMinimumSize);

    // The texts of the window keep their room (steady_text.h): nothing moves as they change.
    target_label_ = new SteadyText(this);
    target_label_->setObjectName(QStringLiteral("plate_solve_target"));
    target_label_->setTextFormat(Qt::PlainText);
    target_label_->set_possible_texts(
        {tr("Activate an image to solve it."),
         tr("Solves %1.").arg(QString(target_name_characters, QLatin1Char('x')))});
    outer->addWidget(target_label_);

    grid_ = new QGridLayout;
    form_layout::set_grid(*grid_);
    int row = 0;
    const auto add_row = [&](QLabel* label, QWidget* field) {
        label->setBuddy(field);
        grid_->addWidget(label, row, 0);
        grid_->addWidget(field, row, 1);
        ++row;
    };

    right_ascension_ = new QLineEdit(this);
    right_ascension_->setObjectName(QStringLiteral("plate_solve_ra"));
    right_ascension_->setPlaceholderText(QStringLiteral("10 00 00"));
    right_ascension_->setToolTip(
        tr("The right ascension of the image's centre, about: in hours, minutes and seconds "
           "(10 00 00 or 10:00:00), or in degrees as a plain number (150.0)."));
    add_row(new QLabel(tr("Right ascension"), this), right_ascension_);
    declination_ = new QLineEdit(this);
    declination_->setObjectName(QStringLiteral("plate_solve_dec"));
    declination_->setPlaceholderText(QStringLiteral("+30 00 00"));
    declination_->setToolTip(tr("The declination of the image's centre, about: in degrees, "
                                "minutes and seconds (+30 00 00) or as a plain number (30.0)."));
    add_row(new QLabel(tr("Declination"), this), declination_);

    scale_mode_ = new QComboBox(this);
    scale_mode_->setObjectName(QStringLiteral("plate_solve_scale_mode"));
    scale_mode_->addItem(tr("Pixel scale"), static_cast<int>(ScaleMode::pixel_scale));
    scale_mode_->addItem(tr("Focal length and pixel size"), static_cast<int>(ScaleMode::optics));
    scale_mode_->addItem(tr("Unknown"), static_cast<int>(ScaleMode::unknown));
    scale_mode_->setToolTip(tr("How the size of a pixel on the sky is given. Unknown tries scales "
                               "from 0.3 to 30 arcseconds per pixel, which takes longer."));
    add_row(new QLabel(tr("Scale"), this), scale_mode_);
    scale_ = number_field(this, "plate_solve_scale", 0.01, 3600.0, 3, tr(" ″/pixel"));
    scale_->setValue(1.0);
    scale_->setToolTip(tr("Arcseconds per pixel, about; within 15 % is enough."));
    scale_label_ = new QLabel(tr("Pixel scale"), this);
    add_row(scale_label_, scale_);
    focal_length_ = number_field(this, "plate_solve_focal_length", 1.0, 100000.0, 1, tr(" mm"));
    focal_length_->setValue(500.0);
    focal_length_->setToolTip(tr("The focal length of the optics, with a reducer or a Barlow "
                                 "lens."));
    focal_length_label_ = new QLabel(tr("Focal length"), this);
    add_row(focal_length_label_, focal_length_);
    pixel_size_ = number_field(this, "plate_solve_pixel_size", 0.1, 100.0, 2, tr(" µm"));
    pixel_size_->setValue(3.76);
    pixel_size_->setToolTip(tr("The size of a pixel of the image, binning included."));
    pixel_size_label_ = new QLabel(tr("Pixel size"), this);
    add_row(pixel_size_label_, pixel_size_);

    radius_ = number_field(this, "plate_solve_radius", 0.0, 90.0, 1, tr(" °"));
    radius_->setValue(2.0);
    radius_->setToolTip(tr("How far from the centre given the image's centre may lie. A larger "
                           "radius takes longer where the image is not near the centre."));
    add_row(new QLabel(tr("Search radius"), this), radius_);
    order_ = new QComboBox(this);
    order_->setObjectName(QStringLiteral("plate_solve_order"));
    order_->addItem(tr("None"), 0);
    for (int order = 2; order <= 5; ++order) {
        order_->addItem(QString::number(order), order);
    }
    order_->setCurrentIndex(1);
    order_->setToolTip(tr("The order of the polynomials (SIP) that follow the distortion of the "
                          "optics. 2 suits most images. For mosaic panels try 3 and compare the "
                          "RMS and alignment of stars in the overlaps. None gives a plain "
                          "projection."));
    add_row(new QLabel(tr("Distortion order"), this), order_);
    blind_ = new QComboBox(this);
    blind_->setObjectName(QStringLiteral("plate_solve_blind"));
    blind_->addItem(tr("When needed"), static_cast<int>(BlindSolveMode::when_needed));
    blind_->addItem(tr("Always"), static_cast<int>(BlindSolveMode::always));
    blind_->addItem(tr("Off"), static_cast<int>(BlindSolveMode::off));
    blind_->setToolTip(tr("When Skyshot, a blind plate solver that runs as a separate program, "
                          "looks for the position from the stars alone: when no centre is given "
                          "or nothing is found around it, always first, or never. It needs "
                          "Skyshot and its index, set in Edit › Settings › External Tools."));
    add_row(new QLabel(tr("Blind solve"), this), blind_);
    form_layout::set_one_width({scale_, focal_length_, pixel_size_, radius_});
    outer->addLayout(grid_);

    // Which keywords of the header gave the hint, or that it gave none.
    source_ = new SteadyText(this);
    source_->setObjectName(QStringLiteral("plate_solve_source"));
    source_->setTextFormat(Qt::PlainText);
    source_->set_possible_texts(longest_hint_source_texts()
                                << tr("Activate an image to take its hint from its header."));
    set_text_colour(*source_, secondary_text_colour());
    outer->addWidget(source_);
    outer->addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    // The row of Run: Keep as Icon at the left, as in a process window.
    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(tr("Keeps these settings as an icon on the workspace; a centre and a "
                               "scale from the image are taken from the image the icon is "
                               "applied to."),
                            ProcessIconHandle::Drops::solve);
    connect(keep_button_, &QToolButton::clicked, this, &PlateSolveWindow::keep_as_icon_requested);
    buttons->addWidget(keep_button_);
    busy_ = new BusyIndicator(this);
    buttons->addWidget(busy_);
    buttons->addStretch(1);
    cancel_button_ = new QPushButton(tr("Cancel"), this);
    cancel_button_->setObjectName(QStringLiteral("plate_solve_cancel"));
    buttons->addWidget(cancel_button_);
    run_button_ = new QPushButton(tr("Run"), this);
    run_button_->setObjectName(QStringLiteral("plate_solve_run"));
    run_button_->setToolTip(tr("Finds the solution and writes it into the header keywords, as a "
                               "step of the history."));
    set_button_look(*run_button_, ButtonLook::primary);
    buttons->addWidget(run_button_);
    // The row is as high as its highest button.
    const int row_height =
        std::max(run_button_->sizeHint().height(), keep_button_->sizeHint().height());
    for (QWidget* part :
         std::initializer_list<QWidget*>{keep_button_, cancel_button_, run_button_}) {
        part->setFixedHeight(row_height);
    }
    outer->addLayout(buttons);

    // One place below the buttons for what a run says: the progress while it runs, the result
    // afterwards. It is as high as the higher of the two from the start, the result having the
    // height of a solution's summary, so that nothing moves when a run starts or ends or the
    // progress changes; a longer result is whole in its tooltip.
    auto* place = new QWidget(this);
    place->setObjectName(QStringLiteral("plate_solve_place"));
    auto* place_layout = new QStackedLayout(place);
    place_layout->setContentsMargins(0, 0, 0, 0);
    // As wide as a line of the summary, whether something is shown or not.
    place->setMinimumWidth(fontMetrics().averageCharWidth() * 44);

    running_part_ = new QWidget(place);
    auto* running_layout = new QVBoxLayout(running_part_);
    running_layout->setContentsMargins(0, 0, 0, 0);
    running_layout->setSpacing(form_layout::row_spacing);
    progress_ = new SteadyText(running_part_);
    progress_->setObjectName(QStringLiteral("plate_solve_progress"));
    // Room for the longest of its texts at the window's width, so that it does not change its
    // height as the run goes on.
    progress_->setTextFormat(Qt::PlainText);
    progress_->set_least_lines(2);
    progress_->set_possible_texts(longest_plate_solve_progress_texts() << tr("Starting."));
    running_layout->addWidget(progress_);
    auto* bar_row = new QHBoxLayout;
    form_layout::set_row(*bar_row);
    bar_ = new QProgressBar(running_part_);
    bar_->setObjectName(QStringLiteral("plate_solve_bar"));
    bar_->setTextVisible(false);
    bar_->setRange(0, 0);
    bar_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    bar_row->addWidget(bar_, 1, Qt::AlignVCenter);
    elapsed_ = new QLabel(running_part_);
    elapsed_->setObjectName(QStringLiteral("plate_solve_elapsed"));
    elapsed_->setToolTip(tr("The time since Run."));
    set_text_colour(*elapsed_, secondary_text_colour());
    // Room for "59 min 59 s", so that the bar does not change its length every second.
    elapsed_->setMinimumWidth(elapsed_->fontMetrics().horizontalAdvance(elapsed_text(3599)));
    elapsed_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    bar_row->addWidget(elapsed_);
    running_layout->addLayout(bar_row);
    place_layout->addWidget(running_part_);

    result_ = new SteadyText(place);
    result_->setObjectName(QStringLiteral("plate_solve_result"));
    result_->setTextFormat(Qt::PlainText);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    result_->set_least_lines(summary_lines);
    place_layout->addWidget(result_);

    // The controls say what they do in their tooltips; a label says what its field does, and
    // where nothing explains itself the tooltip says what the command does.
    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("plate_solve_explanation"));
    explanation_->set_fallback(QString::fromStdString(plate_solve_declaration().summary));
    for (int index = 0; index < grid_->count(); ++index) {
        if (auto* label = qobject_cast<QLabel*>(grid_->itemAt(index)->widget());
            label != nullptr && label->buddy() != nullptr) {
            label->installEventFilter(this);
        }
    }
    place_ = place_layout;
    show_place();
    outer->addWidget(place, 1);

    measure_ = new QTimer(this);
    measure_->setSingleShot(true);
    measure_->setInterval(0);
    connect(measure_, &QTimer::timeout, this, &PlateSolveWindow::measure_height);
    tick_ = new QTimer(this);
    tick_->setInterval(1000);
    connect(tick_, &QTimer::timeout, this, &PlateSolveWindow::update_elapsed);
    connect(scale_mode_, &QComboBox::currentIndexChanged, this, [this] { update_controls(); });
    connect(run_button_, &QPushButton::clicked, this, &PlateSolveWindow::run_requested);
    connect(cancel_button_, &QPushButton::clicked, this, &PlateSolveWindow::cancel_requested);
    source_->setText(tr("Activate an image to take its hint from its header."));
    // As a new window has them, the fields hold nothing the user gave.
    filled_.mode = scale_mode();
    filled_.scale = scale_->value();
    filled_.focal_length = focal_length_->value();
    filled_.pixel_size = pixel_size_->value();
    update_controls();
}

void PlateSolveWindow::set_target(const QString& name, const PlateSolveHint& hint,
                                  const ApproximatePointing& pointing, bool from_solution) {
    const bool changed = name != target_;
    target_ = name;
    hint_ = hint;
    pointing_ = pointing;
    target_label_->setText(name.isEmpty() ? tr("Activate an image to solve it.")
                                          : tr("Solves %1.").arg(name));
    if (changed && !name.isEmpty()) {
        fill_hint(hint, pointing, from_solution);
        show_result(QString(), false);
    }
    update_controls();
}

void PlateSolveWindow::fill_hint(const PlateSolveHint& hint, const ApproximatePointing& pointing,
                                 bool from_solution) {
    fill_centre(hint);
    fill_scale(hint, pointing);
    source_->setText(hint_source_text(pointing, from_solution));
    check_height();
}

void PlateSolveWindow::fill_centre(const PlateSolveHint& hint) {
    if (hint.centre) {
        right_ascension_->setText(right_ascension_text(hint.centre->ra, 1));
        declination_->setText(declination_text(hint.centre->dec, 0));
    } else {
        right_ascension_->clear();
        declination_->clear();
    }
    filled_.right_ascension = right_ascension_->text();
    filled_.declination = declination_->text();
}

void PlateSolveWindow::fill_scale(const PlateSolveHint& hint, const ApproximatePointing& pointing) {
    header_scale_.reset();
    header_factors_.clear();
    if (hint.pixel_scale && pointing.focal_length && pointing.pixel_size &&
        std::abs(pixel_scale_of(*pointing.focal_length, *pointing.pixel_size) / *hint.pixel_scale -
                 1.0) < 1e-6) {
        focal_length_->setValue(*pointing.focal_length);
        pixel_size_->setValue(*pointing.pixel_size);
        choose_scale_mode(ScaleMode::optics);
    } else if (hint.pixel_scale) {
        scale_->setValue(*hint.pixel_scale);
        choose_scale_mode(ScaleMode::pixel_scale);
    } else {
        choose_scale_mode(ScaleMode::unknown);
    }
    if (hint.pixel_scale) {
        // What the fields show now; the factors hold while they show it.
        header_scale_ = scale_given();
        header_factors_ = hint.scale_factors;
    }
    filled_.mode = scale_mode();
    filled_.scale = scale_->value();
    filled_.focal_length = focal_length_->value();
    filled_.pixel_size = pixel_size_->value();
}

std::optional<double> PlateSolveWindow::scale_given() const {
    switch (scale_mode()) {
    case ScaleMode::pixel_scale:
        return scale_->value();
    case ScaleMode::optics:
        return pixel_scale_of(focal_length_->value(), pixel_size_->value());
    case ScaleMode::unknown:
        break;
    }
    return std::nullopt;
}

std::optional<PlateSolveJob> PlateSolveWindow::job(QString* problem) const {
    const auto fail = [&](const QString& text) -> std::optional<PlateSolveJob> {
        if (problem != nullptr) {
            *problem = text;
        }
        return std::nullopt;
    };
    if (target_.isEmpty()) {
        return fail(tr("There is no image to solve."));
    }
    const auto blind = static_cast<BlindSolveMode>(blind_->currentData().toInt());
    const bool no_centre =
        right_ascension_->text().trimmed().isEmpty() && declination_->text().trimmed().isEmpty();
    const auto centre = parse_sky_position(right_ascension_->text(), declination_->text());
    if (!centre && !(no_centre && blind != BlindSolveMode::off)) {
        return fail(blind == BlindSolveMode::off
                        ? tr("Give the centre: the right ascension in hours (10 00 00) or "
                             "degrees, and the declination in degrees (+30 00 00).")
                        : tr("Give the centre, or leave both fields empty for a blind solve: "
                             "the right ascension in hours (10 00 00) or degrees, and the "
                             "declination in degrees (+30 00 00)."));
    }
    PlateSolveJob job;
    job.hint.centre = centre;
    job.hint.pixel_scale = scale_given();
    if (job.hint.pixel_scale && !(*job.hint.pixel_scale >= 0.01 && *job.hint.pixel_scale <= 3600)) {
        return fail(tr("The focal length and the pixel size give a scale outside 0.01 to 3600 "
                       "arcseconds per pixel."));
    }
    if (job.hint.pixel_scale && header_scale_ && *header_scale_ == *job.hint.pixel_scale) {
        job.hint.scale_factors = header_factors_;
    }
    job.search_radius = radius_->value();
    job.distortion_order = order_->currentData().toInt();
    job.blind = blind;
    return job;
}

void PlateSolveWindow::set_running(bool running) {
    running_ = running;
    busy_->set_busy(running);
    if (running) {
        show_result(QString(), false);
        progress_->setText(tr("Starting."));
        bar_->setRange(0, 0);
        bar_->setValue(0);
        since_run_.start();
        update_elapsed();
        tick_->start();
    } else {
        tick_->stop();
        progress_->clear();
        bar_->setRange(0, 0);
    }
    show_place();
    update_controls();
    check_height();
}

void PlateSolveWindow::show_place() {
    if (place_ == nullptr) {
        return;
    }
    if (running_) {
        place_->setCurrentWidget(running_part_);
        return;
    }
    place_->setCurrentWidget(result_);
}

bool PlateSolveWindow::eventFilter(QObject* watched, QEvent* event) {
    if (const auto* label = qobject_cast<QLabel*>(watched);
        label != nullptr && label->buddy() != nullptr) {
        if (event->type() == QEvent::Enter) {
            explanation_->set_text(label->buddy()->toolTip());
        } else if (event->type() == QEvent::Leave) {
            explanation_->set_text(QString());
        }
    }
    return QWidget::eventFilter(watched, event);
}

void PlateSolveWindow::show_progress(const PlateSolveProgress& figures) {
    progress_->setText(plate_solve_progress_text(figures));
    const ProgressPosition position = plate_solve_progress_position(figures);
    if (bar_->maximum() != position.maximum) {
        bar_->setRange(0, position.maximum);
    }
    bar_->setValue(position.value);
    check_height();
}

void PlateSolveWindow::update_elapsed() {
    elapsed_->setText(since_run_.isValid() ? elapsed_text(since_run_.elapsed() / 1000) : QString());
}

QString PlateSolveWindow::progress_text() const { return progress_->text(); }

void PlateSolveWindow::show_result(const QString& text, bool failed) {
    failed_ = failed && !text.isEmpty();
    result_->setText(text);
    set_text_colour(*result_, failed_ ? problem_colour() : text_colour());
    show_place();
    check_height();
}

QString PlateSolveWindow::result_text() const { return result_->text(); }

QString PlateSolveWindow::source_text() const { return source_->text(); }

void PlateSolveWindow::choose_scale_mode(ScaleMode mode) {
    scale_mode_->setCurrentIndex(scale_mode_->findData(static_cast<int>(mode)));
}

PlateSolveWindow::ScaleMode PlateSolveWindow::scale_mode() const {
    return static_cast<ScaleMode>(scale_mode_->currentData().toInt());
}

void PlateSolveWindow::check_height() {
    // Several changes at once (a row hidden, a text set) are measured once, after the layouts
    // nested in the window have taken them in: they pass a change on to the window's layout
    // only when they handle their own requests.
    if (measure_ != nullptr && !measure_->isActive()) {
        measure_->start();
    }
}

void PlateSolveWindow::measure_height() {
    // Rows shown or hidden and texts changed just now count only once the layouts have taken
    // them in, the inner ones (of the place below the buttons) first; activating the window's
    // layout also raises its minimum size to what its contents need.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    if (layout() != nullptr) {
        layout()->activate();
    }
    // The height at the width the window has; before it has one, the height it asks for.
    const int height =
        width() > 0 && hasHeightForWidth() ? heightForWidth(width()) : sizeHint().height();
    const QSize size(minimumSizeHint().width(), height);
    if (size != last_size_) {
        last_size_ = size;
        emit size_hint_changed();
    }
}

void PlateSolveWindow::update_controls() {
    const ScaleMode mode = scale_mode();
    scale_label_->setVisible(mode == ScaleMode::pixel_scale);
    scale_->setVisible(mode == ScaleMode::pixel_scale);
    for (QWidget* widget : std::initializer_list<QWidget*>{focal_length_label_, focal_length_,
                                                           pixel_size_label_, pixel_size_}) {
        widget->setVisible(mode == ScaleMode::optics);
    }
    for (QWidget* field :
         std::initializer_list<QWidget*>{right_ascension_, declination_, scale_mode_, scale_,
                                         focal_length_, pixel_size_, radius_, order_, blind_}) {
        field->setEnabled(!running_);
    }
    run_button_->setEnabled(!running_ && !target_.isEmpty());
    cancel_button_->setEnabled(running_);
    check_height();
}

const IconCommand& PlateSolveWindow::icon_command() const {
    return *find_icon_command("plate_solve");
}

ProcessIcon PlateSolveWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    // The centre only where it is not what the image gave: the user's.
    const QString right_ascension = right_ascension_->text().trimmed();
    const QString declination = declination_->text().trimmed();
    if (right_ascension != filled_.right_ascension.trimmed() ||
        declination != filled_.declination.trimmed()) {
        kept.fields[QStringLiteral("right_ascension")] =
            right_ascension.left(plate_solve_max_centre_length);
        kept.fields[QStringLiteral("declination")] =
            declination.left(plate_solve_max_centre_length);
    }
    ParameterSet& parameters = kept.parameters;
    // The scale likewise, with only the numbers of the way it is given.
    const ScaleMode mode = scale_mode();
    bool from_image = mode == filled_.mode;
    if (mode == ScaleMode::pixel_scale) {
        from_image = from_image && scale_->value() == filled_.scale;
    } else if (mode == ScaleMode::optics) {
        from_image = from_image && focal_length_->value() == filled_.focal_length &&
                     pixel_size_->value() == filled_.pixel_size;
    }
    if (!from_image) {
        switch (mode) {
        case ScaleMode::pixel_scale:
            parameters.set("scale", std::string(scale_pixel));
            parameters.set("pixel_scale", scale_->value());
            break;
        case ScaleMode::optics:
            parameters.set("scale", std::string(scale_optics));
            parameters.set("focal_length", focal_length_->value());
            parameters.set("pixel_size", pixel_size_->value());
            break;
        case ScaleMode::unknown:
            parameters.set("scale", std::string(scale_unknown));
            break;
        }
    }
    parameters.set("search_radius", radius_->value());
    const int order = order_->currentData().toInt();
    for (const auto& [number, identifier] : orders) {
        if (number == order) {
            parameters.set("distortion_order", std::string(identifier));
        }
    }
    parameters.set("blind", std::string(blind_solve_mode_identifier(
                                static_cast<BlindSolveMode>(blind_->currentData().toInt()))));
    return kept;
}

bool PlateSolveWindow::load_icon(const ProcessIcon& icon, IconMissing& /*missing*/) {
    if (running_ || icon.command != &icon_command()) {
        return false;
    }
    const auto field = [&](const char* key) {
        const auto found = icon.fields.find(QString::fromLatin1(key));
        return found != icon.fields.end() ? found->second.trimmed() : QString();
    };
    // What the icon leaves to the image comes from the image the window has, as when it was
    // given that image.
    const QString right_ascension = field("right_ascension");
    const QString declination = field("declination");
    if (right_ascension.isEmpty() && declination.isEmpty()) {
        fill_centre(hint_);
    } else {
        right_ascension_->setText(right_ascension);
        declination_->setText(declination);
    }
    const ParameterSet& parameters = icon.parameters;
    const std::string& scale = parameters.choice("scale");
    if (scale == scale_pixel) {
        scale_->setValue(parameters.real("pixel_scale"));
        choose_scale_mode(ScaleMode::pixel_scale);
    } else if (scale == scale_optics) {
        focal_length_->setValue(parameters.real("focal_length"));
        pixel_size_->setValue(parameters.real("pixel_size"));
        choose_scale_mode(ScaleMode::optics);
    } else if (scale == scale_unknown) {
        choose_scale_mode(ScaleMode::unknown);
    } else {
        fill_scale(hint_, pointing_);
    }
    radius_->setValue(parameters.real("search_radius"));
    for (const auto& [number, identifier] : orders) {
        if (parameters.choice("distortion_order") == identifier) {
            order_->setCurrentIndex(order_->findData(number));
        }
    }
    if (const auto mode = blind_solve_mode_from(parameters.choice("blind"))) {
        blind_->setCurrentIndex(blind_->findData(static_cast<int>(*mode)));
    }
    update_controls();
    return true;
}

} // namespace starbench::app
