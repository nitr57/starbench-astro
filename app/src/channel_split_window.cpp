// SPDX-License-Identifier: GPL-3.0-or-later
#include "channel_split_window.h"

#include "channel_dialog.h"
#include "file_io.h"
#include "form_layout.h"
#include "steady_text.h"
#include "style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace starbench::app {

namespace {

QString not_colour_text() {
    return ChannelSplitWindow::tr(
        "The active image is not a colour image: there is nothing to split.");
}

} // namespace

ChannelSplitWindow::ChannelSplitWindow(std::function<void(const ChannelSplitRequest&)> split,
                                       QWidget* parent)
    : QWidget(parent), split_(std::move(split)) {
    setObjectName(QStringLiteral("channel_split_window"));
    setWindowTitle(tr("Split Channels"));

    auto* outer = new QVBoxLayout(this);
    form_layout::set_window_margins(*outer);
    outer->setSpacing(form_layout::row_spacing);

    auto* grid = new QGridLayout;
    form_layout::set_grid(*grid);
    auto* space_label = new QLabel(tr("Colour space"), this);
    space_box_ = new QComboBox(this);
    space_box_->setObjectName(QStringLiteral("split_space"));
    for (const ColourSpaceInfo& info : colour_spaces()) {
        space_box_->addItem(colour_space_label(info.space), static_cast<int>(info.space));
    }
    space_box_->setToolTip(tr("The colour space whose three components become images. Each "
                              "component is an image from 0 to 1, as Combine Channels takes "
                              "it in the same space."));
    space_label->setBuddy(space_box_);
    grid->addWidget(space_label, 0, 0);
    grid->addWidget(space_box_, 0, 1);
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        boxes_[c] = new QCheckBox(this);
        boxes_[c]->setObjectName(QStringLiteral("split_component_%1").arg(c));
        boxes_[c]->setChecked(true);
        boxes_[c]->setToolTip(tr("Whether this component becomes an image."));
        names_[c] = new QLineEdit(this);
        names_[c]->setObjectName(QStringLiteral("split_name_%1").arg(c));
        names_[c]->setToolTip(tr("The name of the new image; left empty, the name shown."));
        names_[c]->setMinimumWidth(names_[c]->fontMetrics().averageCharWidth() * 28);
        const int row = static_cast<int>(c) + 1;
        grid->addWidget(boxes_[c], row, 0);
        grid->addWidget(names_[c], row, 1);
        connect(boxes_[c], &QCheckBox::toggled, this, [this] { update_rows(); });
    }
    grid->setColumnStretch(1, 1);
    outer->addLayout(grid);

    // Room for the longest of its texts, so that the window keeps its size.
    message_ = new SteadyText(this);
    message_->setObjectName(QStringLiteral("split_message"));
    message_->setTextFormat(Qt::PlainText);
    message_->set_possible_texts({not_colour_text(), tr("No component is chosen."),
                                  tr("Splits %1.").arg(QString(24, QLatin1Char('x')))});
    QPalette colours = message_->palette();
    colours.setColor(QPalette::WindowText, secondary_text_colour());
    message_->setPalette(colours);
    outer->addWidget(message_);
    outer->addStretch(1);

    auto* buttons = new QHBoxLayout;
    form_layout::set_row(*buttons);
    buttons->addStretch(1);
    split_button_ = new QPushButton(tr("Split"), this);
    split_button_->setObjectName(QStringLiteral("split_button"));
    set_button_look(*split_button_, ButtonLook::primary);
    buttons->addWidget(split_button_);
    outer->addLayout(buttons);

    connect(space_box_, &QComboBox::currentIndexChanged, this, [this] { update_rows(); });
    connect(split_button_, &QPushButton::clicked, this, [this] { this->split(); });
    update_rows();
}

void ChannelSplitWindow::set_source(const QString& name) {
    if (name != source_) {
        source_ = name;
        update_rows();
    }
}

void ChannelSplitWindow::choose_space(ColourSpace space) {
    space_box_->setCurrentIndex(space_box_->findData(static_cast<int>(space)));
}

ColourSpace ChannelSplitWindow::space() const {
    return static_cast<ColourSpace>(space_box_->currentData().toInt());
}

void ChannelSplitWindow::set_wanted(std::size_t component, bool wanted) {
    boxes_.at(component)->setChecked(wanted);
}

void ChannelSplitWindow::set_name(std::size_t component, const QString& name) {
    names_.at(component)->setText(name);
}

ChannelSplitRequest ChannelSplitWindow::request() const {
    ChannelSplitRequest request;
    request.space = space();
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        request.wanted[c] = boxes_[c]->isChecked();
        request.names[c] = names_[c]->text().trimmed();
    }
    return request;
}

QString ChannelSplitWindow::default_name(std::size_t component) const {
    const std::string_view suffix = colour_space_info(space()).components.at(component).suffix;
    return QStringLiteral("%1_%2").arg(
        name_without_extension(source_),
        QString::fromUtf8(suffix.data(), static_cast<qsizetype>(suffix.size())));
}

bool ChannelSplitWindow::can_split() const {
    return !source_.isEmpty() && std::any_of(boxes_.begin(), boxes_.end(),
                                             [](const QCheckBox* box) { return box->isChecked(); });
}

QString ChannelSplitWindow::message() const { return message_->text(); }

bool ChannelSplitWindow::split() {
    if (!can_split()) {
        return false;
    }
    split_(request());
    return true;
}

void ChannelSplitWindow::update_rows() {
    const ColourSpace chosen = space();
    for (std::size_t c = 0; c < colour_channel_count; ++c) {
        boxes_[c]->setText(colour_component_label(chosen, c));
        names_[c]->setEnabled(boxes_[c]->isChecked());
        names_[c]->setPlaceholderText(source_.isEmpty() ? QString() : default_name(c));
    }
    if (source_.isEmpty()) {
        message_->setText(not_colour_text());
    } else if (!can_split()) {
        message_->setText(tr("No component is chosen."));
    } else {
        message_->setText(tr("Splits %1.").arg(source_));
    }
    split_button_->setEnabled(can_split());
}

} // namespace starbench::app
