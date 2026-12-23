// SPDX-License-Identifier: GPL-3.0-or-later

#include "about_dialog.h"
#include "program_log.h"

#include "command_icons.h"
#include "compute_devices.h"
#include "file_io.h"
#include "process_help.h"
#include "spacing.h"
#include "style.h"
#include "whats_new.h"

#include <starbench/gpu.h>
#include <starbench/notices.h>
#include <starbench/process.h>
#include <starbench/star_field.h>
#include <starbench/version.h>

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFile>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QSysInfo>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTransform>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <thread>

namespace starbench::app {

namespace {

/// The size the window asks for; a smaller screen gets a smaller window, whose pages scroll.
constexpr int preferred_width = 780;
constexpr int preferred_height = 720;
/// The height of the logo.
constexpr int logo_height = 44;

QString copied_text() { return AboutDialog::tr("Copied to the clipboard."); }

QString from_utf8(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString compiler_text() {
#if defined(__clang__)
    return QStringLiteral("Clang ") + QStringLiteral(__clang_version__).trimmed();
#elif defined(__MINGW32__)
    return QStringLiteral("GCC (MinGW-w64) ") + QStringLiteral(__VERSION__);
#elif defined(__GNUC__)
    return QStringLiteral("GCC ") + QStringLiteral(__VERSION__);
#elif defined(_MSC_FULL_VER)
    return QStringLiteral("MSVC ") + QString::number(_MSC_FULL_VER);
#else
    return AboutDialog::tr("unknown");
#endif
}

/// The build type, from app/CMakeLists.txt, and whether the build is a package for users.
QString build_text() {
    QString text = QStringLiteral(STARBENCH_BUILD_TYPE);
    if (text.isEmpty()) {
        text = AboutDialog::tr("no build type");
    }
#if STARBENCH_PACKAGE_BUILD
    text += AboutDialog::tr(", package");
#endif
    return text;
}

// --- The logo ---------------------------------------------------------------------------------

/// A shape of the logo with its colours, in the coordinates of the drawing.
struct LogoShape {
    QPainterPath path;
    std::optional<QColor> fill;
    std::optional<QColor> stroke;
    double stroke_width = 1.0;
    Qt::PenCapStyle cap = Qt::FlatCap;
    Qt::PenJoinStyle join = Qt::MiterJoin;
};

struct LogoDrawing {
    QRectF view_box;
    std::vector<LogoShape> shapes;
};

/// The numbers of an attribute such as a view box or the arguments of a transform.
std::vector<double> numbers_in(QStringView text) {
    static const QRegularExpression number(
        QStringLiteral("[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?"));
    std::vector<double> numbers;
    for (auto match = number.globalMatch(text.toString()); match.hasNext();) {
        numbers.push_back(match.next().captured().toDouble());
    }
    return numbers;
}

/// An SVG transform list of translate, scale and matrix; nullopt for anything else.
std::optional<QTransform> transform_of(const QString& text) {
    static const QRegularExpression operation(QStringLiteral("(\\w+)\\s*\\(([^)]*)\\)"));
    QTransform result;
    for (auto match = operation.globalMatch(text); match.hasNext();) {
        const QRegularExpressionMatch part = match.next();
        const std::vector<double> values = numbers_in(part.capturedView(2));
        QTransform step;
        if (part.captured(1) == QStringLiteral("translate") && !values.empty()) {
            step.translate(values[0], values.size() > 1 ? values[1] : 0.0);
        } else if (part.captured(1) == QStringLiteral("scale") && !values.empty()) {
            step.scale(values[0], values.size() > 1 ? values[1] : values[0]);
        } else if (part.captured(1) == QStringLiteral("matrix") && values.size() == 6) {
            step = QTransform(values[0], values[1], values[2], values[3], values[4], values[5]);
        } else {
            return std::nullopt;
        }
        // The first of the list is applied last.
        result = step * result;
    }
    return result;
}

/// The path of SVG path data with the commands M, L, H, V, C, Q and Z, absolute or relative;
/// nullopt for others.
std::optional<QPainterPath> path_of(const QString& data) {
    static const QRegularExpression token(
        QStringLiteral("[MmLlHhVvCcQqZz]|[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?|"
                       "[^\\s,]"));
    std::vector<QString> tokens;
    for (auto match = token.globalMatch(data); match.hasNext();) {
        tokens.push_back(match.next().captured());
    }
    QPainterPath path;
    QPointF at;
    QChar command;
    std::size_t i = 0;
    const auto number = [&](double& value) {
        if (i >= tokens.size() || tokens[i].front().isLetter()) {
            return false;
        }
        bool ok = false;
        value = tokens[i++].toDouble(&ok);
        return ok;
    };
    const auto point = [&](QPointF& p, bool relative) {
        double x = 0.0;
        double y = 0.0;
        if (!number(x) || !number(y)) {
            return false;
        }
        p = relative ? at + QPointF(x, y) : QPointF(x, y);
        return true;
    };
    while (i < tokens.size()) {
        if (tokens[i].front().isLetter()) {
            command = tokens[i++].front();
        } else if (command.isNull()) {
            return std::nullopt;
        }
        const bool relative = command.isLower();
        QPointF a;
        QPointF b;
        QPointF c;
        double value = 0.0;
        switch (command.toUpper().unicode()) {
        case 'M':
            if (!point(a, relative)) {
                return std::nullopt;
            }
            path.moveTo(a);
            at = a;
            // Further pairs are lines.
            command = relative ? QLatin1Char('l') : QLatin1Char('L');
            break;
        case 'L':
            if (!point(a, relative)) {
                return std::nullopt;
            }
            path.lineTo(a);
            at = a;
            break;
        case 'H':
            if (!number(value)) {
                return std::nullopt;
            }
            at.setX(relative ? at.x() + value : value);
            path.lineTo(at);
            break;
        case 'V':
            if (!number(value)) {
                return std::nullopt;
            }
            at.setY(relative ? at.y() + value : value);
            path.lineTo(at);
            break;
        case 'C':
            if (!point(a, relative) || !point(b, relative) || !point(c, relative)) {
                return std::nullopt;
            }
            path.cubicTo(a, b, c);
            at = c;
            break;
        case 'Q':
            if (!point(a, relative) || !point(b, relative)) {
                return std::nullopt;
            }
            path.quadTo(a, b);
            at = b;
            break;
        case 'Z':
            path.closeSubpath();
            at = path.currentPosition();
            break;
        default:
            return std::nullopt;
        }
    }
    return path;
}

/// A drawing of the logo (packaging/icons/logo-on-dark.svg or logo-on-light.svg, resources of
/// the program): its paths with their colours and transforms. The program reads the few elements
/// the drawing uses rather than depending on Qt SVG; nullopt if the drawing holds anything else.
std::optional<LogoDrawing> read_logo_drawing(const QString& resource) {
    QFile file(resource);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    struct Group {
        QTransform transform;
        QString fill;
    };
    std::vector<Group> groups{{}};
    LogoDrawing result;
    QXmlStreamReader reader(&file);
    while (!reader.atEnd()) {
        const QXmlStreamReader::TokenType token = reader.readNext();
        if (token == QXmlStreamReader::EndElement && reader.name() == QStringLiteral("g")) {
            groups.pop_back();
            continue;
        }
        if (token != QXmlStreamReader::StartElement) {
            continue;
        }
        const QXmlStreamAttributes attributes = reader.attributes();
        const auto own_transform =
            transform_of(attributes.value(QStringLiteral("transform")).toString());
        if (!own_transform) {
            return std::nullopt;
        }
        const QTransform transform = *own_transform * groups.back().transform;
        const QString fill = attributes.hasAttribute(QStringLiteral("fill"))
                                 ? attributes.value(QStringLiteral("fill")).toString()
                                 : groups.back().fill;
        if (reader.name() == QStringLiteral("svg")) {
            const std::vector<double> box = numbers_in(attributes.value(QStringLiteral("viewBox")));
            if (box.size() != 4) {
                return std::nullopt;
            }
            result.view_box = QRectF(box[0], box[1], box[2], box[3]);
        } else if (reader.name() == QStringLiteral("g")) {
            groups.push_back({transform, fill});
        } else if (reader.name() == QStringLiteral("path")) {
            const auto path = path_of(attributes.value(QStringLiteral("d")).toString());
            if (!path) {
                return std::nullopt;
            }
            LogoShape shape;
            shape.path = transform.map(*path);
            if (fill != QStringLiteral("none")) {
                shape.fill = fill.isEmpty() ? QColor(Qt::black) : QColor(fill);
            }
            const QString stroke = attributes.value(QStringLiteral("stroke")).toString();
            if (!stroke.isEmpty() && stroke != QStringLiteral("none")) {
                shape.stroke = QColor(stroke);
                // The transforms of the drawing scale both directions alike.
                const double width =
                    attributes.hasAttribute(QStringLiteral("stroke-width"))
                        ? attributes.value(QStringLiteral("stroke-width")).toDouble()
                        : 1.0;
                shape.stroke_width = width * std::sqrt(std::abs(transform.determinant()));
                if (attributes.value(QStringLiteral("stroke-linecap")) == QStringLiteral("round")) {
                    shape.cap = Qt::RoundCap;
                }
                if (attributes.value(QStringLiteral("stroke-linejoin")) ==
                    QStringLiteral("round")) {
                    shape.join = Qt::RoundJoin;
                }
            }
            result.shapes.push_back(std::move(shape));
        }
    }
    if (reader.hasError() || result.shapes.empty() || result.view_box.isEmpty()) {
        return std::nullopt;
    }
    return result;
}

/// The drawing of the logo for the background of the theme in use, each read once.
const std::optional<LogoDrawing>& logo_drawing() {
    static const std::optional<LogoDrawing> on_dark =
        read_logo_drawing(QStringLiteral(":/logo/logo-on-dark.svg"));
    static const std::optional<LogoDrawing> on_light =
        read_logo_drawing(QStringLiteral(":/logo/logo-on-light.svg"));
    return theme() == Theme::light ? on_light : on_dark;
}

/// Draws the logo lock-up, the mark and "starbench astro", into area: as high as it, from its
/// left edge. Its colours are the logo's own, as the program's icon keeps its own (they do not
/// follow the accent). Without the drawing, the program's icon and the name in the program's
/// font.
void paint_logo(QPainter& painter, const QRectF& area) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (const auto& drawing = logo_drawing()) {
        const double scale = std::min(area.height() / drawing->view_box.height(),
                                      area.width() / drawing->view_box.width());
        painter.translate(area.topLeft());
        painter.scale(scale, scale);
        painter.translate(-drawing->view_box.topLeft());
        for (const LogoShape& shape : drawing->shapes) {
            painter.setBrush(shape.fill ? QBrush(*shape.fill) : QBrush(Qt::NoBrush));
            if (shape.stroke) {
                painter.setPen(
                    QPen(*shape.stroke, shape.stroke_width, Qt::SolidLine, shape.cap, shape.join));
            } else {
                painter.setPen(Qt::NoPen);
            }
            painter.drawPath(shape.path);
        }
    } else {
        const int side = static_cast<int>(area.height());
        painter.drawPixmap(area.topLeft(), program_icon().pixmap(side, side));
        QFont font = painter.font();
        font.setPixelSize(std::max(1, side / 2));
        painter.setFont(font);
        painter.setPen(text_colour());
        painter.drawText(area.adjusted(side + side / 4.0, 0, 0, 0),
                         Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("starbench astro"));
    }
    painter.restore();
}

/// The logo at the top of the About tab.
class LogoLockup : public QWidget {
  public:
    explicit LogoLockup(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("about_logo"));
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        setAccessibleName(QStringLiteral("Starbench Astro"));
    }

    [[nodiscard]] QSize sizeHint() const override {
        const auto& drawing = logo_drawing();
        const double ratio = drawing ? drawing->view_box.width() / drawing->view_box.height() : 5.0;
        return {static_cast<int>(std::ceil(logo_height * ratio)), logo_height};
    }
    [[nodiscard]] QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        const QSize size = sizeHint();
        paint_logo(painter, QRectF(QPointF(0, 0), QSizeF(size)));
    }
};

// --- Small parts --------------------------------------------------------------------------------

/// A path of the system information: cut in its middle where it does not fit, whole in its
/// tooltip; selectable as the other texts.
class PathLabel : public QLabel {
  public:
    PathLabel(QString path, QWidget* parent) : QLabel(parent), path_(std::move(path)) {
        setTextFormat(Qt::PlainText);
        setToolTip(path_);
        setTextInteractionFlags(Qt::TextSelectableByMouse);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setText(path_);
    }

    [[nodiscard]] QSize minimumSizeHint() const override {
        return {0, QLabel::minimumSizeHint().height()};
    }
    [[nodiscard]] QSize sizeHint() const override {
        return {fontMetrics().horizontalAdvance(path_), QLabel::sizeHint().height()};
    }

  protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        setText(fontMetrics().elidedText(path_, Qt::ElideMiddle, contentsRect().width()));
    }

  private:
    QString path_;
};

QLabel* text_label(const QString& text, QWidget* parent, const char* name = nullptr) {
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (name != nullptr) {
        label->setObjectName(QLatin1String(name));
    }
    return label;
}

/// Plain text as HTML, with its web addresses as links.
QString linked(const QString& plain) {
    static const QRegularExpression address(
        QStringLiteral("(https?://[^\\s<>\"]*[^\\s<>\".,;:)])"));
    QString html = plain.toHtmlEscaped();
    html.replace(address, QStringLiteral("<a href=\"\\1\">\\1</a>"));
    return html;
}

/// The section "Methods and code from other projects": each process and command whose
/// declaration credits another free program, in the order of the catalogue, with its credits,
/// their licences and addresses.
QString credits_html() {
    QStringList items;
    const auto add = [&items](const QString& label, const std::vector<Credit>& credits) {
        for (const Credit& credit : credits) {
            QString item = QStringLiteral("<li><b>") + label.toHtmlEscaped() +
                           QStringLiteral("</b>: ") + credit_line_text(credit).toHtmlEscaped();
            const QString source = to_qstring(credit_source_text(credit));
            if (!source.isEmpty()) {
                item += QStringLiteral(" (") + linked(source) + QLatin1Char(')');
            }
            items << item + QStringLiteral("</li>");
        }
    };
    for (const Process* process : all_processes()) {
        add(to_qstring(process->declaration().label), process->declaration().credits);
    }
    for (const IconCommand& command : icon_commands()) {
        add(command.label(), command.declaration().credits);
    }
    add(QCoreApplication::translate("starbench::app::StarMeasurementWindow", "Star Measurement"),
        star_field_credits());
    if (items.isEmpty()) {
        return {};
    }
    return QStringLiteral("<h3>") +
           AboutDialog::tr("Methods and code from other projects").toHtmlEscaped() +
           QStringLiteral("</h3><p>") +
           AboutDialog::tr("These processes take up a method, an idea, default settings or code "
                           "of another free program, or work with data they fetch. Their windows "
                           "name a method, code or data in a line above the settings; ported code "
                           "keeps its notice and licence on the Licences tab.")
               .toHtmlEscaped() +
           QStringLiteral("</p><ul>") + items.join(QString()) + QStringLiteral("</ul>");
}

/// A field of an entry of the notices ("Licence:", "Credit:"): its first line and the indented
/// lines that continue it, joined.
QString entry_field(std::string_view entry, const QString& field) {
    QString value;
    bool inside = false;
    for (const QString& line : from_utf8(entry).split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (!inside && trimmed.startsWith(field)) {
            inside = true;
            value = trimmed.mid(field.size()).trimmed();
        } else if (inside && line.startsWith(QStringLiteral("             "))) {
            value += QLatin1Char(' ') + trimmed;
        } else if (inside) {
            break;
        }
    }
    return value;
}

/// The version as the list shows it, without the commit, which the text names.
QString short_version(std::string_view version) {
    return from_utf8(version).section(QStringLiteral(" (commit"), 0, 0);
}

} // namespace

std::vector<InformationLine> system_information(const RunInformation& run) {
    std::vector<InformationLine> lines;
    const auto add = [&lines](const QString& label, const QString& value, bool path = false) {
        lines.push_back({label, value, path});
    };
    add(AboutDialog::tr("Starbench"), to_qstring(version()));
    add(AboutDialog::tr("Qt"),
        AboutDialog::tr("%1, built with %2")
            .arg(QString::fromLatin1(qVersion()), QStringLiteral(QT_VERSION_STR)));
    add(AboutDialog::tr("System"),
        QStringLiteral("%1 (%2 %3, %4)")
            .arg(QSysInfo::prettyProductName(), QSysInfo::kernelType(), QSysInfo::kernelVersion(),
                 QSysInfo::currentCpuArchitecture()));
    add(AboutDialog::tr("Platform plugin"), QGuiApplication::platformName());
    add(AboutDialog::tr("Compiler"), compiler_text());
    add(AboutDialog::tr("Build"), build_text());
    if (run.devices != nullptr) {
        const GpuDeviceList& list = run.devices->devices();
        for (const GpuDeviceInfo& device : list.devices) {
            QString text =
                AboutDialog::tr("%1 (%2), driver %3 %4, Vulkan %5")
                    .arg(to_qstring(device.name), to_qstring(gpu_device_kind_name(device.kind)),
                         to_qstring(device.driver_name), to_qstring(device.driver_version),
                         to_qstring(device.api_version));
            if (list.automatic_choice == device.index) {
                text += AboutDialog::tr("; automatic choice");
            }
            add(AboutDialog::tr("GPU device %1").arg(device.index), text);
        }
        if (list.devices.empty()) {
            add(AboutDialog::tr("GPU devices"),
                AboutDialog::tr("none: %1").arg(to_qstring(list.problem)));
        }
        for (const std::string& unusable : list.unusable) {
            add(AboutDialog::tr("Not usable"), to_qstring(unusable));
        }
        const ComputeChoice choice = run.devices->current();
        QString in_use = choice.name;
        if (!choice.gpu_index) {
            if (const auto preview = run.devices->preview_device()) {
                in_use = AboutDialog::tr("%1; previews that have a fast GPU variant on %2")
                             .arg(choice.name, run.devices->name(*preview));
            }
        }
        add(AboutDialog::tr("In use"), in_use);
    }
    const unsigned cores = std::max(1U, std::thread::hardware_concurrency());
    add(AboutDialog::tr("Threads"), AboutDialog::tr("%1 per step, %2 for the work of all images")
                                        .arg(cores)
                                        .arg(run.pool_threads));
    add(AboutDialog::tr("Settings"), run.settings_file, true);
    if (run.history_folder.isEmpty()) {
        add(AboutDialog::tr("History"), AboutDialog::tr("no folder; older states stay in memory"));
    } else {
        add(AboutDialog::tr("History"), run.history_folder, true);
    }
    add(AboutDialog::tr("Catalogue cache"), run.catalogue_cache, true);
    if (!run.local_catalogue.isEmpty()) {
        add(AboutDialog::tr("Local catalogue"), run.local_catalogue, true);
    }
    if (!run.process_icons_file.isEmpty()) {
        add(AboutDialog::tr("Process icons"), run.process_icons_file, true);
    }
    return lines;
}

QString information_text(const std::vector<InformationLine>& lines) {
    QString text;
    for (const InformationLine& line : lines) {
        if (line.path) {
            continue;
        }
        text += line.label + QStringLiteral(": ") + line.value + QLatin1Char('\n');
    }
    return text;
}

AboutDialog::AboutDialog(const RunInformation& run, QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("about_dialog"));
    setWindowTitle(tr("About Starbench"));
    const std::vector<InformationLine> lines = system_information(run);
    information_ = LogPrivacy::of_session().shareable(information_text(lines));

    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("about_tabs"));
    tabs_->addTab(make_about_page(lines), tr("About"));
    tabs_->addTab(make_whats_new_page(), tr("What's New"));
    tabs_->addTab(make_licences_page(), tr("Licences"));
    tabs_->addTab(make_acknowledgements_page(), tr("Acknowledgements"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(spacing::sections);
    layout->addWidget(tabs_);
    layout->addWidget(buttons);

    // As large as the pages want, on a small screen as large as it allows: the pages scroll.
    QSize size(preferred_width, preferred_height);
    if (const QScreen* screen =
            parent != nullptr ? parent->screen() : QGuiApplication::primaryScreen()) {
        const QSize room = screen->availableGeometry().size() - QSize(40, 60);
        size = size.boundedTo(room);
    }
    resize(size);
}

QWidget* AboutDialog::make_about_page(const std::vector<InformationLine>& lines) {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(new LogoLockup(page));
    layout->addSpacing(spacing::tight);

    auto* version_line =
        text_label(tr("Version %1").arg(to_qstring(version())), page, "about_version");
    QFont bold = version_line->font();
    bold.setWeight(QFont::DemiBold);
    version_line->setFont(bold);
    layout->addWidget(version_line);
    layout->addWidget(text_label(
        tr("Astrophotography image processing for deep-sky images: calibration, registration and "
           "stacking, stretches, colour and the processes around them, each a step of the "
           "image's history, on the processor or a GPU, from this window, the command line or "
           "Python."),
        page, "about_summary"));

    auto* licence = text_label(
        tr("Starbench is free software: you can redistribute it and change it under the terms of "
           "the GNU General Public License, version 3 or (at your option) any later version. It "
           "comes WITHOUT ANY WARRANTY."),
        page, "about_licence");
    auto* licence_button = new QPushButton(tr("Licence Text"), page);
    licence_button->setObjectName(QStringLiteral("about_licence_text"));
    licence_button->setToolTip(tr("Shows the GNU General Public License on the Licences tab."));
    connect(licence_button, &QPushButton::clicked, this, [this] {
        choose_licence(0);
        show_page(Page::licences);
    });
    auto* licence_row = new QHBoxLayout;
    licence_row->addWidget(licence, 1);
    licence_row->addWidget(licence_button, 0, Qt::AlignTop);
    layout->addLayout(licence_row);

    // The copyright line and the first paragraph of AUTHORS, as the repository states them.
    const QString authors = from_utf8(program_authors()).section(QStringLiteral("\n\n"), 0, 0);
    auto* copyright =
        text_label(from_utf8(program_copyright()) + QLatin1Char('\n') + authors.simplified(), page,
                   "about_copyright");
    QPalette muted = copyright->palette();
    muted.setColor(QPalette::WindowText, secondary_text_colour());
    copyright->setPalette(muted);
    layout->addWidget(copyright);
    layout->addWidget(text_label(
        QStringLiteral("Qt %1 – Copyright (C) The Qt Company Ltd. and other contributors.\n")
                .arg(QString::fromLatin1(qVersion())) +
            tr("See Licences > Qt for the GNU LGPL v3 and Licences > Starbench for the GNU GPL "
               "v3."),
        page, "about_qt_copyright"));
    if (find_third_party_notice("libraw")) {
        layout->addWidget(text_label(
            QStringLiteral("LibRaw – ") + from_utf8(libraw_copyright) + QLatin1Char('\n') +
                tr("See Licences > LibRaw for the GNU LGPL v2.1."),
            page, "about_libraw_copyright"));
    }
    // What the program runs on, apart from what it is: another block.
    layout->addSpacing(spacing::blocks - spacing::related);

    auto* information = new QGroupBox(tr("System Information"), page);
    information->setObjectName(QStringLiteral("system_information"));
    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    for (const InformationLine& line : lines) {
        QLabel* value = line.path ? new PathLabel(line.value, information)
                                  : text_label(line.value, information);
        auto* label = text_label(line.label + QLatin1Char(':'), information);
        label->setWordWrap(false);
        form->addRow(label, value);
    }
    copy_ = new QPushButton(tr("Copy"), information);
    copy_->setObjectName(QStringLiteral("copy_system_information"));
    copy_->setToolTip(
        tr("Copies system information without local paths. Review it before sharing."));
    connect(copy_, &QPushButton::clicked, this, &AboutDialog::copy_information);
    copied_ = new QLabel(information);
    copied_->setObjectName(QStringLiteral("system_information_copied"));
    QPalette quiet = copied_->palette();
    quiet.setColor(QPalette::WindowText, secondary_text_colour());
    copied_->setPalette(quiet);
    // Room for what it says after a copy from the start, so that the dialog keeps its size.
    copied_->setMinimumWidth(copied_->fontMetrics().horizontalAdvance(copied_text()));
    auto* copy_row = new QHBoxLayout;
    copy_row->addWidget(copied_, 1);
    copy_row->addWidget(copy_);
    auto* information_layout = new QVBoxLayout(information);
    information_layout->addLayout(form);
    information_layout->addLayout(copy_row);
    layout->addWidget(information);
    layout->addStretch(1);

    // On a small screen the page scrolls rather than making the window taller than the screen.
    auto* scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("about_page"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    return scroll;
}

QWidget* AboutDialog::make_whats_new_page() {
    whats_new_ = new QTextBrowser;
    whats_new_->setObjectName(QStringLiteral("whats_new"));
    // The list has no links; were one added, it would open only on a click.
    whats_new_->setOpenExternalLinks(true);
    whats_new_->setHtml(
        changelog_html(parse_changelog(program_changelog_text()), to_qstring(version())));
    return whats_new_;
}

QWidget* AboutDialog::make_licences_page() {
    auto* page = new QWidget;
    licence_list_ = new QTreeWidget(page);
    licence_list_->setObjectName(QStringLiteral("licence_list"));
    licence_list_->setColumnCount(3);
    licence_list_->setHeaderLabels({tr("Name"), tr("Version"), tr("Licence")});
    licence_list_->setRootIsDecorated(false);
    licence_list_->setUniformRowHeights(true);
    licence_list_->setAllColumnsShowFocus(true);
    licence_list_->header()->setStretchLastSection(false);
    licence_list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    licence_list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    licence_list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    const auto add = [this](const QString& name, const QString& version, const QString& licence,
                            const QString& tip) {
        auto* item = new QTreeWidgetItem(licence_list_, {name, version, licence});
        for (int column = 0; column < 3; ++column) {
            item->setToolTip(column, tip);
        }
    };
    add(QStringLiteral("Starbench"), to_qstring(version()), QStringLiteral("GPL-3.0-or-later"),
        tr("Starbench itself"));
    for (const ThirdPartyNotice& notice : third_party_notices()) {
        add(from_utf8(notice.name), short_version(notice.version), from_utf8(notice.licence),
            from_utf8(notice.entry).trimmed());
    }

    licence_text_ = new QPlainTextEdit(page);
    licence_text_->setObjectName(QStringLiteral("licence_text"));
    licence_text_->setReadOnly(true);
    licence_text_->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                           Qt::TextSelectableByKeyboard);
    licence_text_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    licence_text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    connect(licence_list_, &QTreeWidget::currentItemChanged, this, [this] {
        show_licence(licence_list_->indexOfTopLevelItem(licence_list_->currentItem()));
    });

    auto* splitter = new QSplitter(Qt::Vertical, page);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(licence_list_);
    splitter->addWidget(licence_text_);
    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 3);

    auto* note = text_label(tr("A package carries the same notices in THIRD-PARTY-NOTICES.txt "
                               "beside the program, and the licence texts in licenses/."),
                            page, "licences_note");
    QPalette muted = note->palette();
    muted.setColor(QPalette::WindowText, secondary_text_colour());
    note->setPalette(muted);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(splitter, 1);
    layout->addWidget(note);
    choose_licence(0);
    return page;
}

QWidget* AboutDialog::make_acknowledgements_page() {
    acknowledgements_ = new QTextBrowser;
    acknowledgements_->setObjectName(QStringLiteral("acknowledgements"));
    // Only a click opens a link, in the system's browser; nothing is fetched otherwise.
    acknowledgements_->setOpenExternalLinks(true);
    fill_acknowledgements();
    return acknowledgements_;
}

void AboutDialog::fill_acknowledgements() {
    QString html = QStringLiteral("<p>") +
                   tr("Starbench rests on the work of others. The software and data in it are "
                      "listed on the Licences tab; these sources ask to be credited in the words "
                      "below, also in work made with their data.")
                       .toHtmlEscaped() +
                   QStringLiteral("</p>");

    if (const ThirdPartyNotice* gaia = find_third_party_notice("gaia")) {
        html += QStringLiteral("<h3>") + tr("Gaia").toHtmlEscaped() + QStringLiteral("</h3><p>") +
                tr("Plate solving and the colour calibration use stars of the Gaia catalogue "
                   "(Data Release 3), which Starbench fetches from the Gaia archive of ESA, or "
                   "from its files for bulk download (cdn.gea.esac.esa.int) and then VizieR "
                   "where the archive does not answer, when your work needs them. "
                   "The data are not part of Starbench. Their licence:")
                    .toHtmlEscaped() +
                QStringLiteral(" ") + linked(entry_field(gaia->entry, QStringLiteral("Licence:"))) +
                QStringLiteral("</p><p>") +
                tr("Work that uses them should acknowledge them:").toHtmlEscaped() +
                QStringLiteral("</p><blockquote>") +
                linked(entry_field(gaia->entry, QStringLiteral("Credit:"))) +
                QStringLiteral("</blockquote><p>") +
                tr("and cite Gaia Collaboration, Prusti et al. (2016), A&A 595, A1 and Gaia "
                   "Collaboration, Vallenari et al. (2023), A&A 674, A1; for the spectra also "
                   "De Angeli et al. (2023), A&A 674, A2 and Montegriffo et al. (2023), A&A "
                   "674, A3.")
                    .toHtmlEscaped() +
                QStringLiteral("</p>");
    }

    if (const ThirdPartyNotice* vizier = find_third_party_notice("vizier")) {
        html += QStringLiteral("<h3>") + tr("VizieR").toHtmlEscaped() + QStringLiteral("</h3><p>") +
                tr("When the Gaia archive does not answer, the same data come from VizieR at "
                   "the CDS in Strasbourg or one of its mirrors. The CDS asks work that used "
                   "them to say so:")
                    .toHtmlEscaped() +
                QStringLiteral("</p><blockquote>") +
                linked(entry_field(vizier->entry, QStringLiteral("Credit:"))) +
                QStringLiteral("</blockquote>");
    }

    if (const ThirdPartyNotice* map = find_third_party_notice("halpha-map")) {
        html += QStringLiteral("<h3>") + tr("H-alpha all-sky map").toHtmlEscaped() +
                QStringLiteral("</h3><p>") +
                tr("Gradient Removal by Reference can take the H-alpha all-sky map of "
                   "D. P. Finkbeiner (ApJS 146, 407, 2003) as its reference, cut for the image's "
                   "field by hips2fits at the CDS in Strasbourg. Licence:")
                    .toHtmlEscaped() +
                QStringLiteral(" ") + linked(entry_field(map->entry, QStringLiteral("Licence:"))) +
                QStringLiteral(". ") +
                tr("The paper of the map asks work that used it to cite the three surveys it "
                   "comes from and to carry on their acknowledgements, and the CDS asks for its "
                   "own:")
                    .toHtmlEscaped() +
                QStringLiteral("</p><blockquote>") +
                linked(entry_field(map->entry, QStringLiteral("Credit:"))) +
                QStringLiteral("</blockquote><p>") +
                linked(entry_field(map->entry, QStringLiteral("Data:"))) + QStringLiteral("</p>");
    }

    if (const ThirdPartyNotice* spectra = find_third_party_notice("reference-spectra")) {
        html += QStringLiteral("<h3>") + tr("Reference spectra").toHtmlEscaped() +
                QStringLiteral("</h3><p>") +
                tr("The measured white references of the colour calibration are adapted from "
                   "spectra of the Mikulski Archive for Space Telescopes (MAST) at the Space "
                   "Telescope Science Institute (STScI), under CC BY 4.0, with this "
                   "attribution:")
                    .toHtmlEscaped() +
                QStringLiteral("</p>");
        for (const NoticeText& text : spectra->texts) {
            // The attribution; the licence itself is on the Licences tab.
            if (from_utf8(text.title).endsWith(QStringLiteral("reference-spectra.txt"))) {
                html += QStringLiteral("<pre>") + linked(from_utf8(text.text)) +
                        QStringLiteral("</pre>");
            }
        }
    }

    // Annotation: its letters come with the programs, its catalogues only when the user asks.
    if (find_third_party_notice("annotation-letters") != nullptr) {
        html += QStringLiteral("<h3>") + tr("Annotation").toHtmlEscaped() +
                QStringLiteral("</h3><p>") +
                tr("Annotation names objects after OpenNGC by Mattia Verga (CC BY-SA 4.0), and "
                   "stars after the IAU Catalog of Star Names of the IAU Working Group on Star "
                   "Names and the Yale Bright Star Catalogue (D. Hoffleit and W. H. Warren Jr.), "
                   "which Starbench downloads when asked to. The constellation lines are based "
                   "on charts by the IAU and Sky & Telescope (Roger Sinnott and Rick Fienberg, "
                   "figures by Alan MacRobert), licensed under Creative Commons Attribution 4.0. "
                   "Olaf Frohn modified some lines for d3-celestial (BSD-3-Clause). Starbench "
                   "downloads the lines on request and draws them for the image field. "
                   "The lettering uses Inter (Rasmus Andersson) and Noto Serif (the Noto "
                   "Project Authors), under the SIL Open Font License 1.1. A picture's credit "
                   "line names the catalogues.")
                    .toHtmlEscaped() +
                QStringLiteral("</p>");
    }

    // A package carries Qt, and with it code of third parties whose licences ask for these words.
    if (const ThirdPartyNotice* qt = find_third_party_notice("qt")) {
        const QString credit = entry_field(qt->entry, QStringLiteral("Credit:"));
        if (!credit.isEmpty()) {
            html += QStringLiteral("<h3>") + tr("Qt").toHtmlEscaped() + QStringLiteral("</h3><p>") +
                    tr("The Qt libraries and plugins of this package contain code of third "
                       "parties whose licences ask for these words:")
                        .toHtmlEscaped() +
                    QStringLiteral("</p><blockquote>") + linked(credit) +
                    QStringLiteral("</blockquote>");
        }
    }

    html += QStringLiteral("<h3>") + tr("Methods").toHtmlEscaped() + QStringLiteral("</h3><p>") +
            tr("The processes follow published methods. The documentation of the source code "
               "(docs/) names the papers and books on the pages of the processes and methods, and "
               "so does the code next to each implementation; this window does not repeat them.")
                .toHtmlEscaped() +
            QStringLiteral("</p>");

    html += credits_html();

    html += QStringLiteral("<h3>") + tr("Other programs").toHtmlEscaped() +
            QStringLiteral("</h3><p>") +
            tr("The names of other programs, products and their makers in the program and its "
               "documentation say what Starbench works with or where a method it uses is "
               "described. They belong to their owners, some of them as trade marks. Starbench "
               "is not connected with these makers, and they have not endorsed it.")
                .toHtmlEscaped() +
            QStringLiteral("</p>");

    const int scrolled = acknowledgements_->verticalScrollBar() != nullptr
                             ? acknowledgements_->verticalScrollBar()->value()
                             : 0;
    acknowledgements_->setHtml(html);
    acknowledgements_->verticalScrollBar()->setValue(scrolled);
}

void AboutDialog::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    // Links take the accent colour of the palette when the text is set; another accent scheme
    // sets it again.
    if (event->type() == QEvent::PaletteChange && acknowledgements_ != nullptr) {
        fill_acknowledgements();
    }
}

void AboutDialog::show_page(Page page) {
    switch (page) {
    case Page::about:
        tabs_->setCurrentIndex(0);
        break;
    case Page::whats_new:
        tabs_->setCurrentIndex(1);
        break;
    case Page::licences:
        tabs_->setCurrentIndex(2);
        break;
    case Page::acknowledgements:
        tabs_->setCurrentIndex(3);
        break;
    }
}

AboutDialog::Page AboutDialog::page() const {
    switch (tabs_->currentIndex()) {
    case 1:
        return Page::whats_new;
    case 2:
        return Page::licences;
    case 3:
        return Page::acknowledgements;
    default:
        return Page::about;
    }
}

void AboutDialog::copy_information() {
    QGuiApplication::clipboard()->setText(information_);
    copied_->setText(copied_text());
}

void AboutDialog::choose_licence(int row) {
    if (QTreeWidgetItem* item = licence_list_->topLevelItem(row)) {
        licence_list_->setCurrentItem(item);
        show_licence(row);
    }
}

void AboutDialog::show_licence(int row) {
    const std::span<const ThirdPartyNotice> notices = third_party_notices();
    if (row == 0) {
        licence_text_->setPlainText(from_utf8(program_licence()));
    } else if (row > 0 && static_cast<std::size_t>(row) <= notices.size()) {
        licence_text_->setPlainText(
            from_utf8(notice_text(notices[static_cast<std::size_t>(row) - 1])));
    }
}

} // namespace starbench::app
