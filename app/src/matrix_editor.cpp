// SPDX-License-Identifier: GPL-3.0-or-later

#include "matrix_editor.h"

#include "expression_editor.h"
#include "file_io.h"
#include "form_layout.h"
#include "numbers.h"
#include "steady_text.h"
#include "style.h"

#include <starbench/convolution_kernel.h>

#include <QAction>
#include <QClipboard>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <variant>

namespace starbench::app {

namespace {

/// The rows and columns of fields the grid shows without scrolling.
constexpr int shown_fields = 5;

/// The number a field is as wide as.
constexpr const char* widest_number = "-00.000";

/// Most characters of a template's text in its tooltip line.
constexpr int template_characters = 60;

/// How wide the frame around the centre field and a marked field is.
constexpr qreal frame_width = 2.0;

/// The text of a number as the grid writes it: the shortest that reads back as the same number,
/// in the C locale; 0 without a sign.
QString number_text(double value) {
    return value == 0.0 ? QStringLiteral("0")
                        : QString::number(value, 'g', QLocale::FloatingPointShortest);
}

/// The scroll area of the grid: as large as five rows and five columns of fields, whatever the
/// size of the matrix, so that the window keeps its size when the matrix changes.
class GridArea : public QScrollArea {
  public:
    explicit GridArea(QWidget* parent) : QScrollArea(parent) {}

    void set_hint(QSize hint, QSize least) {
        hint_ = hint;
        least_ = least;
        updateGeometry();
    }

    [[nodiscard]] QSize sizeHint() const override { return hint_; }
    [[nodiscard]] QSize minimumSizeHint() const override { return least_; }

  private:
    QSize hint_;
    QSize least_;
};

} // namespace

/// The widget of the fields: draws the frame of the centre field and that of a marked field
/// around them.
class MatrixEditor::Grid : public QWidget {
  public:
    explicit Grid(QWidget* parent) : QWidget(parent) {}

    QLineEdit* centre = nullptr;
    QLineEdit* marked = nullptr;

  protected:
    void paintEvent(QPaintEvent* event) override {
        QWidget::paintEvent(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(Qt::NoBrush);
        const auto frame = [&](const QLineEdit* field, const QColor& colour) {
            if (field == nullptr || !field->isVisible()) {
                return;
            }
            painter.setPen(QPen(colour, frame_width));
            const qreal out = frame_width;
            painter.drawRoundedRect(QRectF(field->geometry()).adjusted(-out, -out, out, out),
                                    out * 2, out * 2);
        };
        frame(centre, accent_colour());
        // A mistake over the centre's mark.
        frame(marked, problem_colour());
    }
};

MatrixEditor::MatrixEditor(const ParameterDeclaration& parameter, QWidget* parent)
    : QWidget(parent), largest_(convolution_matrix_largest_side) {
    const auto& kind = std::get<TextParameter>(parameter.kind);
    const QString identifier = to_qstring(parameter.identifier);
    setObjectName(identifier);

    // Made in the order of the keyboard focus: the size, the templates, the switch, the fields
    // row by row, the text.
    auto* size_label = new QLabel(tr("Size"), this);
    size_label->setObjectName(identifier + QStringLiteral("_size_label"));
    rows_box_ = new QComboBox(this);
    rows_box_->setObjectName(identifier + QStringLiteral("_rows"));
    rows_box_->setAccessibleName(tr("Rows"));
    rows_box_->setToolTip(tr("Rows of the matrix: an odd number, so that it has a middle row."));
    auto* times = new QLabel(QString(QChar(0x00D7)), this);
    times->setObjectName(identifier + QStringLiteral("_times"));
    columns_box_ = new QComboBox(this);
    columns_box_->setObjectName(identifier + QStringLiteral("_columns"));
    columns_box_->setAccessibleName(tr("Columns"));
    columns_box_->setToolTip(
        tr("Columns of the matrix: an odd number, so that it has a middle column."));
    for (std::size_t n = 1; n <= largest_; n += 2) {
        const QString text = QString::number(n);
        rows_box_->addItem(text, static_cast<int>(n));
        columns_box_->addItem(text, static_cast<int>(n));
    }
    size_label->setBuddy(rows_box_);

    templates_ = new QToolButton(this);
    templates_->setObjectName(identifier + QStringLiteral("_templates"));
    templates_->setText(tr("Templates"));
    templates_->setPopupMode(QToolButton::InstantPopup);
    templates_->setToolTip(tr("Replaces the matrix with one of these."));
    auto* menu = new QMenu(templates_);
    menu->setToolTipsVisible(true);
    for (std::size_t i = 0; i < kind.examples.size(); ++i) {
        const std::string text = kind.examples[i];
        const QString shown = to_qstring(text);
        QString label = i < kind.example_labels.size() ? to_qstring(kind.example_labels[i])
                                                       : shown.simplified();
        if (label.size() > template_characters) {
            label = label.left(template_characters - 1) + QChar(0x2026);
        }
        QAction* action = menu->addAction(label);
        action->setToolTip(shown);
        action->setStatusTip(shown.simplified());
        connect(action, &QAction::triggered, this, [this, text] { take_text(text); });
    }
    templates_->setMenu(menu);
    templates_->setEnabled(!kind.examples.empty());
    // The style draws the arrow of the menu in a corner; room for it beside the text.
    templates_->setMinimumWidth(templates_->sizeHint().width() +
                                templates_->fontMetrics().averageCharWidth());

    text_switch_ = new QToolButton(this);
    text_switch_->setObjectName(identifier + QStringLiteral("_text_switch"));
    text_switch_->setText(tr("Text"));
    text_switch_->setCheckable(true);
    text_switch_->setToolTip(tr("Shows the matrix as text, a row per line, and back as a grid."));

    auto* top = new QHBoxLayout;
    form_layout::set_row(*top);
    top->addWidget(size_label);
    top->addWidget(rows_box_);
    top->addWidget(times);
    top->addWidget(columns_box_);
    top->addWidget(templates_);
    top->addWidget(text_switch_);
    top->addStretch(1);

    area_ = new GridArea(this);
    area_->setObjectName(identifier + QStringLiteral("_grid"));
    area_->setWidgetResizable(true);
    area_->setFocusPolicy(Qt::NoFocus);
    grid_ = new Grid(area_);
    auto* fields = new QGridLayout(grid_);
    // Room around each field for the frame of the centre.
    fields->setContentsMargins(spacing::tight, spacing::tight, spacing::tight, spacing::tight);
    fields->setSpacing(spacing::tight);
    // Any characters of a number; the reader says whether they make one. A comma is a point.
    auto* validator =
        new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[-+0-9.,eE]*")), this);
    for (std::size_t r = 0; r < largest_; ++r) {
        for (std::size_t c = 0; c < largest_; ++c) {
            auto* field = new QLineEdit(grid_);
            field->setObjectName(identifier + QStringLiteral("_cell_%1_%2").arg(r).arg(c));
            field->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            field->setValidator(validator);
            field->installEventFilter(this);
            field->hide();
            fields->addWidget(field, static_cast<int>(r), static_cast<int>(c));
            connect(field, &QLineEdit::textEdited, this, &MatrixEditor::cell_edited);
            connect(field, &QLineEdit::editingFinished, this, [this] {
                if (delay_.isActive()) {
                    flush();
                }
            });
            cells_.push_back(field);
        }
    }
    // The fields stay at the top left of a larger area.
    fields->setRowStretch(static_cast<int>(largest_), 1);
    fields->setColumnStretch(static_cast<int>(largest_), 1);
    area_->setWidget(grid_);

    editor_ = new ExpressionEditor(parameter, this);
    // Named apart from this editor, which bears the parameter's name.
    editor_->setObjectName(identifier + QStringLiteral("_text_editor"));
    editor_->text_edit()->setObjectName(identifier + QStringLiteral("_text_editor_text"));
    // The templates serve the text as well.
    editor_->examples_button()->hide();
    connect(editor_, &ExpressionEditor::changed, this, &MatrixEditor::text_edited);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName(identifier + QStringLiteral("_pages"));
    pages_->addWidget(area_);
    pages_->addWidget(editor_);

    sum_ = new SteadyText(this);
    sum_->setObjectName(identifier + QStringLiteral("_sum"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);
    layout->addLayout(top);
    layout->addWidget(pages_);
    layout->addWidget(sum_);

    // Fields as wide as a number of a few digits, the area as large as five of them each way.
    QLineEdit* first = cells_.front();
    const QFontMetrics metrics(first->font());
    const int padding =
        first->sizeHint().width() - metrics.horizontalAdvance(QLatin1Char('x')) * 17;
    const int field_width =
        metrics.horizontalAdvance(QString::fromLatin1(widest_number)) + std::max(padding, 0);
    for (QLineEdit* field : cells_) {
        field->setFixedWidth(field_width);
    }
    const int field_height = first->sizeHint().height();
    const int frame = 2 * area_->frameWidth();
    const int bar = area_->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, area_);
    const auto across = [&](int count) {
        return count * field_width + (count - 1) * spacing::tight + 2 * spacing::tight;
    };
    const int height = shown_fields * field_height + (shown_fields - 1) * spacing::tight +
                       2 * spacing::tight + frame + bar;
    static_cast<GridArea*>(area_)->set_hint(QSize(across(shown_fields) + frame + bar, height),
                                            QSize(across(3) + frame + bar, height));
    area_->setFixedHeight(height);

    delay_.setSingleShot(true);
    delay_.setInterval(ExpressionEditor::check_delay);
    connect(&delay_, &QTimer::timeout, this, &MatrixEditor::flush);
    connect(rows_box_, &QComboBox::activated, this, &MatrixEditor::size_chosen);
    connect(columns_box_, &QComboBox::activated, this, &MatrixEditor::size_chosen);
    connect(text_switch_, &QToolButton::toggled, this, [this](bool on) { show_text(on); });

    set_text(kind.default_value);
}

MatrixEditor::~MatrixEditor() {
    // The parts are destroyed after the members; what they signal on the way must not reach the
    // editor any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

std::string MatrixEditor::text() const { return exact_; }

void MatrixEditor::set_text(const std::string& text) {
    delay_.stop();
    exact_ = text;
    reported_ = text;
    written_by_grid_ = false;
    editor_->set_text(text);
    show_reading();
}

QLineEdit* MatrixEditor::cell(std::size_t row, std::size_t column) const {
    if (row >= largest_ || column >= largest_) {
        return nullptr;
    }
    return cells_[row * largest_ + column];
}

bool MatrixEditor::change_pending() const { return delay_.isActive() || editor_->change_pending(); }

void MatrixEditor::flush() {
    delay_.stop();
    if (editor_->change_pending()) {
        // Reports through text_edited.
        editor_->flush();
    }
    if (exact_ != reported_) {
        reported_ = exact_;
        emit changed();
    }
}

bool MatrixEditor::text_shown() const { return pages_->currentWidget() == editor_; }

void MatrixEditor::show_text(bool shown) {
    text_wanted_ = shown;
    show_page();
}

void MatrixEditor::show_matrix(std::size_t rows, std::size_t columns,
                               const std::vector<QString>& numbers) {
    rows_ = rows;
    columns_ = columns;
    for (std::size_t r = 0; r < largest_; ++r) {
        for (std::size_t c = 0; c < largest_; ++c) {
            QLineEdit* field = cell(r, c);
            const bool used = r < rows && c < columns;
            if (used) {
                field->setText(numbers[r * columns + c]);
                field->setCursorPosition(0);
            }
            const bool centre = used && r == rows / 2 && c == columns / 2;
            QFont font = field->font();
            font.setBold(centre);
            field->setFont(font);
            field->setAccessibleName(centre
                                         ? tr("Row %1, column %2, the centre").arg(r + 1).arg(c + 1)
                                         : tr("Row %1, column %2").arg(r + 1).arg(c + 1));
            field->setVisible(used);
        }
    }
    {
        const QSignalBlocker rows_blocker(rows_box_);
        const QSignalBlocker columns_blocker(columns_box_);
        rows_box_->setCurrentIndex(static_cast<int>(rows / 2));
        columns_box_->setCurrentIndex(static_cast<int>(columns / 2));
    }
    grid_->centre = cell(rows / 2, columns / 2);
    grid_->marked = nullptr;
    marked_cell_.reset();
    grid_->update();
}

std::string MatrixEditor::grid_text(std::vector<std::size_t>* starts) const {
    std::string text;
    for (std::size_t r = 0; r < rows_; ++r) {
        if (r > 0) {
            text += '\n';
        }
        for (std::size_t c = 0; c < columns_; ++c) {
            if (c > 0) {
                text += ' ';
            }
            if (starts != nullptr) {
                starts->push_back(text.size());
            }
            const QString number = typed_number(cell(r, c)->text().trimmed());
            text += number.isEmpty() ? std::string("0") : number.toStdString();
        }
    }
    if (starts != nullptr) {
        // The places of the fields as typed, for a mistake.
        return text;
    }
    // Each number as the shortest text that reads back as it, where they all are numbers.
    const auto read = read_convolution_matrix(text);
    const auto* matrix = std::get_if<ConvolutionMatrix>(&read);
    if (matrix == nullptr || matrix->rows != rows_ || matrix->columns != columns_) {
        return text;
    }
    std::string written;
    for (std::size_t r = 0; r < rows_; ++r) {
        for (std::size_t c = 0; c < columns_; ++c) {
            if (c > 0 || r > 0) {
                written += c > 0 ? ' ' : '\n';
            }
            written += number_text(matrix->weights[r * columns_ + c]).toStdString();
        }
    }
    return written;
}

void MatrixEditor::cell_edited() {
    exact_ = grid_text();
    written_by_grid_ = true;
    grid_available_ = true;
    // The text editor shows the same text, so that a mark there belongs to it.
    editor_->set_text(exact_);
    if (grid_->marked != nullptr) {
        grid_->marked = nullptr;
        marked_cell_.reset();
        grid_->update();
    }
    show_sum();
    delay_.start();
}

void MatrixEditor::resize_grid(std::size_t rows, std::size_t columns) {
    rows = std::clamp<std::size_t>(rows | 1U, 1, largest_);
    columns = std::clamp<std::size_t>(columns | 1U, 1, largest_);
    if (!grid_available_ || (rows == rows_ && columns == columns_)) {
        return;
    }
    // Both sizes are odd, so the matrix grows or shrinks by as much on each side.
    const auto shift_rows =
        (static_cast<std::ptrdiff_t>(rows) - static_cast<std::ptrdiff_t>(rows_)) / 2;
    const auto shift_columns =
        (static_cast<std::ptrdiff_t>(columns) - static_cast<std::ptrdiff_t>(columns_)) / 2;
    std::vector<QString> numbers(rows * columns, QStringLiteral("0"));
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            const std::ptrdiff_t from_row = static_cast<std::ptrdiff_t>(r) - shift_rows;
            const std::ptrdiff_t from_column = static_cast<std::ptrdiff_t>(c) - shift_columns;
            if (from_row >= 0 && from_row < static_cast<std::ptrdiff_t>(rows_) &&
                from_column >= 0 && from_column < static_cast<std::ptrdiff_t>(columns_)) {
                const QString number =
                    cell(static_cast<std::size_t>(from_row), static_cast<std::size_t>(from_column))
                        ->text()
                        .trimmed();
                numbers[r * columns + c] = number.isEmpty() ? QStringLiteral("0") : number;
            }
        }
    }
    show_matrix(rows, columns, numbers);
    exact_ = grid_text();
    written_by_grid_ = true;
    editor_->set_text(exact_);
    show_sum();
    flush();
}

void MatrixEditor::size_chosen() {
    resize_grid(static_cast<std::size_t>(rows_box_->currentData().toInt()),
                static_cast<std::size_t>(columns_box_->currentData().toInt()));
}

void MatrixEditor::take_text(const std::string& text) {
    delay_.stop();
    exact_ = text;
    written_by_grid_ = false;
    editor_->set_text(text);
    show_reading();
    flush();
}

void MatrixEditor::text_edited() {
    exact_ = editor_->text();
    written_by_grid_ = false;
    show_reading();
    if (exact_ != reported_) {
        reported_ = exact_;
        emit changed();
    }
}

void MatrixEditor::show_reading() {
    const auto read = read_convolution_matrix(exact_);
    if (const auto* matrix = std::get_if<ConvolutionMatrix>(&read)) {
        std::vector<QString> numbers;
        numbers.reserve(matrix->weights.size());
        for (const double w : matrix->weights) {
            numbers.push_back(number_text(w));
        }
        show_matrix(matrix->rows, matrix->columns, numbers);
        grid_available_ = true;
    } else {
        grid_available_ = false;
    }
    show_page();
    show_sum();
}

void MatrixEditor::show_page() {
    const bool text = text_wanted_ || !grid_available_;
    QWidget* page = text ? static_cast<QWidget*>(editor_) : static_cast<QWidget*>(area_);
    if (pages_->currentWidget() != page) {
        const bool focused = pages_->currentWidget()->isAncestorOf(focusWidget());
        pages_->setCurrentWidget(page);
        if (focused) {
            // The focus stays on the switch rather than leaving the editor.
            text_switch_->setFocus(Qt::OtherFocusReason);
        }
    }
    {
        const QSignalBlocker blocker(text_switch_);
        text_switch_->setChecked(text);
    }
    text_switch_->setEnabled(grid_available_);
    text_switch_->setToolTip(
        grid_available_ ? tr("Shows the matrix as text, a row per line, and back as a grid.")
                        : tr("The grid shows the matrix once the text is one: an odd number of "
                             "rows and columns, each row as long as the first."));
    rows_box_->setEnabled(!text);
    columns_box_->setEnabled(!text);
}

void MatrixEditor::show_sum() {
    const auto read = read_convolution_matrix(exact_);
    const auto* matrix = std::get_if<ConvolutionMatrix>(&read);
    if (matrix == nullptr) {
        sum_->setText(tr("Sum of the weights: %1").arg(QChar(0x2013)));
        return;
    }
    double sum = 0.0;
    double magnitudes = 0.0;
    for (const double w : matrix->weights) {
        sum += w;
        magnitudes += std::abs(w);
    }
    // What rounding leaves of a sum of 0 is 0.
    if (std::abs(sum) <= 1e-12 * magnitudes) {
        sum = 0.0;
    }
    // Ten digits, so that what rounding leaves of the sum of decimals does not show.
    sum_->setText(tr("Sum of the weights: %1").arg(QString::number(sum, 'g', 10)));
}

void MatrixEditor::mark(std::optional<std::size_t> offset, const std::string& checked) {
    editor_->mark(offset, checked);
    std::optional<std::pair<std::size_t, std::size_t>> found;
    if (offset && written_by_grid_ && checked == exact_ && grid_available_) {
        std::vector<std::size_t> starts;
        const std::string written = grid_text(&starts);
        for (std::size_t k = 0; k < starts.size() && written == exact_; ++k) {
            const std::size_t end = k + 1 < starts.size() ? starts[k + 1] - 1 : written.size();
            if (*offset < starts[k] || *offset >= end) {
                continue;
            }
            // Marked where the field's text is no number, as the reader reads one between
            // others (a mistake of the whole, such as weights that are all 0, marks none).
            const std::string number = written.substr(starts[k], end - starts[k]);
            if (std::holds_alternative<ConvolutionMatrixMistake>(
                    read_convolution_matrix("1 " + number + " 1"))) {
                found = std::pair{k / columns_, k % columns_};
            }
            break;
        }
    }
    if (found == marked_cell_) {
        return;
    }
    marked_cell_ = found;
    grid_->marked = found ? cell(found->first, found->second) : nullptr;
    grid_->update();
}

namespace {

/// Whether a text is a table as a file of separated values has it: two lines or more, each
/// with the same number of fields, at least two, that semicolons separate. The process would
/// read every semicolon as the end of a row, and such a table as a single column.
bool lines_of_separated_fields(const QString& text) {
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.size() < 2) {
        return false;
    }
    const qsizetype fields = lines.front().count(QLatin1Char(';')) + 1;
    if (fields < 2) {
        return false;
    }
    return std::all_of(lines.begin(), lines.end(), [fields](const QString& line) {
        return line.count(QLatin1Char(';')) + 1 == fields &&
               !line.trimmed().endsWith(QLatin1Char(';'));
    });
}

} // namespace

bool MatrixEditor::paste_table() {
    QString text = QGuiApplication::clipboard()->text();
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    text = text.trimmed();
    // One number is pasted into the field as it is.
    static const QRegularExpression separator(QStringLiteral("[\\s;]"));
    if (!text.contains(separator)) {
        return false;
    }
    // A text that the process reads as a matrix keeps the process's meaning (semicolons and
    // line ends between rows, tabs or spaces between numbers). Two kinds of text are read the
    // way a spreadsheet copies a table instead: lines of fields that semicolons separate, as a
    // file of separated values has them, and a text the process refuses that holds a tab, or
    // line ends and semicolons.
    std::string table = text.toStdString();
    auto read = read_convolution_matrix(table);
    if (lines_of_separated_fields(text) ||
        (!std::holds_alternative<ConvolutionMatrix>(read) &&
         (text.contains(QLatin1Char('\t')) ||
          (text.contains(QLatin1Char('\n')) && text.contains(QLatin1Char(';')))))) {
        // As a spreadsheet copies a table: tabs or semicolons between the numbers of a row, line
        // ends between rows, and a comma, if any, as the decimal separator.
        text.replace(QLatin1Char(';'), QLatin1Char(' '));
        text.replace(QLatin1Char('\t'), QLatin1Char(' '));
        text = typed_number(text);
        table = text.toStdString();
        read = read_convolution_matrix(table);
    }
    if (const auto* matrix = std::get_if<ConvolutionMatrix>(&read)) {
        std::vector<QString> numbers;
        for (const double w : matrix->weights) {
            numbers.push_back(number_text(w));
        }
        delay_.stop();
        show_matrix(matrix->rows, matrix->columns, numbers);
        exact_ = grid_text();
        written_by_grid_ = true;
        grid_available_ = true;
        editor_->set_text(exact_);
        show_page();
        show_sum();
        flush();
    } else {
        // Shown as text, with the reader's message in the window.
        take_text(table);
    }
    return true;
}

bool MatrixEditor::move_focus(QLineEdit* from, int key) {
    const auto found = std::find(cells_.begin(), cells_.end(), from);
    if (found == cells_.end()) {
        return false;
    }
    const auto index = static_cast<std::size_t>(found - cells_.begin());
    std::ptrdiff_t row = static_cast<std::ptrdiff_t>(index / largest_);
    std::ptrdiff_t column = static_cast<std::ptrdiff_t>(index % largest_);
    switch (key) {
    case Qt::Key_Up:
        --row;
        break;
    case Qt::Key_Down:
        ++row;
        break;
    case Qt::Key_Left:
        --column;
        break;
    case Qt::Key_Right:
        ++column;
        break;
    default:
        return false;
    }
    if (row < 0 || column < 0 || row >= static_cast<std::ptrdiff_t>(rows_) ||
        column >= static_cast<std::ptrdiff_t>(columns_)) {
        return false;
    }
    QLineEdit* to = cell(static_cast<std::size_t>(row), static_cast<std::size_t>(column));
    to->setFocus(Qt::TabFocusReason);
    to->selectAll();
    area_->ensureWidgetVisible(to);
    return true;
}

bool MatrixEditor::eventFilter(QObject* watched, QEvent* event) {
    auto* field = qobject_cast<QLineEdit*>(watched);
    if (field != nullptr && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->matches(QKeySequence::Paste)) {
            return paste_table();
        }
        const bool plain = (key->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier;
        if (plain && (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down)) {
            move_focus(field, key->key());
            return true;
        }
        if (plain && !field->hasSelectedText() &&
            ((key->key() == Qt::Key_Left && field->cursorPosition() == 0) ||
             (key->key() == Qt::Key_Right && field->cursorPosition() == field->text().size()))) {
            return move_focus(field, key->key());
        }
    }
    if (field != nullptr && event->type() == QEvent::FocusIn) {
        area_->ensureWidgetVisible(field);
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
