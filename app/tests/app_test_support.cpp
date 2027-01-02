// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"

#include "floating_process_window.h"
#include "main_tool_bar.h"
#include "main_window.h"
#include "selection_tools.h"
#include "status_line.h"

#include <catch2/catch_test_macros.hpp>

#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>

#include <QAbstractButton>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QTest>
#include <QTextDocumentFragment>
#include <QToolButton>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <utility>
#include <variant>

namespace starbench::app::test {

bool wait_until(const std::function<bool()>& condition, std::chrono::milliseconds timeout) {
    return QTest::qWaitFor(condition, static_cast<int>(timeout.count()));
}

ScreenRoom::ScreenRoom(const QRect& room) { FloatingProcessWindow::set_room_for_tests(room); }

ScreenRoom::~ScreenRoom() { FloatingProcessWindow::set_room_for_tests(std::nullopt); }

FileRequests::FileRequests()
    : kept_(file_dialogs::set_hook([this](const file_dialogs::Request& request) {
          requests.push_back(request);
          return answer;
      })) {}

FileRequests::~FileRequests() { file_dialogs::set_hook(std::move(kept_)); }

int fitted_height(FloatingProcessWindow& floating) {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    const int for_width = floating.heightForWidth(floating.width());
    const int wanted = for_width > 0 ? for_width : floating.sizeHint().height();
    // Its room: the visible workspace while the workspace holds it, its screen while it floats.
    const QRect room = floating.room();
    const int below = room.bottom() + 1 - std::max(floating.frame().top(), room.top());
    return std::max(std::min(wanted, below), floating.minimumSizeHint().height());
}

std::optional<Qt::DropAction> drag_and_drop(QWidget& target, const QMimeData& data, QPoint point) {
    constexpr Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction;
    QDragEnterEvent enter(point, actions, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&target, &enter);
    if (!enter.isAccepted()) {
        return std::nullopt;
    }
    QDragMoveEvent move(point, actions, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&target, &move);
    if (!move.isAccepted()) {
        // Qt keeps the widget that took the drag until the drag has left it.
        QDragLeaveEvent leave;
        QApplication::sendEvent(&target, &leave);
        return std::nullopt;
    }
    QDropEvent drop(QPointF(point), actions, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&target, &drop);
    return drop.isAccepted() ? std::optional(drop.dropAction()) : std::nullopt;
}

int bottom_on_desktop(const QWidget& widget) {
    const QWidget* window = widget.window();
    return window->y() + widget.mapTo(window, QPoint(0, widget.height())).y();
}

const Process& process(const char* identifier) {
    const Process* found = find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

std::string xisf_unit_of(const std::vector<std::string>& ids) {
    std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>)"
                      R"(<xisf version="1.0">)";
    std::string data;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const bool complex = ids[i] == "complex";
        const std::size_t size = complex ? 32 : 16;
        xml += "<Image" + (ids[i].empty() ? std::string() : " id=\"" + ids[i] + "\"") +
               R"( geometry="2:2:1" sampleFormat=")" + (complex ? "Complex32" : "Float32") +
               R"(" location="attachment:)" + std::to_string(4096 + data.size()) + ":" +
               std::to_string(size) + R"("/>)";
        std::vector<float> samples(size / sizeof(float), static_cast<float>(i) / 16.0F);
        data.append(reinterpret_cast<const char*>(samples.data()), size);
    }
    xml += "</xisf>";
    // The signature, the length of the header (little-endian) and four reserved bytes.
    std::string file = "XISF0100";
    const std::uint32_t length = 4096 - 16;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        file += static_cast<char>((length >> shift) & 0xFFU);
    }
    file.append(4, '\0');
    file += xml;
    file.append(4096 - file.size(), '\0');
    return file + data;
}

Document reduced_to_blocks(const Document& document, const QuickGrid& grid) {
    return document.reduced_copy(
        grid.columns.size(), grid.rows.size(),
        [&](const Image& image) {
            return grid.stride == 1 ? pick_pixels(image, grid.columns, grid.rows)
                                    : block_means(image, grid.columns, grid.rows, grid.stride);
        },
        HistoryStorage::shared());
}

Image linear_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    for (std::size_t c = 0; c < channels; ++c) {
        std::normal_distribution<float> noise(0.002F + 0.0004F * static_cast<float>(c), 0.0002F);
        for (float& sample : image.plane(c)) {
            sample = noise(generator);
        }
    }
    std::uniform_int_distribution<std::size_t> x(0, width - 1);
    std::uniform_int_distribution<std::size_t> y(0, height - 1);
    for (std::size_t star = 0; star < width * height / 2000 + 1; ++star) {
        const std::size_t sx = x(generator);
        const std::size_t sy = y(generator);
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(sx, sy, c) = 0.8F;
        }
    }
    return image;
}

Image filled_nebula_image(bool nebula) {
    Image image(300, 200, 1);
    std::mt19937 generator(3);
    std::normal_distribution<double> noise(0.0, 0.002);
    const double patches[3][3] = {{-0.55, -0.45, 0.32}, {0.5, 0.35, 0.3}, {0.05, 0.7, 0.22}};
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double u = (static_cast<double>(x) + 0.5) / 150.0 - 1.0;
            const double v = (static_cast<double>(y) + 0.5) / 100.0 - 1.0;
            double free = 0.0;
            for (const auto& patch : patches) {
                const double r = std::hypot(u - patch[0], (v - patch[1]) * 2.0 / 3.0) / patch[2];
                free = std::max(free, 1.0 / (1.0 + std::pow(r, 8.0)));
            }
            const double light = nebula
                                     ? 0.05 * (1.0 - free) *
                                           (1.0 + 0.2 * std::cos(2.5 * u + 1.0) * std::cos(2.0 * v))
                                     : 0.0;
            image.at(x, y) =
                static_cast<float>(0.1 + 0.02 * u + 0.01 * v * v + light + noise(generator));
        }
    }
    return image;
}

SessionEnvironment::SessionEnvironment(GpuDeviceOptions options)
    : devices(std::make_shared<GpuDevicePool>(std::move(options))) {}

SessionEnvironment::~SessionEnvironment() { pool.waitForDone(); }

std::unique_ptr<ImageSession> SessionEnvironment::session(Image image, const QString& name) {
    return std::make_unique<ImageSession>(name, make_rendered_document(std::move(image)), devices,
                                          pool, log);
}

namespace {

std::filesystem::path fresh_test_directory(const QString& name) {
    const std::filesystem::path directory =
        std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) / ("settings-" + name.toStdString());
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    return directory;
}

/// In Qt's form, with '/' also on Windows, as the program keeps paths.
QString to_text(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

} // namespace

std::optional<AccentScheme> test_accent_scheme() {
    const QString key = qEnvironmentVariable("STARBENCH_TEST_ACCENT");
    if (key.isEmpty()) {
        return std::nullopt;
    }
    return accent_scheme_of_key(key);
}

std::optional<Theme> test_theme() {
    const QString key = qEnvironmentVariable("STARBENCH_TEST_THEME");
    if (key.isEmpty()) {
        return std::nullopt;
    }
    return theme_of_key(key);
}

TestSettings::TestSettings(const QString& name,
                           std::optional<std::optional<QString>> folder_of_this_run,
                           HistoryStorage storage)
    : directory(fresh_test_directory(name)), history_folder(to_text(directory / "history")),
      store(to_text(directory / "settings.ini"), QSettings::IniFormat),
      settings(store, history_folder, std::move(folder_of_this_run), std::move(storage)) {
    // What the storage said before belongs to earlier tests.
    static_cast<void>(settings.storage().take_events());
    // The windows of the tests start without the labelled buttons, as the program was without
    // them; the tests of the option switch them on.
    MainToolBar::store_choice(store, false);
    if (const std::optional<AccentScheme> scheme = test_accent_scheme()) {
        settings.set_accent(*scheme);
    }
    if (const std::optional<Theme> chosen = test_theme()) {
        settings.set_theme(*chosen);
    }
}

TestSettings::~TestSettings() {
    if (settings.storage() == HistoryStorage::shared()) {
        settings.storage().set_settings(HistorySettings{});
        settings.storage().wait_until_idle();
        // What the storage had to say belongs to this test.
        static_cast<void>(settings.storage().take_events());
    }
}

bool chooses_curve_target(const ProcessDeclaration& declaration,
                          const ParameterDeclaration& parameter) {
    for (const ParameterDeclaration& other : declaration.parameters) {
        if (const auto* points = std::get_if<PointListParameter>(&other.kind);
            points != nullptr && points->stage && points->input_choice &&
            points->input_choice->parameter == parameter.identifier) {
            return true;
        }
    }
    return false;
}

bool has_no_control(const ProcessDeclaration& declaration, const ParameterDeclaration& parameter) {
    const auto* text = std::get_if<TextParameter>(&parameter.kind);
    return (text != nullptr && text->settled) || chooses_curve_target(declaration, parameter);
}

QWidget* parameter_widget(const QWidget& parent, const ProcessDeclaration& declaration,
                          const ParameterDeclaration& parameter) {
    if (has_no_control(declaration, parameter)) {
        return nullptr;
    }
    const QString name = QString::fromStdString(parameter.identifier);
    if (const auto* points = std::get_if<PointListParameter>(&parameter.kind);
        points != nullptr && points->stage) {
        return parent.findChild<QToolButton*>(name + QStringLiteral("_target"));
    }
    return parent.findChild<QWidget*>(name);
}

Image applied(const Image& image, const Process& process, const ParameterSet& parameters) {
    Image copy = image;
    process.apply(copy, parameters);
    return copy;
}

Image image_after(const Image& image, const Process& process, const ParameterSet& parameters) {
    return process.declaration().makes_selection ? image : applied(image, process, parameters);
}

bool within_tolerance(const Image& cpu, const Image& gpu, double tolerance) {
    if (cpu.width() != gpu.width() || cpu.height() != gpu.height() ||
        cpu.channels() != gpu.channels()) {
        return false;
    }
    const auto a = cpu.samples();
    const auto b = gpu.samples();
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::isnan(a[i]) || std::isnan(b[i])) {
            if (std::isnan(a[i]) != std::isnan(b[i])) {
                return false;
            }
        } else if (std::isinf(a[i]) || std::isinf(b[i])) {
            if (a[i] != b[i]) {
                return false;
            }
        } else if (std::abs(static_cast<double>(a[i]) - static_cast<double>(b[i])) > tolerance) {
            return false;
        }
    }
    return true;
}

QString tooltip_of(QWidget& widget, std::optional<QPoint> at) {
    // The tooltip of an earlier widget goes at once (hideText takes its time), so that what is
    // on screen afterwards is this one's.
    for (QWidget* top : QApplication::topLevelWidgets()) {
        if (top->inherits("QTipLabel")) {
            top->close();
        }
    }
    const QPoint point = at.value_or(widget.rect().center());
    QHelpEvent event(QEvent::ToolTip, point, widget.mapToGlobal(point));
    QApplication::sendEvent(&widget, &event);
    if (!event.isAccepted() || !QToolTip::isVisible()) {
        return {};
    }
    const QString text = QToolTip::text();
    return Qt::mightBeRichText(text) ? QTextDocumentFragment::fromHtml(text).toPlainText() : text;
}

HintShown hint_shown(const MainWindow& window, const SelectionTools& tools) {
    HintShown result;
    const StatusLine& status = window.status_line();
    const QLabel* line = status.line();
    const QString& hint = tools.hint();
    if (hint.isEmpty() || status.hint() != hint || !status.isVisible() || !line->isVisible()) {
        return result;
    }
    // The line lies inside the window, in the status bar at its bottom.
    const QRect in_window(line->mapTo(&window, QPoint(0, 0)), line->size());
    const QRect status_in_window(status.mapTo(&window, QPoint(0, 0)), status.size());
    result.shown = window.rect().contains(in_window) &&
                   status_in_window.bottom() == window.rect().bottom() && line->width() > 0;
    const QString elided =
        line->fontMetrics().elidedText(hint, Qt::ElideRight, line->contentsRect().width());
    result.fits = elided == hint;
    if (status.shown() == StatusLine::Shown::hint) {
        // Shown now: as it fits, and where it is cut, whole in the tooltip.
        result.shown = result.shown && line->text() == elided && status.elided() == !result.fits &&
                       (result.fits || line->toolTip().contains(hint.toHtmlEscaped()));
    }
    return result;
}

void accept_licence(std::string_view tool) {
    accept_external_tool_licence(external_tool_agreement(tool));
}

void withdraw_licences() {
    for (const ExternalToolDescription& tool : external_tools()) {
        if (tool.needs_licence_acceptance) {
            withdraw_external_tool_licence(tool.identifier);
        }
    }
}

LicenceAnswerer::LicenceAnswerer(bool answer_accept)
    : timer_(std::make_unique<QTimer>()), accept_(answer_accept) {
    timer_->setInterval(10);
    QObject::connect(timer_.get(), &QTimer::timeout, timer_.get(), [this] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr || dialog->objectName() != QStringLiteral("licence_dialog")) {
            return;
        }
        QStringList texts;
        for (const QLabel* label : dialog->findChildren<QLabel*>()) {
            texts << label->text();
        }
        labels_ = texts.join(QLatin1Char('\n'));
        const auto* text = dialog->findChild<QPlainTextEdit*>(QStringLiteral("licence_text"));
        agreement_ = text != nullptr ? text->toPlainText() : QString();
        auto* accept = dialog->findChild<QPushButton*>(QStringLiteral("licence_accept"));
        auto* decline = dialog->findChild<QPushButton*>(QStringLiteral("licence_decline"));
        auto* close = dialog->findChild<QPushButton*>(QStringLiteral("licence_close"));
        decline_default_ = decline != nullptr && decline->isDefault() &&
                           (accept == nullptr || !accept->isDefault());
        accept_enabled_ = accept != nullptr && accept->isEnabled();
        ++answered_;
        if (close != nullptr) {
            close->click();
        } else if (accept_ && accept_enabled_) {
            accept->click();
        } else if (decline != nullptr) {
            decline->click();
        } else {
            dialog->reject();
        }
    });
    timer_->start();
}

LicenceAnswerer::~LicenceAnswerer() = default;

std::optional<ParameterValue> other_value(const ParameterDeclaration& parameter) {
    using namespace starbench;
    return std::visit(
        [&](const auto& kind) -> std::optional<ParameterValue> {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, BooleanParameter>) {
                return ParameterValue(!kind.default_value);
            } else if constexpr (std::is_same_v<Kind, IntegerParameter>) {
                if (kind.default_value < kind.maximum) {
                    return ParameterValue(std::int64_t{kind.default_value + 1});
                }
                if (kind.default_value > kind.minimum) {
                    return ParameterValue(std::int64_t{kind.default_value - 1});
                }
                return std::nullopt;
            } else if constexpr (std::is_same_v<Kind, RealParameter>) {
                // A quarter of the way to an end, at a value a control with two decimals shows.
                const double towards =
                    kind.default_value < kind.maximum ? kind.maximum : kind.minimum;
                double value = kind.default_value + (towards - kind.default_value) * 0.25;
                const double rounded = std::round(value * 100.0) / 100.0;
                if (rounded != kind.default_value && rounded >= kind.minimum &&
                    rounded <= kind.maximum) {
                    value = rounded;
                }
                if (value == kind.default_value) {
                    return std::nullopt;
                }
                return ParameterValue(value);
            } else if constexpr (std::is_same_v<Kind, ChoiceParameter>) {
                for (const ChoiceOption& option : choice_options(kind)) {
                    if (option.identifier != kind.default_value) {
                        return ParameterValue(option.identifier);
                    }
                }
                return std::nullopt;
            } else if constexpr (std::is_same_v<Kind, PointListParameter>) {
                std::vector<Point> points = kind.default_value.points();
                if (points.size() < 2) {
                    return std::nullopt;
                }
                const double step = 0.05 * (kind.y_maximum - kind.y_minimum);
                if (points.size() < kind.maximum_count) {
                    // A point between the first two, a little off their line.
                    const Point a = points[0];
                    const Point b = points[1];
                    const double y = std::min(std::max((a.y + b.y) / 2.0 + step, kind.y_minimum),
                                              kind.y_maximum);
                    points.insert(points.begin() + 1, Point{(a.x + b.x) / 2.0, y});
                } else {
                    Point& last = points.back();
                    last.y = last.y > (kind.y_minimum + kind.y_maximum) / 2.0 ? last.y - step
                                                                              : last.y + step;
                }
                return ParameterValue(PointList(std::move(points)));
            } else {
                static_assert(std::is_same_v<Kind, TextParameter>);
                // Only a step holds the curves it read. They have no editor and icons
                // deliberately leave them out (process_icons.cpp, without_settled).
                if (kind.settled) {
                    return std::nullopt;
                }
                return ParameterValue(kind.default_value.empty() ? std::string("1")
                                                                 : "(" + kind.default_value + ")");
            }
        },
        parameter.kind);
}

ParameterSet changed_parameters(const Process& process) {
    // With guarded, a value the combination with the others refuses stays at its default.
    const auto changed = [&process](bool guarded) {
        starbench::ParameterSet parameters = process.default_parameters();
        for (const starbench::ParameterDeclaration& parameter : process.declaration().parameters) {
            if (const auto value = other_value(parameter)) {
                try {
                    starbench::ParameterSet tried = parameters;
                    tried.set(parameter.identifier, *value);
                    if (!guarded || !process.check(tried)) {
                        parameters = std::move(tried);
                    }
                } catch (const starbench::ParameterError&) {
                    // A value the set refuses stays at its default; the check below names it.
                }
            }
        }
        return parameters;
    };
    // Every value changed, unless the process refuses that set as a whole (Curves: the target
    // of the curve points named while that target's own list is changed too).
    starbench::ParameterSet parameters = changed(false);
    const bool refused = process.check(parameters) && !process.check(process.default_parameters());
    return refused ? changed(true) : parameters;
}

QuestionAnswerer::QuestionAnswerer(QString answer) : button_(std::move(answer)) {
    timer_.setInterval(10);
    QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
        const QPointer<QMessageBox> box =
            qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (box == nullptr) {
            return;
        }
        texts_ << box->text();
        const auto plain = [](const QAbstractButton* one) {
            return one != nullptr ? one->text().remove(QLatin1Char('&')) : QString();
        };
        defaults_ << plain(box->defaultButton());
        if (const auto meanwhile = std::exchange(meanwhile_, {})) {
            meanwhile();
        }
        // What happened meanwhile may have closed it.
        if (box == nullptr || !box->isVisible()) {
            return;
        }
        for (QAbstractButton* button : box->buttons()) {
            if (!button_.isEmpty() && plain(button) == button_) {
                button->click();
                return;
            }
        }
        QTest::keyClick(box, Qt::Key_Escape);
        // A box without an answer to Escape would hold the test for good.
        if (box != nullptr && box->isVisible()) {
            box->done(0);
        }
    });
    timer_.start();
}

QStringList asked_on_closing(QWidget& window) {
    QWidget main_window;
    const QPointer<FloatingProcessWindow> frame =
        new FloatingProcessWindow(window, true, main_window);
    frame->show();
    const QuestionAnswerer answers;
    frame->close();
    frame->take_contents();
    delete frame.data();
    window.show();
    return answers.texts();
}

} // namespace starbench::app::test
