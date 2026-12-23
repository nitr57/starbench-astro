// SPDX-License-Identifier: GPL-3.0-or-later

#include "calibration_window.h"

#include "background.h"
#include "calibration_texts.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "file_targets.h"
#include "form_layout.h"
#include "frame_review_link.h"
#include "help_tip.h"
#include "icons.h"
#include "image_session.h"
#include "list_rows.h"
#include "log.h"
#include "master_dialog.h"
#include "option_texts.h"
#include "parameter_form.h"
#include "preprocessing_frames.h"
#include "process_help.h"
#include "process_icon_handle.h"
#include "saved_samples_text.h"
#include "small_widgets.h"
#include "style.h"

#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QSpinBox>
#include <QThreadPool>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <utility>
#include <variant>

namespace starbench::app {

using calibration::Master;

namespace calibration {

namespace {

QString from_path(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

QString file_name(const QString& path) { return QFileInfo(path).fileName(); }

/// The failure and the warnings of a light in the window's words, each once.
QStringList remark_lines(const CalibratedFrame& frame) {
    QStringList lines;
    const std::string subject = frame.input.string();
    if (!frame.error.empty()) {
        lines << message_text(frame.error, subject);
    }
    for (const std::string& warning : frame.calibration.warnings) {
        const QString line = message_text(warning, subject);
        if (!lines.contains(line)) {
            lines << line;
        }
    }
    // What an integer sample format limited in the result.
    if (const QString limited = saved_samples_message(frame.limited); !limited.isEmpty()) {
        lines << limited;
    }
    return lines;
}

/// Whether a light has warnings: its calibration's, or samples its result limited.
bool warned_of(const CalibratedFrame& frame) {
    return !frame.calibration.warnings.empty() || !frame.limited.empty();
}

} // namespace

/// The lights in their groups (calibration_check.h), each group's lines of what does not fit,
/// and below each light what the run did to it: its failure and warnings, each once, those a
/// group repeats said once.
class LightsModel final : public QAbstractItemModel {
  public:
    enum Column {
        light_column,
        filter_column,
        exposure_column,
        temperature_column,
        gain_column,
        size_column,
        status_column,
        result_column,
        dark_column,
        noise_column,
        pedestals_column,
        column_count
    };
    enum Role { kind_role = Qt::UserRole + 1, light_role, sort_role, summary_role, group_role };
    enum class Kind { group, line, light, remark };

    using QAbstractItemModel::QAbstractItemModel;
    FrameWorkspace* workspace = nullptr;

    [[nodiscard]] const std::vector<Light>& lights() const noexcept { return lights_; }
    [[nodiscard]] QStringList paths() const {
        QStringList found;
        for (const Light& light : lights_) {
            found << light.path;
        }
        return found;
    }

    /// Adds the paths not in the list yet; gives those added, and counts those that were in it.
    QStringList add(const QStringList& paths, int& known) {
        QStringList fresh;
        known = 0;
        for (const QString& path : paths) {
            const QString clean = QDir::cleanPath(path);
            if (known_.contains(clean)) {
                ++known;
                continue;
            }
            known_.insert(clean);
            fresh << clean;
            lights_.push_back(Light{clean, std::nullopt});
            outcomes_.emplace_back();
        }
        return fresh;
    }

    /// Takes the frames read for lights of the list.
    void set_frames(const std::vector<preprocessing::Frame>& frames) {
        std::map<QString, const preprocessing::Frame*> by_path;
        for (const preprocessing::Frame& frame : frames) {
            by_path[QDir::cleanPath(frame.path)] = &frame;
        }
        for (Light& light : lights_) {
            if (const auto found = by_path.find(light.path); found != by_path.end()) {
                light.frame = *found->second;
            }
        }
    }

    void remove(const std::set<std::size_t>& indices) {
        if (indices.empty()) {
            return;
        }
        beginResetModel();
        std::vector<Light> kept;
        std::vector<Outcome> kept_outcomes;
        for (std::size_t i = 0; i < lights_.size(); ++i) {
            if (indices.count(i) == 0) {
                kept.push_back(std::move(lights_[i]));
                kept_outcomes.push_back(std::move(outcomes_[i]));
            } else {
                known_.remove(lights_[i].path);
            }
        }
        lights_ = std::move(kept);
        outcomes_ = std::move(kept_outcomes);
        check_ = Check{};
        nodes_.clear();
        roots_.clear();
        light_nodes_.clear();
        endResetModel();
    }

    void clear() {
        beginResetModel();
        lights_.clear();
        outcomes_.clear();
        known_.clear();
        check_ = Check{};
        nodes_.clear();
        roots_.clear();
        light_nodes_.clear();
        endResetModel();
    }

    /// Groups the lights as the check found them, with what the run did to them. Where the rows
    /// stay as they were (only what they say changed, such as the results that exist), they are
    /// updated in place, so that the selection, the current row and open menus stay with them.
    void set_check(const Check& check) {
        Check old_check = std::move(check_);
        std::vector<Node> old_nodes = std::move(nodes_);
        std::vector<int> old_roots = std::move(roots_);
        std::map<std::size_t, int> old_light_nodes = std::move(light_nodes_);
        std::set<std::size_t> old_left_out = std::move(left_out_);
        check_ = check;
        build();
        const auto same = [](const Node& a, const Node& b) {
            return a.kind == b.kind && a.parent == b.parent && a.children == b.children &&
                   a.group == b.group && a.light == b.light;
        };
        if (std::equal(nodes_.begin(), nodes_.end(), old_nodes.begin(), old_nodes.end(), same) &&
            roots_ == old_roots) {
            for (std::size_t node = 0; node < nodes_.size(); ++node) {
                const QModelIndex row = index_of(static_cast<int>(node), 0);
                emit dataChanged(row, row.siblingAtColumn(column_count - 1));
            }
            return;
        }
        // Rows come or go: the model is set anew.
        std::swap(check_, old_check);
        std::swap(nodes_, old_nodes);
        std::swap(roots_, old_roots);
        std::swap(light_nodes_, old_light_nodes);
        std::swap(left_out_, old_left_out);
        beginResetModel();
        check_ = std::move(old_check);
        nodes_ = std::move(old_nodes);
        roots_ = std::move(old_roots);
        light_nodes_ = std::move(old_light_nodes);
        left_out_ = std::move(old_left_out);
        endResetModel();
    }

    /// Takes every outcome away from the lights and gives them the state ("waiting", "left
    /// out"; empty for none).
    void set_states(const std::map<std::size_t, QString>& states) {
        for (std::size_t i = 0; i < outcomes_.size(); ++i) {
            outcomes_[i].frame.reset();
            const auto found = states.find(i);
            outcomes_[i].state = found != states.end() ? found->second : QString();
        }
        rebuild();
    }

    /// Shows what the run did to the light, as it ends.
    void set_outcome(std::size_t index, const CalibratedFrame& frame) {
        if (index >= outcomes_.size()) {
            return;
        }
        outcomes_[index].frame = frame;
        outcomes_[index].state.clear();
        const auto node = light_nodes_.find(index);
        if (node != light_nodes_.end()) {
            const QModelIndex row = index_of(node->second, 0);
            emit dataChanged(row, row.siblingAtColumn(column_count - 1));
        }
    }

    /// Gives the lights without an outcome the state (such as "cancelled").
    void set_unfinished_state(const QString& state, const std::set<std::size_t>& among) {
        for (const std::size_t i : among) {
            if (i < outcomes_.size() && !outcomes_[i].frame) {
                outcomes_[i].state = state;
            }
        }
    }

    void rebuild() {
        beginResetModel();
        build();
        endResetModel();
    }

    [[nodiscard]] const std::optional<CalibratedFrame>& outcome(std::size_t index) const {
        return outcomes_.at(index).frame;
    }

    /// The result of the light, if it was calibrated or kept.
    [[nodiscard]] QString output_of(std::size_t index) const {
        if (index >= outcomes_.size() || !outcomes_[index].frame) {
            return {};
        }
        const CalibratedFrame& frame = *outcomes_[index].frame;
        if (frame.status != CalibratedFrame::Status::calibrated &&
            frame.status != CalibratedFrame::Status::kept) {
            return {};
        }
        return from_path(frame.output);
    }

    /// The light of the row, or of the row a remark belongs to.
    [[nodiscard]] std::optional<std::size_t> light_of(const QModelIndex& index) const {
        const Node* node = node_of(index);
        while (node != nullptr && node->kind == Kind::remark) {
            node = node->parent >= 0 ? &nodes_[static_cast<std::size_t>(node->parent)] : nullptr;
        }
        if (node == nullptr || node->kind != Kind::light) {
            return std::nullopt;
        }
        return node->light;
    }

    /// The group of the row.
    [[nodiscard]] std::optional<std::size_t> group_of(const QModelIndex& index) const {
        const Node* node = node_of(index);
        if (node == nullptr) {
            return std::nullopt;
        }
        return node->group;
    }

    [[nodiscard]] Kind kind_of(const QModelIndex& index) const {
        const Node* node = node_of(index);
        return node != nullptr ? node->kind : Kind::group;
    }

    /// Whether the light has remarks, and whether it failed or was left out.
    [[nodiscard]] bool has_remarks(std::size_t index) const {
        return index < outcomes_.size() && outcomes_[index].frame &&
               !remark_lines(*outcomes_[index].frame).isEmpty();
    }
    [[nodiscard]] bool failed(std::size_t index) const {
        if (index >= outcomes_.size()) {
            return false;
        }
        const Outcome& outcome = outcomes_[index];
        return (outcome.frame && (outcome.frame->status == CalibratedFrame::Status::failed ||
                                  outcome.frame->status == CalibratedFrame::Status::not_started)) ||
               left_out_.count(index) > 0;
    }

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override {
        if (row < 0 || column < 0 || column >= column_count) {
            return {};
        }
        const std::vector<int>& children =
            parent.isValid() ? nodes_[static_cast<std::size_t>(parent.internalId())].children
                             : roots_;
        if (row >= static_cast<int>(children.size())) {
            return {};
        }
        return createIndex(row, column,
                           static_cast<quintptr>(children[static_cast<std::size_t>(row)]));
    }

    QModelIndex parent(const QModelIndex& child) const override {
        const Node* node = node_of(child);
        if (node == nullptr || node->parent < 0) {
            return {};
        }
        return index_of(node->parent, 0);
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        if (!parent.isValid()) {
            return static_cast<int>(roots_.size());
        }
        if (parent.column() != 0) {
            return 0;
        }
        return static_cast<int>(
            nodes_[static_cast<std::size_t>(parent.internalId())].children.size());
    }

    int columnCount(const QModelIndex& /*parent*/ = {}) const override { return column_count; }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return {};
        }
        switch (section) {
        case light_column:
            return CalibrationWindow::tr("Light");
        case filter_column:
            return CalibrationWindow::tr("Filter");
        case exposure_column:
            return CalibrationWindow::tr("Exposure");
        case temperature_column:
            return CalibrationWindow::tr("Temp.");
        case gain_column:
            return CalibrationWindow::tr("Gain");
        case size_column:
            return CalibrationWindow::tr("Size");
        case status_column:
            return CalibrationWindow::tr("Status");
        case result_column:
            return CalibrationWindow::tr("Result");
        case dark_column:
            return CalibrationWindow::tr("Dark factor");
        case noise_column:
            return CalibrationWindow::tr("Noise");
        case pedestals_column:
            return CalibrationWindow::tr("Pedestals");
        default:
            return {};
        }
    }

    QVariant data(const QModelIndex& index, int role) const override {
        const Node* node = node_of(index);
        if (node == nullptr) {
            return {};
        }
        if (role == kind_role) {
            return static_cast<int>(node->kind);
        }
        switch (node->kind) {
        case Kind::group:
            return group_data(*node, index.column(), role);
        case Kind::line:
        case Kind::remark:
            if (index.column() != 0) {
                return {};
            }
            if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
                return node->text;
            }
            if (role == Qt::ForegroundRole && node->problem) {
                return QBrush(problem_colour());
            }
            return {};
        case Kind::light:
            break;
        }
        return light_data(node->light, index.column(), role);
    }

  private:
    struct Outcome {
        std::optional<CalibratedFrame> frame;
        QString state;
    };
    struct Node {
        Kind kind = Kind::group;
        int parent = -1;
        std::vector<int> children;
        std::size_t group = 0;
        std::size_t light = 0;
        QString text;
        bool problem = false;
    };

    [[nodiscard]] const Node* node_of(const QModelIndex& index) const {
        if (!index.isValid() || index.internalId() >= nodes_.size()) {
            return nullptr;
        }
        return &nodes_[static_cast<std::size_t>(index.internalId())];
    }

    [[nodiscard]] QModelIndex index_of(int node, int column) const {
        const Node& found = nodes_[static_cast<std::size_t>(node)];
        const std::vector<int>& siblings =
            found.parent >= 0 ? nodes_[static_cast<std::size_t>(found.parent)].children : roots_;
        const auto at = std::find(siblings.begin(), siblings.end(), node);
        return createIndex(static_cast<int>(at - siblings.begin()), column,
                           static_cast<quintptr>(node));
    }

    int add_node(Node node) {
        const int at = static_cast<int>(nodes_.size());
        if (node.parent >= 0) {
            nodes_[static_cast<std::size_t>(node.parent)].children.push_back(at);
        } else {
            roots_.push_back(at);
        }
        nodes_.push_back(std::move(node));
        return at;
    }

    void build() {
        nodes_.clear();
        roots_.clear();
        light_nodes_.clear();
        left_out_ = std::set<std::size_t>(check_.left_out.begin(), check_.left_out.end());
        for (std::size_t g = 0; g < check_.groups.size(); ++g) {
            const LightGroup& group = check_.groups[g];
            const int group_node = add_node(Node{Kind::group, -1, {}, g, 0, group.title, false});
            for (const QString& line : group.lines) {
                add_node(
                    Node{Kind::line,
                         group_node,
                         {},
                         g,
                         0,
                         line,
                         group.state == GroupState::left_out || group.state == GroupState::unread});
            }
            // Remarks a group repeats are said once, below the first light that has them.
            std::map<QStringList, std::pair<int, int>> said;
            for (const std::size_t light : group.lights) {
                if (light >= lights_.size()) {
                    continue;
                }
                const int light_node =
                    add_node(Node{Kind::light, group_node, {}, g, light, QString(), false});
                light_nodes_[light] = light_node;
                const auto& frame = outcomes_[light].frame;
                if (!frame) {
                    continue;
                }
                const QStringList lines = remark_lines(*frame);
                if (lines.isEmpty()) {
                    continue;
                }
                const auto first = said.find(lines);
                if (first != said.end()) {
                    ++first->second.second;
                    continue;
                }
                said[lines] = {light_node, 0};
                const bool problem = frame->status == CalibratedFrame::Status::failed;
                for (const QString& line : lines) {
                    add_node(Node{Kind::remark, light_node, {}, g, light, line, problem});
                }
            }
            for (const auto& [lines, first] : said) {
                if (first.second > 0) {
                    add_node(Node{Kind::remark,
                                  first.first,
                                  {},
                                  g,
                                  nodes_[static_cast<std::size_t>(first.first)].light,
                                  CalibrationWindow::tr("%n more light(s) of the group with the "
                                                        "same remarks.",
                                                        nullptr, first.second),
                                  false});
                }
            }
        }
    }

    [[nodiscard]] QString group_summary(const LightGroup& group) const {
        const auto count = static_cast<int>(group.lights.size());
        std::size_t done = 0;
        std::map<CalibratedFrame::Status, int> statuses;
        int warned = 0;
        for (const std::size_t light : group.lights) {
            if (light < outcomes_.size() && outcomes_[light].frame) {
                ++done;
                const CalibratedFrame& frame = *outcomes_[light].frame;
                ++statuses[frame.status];
                if (frame.status == CalibratedFrame::Status::calibrated && warned_of(frame)) {
                    ++warned;
                }
            }
        }
        if (done > 0) {
            QStringList parts;
            const auto part = [&](CalibratedFrame::Status status) {
                if (const auto found = statuses.find(status); found != statuses.end()) {
                    parts << CalibrationWindow::tr("%1 %2")
                                 .arg(found->second)
                                 .arg(status_text(status));
                }
            };
            part(CalibratedFrame::Status::calibrated);
            if (warned > 0) {
                parts << CalibrationWindow::tr("%n with warnings", nullptr, warned);
            }
            part(CalibratedFrame::Status::failed);
            part(CalibratedFrame::Status::skipped);
            part(CalibratedFrame::Status::kept);
            part(CalibratedFrame::Status::not_started);
            return CalibrationWindow::tr("%1 of %2")
                .arg(parts.join(QStringLiteral(", ")))
                .arg(count);
        }
        const QString lights = CalibrationWindow::tr("%n light(s)", nullptr, count);
        switch (group.state) {
        case GroupState::left_out:
            return CalibrationWindow::tr("%1 · left out").arg(lights);
        case GroupState::doubtful:
            return group.fitting.isEmpty()
                       ? CalibrationWindow::tr("%1 · with doubts").arg(lights)
                       : CalibrationWindow::tr("%1 · with doubts · %2")
                             .arg(lights, group.fitting.join(QStringLiteral(" · ")));
        case GroupState::unread:
            return lights;
        case GroupState::fits:
            break;
        }
        return group.fitting.isEmpty()
                   ? lights
                   : CalibrationWindow::tr("%1 · fits: %2")
                         .arg(lights, group.fitting.join(QStringLiteral(" · ")));
    }

    QVariant group_data(const Node& node, int column, int role) const {
        const LightGroup& group = check_.groups[node.group];
        if (role == summary_role) {
            return group_summary(group);
        }
        if (role == group_role) {
            return group.key;
        }
        if (column != 0) {
            return {};
        }
        switch (role) {
        case Qt::DisplayRole:
            return group.title;
        case Qt::ToolTipRole:
            return QStringList{group.title, group_summary(group)}.join(QStringLiteral(": "));
        case Qt::DecorationRole:
            switch (group.state) {
            case GroupState::fits:
                return line_icon(Icon::check);
            case GroupState::doubtful:
                return line_icon(Icon::warning);
            case GroupState::left_out:
                return line_icon(Icon::close);
            case GroupState::unread:
                return {};
            }
            return {};
        case Qt::ForegroundRole:
            return group.state == GroupState::left_out ? QBrush(problem_colour()) : QVariant();
        default:
            return {};
        }
    }

    QVariant light_data(std::size_t index, int column, int role) const {
        const Light& light = lights_[index];
        const Outcome& outcome = outcomes_[index];
        const preprocessing::FrameHeader* header =
            light.frame && light.frame->header ? &*light.frame->header : nullptr;
        if (role == light_role) {
            return static_cast<qulonglong>(index);
        }
        if (role == Qt::FontRole && column != light_column && column != filter_column &&
            column != status_column && column != result_column) {
            return fixed_width_font(QApplication::font());
        }
        if (role == Qt::TextAlignmentRole && column != light_column && column != filter_column &&
            column != status_column && column != result_column) {
            return QVariant(Qt::AlignRight | Qt::AlignVCenter);
        }
        const bool left_out = left_out_.count(index) > 0;
        if (role == sort_role) {
            switch (column) {
            case exposure_column:
                return header && header->exposure ? *header->exposure : -1.0;
            case temperature_column:
                return header && header->temperature ? *header->temperature : -1000.0;
            case gain_column:
                return header && header->gain ? *header->gain : -1.0;
            case size_column:
                return header ? static_cast<double>(header->width * header->height) : 0.0;
            default:
                return light_data(index, column, Qt::DisplayRole);
            }
        }
        if (role == Qt::ToolTipRole) {
            if (column == light_column) {
                if (workspace && workspace->choice(light.path)) {
                    return workspace->choice(light.path)->tooltip();
                }
                return QDir::toNativeSeparators(light.path);
            }
            if (column == result_column && outcome.frame && !outcome.frame->output.empty()) {
                return QDir::toNativeSeparators(from_path(outcome.frame->output));
            }
            return light_data(index, column, Qt::DisplayRole);
        }
        const bool problem =
            left_out ||
            (outcome.frame && (outcome.frame->status == CalibratedFrame::Status::failed ||
                               outcome.frame->status == CalibratedFrame::Status::not_started));
        if (role == Qt::ForegroundRole) {
            if (column == status_column && problem) {
                return QBrush(problem_colour());
            }
            if (column == status_column && !outcome.frame) {
                return QBrush(muted_text_colour());
            }
            return {};
        }
        if (role == Qt::DecorationRole && column == status_column && outcome.frame) {
            const bool calibrated = outcome.frame->status == CalibratedFrame::Status::calibrated;
            const bool kept = outcome.frame->status == CalibratedFrame::Status::kept;
            if (problem) {
                return line_icon(Icon::close);
            }
            return line_icon((calibrated && !warned_of(*outcome.frame)) || kept ? Icon::check
                                                                                : Icon::warning);
        }
        if (role != Qt::DisplayRole) {
            return {};
        }
        switch (column) {
        case light_column:
            return workspace ? workspace->label(light.path) : file_name(light.path);
        case filter_column:
            return header ? header->filter : QString();
        case exposure_column:
            return header && header->exposure ? preprocessing::exposure_text(*header->exposure)
                                              : QString();
        case temperature_column:
            return header && header->temperature
                       ? preprocessing::temperature_text(*header->temperature)
                       : QString();
        case gain_column:
            return header && header->gain ? preprocessing::number_text(*header->gain) : QString();
        case size_column:
            return header ? QStringLiteral("%1 × %2").arg(header->width).arg(header->height)
                          : QString();
        default:
            break;
        }
        if (!outcome.frame) {
            if (column != status_column) {
                return {};
            }
            return left_out ? CalibrationWindow::tr("left out") : outcome.state;
        }
        const CalibratedFrame& frame = *outcome.frame;
        const FrameCalibration& done = frame.calibration;
        const bool calibrated = frame.status == CalibratedFrame::Status::calibrated;
        switch (column) {
        case status_column:
            return status_text(frame.status);
        case result_column:
            return calibrated || frame.status == CalibratedFrame::Status::kept
                       ? file_name(from_path(frame.output))
                       : QString();
        case dark_column:
            return calibrated ? dark_scale_text(done) : QString();
        case pedestals_column:
            return calibrated
                       ? CalibrationWindow::tr("%1 → %2").arg(pedestal_text(done.input_pedestal),
                                                              pedestal_text(done.output_pedestal))
                       : QString();
        case noise_column:
            return calibrated ? noise_text(done.noise) : QString();
        default:
            return {};
        }
    }

    std::vector<Light> lights_;
    std::vector<Outcome> outcomes_;
    QSet<QString> known_;
    Check check_;
    std::set<std::size_t> left_out_;
    std::vector<Node> nodes_;
    std::vector<int> roots_;
    std::map<std::size_t, int> light_nodes_;
};

/// Shows all lights, those with remarks or those that failed, and sorts the lights within their
/// groups; groups, their lines and the remarks keep their order.
class LightsFilter final : public QSortFilterProxyModel {
  public:
    LightsFilter(LightsModel& model, QObject* parent)
        : QSortFilterProxyModel(parent), model_(model) {
        setSourceModel(&model);
        setRecursiveFilteringEnabled(true);
        setAutoAcceptChildRows(true);
        setSortRole(LightsModel::sort_role);
    }

    void set_shown(CalibrationWindow::Shown shown) {
        if (shown != shown_) {
            shown_ = shown;
            invalidate();
        }
    }

  protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        if (shown_ == CalibrationWindow::Shown::all) {
            return true;
        }
        const QModelIndex index = model_.index(row, 0, parent);
        switch (model_.kind_of(index)) {
        case LightsModel::Kind::group:
        case LightsModel::Kind::remark:
            return false;
        case LightsModel::Kind::line:
            return shown_ == CalibrationWindow::Shown::with_remarks;
        case LightsModel::Kind::light:
            break;
        }
        const std::optional<std::size_t> light = model_.light_of(index);
        if (!light) {
            return false;
        }
        return shown_ == CalibrationWindow::Shown::failed
                   ? model_.failed(*light)
                   : model_.has_remarks(*light) || model_.failed(*light);
    }

    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override {
        const auto rank = [this](const QModelIndex& index) {
            const LightsModel::Kind kind = model_.kind_of(index);
            return kind == LightsModel::Kind::light ? 1 : 0;
        };
        const bool ascending = sortOrder() == Qt::AscendingOrder;
        const int left_rank = rank(left);
        const int right_rank = rank(right);
        if (left_rank != right_rank || left_rank == 0) {
            // Not lights: in their order, whichever way the lights are sorted.
            const auto key = [&](const QModelIndex& index, int index_rank) {
                return std::pair{index_rank, index.row()};
            };
            return ascending ? key(left, left_rank) < key(right, right_rank)
                             : key(left, left_rank) > key(right, right_rank);
        }
        const QVariant a = left.data(LightsModel::sort_role);
        const QVariant b = right.data(LightsModel::sort_role);
        if (a.typeId() == QMetaType::Double && b.typeId() == QMetaType::Double) {
            return a.toDouble() < b.toDouble();
        }
        return preprocessing::natural_less(a.toString(), b.toString());
    }

  private:
    LightsModel& model_;
    CalibrationWindow::Shown shown_ = CalibrationWindow::Shown::all;
};

namespace {

/// Draws a group's row as a quiet title with what it holds at its right, as a section title
/// does (section_title.h).
class GroupRowDelegate final : public ListRowDelegate {
  public:
    GroupRowDelegate(QAbstractItemView& view, std::set<int> quiet)
        : ListRowDelegate(view, std::move(quiet)) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        ListRowDelegate::paint(painter, option, index);
        if (index.column() != 0 || index.data(LightsModel::kind_role).toInt() !=
                                       static_cast<int>(LightsModel::Kind::group)) {
            return;
        }
        const QString summary = index.data(LightsModel::summary_role).toString();
        if (summary.isEmpty()) {
            return;
        }
        const QFontMetrics metrics(option.font);
        const QString title = index.data(Qt::DisplayRole).toString();
        // Right of the title, at the right end of the row.
        const int title_end = option.rect.left() + list_row_height +
                              metrics.horizontalAdvance(title) + 2 * list_row_padding;
        QRect band = option.rect.adjusted(0, 0, -2 * list_row_padding, 0);
        band.setLeft(std::max(band.left(), title_end + 3 * list_row_padding));
        if (band.width() <= 0) {
            return;
        }
        const bool selected = (option.state & QStyle::State_Selected) != 0;
        painter->save();
        painter->setPen(selected ? secondary_text_colour() : muted_text_colour());
        painter->drawText(band, Qt::AlignRight | Qt::AlignVCenter,
                          metrics.elidedText(summary, Qt::ElideRight, band.width()));
        painter->restore();
    }
};

} // namespace

} // namespace calibration

struct CalibrationWindow::MasterRow {
    QLabel* label = nullptr;
    QLineEdit* field = nullptr;
    QToolButton* choose = nullptr;
    QMenu* menu = nullptr;
    QPushButton* make = nullptr;
    QLabel* facts = nullptr;
    /// The file as given; the field shows its name while it does not have the focus.
    QString path;
    /// The open image chosen in the file's place (the four masters only); path is empty then.
    OpenImageChoice image;
    /// The header of the file, once read; the reading of the path it is for.
    std::optional<preprocessing::Frame> frame;
    int reading = 0;
};

struct CalibrationWindow::Finished {
    std::mutex mutex;
    std::vector<std::pair<std::size_t, CalibratedFrame>> frames;
};

namespace {

constexpr const char* help_property = "starbench_help";
constexpr int recent_masters = 5;

QHBoxLayout* new_row() {
    auto* row = new QHBoxLayout;
    form_layout::set_row(*row);
    return row;
}

QStringList dropped_files(const QMimeData* data) {
    QStringList files;
    if (data == nullptr || !data->hasUrls()) {
        return files;
    }
    for (const QUrl& url : data->urls()) {
        if (url.isLocalFile()) {
            files << url.toLocalFile();
        }
    }
    return files;
}

constexpr std::array<Master, 6> all_masters{Master::bias,       Master::dark,
                                            Master::flat,       Master::flat_dark,
                                            Master::defect_map, Master::defect_list};

QString master_label(Master master) {
    switch (master) {
    case Master::bias:
        return CalibrationWindow::tr("Master bias");
    case Master::dark:
        return CalibrationWindow::tr("Master dark");
    case Master::flat:
        return CalibrationWindow::tr("Master flat");
    case Master::flat_dark:
        return CalibrationWindow::tr("Master flat-dark");
    case Master::defect_map:
        return CalibrationWindow::tr("Defect map");
    case Master::defect_list:
        break;
    }
    return CalibrationWindow::tr("Defect list");
}

QString master_help(Master master) {
    switch (master) {
    case Master::bias:
        return CalibrationWindow::tr(
            "Master bias: subtracted from the lights where the dark does not contain it, or "
            "where the dark is scaled; without a dark, the bias alone is subtracted.");
    case Master::dark:
        return CalibrationWindow::tr(
            "Master dark: a dark of the lights' exposure, temperature and gain, subtracted from "
            "every light; scaled, a dark of another exposure.");
    case Master::flat:
        return CalibrationWindow::tr(
            "Master flat: scaled to a mean of 1, every light is divided by it. Without a master "
            "flat-dark it must be free of bias and dark signal: made from flats with a master "
            "bias subtracted.");
    case Master::flat_dark:
        return CalibrationWindow::tr(
            "Master flat-dark: a dark of the flats' exposure, subtracted from the master flat "
            "before it is scaled. Needs a master flat.");
    case Master::defect_map:
        return CalibrationWindow::tr(
            "Defect map: an image of the lights' size whose marked pixels (hot, cold) are "
            "replaced in every calibrated light by the median of their neighbours, but for hot "
            "pixels in stars.");
    case Master::defect_list:
        break;
    }
    return CalibrationWindow::tr(
        "Defect list: a text file with one defect per line, 'pixel X Y', 'column X', 'column X "
        "FIRST LAST', 'row Y' or 'row Y FIRST LAST', counted from 0 at the top left pixel; "
        "listed pixels are always replaced. Read by the cosmetic correction.");
}

/// The masters that an open image can be.
bool takes_images(Master master) {
    return master == Master::bias || master == Master::dark || master == Master::flat ||
           master == Master::flat_dark || master == Master::defect_map;
}

preprocessing::FrameKind frame_kind(Master master) {
    return master == Master::bias   ? preprocessing::FrameKind::bias
           : master == Master::flat ? preprocessing::FrameKind::flat
                                    : preprocessing::FrameKind::dark;
}

QString object_name(Master master) {
    switch (master) {
    case Master::bias:
        return QStringLiteral("master_bias");
    case Master::dark:
        return QStringLiteral("master_dark");
    case Master::flat:
        return QStringLiteral("master_flat");
    case Master::flat_dark:
        return QStringLiteral("master_flat_dark");
    case Master::defect_map:
        return QStringLiteral("defect_map");
    case Master::defect_list:
        break;
    }
    return QStringLiteral("defect_list");
}

/// The values of the set as texts, as the Integration window and the preprocessing arrangement
/// keep them.
std::map<QString, QString> option_texts(const ParameterSet& set) {
    std::map<QString, QString> texts;
    preprocessing::add_option_texts(set, texts);
    return texts;
}

/// The set with the values of the texts it accepts; a value of another version that this one
/// refuses stays at its default.
ParameterSet options_from_texts(const std::map<QString, QString>& texts) {
    ParameterSet set(calibration::options_declaration());
    static_cast<void>(preprocessing::apply_option_texts(texts, set));
    return set;
}

/// The label of the option chosen, as the form shows it.
QString choice_label(const ParameterSet& parameters, const char* identifier) {
    const ParameterDeclaration* parameter =
        calibration::options_declaration().find_parameter(identifier);
    if (parameter == nullptr) {
        return {};
    }
    const auto* choice = std::get_if<ChoiceParameter>(&parameter->kind);
    if (choice == nullptr) {
        return {};
    }
    const std::string& chosen = parameters.choice(identifier);
    for (const ChoiceOption& option : choice_options(*choice)) {
        if (option.identifier == chosen) {
            return to_qstring(option.label);
        }
    }
    return {};
}

QString number(double value) { return preprocessing::number_text(value); }

} // namespace

CalibrationWindow::CalibrationWindow(QThreadPool& pool, Log& log, QSettings* store, QWidget* parent)
    : QWidget(parent), pool_(pool), log_(log), store_(store),
      stop_reading_(std::make_shared<std::atomic<bool>>(false)),
      finished_(std::make_shared<Finished>()) {
    setWindowTitle(tr("Calibration"));
    setObjectName(QStringLiteral("calibration"));
    setAcceptDrops(true);
    model_ = new calibration::LightsModel(this);
    filter_ = new calibration::LightsFilter(*model_, this);
    // What the output folder holds, as it changes on disk.
    watcher_ = new QFileSystemWatcher(this);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this] {
        if (!running_) {
            list_output_folder_again();
        }
    });

    // From the top left to the bottom right, in the order of the keyboard: the lights, the
    // masters and the options, the lines of the run, the command row.
    auto* body = new_row();
    body->addWidget(make_lights_part(), 1);
    body->addWidget(make_settings_part());

    // What keeps the run from starting, what the run would do, the warnings about the masters and
    // the outcome of a run share one place of fixed height, so that nothing moves when they come
    // and go.
    auto* messages = new SteadyTextPlace(this);
    messages->setObjectName(QStringLiteral("messages"));
    messages->set_least_lines(3);
    problem_label_ = messages->add_text(QStringLiteral("problem"), problem_colour());
    plan_label_ = messages->add_text(QStringLiteral("plan"), text_colour());
    masters_note_ = messages->add_text(QStringLiteral("masters_note"), problem_colour());
    masters_note_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    message_label_ = messages->add_text(QStringLiteral("message"), text_colour());
    message_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    help_view_ = new ProcessHelpView(calibration::options_declaration(), this);
    help_view_->setObjectName(QStringLiteral("help_view"));
    help_view_->hide();

    // The command row: Keep as Icon, Copy Report, Help and Reset at the left; the output folder,
    // or after a run Open Folder and Add Results to, and Calibrate at the right, whose place the
    // progress and Cancel take while the run goes on.
    const QFontMetrics metrics = fontMetrics();
    keep_button_ = new ProcessIconHandle([this] { return icon(); }, this);
    keep_button_->set_texts(tr("Keeps these settings, with the masters, the lights and the "
                               "output folder, as an icon on the workspace that opens this "
                               "window with them again."),
                            ProcessIconHandle::Drops::files);
    connect(keep_button_, &QToolButton::clicked, this, &CalibrationWindow::keep_as_icon_requested);
    copy_button_ = new QPushButton(tr("Copy Report"), this);
    copy_button_->setObjectName(QStringLiteral("copy_report"));
    set_button_look(*copy_button_, ButtonLook::quiet);
    help_button_ = new QToolButton(this);
    help_button_->setObjectName(QStringLiteral("help"));
    help_button_->setCheckable(true);
    help_button_->setIcon(line_icon(Icon::help));
    help_button_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    help_button_->setText(tr("Help"));
    help_button_->setToolTip(tr("Help (F1)"));
    help_button_->setAccessibleName(tr("Help"));
    reset_button_ = new QPushButton(tr("Reset"), this);
    reset_button_->setObjectName(QStringLiteral("reset"));
    set_button_look(*reset_button_, ButtonLook::quiet);
    folder_label_ = new QLabel(tr("Output folder"), this);
    folder_field_ = new QLineEdit(this);
    folder_field_->setObjectName(QStringLiteral("output_folder"));
    folder_field_->setMinimumWidth(metrics.averageCharWidth() * 16);
    folder_field_->setPlaceholderText(tr("Where the calibrated lights go"));
    folder_field_->installEventFilter(this);
    folder_label_->setBuddy(folder_field_);
    browse_button_ = new QPushButton(tr("Choose..."), this);
    browse_button_->setObjectName(QStringLiteral("choose_folder"));
    browse_button_->setAccessibleName(tr("Choose the output folder"));
    open_folder_button_ = new QPushButton(tr("Open Folder"), this);
    open_folder_button_->setObjectName(QStringLiteral("open_folder"));
    open_folder_button_->hide();
    add_results_button_ = new QPushButton(tr("Add Results to"), this);
    add_results_button_->setObjectName(QStringLiteral("add_results"));
    add_results_button_->hide();
    {
        auto* menu = new QMenu(add_results_button_);
        const std::array<std::pair<QString, QString>, 4> windows{{
            {QStringLiteral("debayer"), tr("Debayer")},
            {QStringLiteral("cosmetic_correction"), tr("Cosmetic Correction")},
            {QStringLiteral("star_alignment"), tr("Star Alignment")},
            {QStringLiteral("integration"), tr("Integration")},
        }};
        for (const auto& [identifier, name] : windows) {
            QAction* action = menu->addAction(name);
            action->setObjectName(QStringLiteral("add_results_to_") + identifier);
            connect(action, &QAction::triggered, this, [this, identifier = identifier] {
                const QStringList files = result_files();
                if (files.isEmpty()) {
                    return;
                }
                if (const FileTarget* target = FileTargets::instance().target(identifier);
                    target != nullptr && target->add) {
                    target->add(files);
                } else {
                    emit results_requested(identifier, files);
                }
                show_message(tr("Added %n result(s).", nullptr, static_cast<int>(files.size())));
            });
        }
        add_results_button_->setMenu(menu);
    }
    run_button_ = new QPushButton(tr("Calibrate"), this);
    run_button_->setObjectName(QStringLiteral("run"));
    run_button_->setDefault(true);
    set_button_look(*run_button_, ButtonLook::primary);
    progress_ = new QProgressBar(this);
    progress_->setObjectName(QStringLiteral("progress"));
    progress_->setRange(0, progress_steps);
    progress_->setTextVisible(false);
    progress_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    progress_->hide();
    cancel_button_ = new QPushButton(tr("Cancel"), this);
    cancel_button_->setObjectName(QStringLiteral("cancel"));
    cancel_button_->hide();
    auto* command_row = new_row();
    command_row->addWidget(keep_button_);
    command_row->addWidget(copy_button_);
    command_row->addWidget(help_button_);
    command_row->addWidget(reset_button_);
    command_row->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    command_row->addWidget(folder_label_);
    command_row->addWidget(folder_field_, 3);
    command_row->addWidget(browse_button_);
    command_row->addStretch(0);
    command_row->addWidget(open_folder_button_);
    command_row->addWidget(add_results_button_);
    command_row->addWidget(progress_, 2, Qt::AlignVCenter);
    command_row->addWidget(cancel_button_);
    command_row->addWidget(run_button_);
    const int row_height =
        std::max(run_button_->sizeHint().height(), folder_field_->sizeHint().height());
    for (QWidget* part : std::initializer_list<QWidget*>{
             keep_button_, copy_button_, reset_button_, browse_button_, run_button_, cancel_button_,
             folder_field_, open_folder_button_, add_results_button_}) {
        part->setFixedHeight(row_height);
    }
    help_button_->setFixedSize(row_height, row_height);

    explanation_ = new HelpTip(this);
    explanation_->setObjectName(QStringLiteral("explanation"));

    auto* layout = new QVBoxLayout(this);
    form_layout::set_window_margins(*layout);
    layout->addLayout(body, 1);
    layout->addWidget(help_view_);
    layout->addWidget(messages);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);
    layout->addLayout(command_row);

    connect(copy_button_, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(report_text());
        show_message(tr("Copied the report."));
    });
    connect(folder_field_, &QLineEdit::textChanged, this, [this] {
        list_output_folder();
        recheck();
    });
    connect(reset_button_, &QPushButton::clicked, this, &CalibrationWindow::reset_settings);
    connect(browse_button_, &QPushButton::clicked, this, &CalibrationWindow::choose_folder);
    connect(open_folder_button_, &QPushButton::clicked, this,
            [this] { FileTargets::instance().request_browse(objectName(), run_folder()); });
    connect(run_button_, &QPushButton::clicked, this, [this] { run(); });
    connect(cancel_button_, &QPushButton::clicked, this, &CalibrationWindow::cancel);
    connect(help_button_, &QToolButton::toggled, this, [this](bool shown) {
        help_view_->setVisible(shown);
        if (shown) {
            help_view_->moveCursor(QTextCursor::Start);
        }
    });
    connect(help_view_, &ProcessHelpView::close_requested, this, [this] {
        help_button_->setChecked(false);
        help_button_->setFocus(Qt::OtherFocusReason);
    });
    auto* help_key = new QShortcut(QKeySequence::HelpContents, this);
    connect(help_key, &QShortcut::activated, this, [this] {
        help_button_->setChecked(true);
        help_view_->setFocus(Qt::ShortcutFocusReason);
    });
    connect(form_, &ParameterForm::changed, this, [this] {
        this->store();
        recheck();
    });
    connect(form_, &ParameterForm::help_requested, this, &CalibrationWindow::show_explanation);

    const QString folder_help =
        tr("Output folder: where the calibrated lights go, each named after its light with the "
           "suffix; it is made if it does not exist. Empty, the folder \"calibrated\" next to the "
           "folder of the first lights, as the field suggests; Tab takes the suggestion.");
    watch_for_help(keep_button_,
                   tr("Keep as Icon: keeps the options, the keyword, the suffix and the masters "
                      "(an open image by its name), with the lights and the output folder, as an "
                      "icon on the workspace; a double-click on the icon opens this window with "
                      "them again.") +
                       QLatin1Char(' ') +
                       ProcessIconHandle::drag_text(ProcessIconHandle::Drops::files));
    watch_for_help(copy_button_, tr("Copy Report: puts the report of the last run, with every "
                                    "light's result, failure and warnings, on the clipboard as "
                                    "text."));
    // What the window does, where the help of the window is asked for.
    watch_for_help(help_button_,
                   tr("Calibration: each light has its pedestal, the bias and the dark current "
                      "subtracted and is divided by the flat scaled to a mean of 1. The results "
                      "go into the output folder.") +
                       QStringLiteral("\n\n") +
                       tr("Help: shows what calibration and each setting do, below the "
                          "settings, to read and copy. F1 opens it; the button or "
                          "Escape closes it."));
    watch_for_help(reset_button_, tr("Reset: sets every setting back to its default. The lights, "
                                     "the masters and the output folder stay."));
    watch_for_help(folder_field_, folder_help);
    watch_for_help(browse_button_, folder_help);
    watch_for_help(open_folder_button_,
                   tr("Open Folder: opens the File Browser in the output folder."));
    watch_for_help(add_results_button_,
                   tr("Add Results to: adds the calibrated lights to the window chosen, which "
                      "opens if it is not open."));
    watch_for_help(run_button_, tr("Calibrate: calibrates the lights of the list with the masters "
                                   "into the output folder, in the background; the lights left "
                                   "out are not, and with Existing results at Skip neither are "
                                   "those whose result exists. Enter starts it too."));
    watch_for_help(cancel_button_, tr("Cancel: stops the run as soon as it can. Results written "
                                      "so far stay; none is left half written."));

    inputs_.insert(inputs_.end(), {folder_field_, browse_button_, form_, keyword_field_,
                                   suffix_field_, reset_button_, show_box_});

    // The options kept the last time come back; without a store, the defaults.
    set_setup(store_ != nullptr ? calibration::stored_setup(*store_) : calibration::Setup{});
    show_explanation(QString());
}

CalibrationWindow::~CalibrationWindow() {
    // The run and the readings, which own their data, end at their next check of the flags.
    if (cancel_) {
        cancel_->store(true);
    }
    stop_reading_->store(true);
}

QWidget* CalibrationWindow::make_lights_part() {
    auto* part = new QWidget(this);
    auto* layout = new QVBoxLayout(part);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);

    // Above the list what adds lights; below it the count, Show, Remove and Clear.
    auto* add_files_button = new QPushButton(tr("Add Files..."), part);
    add_files_button->setObjectName(QStringLiteral("add_files"));
    auto* add_folder_button = new QPushButton(tr("Add Folder..."), part);
    add_folder_button->setObjectName(QStringLiteral("add_folder"));
    auto* browse_files_button =
        make_browse_button(this, store_, QStringLiteral("calibration"), tr("Calibration"),
                           [this](const QStringList& paths) { add_lights(paths); });
    busy_ = new BusyIndicator(part);
    count_label_ = new QLabel(part);
    count_label_->setObjectName(QStringLiteral("lights_count"));
    count_label_->setMinimumWidth(0);
    count_label_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    remove_button_ = new QPushButton(tr("Remove"), part);
    remove_button_->setObjectName(QStringLiteral("remove"));
    set_button_look(*remove_button_, ButtonLook::quiet);
    clear_button_ = new QPushButton(tr("Clear"), part);
    clear_button_->setObjectName(QStringLiteral("clear"));
    set_button_look(*clear_button_, ButtonLook::quiet);
    auto* show_label = new QLabel(tr("Show"), part);
    show_box_ = new QComboBox(part);
    show_box_->setObjectName(QStringLiteral("show_filter"));
    show_box_->addItems({tr("All"), tr("With remarks"), tr("Failed")});
    show_box_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    show_label->setBuddy(show_box_);
    auto* buttons = new_row();
    buttons->addWidget(add_files_button);
    buttons->addWidget(add_folder_button);
    buttons->addWidget(browse_files_button);
    // Frame Review on the lights; its rejected lights are removed from the list.
    {
        FrameReviewButtons::Hooks hooks;
        hooks.name = tr("Calibration");
        hooks.frames = [this] { return model_->paths(); };
        hooks.leave_out = [this](const QStringList& rejected) {
            const QSet<QString> leaving(rejected.begin(), rejected.end());
            std::vector<int> rows;
            const QStringList paths = model_->paths();
            for (int row = 0; row < static_cast<int>(paths.size()); ++row) {
                if (leaving.contains(paths[row])) {
                    rows.push_back(row);
                }
            }
            remove_lights(rows);
            return static_cast<int>(rows.size());
        };
        hooks.state = [this] { return model_->paths().join(QLatin1Char('\n')); };
        hooks.keep = [this]() -> std::function<void()> {
            // The lights come back with the headers read of them; those still unread are read
            // again.
            return [this, kept = model_->lights()] {
                clear_lights();
                int known = 0;
                QStringList unread;
                for (const calibration::Light& light : kept) {
                    model_->add({light.path}, known);
                    if (light.frame) {
                        model_->set_frames({*light.frame});
                    } else {
                        unread << light.path;
                    }
                }
                read_headers(unread);
                list_output_folder();
                recheck();
            };
        };
        hooks.message = [this](const QString& text) { show_message(text); };
        review_buttons_ = new FrameReviewButtons(std::move(hooks), part);
    }
    buttons->addWidget(review_buttons_);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    workspace_ = new FrameWorkspace(part);
    model_->workspace = workspace_;
    layout->addWidget(workspace_);
    connect(workspace_, &FrameWorkspace::changed, this, [this] {
        list_output_folder();
        recheck();
    });
    connect(workspace_, &FrameWorkspace::selected, this, [this](const QStringList& names) {
        if (running_) {
            return;
        }
        if (model_->lights().empty() && output_folder().isEmpty() && !names.isEmpty()) {
            workspace_->use_memory();
        }
        for (const QString& name : names) {
            int known = 0;
            model_->add({workspace_->remember(name)}, known);
        }
        open_images_changed();
    });

    lights_view_ = new QTreeView(part);
    lights_view_->setObjectName(QStringLiteral("lights"));
    lights_view_->setModel(filter_);
    lights_view_->setUniformRowHeights(true);
    lights_view_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    lights_view_->setSelectionBehavior(QAbstractItemView::SelectRows);
    lights_view_->setAllColumnsShowFocus(true);
    lights_view_->setTextElideMode(Qt::ElideMiddle);
    lights_view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lights_view_->setContextMenuPolicy(Qt::CustomContextMenu);
    lights_view_->setAccessibleName(tr("Lights"));
    lights_view_->setItemDelegate(new calibration::GroupRowDelegate(*lights_view_, {}));
    lights_view_->setSortingEnabled(true);
    lights_view_->sortByColumn(calibration::LightsModel::light_column, Qt::AscendingOrder);
    QHeaderView* header = lights_view_->header();
    header->setStretchLastSection(true);
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setSortIndicatorShown(true);
    const QFontMetrics metrics = fontMetrics();
    const QFontMetrics fixed(fixed_width_font(font()));
    const int character = metrics.averageCharWidth();
    const int padding = 2 * list_row_padding + 8;
    // The status column holds its longest word with its symbol, in the user's language.
    int status_width = metrics.horizontalAdvance(tr("Status"));
    for (const auto status : {CalibratedFrame::Status::calibrated, CalibratedFrame::Status::failed,
                              CalibratedFrame::Status::skipped, CalibratedFrame::Status::kept,
                              CalibratedFrame::Status::not_started}) {
        status_width =
            std::max(status_width, metrics.horizontalAdvance(calibration::status_text(status)));
    }
    for (const QString& state : {tr("left out"), tr("waiting"), tr("cancelled")}) {
        status_width = std::max(status_width, metrics.horizontalAdvance(state));
    }
    using Column = calibration::LightsModel::Column;
    const std::map<Column, int> widths{
        {Column::light_column, character * 26 + padding},
        {Column::filter_column, character * 6 + padding},
        {Column::exposure_column, fixed.horizontalAdvance(QStringLiteral("0000 s")) + padding},
        {Column::temperature_column, fixed.horizontalAdvance(QStringLiteral("-00.0 °C")) + padding},
        {Column::gain_column, fixed.horizontalAdvance(QStringLiteral("0000")) + padding},
        {Column::size_column, fixed.horizontalAdvance(QStringLiteral("0000 × 0000")) + padding},
        {Column::status_column, status_width + list_row_height + padding},
        {Column::result_column, character * 26 + padding},
        {Column::dark_column, fixed.horizontalAdvance(QStringLiteral("× 0.000")) + padding},
        {Column::noise_column, fixed.horizontalAdvance(QStringLiteral("0.00000")) + padding},
        {Column::pedestals_column,
         fixed.horizontalAdvance(QStringLiteral("000 DN → 000 DN")) + padding},
    };
    for (const auto& [column, width] : widths) {
        header->resizeSection(
            column,
            std::max(width,
                     metrics.horizontalAdvance(
                         model_->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString()) +
                         padding + 12));
    }
    layout->addWidget(lights_view_, 1);
    // The empty list says how lights come in.
    empty_line_ =
        new QLabel(tr("Add lights, or drop files and folders here."), lights_view_->viewport());
    empty_line_->setObjectName(QStringLiteral("empty_line"));
    empty_line_->setAlignment(Qt::AlignCenter);
    empty_line_->setWordWrap(true);
    {
        QPalette palette = empty_line_->palette();
        palette.setColor(QPalette::WindowText, muted_text_colour());
        empty_line_->setPalette(palette);
    }
    empty_line_->setAttribute(Qt::WA_TransparentForMouseEvents);
    lights_view_->viewport()->installEventFilter(this);

    auto* below = new_row();
    below->addWidget(busy_);
    below->addWidget(count_label_, 1);
    // Show stands below the list, where the row has room: above it, it would set the width.
    below->addWidget(show_label);
    below->addWidget(show_box_);
    below->addSpacing(form_layout::section_spacing - form_layout::column_spacing);
    below->addWidget(remove_button_);
    below->addWidget(clear_button_);
    layout->addLayout(below);

    connect(add_files_button, &QPushButton::clicked, this, [this] {
        const QStringList files = file_dialogs::open_files(
            this, tr("Add Lights"), remembered_frame_folder(store_, QStringLiteral("calibration")),
            image_files_filter());
        remember_frame_folder(store_, QStringLiteral("calibration"), files);
        add_lights(files);
    });
    connect(add_folder_button, &QPushButton::clicked, this, [this] {
        const QStringList folders = file_dialogs::choose_folders(
            this, tr("Add Folder"), remembered_frame_folder(store_, QStringLiteral("calibration")));
        if (!folders.isEmpty()) {
            remember_frame_folder(store_, QStringLiteral("calibration"), folders);
            add_lights(folders);
        }
    });
    connect(remove_button_, &QPushButton::clicked, this,
            [this] { remove_lights(selected_rows()); });
    connect(clear_button_, &QPushButton::clicked, this, &CalibrationWindow::clear_lights);
    connect(show_box_, &QComboBox::currentIndexChanged, this, [this](int index) {
        show_lights(index == 1 ? Shown::with_remarks : index == 2 ? Shown::failed : Shown::all);
    });
    connect(lights_view_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &CalibrationWindow::update_state);
    connect(lights_view_, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
        const auto light = model_->light_of(filter_->mapToSource(index));
        if (!light) {
            return;
        }
        const QString output = model_->output_of(*light);
        if (!output.isEmpty() && QFileInfo::exists(output)) {
            emit open_requested({output});
        }
    });
    connect(lights_view_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& at) {
        QMenu* menu = context_menu(lights_view_->indexAt(at));
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->popup(lights_view_->viewport()->mapToGlobal(at));
    });
    auto* menu_key = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F10), lights_view_);
    menu_key->setContext(Qt::WidgetShortcut);
    connect(menu_key, &QShortcut::activated, this, [this] {
        const QModelIndex current = lights_view_->currentIndex();
        const QRect rect = lights_view_->visualRect(current);
        QMenu* menu = context_menu(current);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->popup(lights_view_->viewport()->mapToGlobal(rect.bottomLeft()));
    });
    auto* delete_key = new QShortcut(QKeySequence::Delete, lights_view_);
    delete_key->setContext(Qt::WidgetShortcut);
    connect(delete_key, &QShortcut::activated, this, [this] { remove_lights(selected_rows()); });
    // Groups, their lines and the remarks take the width of the row; every group is open.
    const auto span = [this] {
        std::function<void(const QModelIndex&)> visit = [&](const QModelIndex& parent) {
            for (int row = 0; row < filter_->rowCount(parent); ++row) {
                const QModelIndex index = filter_->index(row, 0, parent);
                const auto kind = static_cast<calibration::LightsModel::Kind>(
                    index.data(calibration::LightsModel::kind_role).toInt());
                lights_view_->setFirstColumnSpanned(row, parent,
                                                    kind != calibration::LightsModel::Kind::light);
                visit(index);
            }
        };
        visit(QModelIndex());
        lights_view_->expandAll();
    };
    connect(filter_, &QAbstractItemModel::modelReset, this, span);
    connect(filter_, &QAbstractItemModel::layoutChanged, this, span);
    connect(filter_, &QAbstractItemModel::rowsInserted, this, span);

    watch_for_help(add_files_button,
                   tr("Add Files...: adds light frames; a dialogue chooses them. Files and "
                      "folders can also be dropped on the window; masters dropped go to their "
                      "fields."));
    watch_for_help(add_folder_button,
                   tr("Add Folder...: adds the image files of a folder and its subfolders as "
                      "light frames; several folders can be chosen at once."));
    watch_for_help(browse_files_button,
                   tr("Browse...: opens the File Browser with this window as its target, to "
                      "choose light frames by what their headers say."));
    watch_for_help(show_box_, tr("Show: all lights, those with remarks, or those that failed or "
                                 "are left out."));
    watch_for_help(remove_button_, tr("Remove: takes the selected lights out of the list; Delete "
                                      "does so too. The files stay where they are."));
    watch_for_help(clear_button_, tr("Clear: empties the list of lights."));
    watch_for_help(lights_view_,
                   tr("The lights in groups by filter, exposure and night, each group with the "
                      "masters that fit it and, below its title, what does not fit. After a run, "
                      "what it did to each light, with its remarks below it. Double-click a "
                      "calibrated light to open its result; the context menu holds more."));
    inputs_.insert(inputs_.end(), {add_files_button, add_folder_button});
    return part;
}

QWidget* CalibrationWindow::make_settings_part() {
    auto* part = new QWidget(this);
    auto* layout = new QVBoxLayout(part);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(form_layout::row_spacing);

    auto* grid = new QGridLayout;
    form_layout::set_grid(*grid);
    grid->setColumnStretch(1, 1);
    int row = 0;
    for (const Master master : {Master::bias, Master::dark, Master::flat, Master::flat_dark}) {
        make_master_row(master, part, grid, row);
        row += 2;
    }
    layout->addLayout(grid);
    layout->addSpacing(form_layout::section_spacing - form_layout::row_spacing);

    form_ = new ParameterForm(calibration::options_declaration(), part);
    form_->setObjectName(QStringLiteral("options"));
    keyword_field_ = new QLineEdit(form_);
    keyword_field_->setObjectName(QStringLiteral("input_pedestal_keyword"));
    keyword_field_->setMaxLength(68);
    keyword_label_ =
        form_->add_row(tr("Keyword"), keyword_field_, QStringLiteral("input_pedestal"));
    suffix_field_ = new QLineEdit(form_);
    suffix_field_->setObjectName(QStringLiteral("suffix"));
    form_->add_row(tr("Suffix"), suffix_field_, QStringLiteral("sample_format"));
    // What Automatic and Dark scaling give with these masters, below each.
    const auto note = [this](const QString& name) {
        auto* label = new QLabel(form_);
        label->setObjectName(name);
        label->setWordWrap(true);
        QPalette palette = label->palette();
        palette.setColor(QPalette::WindowText, secondary_text_colour());
        label->setPalette(palette);
        return label;
    };
    dark_bias_note_ = note(QStringLiteral("dark_bias_note"));
    form_->add_row(QString(), dark_bias_note_, QStringLiteral("dark_includes_bias"));
    scaling_note_ = note(QStringLiteral("dark_scaling_note"));
    form_->add_row(QString(), scaling_note_, QStringLiteral("dark_optimisation"));
    // The defect map and the defect list are sources of the cosmetic correction: rows of its
    // section, below its switch.
    for (const Master master : {Master::defect_list, Master::defect_map}) {
        auto* holder = new QWidget(form_);
        auto* line = new QHBoxLayout(holder);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(form_layout::column_spacing);
        make_master_row(master, holder, nullptr, 0);
        MasterRow& made = *master_rows_.at(master);
        line->addWidget(made.field, 1);
        line->addWidget(made.choose);
        made.label =
            form_->add_row(master_label(master), holder, QStringLiteral("cosmetic_correction"));
        made.label->setBuddy(made.field);
    }
    // The optimisation square of 0 px measures the whole frame: said so.
    if (auto* square = form_->findChild<QSpinBox*>(QStringLiteral("dark_optimisation_window"))) {
        square->setSpecialValueText(tr("whole frame"));
    }
    // The sharpest stars of 0 px are chosen for each light.
    for (const QString& name :
         {QStringLiteral("cosmetic_star_fwhm"), QStringLiteral("star_fwhm")}) {
        if (auto* sharpest = form_->findChild<QDoubleSpinBox*>(name)) {
            sharpest->setSpecialValueText(tr("Automatic"));
        }
    }
    form_->allow_scrolling();
    layout->addWidget(form_, 1);
    for (QLineEdit* field : {keyword_field_, suffix_field_}) {
        connect(field, &QLineEdit::textChanged, this, [this] {
            store();
            list_output_folder_again();
            recheck();
        });
    }
    watch_for_help(keyword_field_,
                   tr("Keyword: the header keyword that holds each file's pedestal, in data "
                      "numbers; used when the input pedestal comes from a keyword."));
    watch_for_help(suffix_field_, tr("Suffix: added to each light's name for its result, such as "
                                     "M31_0001_calibrated.fits."));
    return part;
}

void CalibrationWindow::make_master_row(Master master, QWidget* parent, QGridLayout* grid,
                                        int row) {
    auto made = std::make_unique<MasterRow>();
    const QString name = calibration::master_name(master);
    made->field = new QLineEdit(parent);
    made->field->setObjectName(object_name(master));
    made->field->setPlaceholderText(tr("None"));
    made->field->setMinimumWidth(fontMetrics().averageCharWidth() * 18);
    made->field->setClearButtonEnabled(true);
    made->field->setAccessibleName(master_label(master));
    made->field->installEventFilter(this);
    made->field->setAcceptDrops(true);
    // The cross of the field is named after its master, as Clear in the menu is.
    for (QAction* action : made->field->findChildren<QAction*>()) {
        action->setText(tr("Clear %1").arg(name));
        action->setToolTip(tr("Clear %1").arg(name));
    }
    made->choose = new QToolButton(parent);
    made->choose->setObjectName(object_name(master) + QStringLiteral("_choose"));
    made->choose->setText(tr("Choose..."));
    made->choose->setToolButtonStyle(Qt::ToolButtonTextOnly);
    made->choose->setPopupMode(QToolButton::MenuButtonPopup);
    made->choose->setAccessibleName(tr("Choose %1").arg(name));
    made->menu = new QMenu(made->choose);
    made->choose->setMenu(made->menu);
    connect(made->menu, &QMenu::aboutToShow, this, [this, master] { fill_choose_menu(master); });
    connect(made->choose, &QToolButton::clicked, this, [this, master] { choose_master(master); });
    const QString help = master_help(master);
    made->facts = new QLabel(parent);
    made->facts->setObjectName(object_name(master) + QStringLiteral("_facts"));
    {
        QPalette palette = made->facts->palette();
        palette.setColor(QPalette::WindowText, muted_text_colour());
        made->facts->setPalette(palette);
    }
    made->facts->setFont(fixed_width_font(font()));
    made->facts->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    if (grid != nullptr) {
        made->label = new QLabel(master_label(master), parent);
        made->label->setBuddy(made->field);
        grid->addWidget(made->label, row, 0);
        grid->addWidget(made->field, row, 1);
        grid->addWidget(made->choose, row, 2);
        made->make = new QPushButton(tr("Make..."), parent);
        made->make->setObjectName(object_name(master) + QStringLiteral("_make"));
        made->make->setAccessibleName(tr("Make %1").arg(name));
        grid->addWidget(made->make, row, 3);
        grid->addWidget(made->facts, row + 1, 1, 1, 3);
        made->facts->hide();
        connect(made->make, &QPushButton::clicked, this, [this, master] {
            if (MakeMasterDialog* dialog = make_master(master)) {
                dialog->show();
                dialog->raise();
            }
        });
        watch_for_help(made->make,
                       help + QLatin1Char(' ') + tr("Make...: combines frames into this master."));
        inputs_.push_back(made->make);
    } else {
        made->facts->hide();
    }
    connect(made->field, &QLineEdit::textChanged, this, [this, master](const QString& text) {
        MasterRow& edited = *master_rows_.at(master);
        // Typed while the field has the focus, or emptied with its cross; an open image is not
        // typed.
        if (edited.image.chosen()) {
            return;
        }
        if (edited.field->hasFocus() || text.isEmpty()) {
            edited.path = QDir::fromNativeSeparators(text.trimmed());
            master_changed(master);
        }
    });
    watch_for_help(made->field,
                   help + QLatin1Char(' ') + tr("A master file dropped on the field goes there."));
    watch_for_help(made->choose,
                   help + QLatin1Char(' ') +
                       (takes_images(master)
                            ? tr("Choose...: a file dialogue; its menu holds the last masters of "
                                 "the kind, the open images and Clear. An open image is taken as "
                                 "it is when the run starts.")
                            : tr("Choose...: a file dialogue; its menu holds the last masters of "
                                 "the kind and Clear.")));
    inputs_.insert(inputs_.end(), {made->field, made->choose});
    master_rows_[master] = std::move(made);
}

void CalibrationWindow::watch_for_help(QWidget* widget, const QString& text) {
    widget->setProperty(help_property, text);
    widget->installEventFilter(this);
}

bool CalibrationWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == lights_view_->viewport() && event->type() == QEvent::Resize) {
        empty_line_->setGeometry(lights_view_->viewport()->rect().adjusted(16, 0, -16, 0));
    }
    // The master fields show the file's name, and its whole path while they are edited.
    for (const auto& [master, row] : master_rows_) {
        if (watched != row->field) {
            continue;
        }
        if (row->image.chosen() &&
            (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut)) {
            // An open image shows the same in both.
        } else if (event->type() == QEvent::FocusIn) {
            const QSignalBlocker blocker(row->field);
            row->field->setText(QDir::toNativeSeparators(row->path));
        } else if (event->type() == QEvent::FocusOut) {
            const QSignalBlocker blocker(row->field);
            row->field->setText(row->path.isEmpty() ? QString() : QFileInfo(row->path).fileName());
            row->field->setCursorPosition(0);
        } else if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
            auto* drag = static_cast<QDropEvent*>(event);
            if (!running_ && dropped_files(drag->mimeData()).size() == 1) {
                drag->acceptProposedAction();
                return true;
            }
        } else if (event->type() == QEvent::Drop) {
            auto* drop = static_cast<QDropEvent*>(event);
            const QStringList files = dropped_files(drop->mimeData());
            if (!running_ && files.size() == 1) {
                set_master(master, files.front());
                drop->acceptProposedAction();
                return true;
            }
        }
    }
    // Tab takes the suggested output folder.
    if (watched == folder_field_ && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Tab && folder_field_->text().isEmpty() &&
        !suggested_output_folder().isEmpty()) {
        set_output_folder(suggested_output_folder());
    }
    const bool helps = watched->property(help_property).isValid();
    if (helps && event->type() == QEvent::Enter) {
        show_explanation(watched->property(help_property).toString());
    } else if (helps && event->type() == QEvent::Leave) {
        show_explanation(QString());
    }
    return QWidget::eventFilter(watched, event);
}

void CalibrationWindow::keyPressEvent(QKeyEvent* event) {
    // Enter starts the run, as the default button of a dialogue would.
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        run_button_->isVisible() && run_button_->isEnabled()) {
        run();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && help_button_->isChecked()) {
        help_button_->setChecked(false);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void CalibrationWindow::show_explanation(const QString& text) { explanation_->set_text(text); }

void CalibrationWindow::show_message(const QString& text, bool problem) {
    QPalette palette = message_label_->palette();
    palette.setColor(QPalette::WindowText, problem ? problem_colour() : text_colour());
    message_label_->setPalette(palette);
    message_label_->setText(text);
    message_label_->setVisible(!text.isEmpty());
}

void CalibrationWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && !dropped_files(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    }
}

void CalibrationWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (!running_ && !dropped_files(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    }
}

void CalibrationWindow::dropEvent(QDropEvent* event) {
    const QStringList files = dropped_files(event->mimeData());
    if (running_ || files.isEmpty()) {
        return;
    }
    add_lights(files);
    event->acceptProposedAction();
}

void CalibrationWindow::add_lights(const QStringList& paths) {
    if (paths.isEmpty() || running_) {
        return;
    }
    ++reads_pending_;
    update_state();
    run_in_background<QStringList>(
        pool_, this,
        [paths](const std::function<void(double)>& /*progress*/) {
            return preprocessing::image_files(paths);
        },
        [this, stop = stop_reading_](Outcome<QStringList> outcome) {
            --reads_pending_;
            if (stop->load()) {
                update_state();
                if (reads_pending_ == 0) {
                    emit reading_finished();
                }
                return;
            }
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                show_message(failure->message, true);
            } else {
                int known = 0;
                const QStringList fresh = model_->add(std::get<QStringList>(outcome), known);
                if (known > 0) {
                    show_message(tr("%n file(s) were in the list already.", nullptr, known));
                }
                leave_run_view();
                read_headers(fresh);
                list_output_folder();
                recheck();
            }
            update_state();
            if (reads_pending_ == 0) {
                emit reading_finished();
            }
        });
}

void CalibrationWindow::read_headers(const QStringList& paths) {
    // As Preprocessing reads them: some files per task, so that the list fills as they come.
    constexpr qsizetype files_per_task = 32;
    for (qsizetype first = 0; first < paths.size(); first += files_per_task) {
        const QStringList part = paths.mid(first, files_per_task);
        ++reads_pending_;
        run_in_background<std::vector<preprocessing::Frame>>(
            pool_, this,
            [part, stop = stop_reading_](const std::function<void(double)>& /*progress*/) {
                std::vector<preprocessing::Frame> frames;
                for (const QString& path : part) {
                    if (stop->load()) {
                        break;
                    }
                    frames.push_back(
                        preprocessing::read_frame(path, preprocessing::FrameKind::light));
                }
                return frames;
            },
            [this, stop = stop_reading_](Outcome<std::vector<preprocessing::Frame>> outcome) {
                --reads_pending_;
                if (!stop->load()) {
                    if (auto* frames = std::get_if<std::vector<preprocessing::Frame>>(&outcome)) {
                        take_dropped_masters(*frames);
                        model_->set_frames(*frames);
                    }
                    // Masters left the list: the output folder in force may have changed.
                    list_output_folder();
                    recheck();
                }
                update_state();
                if (reads_pending_ == 0) {
                    emit reading_finished();
                }
            });
    }
}

void CalibrationWindow::take_dropped_masters(std::vector<preprocessing::Frame>& frames) {
    // A master among the lights goes to its field if that is empty; it leaves the list either way.
    std::set<std::size_t> leaving;
    QStringList taken;
    QStringList refused;
    const std::vector<calibration::Light>& lights = model_->lights();
    for (auto frame = frames.begin(); frame != frames.end();) {
        const std::optional<Master> master =
            frame->header ? calibration::dropped_master(*frame->header) : std::nullopt;
        if (!master) {
            ++frame;
            continue;
        }
        const QString path = QDir::cleanPath(frame->path);
        for (std::size_t i = 0; i < lights.size(); ++i) {
            if (lights[i].path == path) {
                leaving.insert(i);
            }
        }
        if (!given(*master)) {
            set_master(*master, path);
            taken << tr("%1 (%2)").arg(QFileInfo(path).fileName(),
                                       calibration::master_name(*master));
        } else {
            refused << QFileInfo(path).fileName();
        }
        frame = frames.erase(frame);
    }
    if (leaving.empty()) {
        return;
    }
    model_->remove(leaving);
    QStringList said;
    if (!taken.isEmpty()) {
        said << tr("Took %1 as master(s), not as light(s).").arg(taken.join(QStringLiteral(", ")));
    }
    if (!refused.isEmpty()) {
        said << tr("%1: master(s) whose field holds one already, left out of the lights; "
                   "Choose... takes them.")
                    .arg(refused.join(QStringLiteral(", ")));
    }
    show_message(said.join(QLatin1Char(' ')));
}

void CalibrationWindow::remove_lights(const std::vector<int>& rows) {
    if (running_ || rows.empty()) {
        return;
    }
    std::set<std::size_t> indices;
    for (const int row : rows) {
        if (row >= 0) {
            indices.insert(static_cast<std::size_t>(row));
        }
    }
    model_->remove(indices);
    show_message(
        tr("Removed %n light(s) from the list.", nullptr, static_cast<int>(indices.size())));
    leave_run_view();
    // The output folder in force follows the first light.
    list_output_folder();
    recheck();
}

void CalibrationWindow::remove_group(const QString& key) {
    std::vector<int> rows;
    for (const calibration::LightGroup& group : check_.groups) {
        if (group.key == key) {
            for (const std::size_t light : group.lights) {
                rows.push_back(static_cast<int>(light));
            }
        }
    }
    remove_lights(rows);
}

void CalibrationWindow::clear_lights() {
    if (running_) {
        return;
    }
    // Headers still being read are for lights no longer in the list.
    stop_reading_->store(true);
    stop_reading_ = std::make_shared<std::atomic<bool>>(false);
    model_->clear();
    report_.reset();
    leave_run_view();
    list_output_folder();
    recheck();
}

QStringList CalibrationWindow::lights() const { return model_->paths(); }

std::vector<int> CalibrationWindow::selected_rows() const {
    std::set<int> rows;
    for (const QModelIndex& index : lights_view_->selectionModel()->selectedRows()) {
        const QModelIndex source = filter_->mapToSource(index);
        if (model_->kind_of(source) == calibration::LightsModel::Kind::group) {
            if (const auto group = model_->group_of(source);
                group && *group < check_.groups.size()) {
                for (const std::size_t light : check_.groups[*group].lights) {
                    rows.insert(static_cast<int>(light));
                }
            }
        } else if (const auto light = model_->light_of(source)) {
            rows.insert(static_cast<int>(*light));
        }
    }
    return {rows.begin(), rows.end()};
}

void CalibrationWindow::show_lights(Shown shown) {
    filter_->set_shown(shown);
    const int index = shown == Shown::with_remarks ? 1 : shown == Shown::failed ? 2 : 0;
    if (show_box_->currentIndex() != index) {
        const QSignalBlocker blocker(show_box_);
        show_box_->setCurrentIndex(index);
    }
}

QMenu* CalibrationWindow::context_menu(const QModelIndex& index) {
    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("lights_menu"));
    const QModelIndex source = filter_->mapToSource(index);
    const std::optional<std::size_t> group = model_->group_of(source);
    const std::optional<std::size_t> light = model_->light_of(source);
    const bool idle = !running_ && !reading();
    if (group && *group < check_.groups.size()) {
        const calibration::LightGroup& chosen = check_.groups[*group];
        QAction* remove = menu->addAction(tr("Remove Group"), this,
                                          [this, key = chosen.key] { remove_group(key); });
        remove->setObjectName(QStringLiteral("remove_group"));
        remove->setEnabled(idle);
        QAction* only = menu->addAction(tr("Calibrate Only This Group"), this,
                                        [this, key = chosen.key] { run(key); });
        only->setObjectName(QStringLiteral("calibrate_group"));
        only->setEnabled(idle && chosen.state != calibration::GroupState::left_out &&
                         chosen.state != calibration::GroupState::unread);
        // The group's lights by path, as they are when the action is chosen: the list may have
        // changed since the menu opened.
        QSet<QString> members;
        for (const std::size_t each : chosen.lights) {
            if (each < model_->lights().size()) {
                members.insert(model_->lights()[each].path);
            }
        }
        QAction* preprocessing =
            menu->addAction(tr("Open in Preprocessing"), this, [this, members] {
                QStringList paths;
                for (const QString& path : model_->paths()) {
                    if (members.contains(path)) {
                        paths << path;
                    }
                }
                if (paths.isEmpty()) {
                    return;
                }
                std::map<QString, QString> masters;
                const std::array<std::pair<Master, const char*>, 3> kinds{
                    {{Master::bias, "bias"}, {Master::dark, "dark"}, {Master::flat, "flat"}}};
                for (const auto& [kind, word] : kinds) {
                    if (!this->master(kind).isEmpty()) {
                        masters[QString::fromLatin1(word)] = this->master(kind);
                    }
                }
                emit preprocessing_requested(paths, masters);
            });
        preprocessing->setObjectName(QStringLiteral("open_in_preprocessing"));
        menu->addSeparator();
    }
    if (light && *light < model_->lights().size()) {
        const QString path = model_->lights()[*light].path;
        const QString output = model_->output_of(*light);
        QAction* open =
            menu->addAction(tr("Open Light"), this, [this, path] { emit open_requested({path}); });
        open->setObjectName(QStringLiteral("open_light"));
        open->setEnabled(!workspace_->choice(path));
        if (!output.isEmpty()) {
            QAction* result = menu->addAction(tr("Open Result"), this,
                                              [this, output] { emit open_requested({output}); });
            result->setObjectName(QStringLiteral("open_result"));
        }
        QAction* show = menu->addAction(tr("Show in File Browser"), this, [this, path] {
            FileTargets::instance().request_browse(objectName(), QFileInfo(path).absolutePath());
        });
        show->setObjectName(QStringLiteral("show_in_file_browser"));
        QAction* copy = menu->addAction(tr("Copy Path"), this, [path] {
            QApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        });
        copy->setObjectName(QStringLiteral("copy_path"));
        menu->addSeparator();
    }
    // The lights selected as the menu opens, by path: the list may change before the action is
    // chosen.
    QStringList selected;
    for (const int row : selected_rows()) {
        selected << model_->lights()[static_cast<std::size_t>(row)].path;
    }
    QAction* remove = menu->addAction(tr("Remove"), this, [this, selected] {
        const QStringList paths = model_->paths();
        std::vector<int> rows;
        for (const QString& path : selected) {
            if (const auto row = paths.indexOf(path); row >= 0) {
                rows.push_back(static_cast<int>(row));
            }
        }
        remove_lights(rows);
    });
    remove->setObjectName(QStringLiteral("remove_lights"));
    remove->setShortcut(QKeySequence::Delete);
    remove->setEnabled(idle && !selected.isEmpty());
    return menu;
}

QLineEdit* CalibrationWindow::master_field(Master master) const {
    return master_rows_.at(master)->field;
}

QToolButton* CalibrationWindow::choose_button(Master master) const {
    return master_rows_.at(master)->choose;
}

QLabel* CalibrationWindow::facts_label(Master master) const {
    return master_rows_.at(master)->facts;
}

QString CalibrationWindow::master(Master master) const { return master_rows_.at(master)->path; }

void CalibrationWindow::set_master(Master master, const QString& path) {
    MasterRow& row = *master_rows_.at(master);
    row.image = OpenImageChoice();
    row.path = QDir::fromNativeSeparators(path.trimmed());
    show_field(row);
    master_changed(master);
}

QString CalibrationWindow::master_image(Master master) const {
    return master_rows_.at(master)->image.name();
}

void CalibrationWindow::set_master_image(Master master, ImageSession& session) {
    if (!takes_images(master) || running_) {
        return;
    }
    MasterRow& row = *master_rows_.at(master);
    row.path.clear();
    row.image = OpenImageChoice(session);
    show_field(row);
    master_changed(master);
}

void CalibrationWindow::set_open_sessions(OpenSessions sessions) {
    workspace_->sessions = sessions;
    open_sessions_ = std::move(sessions);
    open_images_changed();
}

void CalibrationWindow::open_images_changed() {
    if (running_) {
        return;
    }
    workspace_->refresh();
    if (master_dialog_) {
        master_dialog_->open_images_changed();
    }
    bool changed = false;
    for (const auto& light : model_->lights()) {
        if (const auto* image = workspace_->choice(light.path)) {
            if (image->session()) {
                auto frame = open_image_frame(*image->session(), preprocessing::FrameKind::light);
                frame.path = light.path;
                model_->set_frames({frame});
            }
            changed = true;
        }
    }
    if (changed) {
        list_output_folder();
        recheck();
    }
    for (const Master each : {Master::bias, Master::dark, Master::flat, Master::flat_dark,
                              Master::defect_map}) {
        MasterRow& row = *master_rows_.at(each);
        if (!row.image.chosen()) {
            continue;
        }
        // Renamed, closed, opened again or changed: its text, its header and the check follow.
        row.image.refresh(open_sessions_);
        show_field(row);
        master_changed(each);
    }
}

void CalibrationWindow::show_field(MasterRow& row) {
    const QSignalBlocker blocker(row.field);
    if (row.image.chosen()) {
        row.field->setReadOnly(true);
        row.field->setText(row.image.field_text());
    } else {
        row.field->setReadOnly(false);
        row.field->setText(row.field->hasFocus() ? QDir::toNativeSeparators(row.path)
                           : row.path.isEmpty()  ? QString()
                                                 : QFileInfo(row.path).fileName());
    }
    row.field->setCursorPosition(0);
}

bool CalibrationWindow::given(Master master) const {
    const MasterRow& row = *master_rows_.at(master);
    return !row.path.isEmpty() || row.image.chosen();
}

std::set<Master> CalibrationWindow::image_masters() const {
    std::set<Master> masters;
    for (const auto& [master, row] : master_rows_) {
        if (row->image.chosen()) {
            masters.insert(master);
        }
    }
    return masters;
}

void CalibrationWindow::show_facts(MasterRow& row, const QString& text) {
    row.facts->setText(text);
    // A row of the grid shows its facts below the field; without facts the line takes no room.
    row.facts->setVisible(row.make != nullptr && !text.isEmpty());
}

void CalibrationWindow::master_changed(Master master) {
    MasterRow& row = *master_rows_.at(master);
    row.field->setToolTip(row.image.chosen()   ? row.image.tooltip()
                          : row.path.isEmpty() ? QString()
                                               : QDir::toNativeSeparators(row.path));
    row.frame.reset();
    const int reading = ++row.reading;
    // An open image: what its document's header says, as a file's would.
    if (row.image.chosen()) {
        if (const ImageSession* session = row.image.session()) {
            row.frame = open_image_frame(*session, frame_kind(master));
            show_facts(row, calibration::master_facts(master, *row.frame));
            row.facts->setToolTip(row.facts->text());
        } else {
            show_facts(row, QString());
        }
        recheck();
        return;
    }
    const QString path = row.path;
    // The header of an image master is read in the background; its facts go below the field.
    if (path.isEmpty() || master == Master::defect_list || !QFileInfo(path).isFile()) {
        show_facts(row,
                   path.isEmpty() || QFileInfo(path).isFile() ? QString() : tr("No such file."));
        recheck();
        return;
    }
    show_facts(row, tr("Reading the header..."));
    ++reads_pending_;
    run_in_background<preprocessing::Frame>(
        pool_, this,
        [path, master](const std::function<void(double)>& /*progress*/) {
            return preprocessing::read_frame(path, frame_kind(master));
        },
        [this, master, reading](Outcome<preprocessing::Frame> outcome) {
            --reads_pending_;
            MasterRow& read = *master_rows_.at(master);
            if (reading == read.reading) {
                if (auto* frame = std::get_if<preprocessing::Frame>(&outcome)) {
                    read.frame = *frame;
                    show_facts(read, calibration::master_facts(master, *frame));
                    read.facts->setToolTip(read.facts->text());
                    remember_master(master);
                } else {
                    show_facts(read, std::get<Failure>(outcome).message);
                }
                recheck();
            }
            update_state();
            if (reads_pending_ == 0) {
                emit reading_finished();
            }
        });
    recheck();
}

void CalibrationWindow::remember_master(Master master) {
    if (store_ == nullptr) {
        return;
    }
    const MasterRow& row = *master_rows_.at(master);
    const QString key = QStringLiteral("calibration/recent_") + object_name(master);
    QStringList recent = store_->value(key).toStringList();
    const QString entry = row.path + QLatin1Char('\t') + row.facts->text();
    recent.erase(std::remove_if(recent.begin(), recent.end(),
                                [&](const QString& kept) {
                                    return kept.section(QLatin1Char('\t'), 0, 0) == row.path;
                                }),
                 recent.end());
    recent.prepend(entry);
    while (recent.size() > recent_masters) {
        recent.removeLast();
    }
    store_->setValue(key, recent);
}

void CalibrationWindow::fill_choose_menu(Master master) {
    MasterRow& row = *master_rows_.at(master);
    QMenu* menu = row.menu;
    menu->clear();
    QAction* choose =
        menu->addAction(tr("Choose..."), this, [this, master] { choose_master(master); });
    choose->setObjectName(QStringLiteral("choose"));
    if (store_ != nullptr) {
        const QStringList recent =
            store_->value(QStringLiteral("calibration/recent_") + object_name(master))
                .toStringList();
        bool first = true;
        for (const QString& entry : recent) {
            const QString path = entry.section(QLatin1Char('\t'), 0, 0);
            const QString facts = entry.section(QLatin1Char('\t'), 1);
            if (path.isEmpty() || !QFileInfo(path).isFile()) {
                continue;
            }
            if (first) {
                menu->addSeparator();
                first = false;
            }
            QAction* action = menu->addAction(
                facts.isEmpty() ? QFileInfo(path).fileName()
                                : tr("%1 — %2").arg(QFileInfo(path).fileName(), facts),
                this, [this, master, path] { set_master(master, path); });
            action->setObjectName(QStringLiteral("recent_master"));
            action->setToolTip(QDir::toNativeSeparators(path));
        }
    }
    // The open images, by name: the one chosen is ticked.
    if (takes_images(master)) {
        menu->addSection(tr("Open images"));
        const std::vector<ImageSession*> sessions =
            open_sessions_ ? open_sessions_() : std::vector<ImageSession*>();
        if (sessions.empty()) {
            QAction* none = menu->addAction(tr("No image is open"));
            none->setObjectName(QStringLiteral("no_open_image"));
            none->setEnabled(false);
        }
        for (ImageSession* session : sessions) {
            const QPointer<ImageSession> guarded(session);
            QAction* action = menu->addAction(session->name(), this, [this, master, guarded] {
                if (guarded != nullptr) {
                    set_master_image(master, *guarded);
                }
            });
            action->setObjectName(QStringLiteral("open_image"));
            action->setCheckable(true);
            action->setChecked(row.image.session() == session);
            action->setToolTip(tr("Takes %1 as the %2, as it is when the run starts.")
                                   .arg(session->name(), calibration::master_name(master)));
        }
    }
    menu->addSeparator();
    QAction* clear = menu->addAction(tr("Clear"), this, [this, master] { set_master(master, {}); });
    clear->setObjectName(QStringLiteral("clear"));
    clear->setEnabled(!row.path.isEmpty() || row.image.chosen());
}

void CalibrationWindow::choose_master(Master master) {
    const QString current = this->master(master);
    const QString file = file_dialogs::open_file(
        this, master_label(master),
        current.isEmpty() ? run_folder() : QFileInfo(current).absolutePath(),
        master == Master::defect_list ? tr("Text files (*.txt);;All files (*)")
                                      : image_files_filter());
    if (!file.isEmpty()) {
        set_master(master, file);
    }
}

MakeMasterDialog* CalibrationWindow::make_master(Master master) {
    if (master == Master::defect_map || master == Master::defect_list || running_) {
        return nullptr;
    }
    if (master_dialog_ != nullptr) {
        if (master_dialog_->running()) {
            master_dialog_->raise();
            show_message(tr("Make Master is still making the %1; it takes the next master when "
                            "it is done.")
                             .arg(calibration::master_name(master_dialog_->kind())));
            return nullptr;
        }
        master_dialog_->deleteLater();
    }
    // The masters go into a folder "masters" next to the lights' folder, as Preprocessing puts
    // them; without lights where another master is kept, else into the output folder. The
    // dialogue makes the folder when it writes the master.
    QString folder;
    if (!suggested_output_folder().isEmpty()) {
        folder = QFileInfo(suggested_output_folder()).absolutePath() + QStringLiteral("/masters");
    }
    for (const Master each : {Master::bias, Master::dark, Master::flat, Master::flat_dark,
                              Master::defect_map}) {
        if (folder.isEmpty() && !this->master(each).isEmpty()) {
            folder = QFileInfo(this->master(each)).absolutePath();
        }
    }
    if (folder.isEmpty()) {
        folder = output_folder();
    }
    auto* dialog =
        new MakeMasterDialog(master, pool_, log_, this->master(Master::bias), folder, this, store_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->set_device_source(device_source_);
    dialog->set_open_sessions(open_sessions_, master_image(Master::bias));
    connect(dialog, &MakeMasterDialog::image_made, this,
            [this, master](const std::shared_ptr<Image>& image, const QString& base) {
                emit master_image_made(master, image, base);
            });
    connect(dialog, &MakeMasterDialog::made, this,
            [this](Master kind, const QString& file) { set_master(kind, file); });
    master_dialog_ = dialog;
    return dialog;
}

void CalibrationWindow::choose_folder() {
    const QString folder = file_dialogs::choose_folder(this, tr("Output Folder"), run_folder());
    if (!folder.isEmpty()) {
        set_output_folder(folder);
    }
}

QString CalibrationWindow::output_folder() const {
    return QDir::fromNativeSeparators(folder_field_->text().trimmed());
}

void CalibrationWindow::set_output_folder(const QString& folder) {
    folder_field_->setText(QDir::toNativeSeparators(folder));
}

QString CalibrationWindow::suggested_output_folder() const {
    const std::vector<calibration::Light>& lights = model_->lights();
    if (lights.empty() || workspace_->choice(lights.front().path)) {
        return {};
    }
    // Next to the lights' folder; in it where that is the root.
    QDir folder = QFileInfo(lights.front().path).absoluteDir();
    static_cast<void>(folder.cdUp());
    return QDir::cleanPath(folder.absolutePath() + QStringLiteral("/calibrated"));
}

QString CalibrationWindow::run_folder() const {
    if (!workspace_->files()) {
        return {};
    }
    const QString chosen = output_folder();
    return chosen.isEmpty() ? suggested_output_folder() : chosen;
}

void CalibrationWindow::list_output_folder(bool again) {
    const QString folder = run_folder();
    folder_field_->setPlaceholderText(folder.isEmpty() ? tr("Where the calibrated lights go")
                                                       : QDir::toNativeSeparators(folder));
    const bool same = folder == listed_folder_ && !folder.isEmpty();
    if (same && !again) {
        return;
    }
    listed_folder_ = folder;
    const int listing = ++listing_;
    watch_output_folder(folder);
    // The same folder listed again keeps its last listing until the new one is there, without
    // showing the window as busy; another folder has none.
    if (!same) {
        existing_.clear();
    }
    if (folder.isEmpty()) {
        return;
    }
    // Counted as reading: the count and the plan wait for what the folder holds.
    ++reads_pending_;
    ++listings_pending_;
    quiet_listings_ += same ? 1 : 0;
    run_in_background<QStringList>(
        pool_, this,
        [folder](const std::function<void(double)>& /*progress*/) {
            return QDir(folder).entryList(QDir::Files);
        },
        [this, listing, same](Outcome<QStringList> outcome) {
            --reads_pending_;
            --listings_pending_;
            quiet_listings_ -= same ? 1 : 0;
            if (listing == listing_) {
                if (const auto* names = std::get_if<QStringList>(&outcome)) {
                    existing_ = QSet<QString>(names->begin(), names->end());
                }
                recheck();
            }
            update_state();
            if (reads_pending_ == 0) {
                emit reading_finished();
            }
        });
}

calibration::Setup CalibrationWindow::setup() const {
    calibration::Setup setup;
    setup.lights = lights();
    for (const Master each : all_masters) {
        setup.masters[each] = master(each);
    }
    setup.options = option_texts(form_->parameters());
    setup.keyword = keyword_field_->text().trimmed();
    setup.suffix = suffix_field_->text().trimmed();
    setup.output_folder = output_folder();
    return setup;
}

void CalibrationWindow::set_setup(const calibration::Setup& setup) {
    if (running_) {
        return;
    }
    {
        const QSignalBlocker form_blocker(form_);
        form_->set_parameters(options_from_texts(setup.options));
    }
    for (const Master each : all_masters) {
        set_master(each, setup.masters[each]);
    }
    {
        const QSignalBlocker keyword_blocker(keyword_field_);
        const QSignalBlocker suffix_blocker(suffix_field_);
        const QSignalBlocker folder_blocker(folder_field_);
        keyword_field_->setText(setup.keyword);
        suffix_field_->setText(setup.suffix);
        set_output_folder(setup.output_folder);
    }
    stop_reading_->store(true);
    stop_reading_ = std::make_shared<std::atomic<bool>>(false);
    model_->clear();
    report_.reset();
    masters_note_->hide();
    leave_run_view();
    if (!setup.lights.isEmpty()) {
        add_lights(setup.lights);
    }
    list_output_folder();
    recheck();
}

void CalibrationWindow::reset_settings() {
    if (running_) {
        return;
    }
    const calibration::Setup defaults;
    form_->reset();
    keyword_field_->setText(defaults.keyword);
    suffix_field_->setText(defaults.suffix);
    recheck();
}

const IconCommand& CalibrationWindow::icon_command() const {
    return *find_icon_command("calibration");
}

ProcessIcon CalibrationWindow::icon() const {
    ProcessIcon kept = ProcessIcon::with_defaults(icon_command());
    kept.parameters = form_->parameters();
    const calibration::Setup current = setup();
    kept.fields[keyword_field_->objectName()] = current.keyword;
    kept.fields[suffix_field_->objectName()] = current.suffix;
    for (const Master each : all_masters) {
        kept.fields[object_name(each)] = current.masters[each];
        if (takes_images(each)) {
            // An open image by its name, looked up again when the icon is opened.
            kept.fields[object_name(each) + QStringLiteral("_image")] = master_image(each);
        }
    }
    // The lights and the output folder, where the window has them; an empty folder field
    // stands for the suggestion, which follows the lights.
    if (const QStringList paths = lights(); !paths.isEmpty()) {
        std::vector<IconListFile>& files = kept.lists[QStringLiteral("lights")];
        for (const QString& path : paths) {
            files.push_back(workspace_->entry(path));
        }
    }
    if (!output_folder().isEmpty()) {
        kept.paths[folder_field_->objectName()] = output_folder();
    }
    workspace_->keep(kept);
    return kept;
}

bool CalibrationWindow::load_icon(const ProcessIcon& icon, IconMissing& missing) {
    if (running_ || icon.command != &icon_command()) {
        return false;
    }
    workspace_->restore(icon);
    const auto field = [&](const QString& key, const QString& otherwise) {
        const auto found = icon.fields.find(key);
        return found != icon.fields.end() ? found->second : otherwise;
    };
    // The lights the icon holds take the place of the window's, with nothing a run did to
    // them; their headers are read again as for lights added. So does the output folder. An
    // icon without them (written before icons held the files a window works on, or kept from an
    // empty window) leaves the window's as they are, with what the last run did. A light that
    // is not there is left out: the list marks no light as not there.
    if (const auto files = present_list_files(icon, "lights", missing)) {
        clear_lights();
        QStringList paths;
        for (const IconListFile& file : *files) {
            paths << (file.image ? workspace_->remember(file.path)
                                 : QDir::cleanPath(QFileInfo(file.path).absoluteFilePath()));
        }
        int known = 0;
        auto added = model_->add(paths, known);
        added.removeIf([this](const QString& path) { return workspace_->choice(path) != nullptr; });
        read_headers(added);
        open_images_changed();
    }
    if (const auto folder = icon_path(icon, "output_folder", missing)) {
        set_output_folder(folder->trimmed());
    }
    {
        const QSignalBlocker form_blocker(form_);
        form_->set_parameters(icon.parameters);
        form_->unfold_changed_sections();
    }
    {
        const QSignalBlocker keyword_blocker(keyword_field_);
        const QSignalBlocker suffix_blocker(suffix_field_);
        keyword_field_->setText(field(keyword_field_->objectName(), calibration::Setup{}.keyword));
        suffix_field_->setText(field(suffix_field_->objectName(), calibration::Setup{}.suffix));
    }
    for (const Master each : all_masters) {
        // A master that is not there stays in its field, where the problems name it.
        const QString path = field(object_name(each), QString());
        set_master(each, path);
        const QString image = takes_images(each)
                                  ? field(object_name(each) + QStringLiteral("_image"), QString())
                                  : QString();
        if (!image.trimmed().isEmpty()) {
            // The open image of that name; one that is not open stays named in the field.
            MasterRow& row = *master_rows_.at(each);
            row.path.clear();
            row.image = OpenImageChoice(image.trimmed());
            row.image.refresh(open_sessions_);
            show_field(row);
            master_changed(each);
            if (row.image.session() == nullptr) {
                missing.fields << tr("%1: %2").arg(master_label(each), row.image.field_text());
            }
        } else if (!path.trimmed().isEmpty() && !QFileInfo(path).isFile()) {
            missing.fields << tr("%1: %2").arg(master_label(each), QDir::toNativeSeparators(path));
        }
    }
    store();
    list_output_folder();
    recheck();
    return true;
}

calibration::MasterFrames CalibrationWindow::master_frames() const {
    calibration::MasterFrames frames;
    frames.bias = master_rows_.at(Master::bias)->frame;
    frames.dark = master_rows_.at(Master::dark)->frame;
    frames.flat = master_rows_.at(Master::flat)->frame;
    frames.flat_dark = master_rows_.at(Master::flat_dark)->frame;
    return frames;
}

QStringList CalibrationWindow::problems() const { return problems_of(nullptr); }

QStringList CalibrationWindow::problems_of(const std::set<std::size_t>* run) const {
    calibration::Setup current = setup();
    current.output_folder = run_folder();
    const MasterRow& dark = *master_rows_.at(Master::dark);
    const std::optional<bool> dark_header =
        dark.frame && dark.frame->header ? dark.frame->header->includes_bias : std::nullopt;
    QStringList found =
        calibration::problems(form_->parameters(), current, dark_header, image_masters(),
                              workspace_->files());
    // An open image that is closed, or busy with a step.
    for (const Master each : {Master::bias, Master::dark, Master::flat, Master::flat_dark,
                              Master::defect_map}) {
        const MasterRow& row = *master_rows_.at(each);
        if (row.image.chosen()) {
            if (const QString problem =
                    open_image_problem(row.image, calibration::master_name(each));
                !problem.isEmpty()) {
                found << problem;
            }
        }
    }
    found << form_->problems();
    found << check_.problems;
    // What the lights of the run would write: every light of the list stays as it is.
    const auto in_run = [run](std::size_t light) {
        return run == nullptr || run->count(light) > 0;
    };
    for (std::size_t i = 0; i < model_->lights().size(); ++i) {
        if (in_run(i)) {
            const QString why = workspace_->problem(model_->lights()[i].path);
            if (!why.isEmpty()) {
                found << why;
            }
        }
    }
    if (!workspace_->files()) {
        return found;
    }
    for (const auto& [light, over] : check_.overwrites) {
        if (in_run(light) && light < model_->lights().size() && over < model_->lights().size()) {
            found << tr("The result of %1 would be written over the light %2 of the list. Choose "
                        "another output folder or suffix.")
                         .arg(QDir::toNativeSeparators(model_->lights()[light].path),
                              QDir::toNativeSeparators(model_->lights()[over].path));
        }
    }
    for (const auto& [name, writers] : check_.duplicates) {
        QStringList lights;
        for (const std::size_t light : writers) {
            if (in_run(light) && light < model_->lights().size()) {
                lights << QDir::toNativeSeparators(model_->lights()[light].path);
            }
        }
        if (lights.size() > 1) {
            found << tr("Lights of the same name would write one result, %1: %2. Remove all but "
                        "one, or calibrate them into other folders.")
                         .arg(name, lights.join(QStringLiteral(", ")));
            break;
        }
    }
    return found;
}

int CalibrationWindow::lights_to_calibrate() const {
    const std::size_t lights = model_->lights().size();
    std::size_t count = lights - std::min(lights, check_.left_out.size());
    if (form_->parameters().choice("overwrite") == "skip") {
        count -= std::min(count, check_.existing.size());
    }
    return static_cast<int>(count);
}

void CalibrationWindow::recheck() {
    if (running_) {
        update_state();
        return;
    }
    check_ = calibration::check_lights(model_->lights(), master_frames(), form_->parameters(),
                                       run_folder(), suffix_field_->text().trimmed(), existing_);
    model_->set_check(check_);
    update_notes();
    update_state();
}

void CalibrationWindow::update_notes() {
    const ParameterSet parameters = form_->parameters();
    const MasterRow& dark = *master_rows_.at(Master::dark);
    const bool given_dark = given(Master::dark);
    const bool given_bias = given(Master::bias);
    // Contains the bias: what Automatic gives.
    QString bias_note;
    if (parameters.choice("dark_includes_bias") == "automatic" && given_dark) {
        if (dark.frame && dark.frame->header && dark.frame->header->includes_bias) {
            bias_note = *dark.frame->header->includes_bias ? tr("Automatic: yes, by its header.")
                                                           : tr("Automatic: no, by its header.");
        } else if (given_bias) {
            bias_note = tr("Automatic: its header does not say; the run compares the medians "
                           "of the dark and the bias.");
        } else {
            bias_note = tr("Automatic: yes; its header does not say, and no master bias is there "
                           "to compare with.");
        }
    }
    dark_bias_note_->setText(bias_note);
    // Dark scaling: what it does with these masters.
    QString scaling;
    const bool with_bias = calibration::dark_taken_with_bias(parameters, dark.frame);
    const std::string& optimisation = parameters.choice("dark_optimisation");
    if (given_dark) {
        if (optimisation == "automatic") {
            scaling = with_bias && !given_bias
                          ? tr("Automatic: subtracted as it is; without a master bias the dark "
                               "current cannot be measured.")
                          : tr("Automatic: subtracted as it is for the lights it fits by "
                               "exposure, temperature and gain, fitted to the others; its factor "
                               "is measured for every light.");
        } else if (optimisation == "always") {
            scaling = with_bias && !given_bias
                          ? tr("Subtracted as it is: no master bias separates the dark current.")
                          : tr("Fits the dark to each light; the master bias separates its dark "
                               "current.");
            if (!with_bias) {
                scaling = tr("Fits the dark to each light.");
            }
        } else if (parameters.boolean("scale_dark")) {
            scaling = tr("Scaled by the ratio of the dark times.");
        } else {
            scaling = tr("Subtracted as it is.");
        }
    }
    scaling_note_->setText(scaling);

    // What the folded sections hold, at the right of their titles.
    const auto summary = [this](const char* parameter, const QString& text) {
        form_->set_section_summary(form_->section_of_parameter(QString::fromLatin1(parameter)),
                                   text);
    };
    QStringList dark_parts{
        tr("contains the bias: %1").arg(choice_label(parameters, "dark_includes_bias").toLower()),
        choice_label(parameters, "dark_optimisation").toLower()};
    summary("dark_includes_bias", dark_parts.join(QStringLiteral(" · ")));
    QString normalisation = choice_label(parameters, "flat_normalisation").toLower();
    if (parameters.choice("flat_normalisation") ==
        flat_normalisation_identifier(FlatNormalisation::automatic)) {
        const MasterRow& flat = *master_rows_.at(Master::flat);
        if (flat.frame && flat.frame->header) {
            normalisation =
                tr("automatic: %1")
                    .arg(calibration::normalisation_text(flat.frame->header->cfa_pattern.isEmpty()
                                                             ? FlatNormalisation::per_channel
                                                             : FlatNormalisation::per_cfa_colour));
        }
    }
    summary("flat_normalisation",
            tr("%1 · trimmed %2 %").arg(normalisation, number(parameters.real("flat_trim"))));
    QString input = choice_label(parameters, "input_pedestal").toLower();
    if (parameters.choice("input_pedestal") == input_pedestal_identifier(InputPedestal::keyword)) {
        input = tr("from %1").arg(keyword_field_->text().trimmed());
    }
    summary("input_pedestal",
            tr("%1 · %2").arg(input, choice_label(parameters, "output_pedestal").toLower()));
    summary("sample_format",
            tr("%1 · %2").arg(choice_label(parameters, "overwrite").toLower(),
                              choice_label(parameters, "sample_format").toLower()));
    const QString overscan = to_qstring(parameters.text("overscan"));
    summary("overscan", overscan.isEmpty() ? tr("none") : overscan);
    int checks = 0;
    int checks_on = 0;
    for (const ParameterDeclaration& parameter : form_->declaration().parameters) {
        if (form_->section_of_parameter(to_qstring(parameter.identifier)) ==
                form_->section_of_parameter(QStringLiteral("check_bias")) &&
            std::holds_alternative<BooleanParameter>(parameter.kind)) {
            ++checks;
            checks_on += parameters.boolean(parameter.identifier) ? 1 : 0;
        }
    }
    summary("check_bias", tr("%1 of %2 on").arg(checks_on).arg(checks));
    summary("cosmetic_correction",
            parameters.boolean("cosmetic_correction") ? tr("on") : tr("off"));
    // The section Defects only while settings of an earlier version use it.
    const QString defects = form_->section_of_parameter(QStringLiteral("detect_defects"));
    form_->hide_section(defects, !parameters.boolean("detect_defects"));
    summary("detect_defects", parameters.boolean("detect_defects") ? tr("on") : tr("off"));
}

void CalibrationWindow::leave_run_view() {
    if (!run_view_) {
        return;
    }
    run_view_ = false;
    std::map<std::size_t, QString> none;
    model_->set_states(none);
    report_.reset();
    masters_note_->hide();
}

void CalibrationWindow::update_state() {
    const bool idle = !running_;
    const bool busy = reads_pending_ > quiet_listings_;
    if (review_buttons_ != nullptr) {
        review_buttons_->setEnabled(idle && !busy && std::none_of(
            model_->lights().begin(), model_->lights().end(), [this](const auto& light) {
                return workspace_->choice(light.path) != nullptr;
            }));
        review_buttons_->list_changed();
    }
    busy_->set_busy(busy);
    const auto count = static_cast<int>(model_->lights().size());
    const int to_calibrate = lights_to_calibrate();
    QStringList counted;
    if (count > 0) {
        const auto groups = static_cast<int>(check_.groups.size());
        counted << (groups > 1 ? tr("%n light(s) in %1", nullptr, count)
                                     .arg(tr("%n group(s)", nullptr, groups))
                               : tr("%n light(s)", nullptr, count));
        if (!busy) {
            counted << tr("%n to calibrate", nullptr, to_calibrate);
        }
    }
    count_label_->setText(counted.join(QStringLiteral(" · ")));
    empty_line_->setVisible(count == 0 && !busy);
    const bool keyword_used = form_->parameters().choice("input_pedestal") ==
                              input_pedestal_identifier(InputPedestal::keyword);

    QStringList found = problems();
    problem_label_->setText(found.join(QLatin1Char(' ')));
    problem_label_->setVisible(idle && !found.isEmpty());

    // What the run would do, in a sentence; while folders are searched, that.
    QString plan;
    if (busy) {
        plan = tr("Searching folders and reading headers...");
    } else if (idle && !run_view_ && count > 0 && found.isEmpty()) {
        QStringList parts;
        // The lights the run calibrates, as the button counts them: those kept under Skip are
        // counted as kept alone.
        const std::string mode = form_->parameters().choice("overwrite");
        const std::set<std::size_t> left_out(check_.left_out.begin(), check_.left_out.end());
        const std::set<std::size_t> kept =
            mode == "skip" ? std::set<std::size_t>(check_.existing.begin(), check_.existing.end())
                           : std::set<std::size_t>();
        int fitting = 0;
        int doubtful = 0;
        QStringList doubtful_groups;
        for (const calibration::LightGroup& group : check_.groups) {
            int calibrated = 0;
            for (const std::size_t light : group.lights) {
                calibrated += left_out.count(light) == 0 && kept.count(light) == 0 ? 1 : 0;
            }
            if (group.state == calibration::GroupState::doubtful) {
                doubtful += calibrated;
                if (calibrated > 0) {
                    doubtful_groups << group.title;
                }
            } else if (group.state == calibration::GroupState::fits) {
                fitting += calibrated;
            }
        }
        if (doubtful > 0) {
            parts << tr("Calibrates %n light(s): %1 with every master fitting; %2 with doubts "
                        "(%3).",
                        nullptr, to_calibrate)
                         .arg(fitting)
                         .arg(doubtful)
                         .arg(doubtful_groups.join(QStringLiteral("; ")));
        } else {
            parts << tr("Calibrates %n light(s), every master fitting.", nullptr, to_calibrate);
        }
        // Why lights are left out, each reason with its count.
        const auto untimed = static_cast<int>(check_.untimed.size());
        const auto outside = static_cast<int>(check_.outside.size());
        const int other_size = static_cast<int>(check_.left_out.size()) - untimed - outside;
        if (other_size > 0) {
            parts << tr("%n light(s) left out: of another size than the masters.", nullptr,
                        other_size);
        }
        if (untimed > 0) {
            parts << tr("%n light(s) left out: without an exposure time to scale the dark by.",
                        nullptr, untimed);
        }
        if (outside > 0) {
            parts << tr("%n light(s) left out: the overscan does not lie in them.", nullptr,
                        outside);
        }
        if (!check_.existing.empty()) {
            const auto existing = static_cast<int>(check_.existing.size());
            parts << (mode == "skip" ? tr("%n result(s) exist and are kept.", nullptr, existing)
                      : mode == "replace"
                          ? tr("%n result(s) exist and are replaced.", nullptr, existing)
                          : tr("%n result(s) exist: those lights fail, as "
                               "Existing results is set to Fail.",
                               nullptr, existing));
        }
        plan = parts.join(QLatin1Char(' '));
    }
    plan_label_->setText(plan);
    plan_label_->setVisible(!plan.isEmpty());

    for (QWidget* input : inputs_) {
        input->setEnabled(idle);
    }
    // Used only with a pedestal from a keyword; it keeps its text.
    keyword_field_->setEnabled(idle && keyword_used);
    keyword_label_->setEnabled(keyword_used);
    remove_button_->setEnabled(idle && !selected_rows().empty());
    clear_button_->setEnabled(idle && count > 0);
    // Before a run the headers' columns; during and after it the run's.
    using Column = calibration::LightsModel::Column;
    for (int column = Column::filter_column; column < Column::column_count; ++column) {
        const bool header_column = column <= Column::size_column;
        lights_view_->setColumnHidden(column, header_column == run_view_);
    }
    // The show filter counts what is worth reading.
    int with_remarks = 0;
    int failed = 0;
    for (std::size_t i = 0; i < model_->lights().size(); ++i) {
        with_remarks += model_->has_remarks(i) || model_->failed(i) ? 1 : 0;
        failed += model_->failed(i) ? 1 : 0;
    }
    show_box_->setItemText(1, tr("With remarks (%1)").arg(with_remarks));
    show_box_->setItemText(2, tr("Failed (%1)").arg(failed));
    const bool results = idle && run_view_ && !result_files().isEmpty();
    workspace_->setEnabled(idle);
    folder_field_->setEnabled(idle && workspace_->files());
    browse_button_->setEnabled(idle && workspace_->files());
    folder_label_->setVisible(!results);
    folder_field_->setVisible(!results);
    browse_button_->setVisible(!results);
    open_folder_button_->setVisible(results);
    add_results_button_->setVisible(results);
    // Without a light to calibrate the button says only what it does.
    run_button_->setText(to_calibrate > 0 ? tr("Calibrate %n Light(s)", nullptr, to_calibrate)
                                          : tr("Calibrate"));
    run_button_->setVisible(idle);
    run_button_->setEnabled(idle && !busy && found.isEmpty() && to_calibrate > 0);
    progress_->setVisible(running_);
    cancel_button_->setVisible(running_);
    copy_button_->setEnabled(report_.has_value());
}

QStringList CalibrationWindow::result_files() const {
    QStringList files;
    for (std::size_t i = 0; i < model_->lights().size(); ++i) {
        const QString output = model_->output_of(i);
        if (!output.isEmpty()) {
            files << output;
        }
    }
    return files;
}

void CalibrationWindow::store() const {
    if (store_ != nullptr) {
        calibration::store_setup(*store_, setup());
    }
}

bool CalibrationWindow::closing_ends_work() const {
    // Make Master is hidden once it was cancelled by closing it.
    return (running_ && cancel_ && !cancel_->load()) ||
           (master_dialog_ != nullptr && master_dialog_->running() && master_dialog_->isVisible());
}

void CalibrationWindow::end_work() {
    if (running_ && cancel_ && !cancel_->load()) {
        cancel_->store(true);
        log_.warning(tr("Calibration was cancelled: its window was closed."));
    }
    if (master_dialog_ != nullptr) {
        master_dialog_->close();
    }
}

void CalibrationWindow::closeEvent(QCloseEvent* event) {
    if (!may_close(*this, *this)) {
        event->ignore();
        return;
    }
    store();
    event->accept();
}

QString CalibrationWindow::report_text() const {
    return report_ ? calibration::report_text(*report_) : QString();
}

bool CalibrationWindow::run(QString group) {
    if (running_) {
        return false;
    }
    if (run_view_) {
        // A new run checks the lights again.
        leave_run_view();
    }
    // What the output folder holds now, which decides the count and the plan; the engine decides
    // for each result as it writes.
    list_output_folder_now();
    recheck();
    const std::set<std::size_t> left_out(check_.left_out.begin(), check_.left_out.end());
    std::set<std::size_t> in_group;
    for (const calibration::LightGroup& each : check_.groups) {
        if (each.key == group) {
            in_group.insert(each.lights.begin(), each.lights.end());
        }
    }
    std::set<std::size_t> chosen;
    for (std::size_t i = 0; i < model_->lights().size(); ++i) {
        if (left_out.count(i) == 0 && (group.isEmpty() || in_group.count(i) > 0)) {
            chosen.insert(i);
        }
    }
    // The problems of this run: what its lights would write, besides those of every run.
    const QStringList found = problems_of(&chosen);
    if (reads_pending_ > listings_pending_ || !found.isEmpty()) {
        show_message(found.isEmpty() ? tr("Wait until the headers have been read.")
                                     : found.join(QLatin1Char(' ')),
                     true);
        return false;
    }
    run_lights_.clear();
    std::vector<std::filesystem::path> inputs;
    std::map<std::size_t, QString> states;
    for (const std::size_t i : chosen) {
        run_lights_.push_back(i);
        inputs.push_back(to_path(model_->lights()[i].path));
        states[i] = tr("waiting");
    }
    if (inputs.empty()) {
        show_message(tr("No light to calibrate: every light is left out."), true);
        return false;
    }
    store();
    const ParameterSet parameters = form_->parameters();
    calibration::Setup current = setup();
    current.output_folder = run_folder();
    FrameIO io = workspace_->begin(inputs);
    run_names_ = {};
    QStringList taken;
    for (const Master each : {Master::bias, Master::dark, Master::flat, Master::flat_dark,
                              Master::defect_map}) {
        const MasterRow& row = *master_rows_.at(each);
        if (!row.image.chosen() || row.image.session() == nullptr) {
            continue;
        }
        const auto key = run_names_.add(io, *row.image.session());
        current.masters[each] = QString::fromStdU16String(key.u16string());
        taken << tr("Calibration takes the open image %1 as the %2, as it is now.")
                     .arg(row.image.name(), calibration::master_name(each));
    }
    CalibrationOptions options =
        calibration::engine_options(parameters, current.masters, current.keyword);
    options.io = std::move(io);
    CalibrationOutput output =
        calibration::engine_output(parameters, current.output_folder, current.suffix);
    // No result may replace a light of the list, also one left out of this run.
    {
        const std::set<std::size_t> running(run_lights_.begin(), run_lights_.end());
        for (std::size_t i = 0; i < model_->lights().size(); ++i) {
            if (running.count(i) == 0) {
                output.protected_files.push_back(to_path(model_->lights()[i].path));
            }
        }
    }

    running_ = true;
    run_time_.start();
    run_view_ = true;
    report_.reset();
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    finished_ = std::make_shared<Finished>();
    model_->set_states(states);
    masters_note_->hide();
    progress_->setValue(0);
    show_message(QString());
    update_state();
    const int count = static_cast<int>(inputs.size());
    log_.info(tr("Calibration started: %n light(s) into %1.", nullptr, count)
                  .arg(workspace_->destination(current.output_folder)));
    for (const QString& line : taken) {
        log_.info(line);
    }
    run_in_background<CalibrationReport>(
        pool_, this,
        [inputs = std::move(inputs), options, output, cancel = cancel_, finished = finished_](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.cancel = cancel.get();
            context.progress = progress;
            // Each light as it ends, for the list; on the run's threads.
            const auto done = [finished](std::size_t index, const CalibratedFrame& frame) {
                const std::lock_guard lock(finished->mutex);
                finished->frames.emplace_back(index, frame);
            };
            return calibrate_frames(inputs, options, output, context, done);
        },
        [this](Outcome<CalibrationReport> outcome) {
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                run_done(nullptr, failure->message, failure->kind == Failure::Kind::cancelled);
            } else {
                run_done(&std::get<CalibrationReport>(outcome), QString(), false);
            }
        },
        [this, count](double fraction) {
            if (!running_) {
                return;
            }
            drain_finished_frames();
            progress_->setValue(static_cast<int>(fraction * progress_steps));
            if (!cancel_->load()) {
                show_message(tr("Calibrating: %1 of %n light(s) done.", nullptr, count)
                                 .arg(static_cast<int>(fraction * count)));
            }
        });
    return true;
}

void CalibrationWindow::drain_finished_frames() {
    std::vector<std::pair<std::size_t, CalibratedFrame>> frames;
    {
        const std::lock_guard lock(finished_->mutex);
        frames.swap(finished_->frames);
    }
    for (const auto& [index, frame] : frames) {
        if (index < run_lights_.size()) {
            model_->set_outcome(run_lights_[index], frame);
        }
    }
}

void CalibrationWindow::cancel() {
    if (running_ && cancel_) {
        cancel_->store(true);
        show_message(tr("Cancelling: the run stops as soon as it can."));
    }
}

void CalibrationWindow::run_done(const CalibrationReport* given_report,
                                 const QString& given_failure, bool cancelled) {
    workspace_->finish(given_report != nullptr && !cancelled);
    running_ = false;
    // What the run says of an open image's file, it says of the image.
    const QString failure = run_names_.named(given_failure);
    std::optional<CalibrationReport> named_report;
    if (given_report != nullptr) {
        named_report = *given_report;
        {
            for (std::string& warning : named_report->warnings) {
                warning = run_names_.named(warning);
            }
            for (CalibratedFrame& frame : named_report->frames) {
                frame.error = run_names_.named(frame.error);
                for (std::string& warning : frame.calibration.warnings) {
                    warning = run_names_.named(warning);
                }
            }
        }
    }
    const CalibrationReport* report = named_report ? &*named_report : nullptr;
    progress_->setValue(progress_steps);
    drain_finished_frames();
    if (report == nullptr) {
        // The lights written stay as they ended; only the others are cancelled.
        const std::set<std::size_t> unfinished(run_lights_.begin(), run_lights_.end());
        model_->set_unfinished_state(cancelled ? tr("cancelled") : QString(), unfinished);
        model_->set_check(check_);
        const QString text =
            cancelled ? tr("Calibration was cancelled. Results finished before stay in the "
                           "output folder; none is left half written.")
                      : tr("Calibration could not run: %1")
                            .arg(calibration::message_text(failure.toStdString()));
        show_message(text, !cancelled);
        log_.warning(cancelled ? text : tr("Calibration could not run: %1").arg(failure));
        list_output_folder_again();
        update_state();
        emit run_finished();
        return;
    }
    report_ = *report;
    for (std::size_t i = 0; i < report->frames.size() && i < run_lights_.size(); ++i) {
        model_->set_outcome(run_lights_[i], report->frames[i]);
    }
    model_->set_check(check_);
    QStringList notes;
    for (const std::string& warning : report->warnings) {
        notes << calibration::message_text(warning);
        log_.warning(tr("Calibration: %1").arg(to_qstring(warning)));
    }
    masters_note_->setText(notes.join(QLatin1Char(' ')));
    masters_note_->setVisible(!notes.isEmpty());
    int warned = 0;
    for (const CalibratedFrame& frame : report->frames) {
        const QString name =
            QFileInfo(QString::fromStdU16String(frame.input.u16string())).fileName();
        if (frame.status == CalibratedFrame::Status::calibrated && calibration::warned_of(frame)) {
            ++warned;
        }
        if (!frame.error.empty()) {
            const QString line = QStringLiteral("%1: %2").arg(name, to_qstring(frame.error));
            if (frame.status == CalibratedFrame::Status::failed) {
                log_.error(line);
            } else {
                log_.warning(line);
            }
        }
        for (const std::string& warning : frame.calibration.warnings) {
            log_.warning(QStringLiteral("%1: %2").arg(name, to_qstring(warning)));
        }
        if (const QString limited = saved_samples_message(frame.limited); !limited.isEmpty()) {
            log_.warning(QStringLiteral("%1: %2").arg(name, limited));
        }
    }
    // What the run did, counted, the warnings among them; coloured as a problem where some
    // failed or have warnings.
    QStringList parts;
    parts << (warned > 0
                  ? tr("%1 calibrated (%2 with warnings)").arg(report->calibrated).arg(warned)
                  : tr("%1 calibrated").arg(report->calibrated));
    if (report->failed > 0) {
        parts << tr("%1 failed").arg(report->failed);
    }
    if (report->skipped > 0) {
        parts << tr("%1 skipped").arg(report->skipped);
    }
    std::size_t left_out = 0;
    for (const std::size_t light : check_.left_out) {
        if (std::find(run_lights_.begin(), run_lights_.end(), light) == run_lights_.end()) {
            ++left_out;
        }
    }
    if (left_out > 0) {
        parts << tr("%1 left out").arg(left_out);
    }
    if (report->kept > 0) {
        parts << tr("%1 kept from before").arg(report->kept);
    }
    // The whole run as the user waited for it, reading the masters included.
    const QString took =
        tr("It took %1 s.")
            .arg(QString::number(static_cast<double>(run_time_.elapsed()) / 1000.0, 'f', 1));
    QString text = tr("Calibration finished: %1.").arg(parts.join(QStringLiteral(", "))) +
                   QLatin1Char(' ') + took;
    if (report->calibrated > 0) {
        text += QLatin1Char(' ') + tr("Double-click a light to open its result.");
    }
    const bool problem = report->failed > 0 || warned > 0 || !report->warnings.empty();
    show_message(text, problem);
    const QString logged = tr("Calibration finished: %1 calibrated, %2 failed, %3 skipped, %4 "
                              "kept of %n light(s).",
                              nullptr, static_cast<int>(report->frames.size()))
                               .arg(report->calibrated)
                               .arg(report->failed)
                               .arg(report->skipped)
                               .arg(report->kept) +
                           QLatin1Char(' ') + took;
    if (problem) {
        log_.warning(logged);
    } else {
        log_.info(logged);
    }
    if (report->series) {
        log_.info(tr("Calibration: %1").arg(calibration::series_text(*report->series)));
    }
    list_output_folder_again();
    update_state();
    emit run_finished();
}

void CalibrationWindow::list_output_folder_again() {
    // Something wrote into the folder, or the names of the results changed: what exists there
    // now.
    list_output_folder(true);
}

void CalibrationWindow::list_output_folder_now() {
    // As a run starts: one listing of one folder on this thread, which a listing under way does
    // not replace.
    const QString folder = run_folder();
    listed_folder_ = folder;
    ++listing_;
    const QStringList names =
        folder.isEmpty() ? QStringList() : QDir(folder).entryList(QDir::Files);
    existing_ = QSet<QString>(names.begin(), names.end());
    watch_output_folder(folder);
}

void CalibrationWindow::watch_output_folder(const QString& folder) {
    // A folder that does not exist yet (or no longer): the nearest folder above it that does,
    // whose change says when it is made; the listing then watches the folder itself.
    QString target = folder.isEmpty() ? QString() : QDir::cleanPath(folder);
    while (!target.isEmpty() && !QFileInfo(target).isDir()) {
        const QString above = QFileInfo(target).absolutePath();
        target = above == target ? QString() : above;
    }
    const QStringList watched = watcher_->directories();
    if (watched.size() == 1 && watched.front() == target) {
        return;
    }
    if (!watched.isEmpty()) {
        watcher_->removePaths(watched);
    }
    if (!target.isEmpty()) {
        watcher_->addPath(target);
    }
}

void CalibrationWindow::changeEvent(QEvent* event) {
    // Back in the window: what the output folder holds now, which another program may have
    // changed.
    if (event->type() == QEvent::ActivationChange && isActiveWindow() && !running_) {
        list_output_folder_again();
    }
    QWidget::changeEvent(event);
}

} // namespace starbench::app
