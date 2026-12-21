// SPDX-License-Identifier: GPL-3.0-or-later

#include "header_editor.h"

#include "file_io.h"
#include "form_layout.h"
#include "style.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <variant>

namespace starbench::app {

namespace {

/// What the column # sorts by: the place of the row in the file.
constexpr int sort_role = Qt::UserRole;
/// How a row is drawn (RowLook).
constexpr int look_role = Qt::UserRole + 1;

enum class RowLook { plain, pending, removed, written };

QString value_text(const HeaderKeyword& keyword) {
    if (is_text_record_name(keyword.name)) {
        return to_qstring(keyword.comment);
    }
    return to_qstring(header_value_text(keyword.value));
}

QString comment_text(const HeaderKeyword& keyword) {
    return is_text_record_name(keyword.name) ? QString() : to_qstring(keyword.comment);
}

/// The readers of the keyword, each once, in the order of the table.
QStringList readers_of(std::string_view name) {
    QStringList readers;
    for (const KeywordUse& use : keyword_uses(name)) {
        const QString reader = to_qstring(use.reader);
        if (!readers.contains(reader)) {
            readers << reader;
        }
    }
    return readers;
}

QString status_text(const HeaderRow& row) {
    QStringList parts;
    switch (row.kind) {
    case HeaderRow::Kind::written:
        return HeaderEditor::tr("written by the file writer");
    case HeaderRow::Kind::removed:
        parts << HeaderEditor::tr("removed");
        break;
    case HeaderRow::Kind::record:
        if (!row.origin.source) {
            parts << HeaderEditor::tr("added");
        } else {
            if (row.origin.changed) {
                parts << HeaderEditor::tr("changed");
            }
            if (row.origin.moved) {
                parts << HeaderEditor::tr("moved");
            }
        }
        break;
    }
    if (const QStringList readers = readers_of(row.keyword.name); !readers.isEmpty()) {
        parts << HeaderEditor::tr("read by %1").arg(readers.join(QStringLiteral(", ")));
    }
    return parts.join(QStringLiteral(" · "));
}

/// A record as a line of a FITS header: the name in eight columns, then "= " and the value with
/// its comment, or the text of a commentary record.
QString record_line(const HeaderKeyword& keyword) {
    const QString name = to_qstring(keyword.name).leftJustified(8);
    if (is_text_record_name(keyword.name)) {
        return name + to_qstring(keyword.comment);
    }
    QString line = name + QStringLiteral("= ") + to_qstring(header_value_text(keyword.value));
    if (!keyword.comment.empty()) {
        line += QStringLiteral(" / ") + to_qstring(keyword.comment);
    }
    return line;
}

/// Draws pending rows in semibold and removed ones struck through.
class HeaderDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;

  protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override {
        QStyledItemDelegate::initStyleOption(option, index);
        const auto look = static_cast<RowLook>(index.data(look_role).toInt());
        if (look == RowLook::pending) {
            option->font.setWeight(QFont::DemiBold);
        } else if (look == RowLook::removed) {
            option->font.setStrikeOut(true);
        }
        if (look == RowLook::removed || look == RowLook::written) {
            option->palette.setColor(QPalette::Text, muted_text_colour());
        }
    }
};

QTableView* new_table(QWidget* parent, const char* name) {
    auto* view = new QTableView(parent);
    view->setObjectName(QString::fromLatin1(name));
    view->verticalHeader()->hide();
    // Every row as high as one line: the view needs no row's contents to lay itself out.
    view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 8);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setWordWrap(false);
    view->setTextElideMode(Qt::ElideRight);
    view->horizontalHeader()->setStretchLastSection(true);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    return view;
}

} // namespace

// --- The models --------------------------------------------------------------------------------

class HeaderTableModel final : public QAbstractTableModel {
  public:
    HeaderTableModel(HeaderEditor& editor, QObject* parent)
        : QAbstractTableModel(parent), editor_(editor) {}

    void reset() {
        beginResetModel();
        endResetModel();
    }

    [[nodiscard]] std::size_t requests() const noexcept { return requests_; }

    [[nodiscard]] int rowCount(const QModelIndex& parent) const override {
        return parent.isValid() ? 0 : static_cast<int>(editor_.rows().size());
    }
    [[nodiscard]] int columnCount(const QModelIndex& parent) const override {
        return parent.isValid() ? 0 : HeaderEditor::column_count;
    }

    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return {};
        }
        switch (section) {
        case HeaderEditor::number_column:
            return HeaderEditor::tr("#");
        case HeaderEditor::name_column:
            return HeaderEditor::tr("Name");
        case HeaderEditor::value_column:
            return HeaderEditor::tr("Value");
        case HeaderEditor::comment_column:
            return HeaderEditor::tr("Comment");
        default:
            return HeaderEditor::tr("Status");
        }
    }

    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override {
        if (!index.isValid()) {
            return Qt::NoItemFlags;
        }
        Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        const HeaderRow& row = editor_.rows()[static_cast<std::size_t>(index.row())];
        if (row.kind != HeaderRow::Kind::record) {
            return flags;
        }
        const bool text = is_text_record_name(row.keyword.name);
        if (index.column() == HeaderEditor::name_column ||
            index.column() == HeaderEditor::value_column ||
            (index.column() == HeaderEditor::comment_column && !text)) {
            flags |= Qt::ItemIsEditable;
        }
        return flags;
    }

    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
        ++requests_;
        if (!index.isValid()) {
            return {};
        }
        const auto r = static_cast<std::size_t>(index.row());
        const HeaderRow& row = editor_.rows()[r];
        switch (role) {
        case Qt::DisplayRole:
        case Qt::EditRole:
            return text(row, index.column());
        case sort_role:
            if (index.column() == HeaderEditor::number_column) {
                // The place in the table as built: the order of the file, removed rows between.
                return static_cast<qulonglong>(r);
            }
            return text(row, index.column()).toLower();
        case look_role:
            return static_cast<int>(look(row));
        case Qt::ToolTipRole:
            return tip(row, index.column());
        case Qt::TextAlignmentRole:
            if (index.column() == HeaderEditor::number_column) {
                return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
            }
            return {};
        default:
            return {};
        }
    }

    bool setData(const QModelIndex& index, const QVariant& value, int role) override {
        if (!index.isValid() || role != Qt::EditRole) {
            return false;
        }
        return editor_.edit_cell(static_cast<std::size_t>(index.row()), index.column(),
                                 value.toString());
    }

    /// Whether a row holds the text in any of its columns; read without counting as requests.
    [[nodiscard]] bool matches(int row, const QString& filter) const {
        const HeaderRow& each = editor_.rows()[static_cast<std::size_t>(row)];
        for (int column = HeaderEditor::name_column; column < HeaderEditor::column_count;
             ++column) {
            if (text(each, column).contains(filter, Qt::CaseInsensitive)) {
                return true;
            }
        }
        return false;
    }

  private:
    [[nodiscard]] static QString text(const HeaderRow& row, int column) {
        switch (column) {
        case HeaderEditor::number_column:
            return row.number == 0 ? QString() : QString::number(row.number);
        case HeaderEditor::name_column:
            return to_qstring(row.keyword.name);
        case HeaderEditor::value_column:
            return value_text(row.keyword);
        case HeaderEditor::comment_column:
            return comment_text(row.keyword);
        default:
            return status_text(row);
        }
    }

    [[nodiscard]] static RowLook look(const HeaderRow& row) {
        switch (row.kind) {
        case HeaderRow::Kind::written:
            return RowLook::written;
        case HeaderRow::Kind::removed:
            return RowLook::removed;
        case HeaderRow::Kind::record:
            break;
        }
        const bool pending = !row.origin.source || row.origin.changed || row.origin.moved;
        return pending ? RowLook::pending : RowLook::plain;
    }

    [[nodiscard]] QString tip(const HeaderRow& row, int column) const {
        if (row.kind == HeaderRow::Kind::written) {
            if (row.keyword.name == "DATE" &&
                std::holds_alternative<std::string>(row.keyword.value)) {
                return HeaderEditor::tr("%1. The value shown is the time at which the file of "
                                        "this image was written, as the file gives it; the "
                                        "next save sets it anew. It cannot be edited.")
                    .arg(to_qstring(written_by_writers_reason(row.keyword.name)));
            }
            return HeaderEditor::tr("%1. It is shown as the FITS writer will write it and cannot "
                                    "be edited.")
                .arg(to_qstring(written_by_writers_reason(row.keyword.name)));
        }
        QStringList lines;
        if (column == HeaderEditor::value_column || column == HeaderEditor::comment_column) {
            // The whole text of a cell that may be cut.
            if (const QString whole = text(row, column); !whole.isEmpty()) {
                lines << whole;
            }
        }
        if (row.kind == HeaderRow::Kind::removed) {
            lines << HeaderEditor::tr("Removed by the edits; Apply takes it out of the header.");
        }
        for (const KeywordUse& use : keyword_uses(row.keyword.name)) {
            lines << HeaderEditor::tr("Read by %1: %2.")
                         .arg(to_qstring(use.reader), to_qstring(use.purpose));
        }
        if (const ImageMetadata* header = editor_.header();
            header != nullptr && holds_solution(*header, row.keyword.name)) {
            lines << HeaderEditor::tr(
                "Part of the astrometric solution: change the solution with Plate Solve, or "
                "remove all its world coordinate keywords to remove it.");
        }
        return lines.join(QLatin1Char('\n'));
    }

    HeaderEditor& editor_;
    mutable std::size_t requests_ = 0;
};

class HeaderFilterModel final : public QSortFilterProxyModel {
  public:
    HeaderFilterModel(HeaderTableModel& source, QObject* parent)
        : QSortFilterProxyModel(parent), source_(source) {
        setSourceModel(&source);
        setSortRole(sort_role);
    }

    void set_filter(const QString& filter) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
        filter_ = filter.trimmed();
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
        filter_ = filter.trimmed();
        invalidateRowsFilter();
#endif
    }
    [[nodiscard]] bool filtered() const { return !filter_.isEmpty(); }

  protected:
    [[nodiscard]] bool filterAcceptsRow(int source_row,
                                        const QModelIndex& source_parent) const override {
        return filter_.isEmpty() || source_parent.isValid() || source_.matches(source_row, filter_);
    }

  private:
    HeaderTableModel& source_;
    QString filter_;
};

// --- The editor --------------------------------------------------------------------------------

HeaderEditor::HeaderEditor(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("header_editor"));
    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("header_tabs"));
    tabs_->setDocumentMode(true);

    // Keywords.
    auto* keywords = new QWidget(tabs_);
    filter_ = new QLineEdit(keywords);
    filter_->setObjectName(QStringLiteral("header_filter"));
    filter_->setPlaceholderText(tr("Search names, values and comments"));
    filter_->setClearButtonEnabled(true);

    model_ = new HeaderTableModel(*this, this);
    filter_model_ = new HeaderFilterModel(*model_, this);
    table_ = new_table(keywords, "header_table");
    table_->setModel(filter_model_);
    table_->setItemDelegate(new HeaderDelegate(table_));
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    // Not sorted until a header is clicked: the order of the file.
    table_->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    table_->setSortingEnabled(true);
    const int character = table_->fontMetrics().averageCharWidth();
    const std::array<int, column_count> widths{5, 10, 22, 24, 20};
    for (int column = 0; column < column_count; ++column) {
        table_->horizontalHeader()->resizeSection(
            column, character * widths[static_cast<std::size_t>(column)] + 12);
    }
    // A few rows at least, so that the window fits a low screen; it grows with the window.
    table_->setMinimumHeight(table_->verticalHeader()->defaultSectionSize() * 4);

    add_ = new QToolButton(keywords);
    add_->setObjectName(QStringLiteral("header_add"));
    add_->setText(tr("Add"));
    add_->setPopupMode(QToolButton::MenuButtonPopup);
    auto* add_menu = new QMenu(add_);
    QAction* add_keyword = add_menu->addAction(tr("Keyword"));
    QAction* add_comment = add_menu->addAction(tr("COMMENT"));
    QAction* add_history = add_menu->addAction(tr("HISTORY"));
    add_->setMenu(add_menu);
    remove_ = new QPushButton(tr("Remove"), keywords);
    remove_->setObjectName(QStringLiteral("header_remove"));
    up_ = new QPushButton(tr("Move Up"), keywords);
    up_->setObjectName(QStringLiteral("header_up"));
    down_ = new QPushButton(tr("Move Down"), keywords);
    down_->setObjectName(QStringLiteral("header_down"));
    copy_ = new QPushButton(tr("Copy"), keywords);
    copy_->setObjectName(QStringLiteral("header_copy"));
    for (QAbstractButton* button :
         std::initializer_list<QAbstractButton*>{remove_, up_, down_, copy_}) {
        set_button_look(*button, ButtonLook::quiet);
    }
    auto* copy_action = new QAction(table_);
    copy_action->setShortcut(QKeySequence::Copy);
    copy_action->setShortcutContext(Qt::WidgetShortcut);
    table_->addAction(copy_action);
    connect(copy_action, &QAction::triggered, this, &HeaderEditor::copy_selection);

    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    buttons->addWidget(add_);
    buttons->addWidget(remove_);
    buttons->addWidget(up_);
    buttons->addWidget(down_);
    buttons->addStretch(1);
    buttons->addWidget(copy_);
    auto* keywords_layout = new QVBoxLayout(keywords);
    keywords_layout->setContentsMargins(0, form_layout::row_spacing, 0, 0);
    keywords_layout->setSpacing(form_layout::row_spacing);
    keywords_layout->addWidget(filter_);
    keywords_layout->addWidget(table_, 1);
    keywords_layout->addLayout(buttons);
    tabs_->addTab(keywords, tr("Keywords"));

    // Properties.
    auto* properties_page = new QWidget(tabs_);
    properties_ = new_table(properties_page, "header_properties");
    properties_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    properties_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    auto* properties_model = new QStandardItemModel(0, 4, properties_);
    properties_model->setHorizontalHeaderLabels(
        {tr("Identifier"), tr("Type"), tr("Size"), tr("Value")});
    properties_->setModel(properties_model);
    const std::array<int, 4> property_widths{30, 10, 6, 30};
    for (int column = 0; column < 4; ++column) {
        properties_->horizontalHeader()->resizeSection(
            column, character * property_widths[static_cast<std::size_t>(column)] + 12);
    }
    properties_note_ = new QLabel(
        tr("What Starbench holds about the image, as typed properties. The properties of an XISF "
           "file are not kept when it is opened; its FITS keywords are, and the astrometric "
           "solution is read from them."),
        properties_page);
    properties_note_->setWordWrap(true);
    QPalette note_palette = properties_note_->palette();
    note_palette.setColor(QPalette::WindowText, secondary_text_colour());
    properties_note_->setPalette(note_palette);
    auto* properties_layout = new QVBoxLayout(properties_page);
    properties_layout->setContentsMargins(0, form_layout::row_spacing, 0, 0);
    properties_layout->setSpacing(form_layout::row_spacing);
    properties_layout->addWidget(properties_, 1);
    properties_layout->addWidget(properties_note_);
    tabs_->addTab(properties_page, tr("Properties"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs_);

    helped_ = {
        {table_, tr("Keywords: the header in the order of the file. Double-click a name, value or "
                    "comment to change it; a value is written as in a FITS file ('text', T, F, a "
                    "number), other text is taken as text. Changes wait, marked in Status, until "
                    "Apply.")},
        {filter_, tr("Search: keeps the rows whose name, value, comment or status contains the "
                     "text.")},
        {add_, tr("Add: a new keyword, COMMENT or HISTORY after the chosen record.")},
        {remove_, tr("Remove: takes the chosen records out of the header when you apply.")},
        {up_, tr("Move Up: moves the chosen record one place towards the start of the header. "
                 "The table must show all records in the order of the file (column #).")},
        {down_, tr("Move Down: moves the chosen record one place towards the end of the header. "
                   "The table must show all records in the order of the file (column #).")},
        {copy_, tr("Copy: puts the chosen rows, or all rows shown, on the clipboard as the lines "
                   "of a FITS header.")},
        {properties_, tr("Properties: what Starbench holds about the image as typed values, "
                         "vectors and matrices shortened, with their sizes.")},
    };

    connect(filter_, &QLineEdit::textChanged, this, [this](const QString& text) {
        filter_model_->set_filter(text);
        update_buttons();
    });
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &HeaderEditor::update_buttons);
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            &HeaderEditor::update_buttons);
    connect(table_->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this,
            &HeaderEditor::update_buttons);
    const auto add = [this](const QString& name) {
        const std::vector<std::size_t> chosen = selected_rows();
        const std::optional<std::size_t> after =
            chosen.empty() ? std::nullopt : std::optional<std::size_t>(chosen.back());
        if (!add_record(name, after) || edits_.empty()) {
            return;
        }
        // The new record is chosen, its first cell open for typing.
        if (const auto row = row_added_by(edits_.size() - 1)) {
            select_row(*row);
            const QModelIndex index = filter_model_->mapFromSource(
                model_->index(static_cast<int>(*row), name.isEmpty() ? name_column : value_column));
            if (index.isValid()) {
                table_->edit(index);
            }
        }
    };
    connect(add_, &QToolButton::clicked, this, [add] { add(QString()); });
    connect(add_keyword, &QAction::triggered, this, [add] { add(QString()); });
    connect(add_comment, &QAction::triggered, this, [add] { add(QStringLiteral("COMMENT")); });
    connect(add_history, &QAction::triggered, this, [add] { add(QStringLiteral("HISTORY")); });
    connect(remove_, &QPushButton::clicked, this, [this] { remove_rows(selected_rows()); });
    const auto move = [this](int direction) {
        const std::vector<std::size_t> chosen = selected_rows();
        if (chosen.size() != 1) {
            return;
        }
        const std::size_t index = rows_[chosen.front()].index;
        if (move_row(chosen.front(), direction)) {
            // The moved record stays chosen.
            for (std::size_t row = 0; row < rows_.size(); ++row) {
                if (rows_[row].kind == HeaderRow::Kind::record &&
                    rows_[row].index ==
                        static_cast<std::size_t>(static_cast<long long>(index) + direction)) {
                    select_row(row);
                    break;
                }
            }
        }
    };
    connect(up_, &QPushButton::clicked, this, [move] { move(-1); });
    connect(down_, &QPushButton::clicked, this, [move] { move(1); });
    connect(copy_, &QPushButton::clicked, this, &HeaderEditor::copy_selection);
    rebuild();
}

HeaderEditor::~HeaderEditor() = default;

void HeaderEditor::set_header(const ImageMetadata& metadata, std::size_t width, std::size_t height,
                              std::size_t channels) {
    if (base_ && *base_ == metadata && width_ == width && height_ == height &&
        channels_ == channels) {
        return;
    }
    base_ = metadata;
    width_ = width;
    height_ = height;
    channels_ = channels;
    rebuild();
}

void HeaderEditor::clear_header() {
    if (!base_) {
        return;
    }
    base_.reset();
    rebuild();
}

void HeaderEditor::set_file_written(const QString& written) {
    if (file_written_ == written) {
        return;
    }
    file_written_ = written;
    if (base_) {
        rebuild();
    }
}

void HeaderEditor::set_edits(std::vector<HeaderEdit> edits) {
    if (edits == edits_) {
        return;
    }
    edits_ = std::move(edits);
    rebuild();
}

std::optional<QString> HeaderEditor::problem() const {
    if (!base_ || !result_.problem) {
        return std::nullopt;
    }
    return tr("Edit %1 (%2): %3.")
        .arg(result_.failed_edit + 1)
        .arg(to_qstring(header_edit_text(edits_[result_.failed_edit])),
             to_qstring(*result_.problem));
}

void HeaderEditor::rebuild() {
    rows_.clear();
    result_ = HeaderEditResult{};
    if (base_) {
        result_ = apply_header_edits(*base_, edits_);
        std::size_t number = 0;
        for (HeaderKeyword& keyword : records_written_by_writers(width_, height_, channels_)) {
            if (keyword.name == "DATE" && !file_written_.isEmpty()) {
                // What the file of the image says now; the writer's own time comes with a save.
                keyword.value = file_written_.toStdString();
                keyword.comment = "time the file was written; the next save sets it anew";
            }
            rows_.push_back(HeaderRow{HeaderRow::Kind::written, std::move(keyword), 0, ++number,
                                      HeaderRecordOrigin{}});
        }
        // A removed record stays before the first record that came after it in the header.
        std::vector<bool> kept(base_->keywords.size(), false);
        for (const HeaderRecordOrigin& origin : result_.origins) {
            if (origin.source && *origin.source < kept.size()) {
                kept[*origin.source] = true;
            }
        }
        std::size_t next_removed = 0;
        const auto removed_before = [&](std::size_t end) {
            for (; next_removed < end && next_removed < kept.size(); ++next_removed) {
                if (!kept[next_removed]) {
                    rows_.push_back(HeaderRow{HeaderRow::Kind::removed,
                                              base_->keywords[next_removed], next_removed, 0,
                                              HeaderRecordOrigin{}});
                }
            }
        };
        for (std::size_t i = 0; i < result_.keywords.size(); ++i) {
            if (const auto& source = result_.origins[i].source) {
                removed_before(*source);
            }
            rows_.push_back(HeaderRow{HeaderRow::Kind::record, result_.keywords[i], i, ++number,
                                      result_.origins[i]});
        }
        removed_before(kept.size());
    }
    model_->reset();

    auto* properties_model = static_cast<QStandardItemModel*>(properties_->model());
    properties_model->removeRows(0, properties_model->rowCount());
    if (base_) {
        for (const ImageProperty& property : image_properties(*base_, width_, height_, channels_)) {
            QList<QStandardItem*> items;
            for (const std::string* text :
                 {&property.identifier, &property.type, &property.size, &property.value}) {
                auto* item = new QStandardItem(to_qstring(*text));
                item->setToolTip(to_qstring(property.description));
                items << item;
            }
            properties_model->appendRow(items);
        }
    }
    update_buttons();
}

std::optional<std::size_t> HeaderEditor::record_index(std::size_t row) const {
    if (row >= rows_.size() || rows_[row].kind != HeaderRow::Kind::record) {
        return std::nullopt;
    }
    return rows_[row].index;
}

std::optional<std::size_t> HeaderEditor::row_added_by(std::size_t edit) const {
    for (std::size_t row = 0; row < rows_.size(); ++row) {
        if (rows_[row].kind == HeaderRow::Kind::record && rows_[row].origin.added_by == edit) {
            return row;
        }
    }
    return std::nullopt;
}

KeywordReference HeaderEditor::reference_of(std::size_t index) const {
    const std::string& name = result_.keywords[index].name;
    std::size_t before = 0;
    std::size_t all = 0;
    for (std::size_t i = 0; i < result_.keywords.size(); ++i) {
        if (result_.keywords[i].name == name) {
            ++all;
            if (i <= index) {
                ++before;
            }
        }
    }
    return KeywordReference{name, all > 1 ? before : 0};
}

bool HeaderEditor::take(std::vector<HeaderEdit> edits) {
    if (!base_) {
        return false;
    }
    const HeaderEditResult result = apply_header_edits(*base_, edits);
    if (result.problem && !result.solution_rule) {
        emit refused(to_qstring(*result.problem));
        return false;
    }
    edits_ = std::move(edits);
    rebuild();
    emit edits_changed();
    return true;
}

bool HeaderEditor::commit(const HeaderEdit& edit, std::optional<std::vector<HeaderEdit>> folded) {
    if (!base_) {
        return false;
    }
    std::vector<HeaderEdit> appended = edits_;
    appended.push_back(edit);
    if (folded) {
        const HeaderEditResult long_way = apply_header_edits(*base_, appended);
        const HeaderEditResult short_way = apply_header_edits(*base_, *folded);
        if (!long_way.problem && !short_way.problem && long_way.keywords == short_way.keywords) {
            return take(std::move(*folded));
        }
    }
    return take(std::move(appended));
}

bool HeaderEditor::edit_cell(std::size_t row, int column, const QString& text) {
    const auto index = record_index(row);
    if (!index) {
        return false;
    }
    const HeaderKeyword& keyword = result_.keywords[*index];
    const KeywordReference reference = reference_of(*index);
    const bool text_record = is_text_record_name(keyword.name);
    // The latest edit, where an edit of this record can change it instead.
    const bool added_last = !edits_.empty() && rows_[row].origin.added_by == edits_.size() - 1;
    const bool set_last = !edits_.empty() && edits_.back().kind == HeaderEditKind::set &&
                          edits_.back().keyword == reference;
    HeaderEdit edit;
    edit.keyword = reference;
    std::optional<std::vector<HeaderEdit>> folded;
    switch (column) {
    case name_column: {
        const std::string name = text.trimmed().toUpper().toStdString();
        if (name == keyword.name) {
            return false;
        }
        edit.kind = HeaderEditKind::rename;
        edit.new_name = name;
        if (added_last) {
            folded = edits_;
            folded->back().keyword.name = name;
        }
        break;
    }
    case value_column: {
        edit.kind = HeaderEditKind::set;
        if (text_record) {
            if (text.toStdString() == keyword.comment) {
                return false;
            }
            edit.comment = text.toStdString();
        } else {
            const QString given = text.trimmed();
            HeaderValue value;
            if (!given.isEmpty()) {
                const HeaderValueReading reading = read_header_value(given.toStdString());
                if (reading.value) {
                    value = *reading.value;
                } else if (given.startsWith(QLatin1Char('\''))) {
                    emit refused(to_qstring(reading.problem));
                    return false;
                } else {
                    // Text that is no value of a record is meant as text.
                    value = given.toStdString();
                }
            }
            if (value == keyword.value) {
                return false;
            }
            edit.value = value;
        }
        if (added_last || set_last) {
            folded = edits_;
            if (text_record) {
                folded->back().comment = edit.comment;
            } else {
                folded->back().value = edit.value;
            }
        }
        break;
    }
    case comment_column: {
        if (text_record) {
            return false;
        }
        const std::string comment = text.trimmed().toStdString();
        if (comment == keyword.comment) {
            return false;
        }
        edit.kind = HeaderEditKind::set;
        edit.comment = comment;
        if (added_last || set_last) {
            folded = edits_;
            folded->back().comment = comment;
        }
        break;
    }
    default:
        return false;
    }
    return commit(edit, std::move(folded));
}

bool HeaderEditor::add_record(const QString& name, std::optional<std::size_t> after_row) {
    if (!base_) {
        return false;
    }
    HeaderEdit edit;
    edit.kind = HeaderEditKind::add;
    if (name.isEmpty()) {
        // A name the header does not have yet.
        std::set<std::string> names;
        for (const HeaderKeyword& keyword : result_.keywords) {
            names.insert(keyword.name);
        }
        std::string fresh = "NEWKEY";
        for (int n = 2; names.contains(fresh); ++n) {
            fresh = "NEWKEY" + std::to_string(n);
        }
        edit.keyword.name = fresh;
        edit.value = HeaderValue{};
    } else {
        edit.keyword.name = name.toStdString();
        edit.comment = std::string();
    }
    if (after_row) {
        if (const auto index = record_index(*after_row)) {
            edit.place = HeaderPlace::after;
            edit.anchor = reference_of(*index);
        }
    }
    return commit(edit);
}

bool HeaderEditor::remove_rows(const std::vector<std::size_t>& rows) {
    std::vector<std::size_t> indices;
    for (const std::size_t row : rows) {
        if (const auto index = record_index(row)) {
            indices.push_back(*index);
        }
    }
    if (indices.empty()) {
        emit refused(tr("Choose records of the header to remove; the records the file writer "
                        "writes itself cannot be removed."));
        return false;
    }
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    if (indices.size() == 1 && !edits_.empty() &&
        result_.origins[indices.front()].added_by == edits_.size() - 1) {
        // The record the latest edit added: that edit goes.
        std::vector<HeaderEdit> fewer = edits_;
        fewer.pop_back();
        return take(std::move(fewer));
    }
    // From the bottom up: the references of the records above stay as they are.
    std::vector<HeaderEdit> edits = edits_;
    for (auto i = indices.rbegin(); i != indices.rend(); ++i) {
        HeaderEdit edit;
        edit.kind = HeaderEditKind::remove;
        edit.keyword = reference_of(*i);
        if (edit.keyword.occurrence == 0 && is_text_record_name(edit.keyword.name)) {
            // The only record of a commentary name; #1 keeps the edit to one record on another
            // header.
            edit.keyword.occurrence = 1;
        }
        edits.push_back(edit);
    }
    return take(std::move(edits));
}

bool HeaderEditor::move_row(std::size_t row, int direction) {
    const auto index = record_index(row);
    if (!index || !in_file_order()) {
        return false;
    }
    const bool up = direction < 0;
    if ((up && *index == 0) || (!up && *index + 1 >= result_.keywords.size())) {
        return false;
    }
    HeaderEdit edit;
    edit.kind = HeaderEditKind::move;
    edit.keyword = reference_of(*index);
    edit.place = up ? HeaderPlace::before : HeaderPlace::after;
    edit.anchor = reference_of(up ? *index - 1 : *index + 1);
    // A move of the record the latest edit moved changes that edit.
    std::optional<std::vector<HeaderEdit>> folded;
    if (!edits_.empty() && edits_.back().kind == HeaderEditKind::move && rows_[row].origin.moved) {
        folded = edits_;
        folded->back().place = edit.place;
        folded->back().anchor = edit.anchor;
    }
    return commit(edit, std::move(folded));
}

QString HeaderEditor::rows_text(const std::vector<std::size_t>& rows) const {
    QStringList lines;
    for (const std::size_t row : rows) {
        if (row < rows_.size() && rows_[row].kind != HeaderRow::Kind::removed) {
            lines << record_line(rows_[row].keyword);
        }
    }
    return lines.join(QLatin1Char('\n'));
}

std::vector<std::size_t> HeaderEditor::selected_rows() const {
    std::vector<std::size_t> rows;
    for (const QModelIndex& index : table_->selectionModel()->selectedRows()) {
        const QModelIndex source = filter_model_->mapToSource(index);
        if (source.isValid()) {
            rows.push_back(static_cast<std::size_t>(source.row()));
        }
    }
    std::sort(rows.begin(), rows.end());
    return rows;
}

void HeaderEditor::select_row(std::size_t row) {
    const QModelIndex index =
        filter_model_->mapFromSource(model_->index(static_cast<int>(row), name_column));
    if (!index.isValid()) {
        return;
    }
    table_->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect |
                                                         QItemSelectionModel::Rows);
    table_->scrollTo(index);
}

bool HeaderEditor::in_file_order() const {
    if (filter_model_->filtered()) {
        return false;
    }
    const int column = filter_model_->sortColumn();
    return column < 0 ||
           (column == number_column && filter_model_->sortOrder() == Qt::AscendingOrder);
}

void HeaderEditor::copy_selection() {
    std::vector<std::size_t> rows = selected_rows();
    if (rows.empty()) {
        // All rows shown, in the order shown.
        for (int row = 0; row < filter_model_->rowCount(); ++row) {
            rows.push_back(static_cast<std::size_t>(
                filter_model_->mapToSource(filter_model_->index(row, 0)).row()));
        }
    }
    QGuiApplication::clipboard()->setText(rows_text(rows));
}

std::size_t HeaderEditor::data_requests() const { return model_->requests(); }

std::vector<std::pair<QWidget*, QString>> HeaderEditor::helped_parts() const { return helped_; }

void HeaderEditor::update_buttons() {
    const std::vector<std::size_t> chosen = selected_rows();
    const bool header = base_.has_value();
    const bool ordered = in_file_order();
    bool records = false;
    bool can_move_up = false;
    bool can_move_down = false;
    for (const std::size_t row : chosen) {
        if (const auto index = record_index(row)) {
            records = true;
            if (chosen.size() == 1 && ordered) {
                can_move_up = *index > 0;
                can_move_down = *index + 1 < result_.keywords.size();
            }
            break;
        }
    }
    add_->setEnabled(header);
    remove_->setEnabled(header && records);
    up_->setEnabled(header && can_move_up);
    down_->setEnabled(header && can_move_down);
    const QString order_tip =
        ordered ? QString()
                : tr("Records move in the order of the file: sort by # and clear the search.");
    up_->setToolTip(order_tip);
    down_->setToolTip(order_tip);
    copy_->setEnabled(header && !rows_.empty());
    filter_->setEnabled(header);
}

} // namespace starbench::app
