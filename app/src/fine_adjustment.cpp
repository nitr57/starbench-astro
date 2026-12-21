// SPDX-License-Identifier: GPL-3.0-or-later

#include "fine_adjustment.h"

#include "file_io.h"
#include "form_layout.h"
#include "numbers.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QListView>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <variant>

namespace starbench::app {

namespace {

/// A positive amount in number_locale without an exponent and without trailing zeros: two
/// significant digits at least, more where they are not zeros.
QString amount_text(double value) {
    const int digits =
        value > 0.0 ? std::max(0, static_cast<int>(std::ceil(-std::log10(value))) + 2) : 0;
    QString text = number_locale().toString(value, 'f', std::min(digits, 12));
    if (text.contains(QLatin1Char('.'))) {
        while (text.endsWith(QLatin1Char('0'))) {
            text.chop(1);
        }
        if (text.endsWith(QLatin1Char('.'))) {
            text.chop(1);
        }
    }
    return text;
}

const RealParameter& real_kind(const ParameterDeclaration& parameter) {
    return std::get<RealParameter>(parameter.kind);
}

} // namespace

// --- SpringSlider -------------------------------------------------------------------------------

SpringSlider::SpringSlider(QWidget* parent) : QSlider(Qt::Horizontal, parent) {
    setRange(-half_range, half_range);
    setValue(0);
    // A click beside the handle does not move it; the handle is dragged.
    setPageStep(0);
    setTickPosition(QSlider::TicksBelow);
    setTickInterval(half_range);
}

void SpringSlider::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Down:
        emit nudged(-FineAdjustment::nudge);
        event->accept();
        return;
    case Qt::Key_Right:
    case Qt::Key_Up:
        emit nudged(FineAdjustment::nudge);
        event->accept();
        return;
    case Qt::Key_Home:
    case Qt::Key_End:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
        // The slider has no ends to go to.
        event->accept();
        return;
    default:
        QSlider::keyPressEvent(event);
    }
}

void SpringSlider::wheelEvent(QWheelEvent* event) {
    // The wheel scrolls what holds the slider, never the value.
    event->ignore();
}

// --- FineAdjustment -----------------------------------------------------------------------------

bool FineAdjustment::applicable(const ProcessDeclaration& declaration) {
    return std::any_of(declaration.parameters.begin(), declaration.parameters.end(),
                       [](const ParameterDeclaration& parameter) {
                           return std::holds_alternative<RealParameter>(parameter.kind);
                       });
}

FineAdjustment::FineAdjustment(const ProcessDeclaration& declaration, QWidget* parent)
    : QWidget(parent), declaration_(declaration) {
    setObjectName(QStringLiteral("fine_adjustment"));
    parameter_box_ = new QComboBox(this);
    parameter_box_->setObjectName(QStringLiteral("fine_adjustment_parameter"));
    for (const ParameterDeclaration& parameter : declaration_.parameters) {
        if (std::holds_alternative<RealParameter>(parameter.kind)) {
            parameters_.push_back(&parameter);
            parameter_box_->addItem(to_qstring(parameter.label), to_qstring(parameter.identifier));
        }
    }
    slider_ = new SpringSlider(this);
    slider_->setObjectName(QStringLiteral("fine_adjustment_slider"));
    slider_->setMinimumWidth(60);
    throw_box_ = new QComboBox(this);
    throw_box_->setObjectName(QStringLiteral("fine_adjustment_throw"));
    for (const double share : throws) {
        throw_box_->addItem(tr("±%1 %").arg(amount_text(100.0 * share)));
    }
    throw_box_->setCurrentIndex(static_cast<int>(default_throw));

    auto* row = new QHBoxLayout(this);
    form_layout::set_row(*row);
    row->addWidget(parameter_box_);
    row->addWidget(slider_, 1);
    row->addWidget(throw_box_);

    connect(parameter_box_, &QComboBox::currentIndexChanged, this, [this] {
        update_state();
        emit help_changed();
    });
    connect(throw_box_, &QComboBox::currentIndexChanged, this, [this] {
        update_state();
        emit help_changed();
    });
    connect(slider_, &QSlider::sliderPressed, this, [this] {
        const ParameterDeclaration* parameter = chosen();
        if (parameter != nullptr && values_) {
            start_ = values_->real(parameter->identifier);
        }
    });
    connect(slider_, &QSlider::valueChanged, this, &FineAdjustment::slider_changed);
    connect(slider_, &QSlider::sliderReleased, this, [this] {
        start_.reset();
        spring_back();
    });
    connect(slider_, &SpringSlider::nudged, this, [this](double fraction) {
        const ParameterDeclaration* parameter = chosen();
        if (parameter != nullptr && values_ && !start_ && slider_->isEnabled()) {
            report(values_->real(parameter->identifier), fraction);
        }
    });
    update_state();
}

const ParameterDeclaration* FineAdjustment::chosen() const {
    const int index = parameter_box_->currentIndex();
    if (index < 0 || static_cast<std::size_t>(index) >= parameters_.size()) {
        return nullptr;
    }
    return parameters_[static_cast<std::size_t>(index)];
}

std::string FineAdjustment::parameter() const {
    const ParameterDeclaration* parameter = chosen();
    return parameter == nullptr ? std::string() : parameter->identifier;
}

void FineAdjustment::set_parameter(std::string_view identifier) {
    const std::string name(identifier);
    if (offered_ && !offered_(name)) {
        return;
    }
    const int index = parameter_box_->findData(to_qstring(name));
    if (index >= 0) {
        parameter_box_->setCurrentIndex(index);
    }
}

void FineAdjustment::set_offered(std::function<bool(const std::string&)> offered,
                                 const std::function<QString(const ParameterDeclaration&)>& label) {
    offered_ = std::move(offered);
    for (std::size_t i = 0; i < parameters_.size(); ++i) {
        parameter_box_->setItemText(static_cast<int>(i), label(*parameters_[i]));
    }
    update_offered();
}

void FineAdjustment::update_offered() { update_state(); }

std::size_t FineAdjustment::throw_index() const {
    return static_cast<std::size_t>(std::max(0, throw_box_->currentIndex()));
}

void FineAdjustment::set_throw_index(std::size_t index) {
    if (index < throws.size()) {
        throw_box_->setCurrentIndex(static_cast<int>(index));
    }
}

double FineAdjustment::amount(const ParameterDeclaration& parameter, std::size_t index) const {
    const RealParameter& kind = real_kind(parameter);
    return throws[std::min(index, throws.size() - 1)] * (kind.maximum - kind.minimum);
}

double FineAdjustment::throw_amount() const {
    const ParameterDeclaration* parameter = chosen();
    return parameter == nullptr ? 0.0 : amount(*parameter, throw_index());
}

void FineAdjustment::show_parameters(const ParameterSet& parameters) {
    values_ = parameters;
    update_state();
}

void FineAdjustment::update_state() {
    // Parameters that the values do not use cannot be chosen.
    // Those not offered are neither listed nor chosen.
    auto* model = qobject_cast<QStandardItemModel*>(parameter_box_->model());
    auto* list = qobject_cast<QListView*>(parameter_box_->view());
    for (std::size_t i = 0; i < parameters_.size(); ++i) {
        const bool offered = !offered_ || offered_(parameters_[i]->identifier);
        const bool used = !values_ || parameter_used(*parameters_[i], *values_);
        if (model != nullptr) {
            if (QStandardItem* item = model->item(static_cast<int>(i))) {
                item->setEnabled(used && offered);
            }
        }
        if (list != nullptr) {
            list->setRowHidden(static_cast<int>(i), !offered);
        }
    }
    const ParameterDeclaration* parameter = chosen();
    const bool used = parameter != nullptr && (!values_ || parameter_used(*parameter, *values_));
    slider_->setEnabled(used);
    if (!used && start_) {
        start_.reset();
        spring_back();
    }
    if (parameter != nullptr) {
        const QString slider_text = slider_help(*parameter, throw_index());
        slider_->setToolTip(slider_text);
        throw_box_->setToolTip(throw_help(*parameter, throw_index()));
    }
}

void FineAdjustment::slider_changed(int position) {
    if (springing_) {
        return;
    }
    const ParameterDeclaration* parameter = chosen();
    if (parameter == nullptr || !values_) {
        spring_back();
        return;
    }
    const double fraction = static_cast<double>(position) / SpringSlider::half_range;
    if (slider_->isSliderDown()) {
        if (!start_) {
            start_ = values_->real(parameter->identifier);
        }
        report(*start_, fraction);
        return;
    }
    // Moved without a drag (not by the user's hand): one change from the current value.
    report(values_->real(parameter->identifier), fraction);
    spring_back();
}

void FineAdjustment::report(double start, double fraction) {
    const ParameterDeclaration* parameter = chosen();
    if (parameter == nullptr) {
        return;
    }
    const RealParameter& kind = real_kind(*parameter);
    const double scale = std::pow(10.0, std::clamp(std::max(kind.decimals, least_decimals), 0, 12));
    double value = std::clamp(start + fraction * amount(*parameter, throw_index()), kind.minimum,
                              kind.maximum);
    value = std::clamp(std::round(value * scale) / scale, kind.minimum, kind.maximum);
    emit adjusted(parameter->identifier, value);
}

void FineAdjustment::spring_back() {
    springing_ = true;
    slider_->setValue(0);
    springing_ = false;
}

QString FineAdjustment::slider_help(const ParameterDeclaration& parameter,
                                    std::size_t index) const {
    const QString reach = amount_text(amount(parameter, index));
    return tr("Fine adjustment: drag the slider away from its centre to change %1 from where it "
              "was by up to ±%2 at either end; it springs back when you let go. Left and Right "
              "change it by ±%3.")
        .arg(to_qstring(parameter.label), reach, amount_text(nudge * amount(parameter, index)));
}

QString FineAdjustment::throw_help(const ParameterDeclaration& parameter, std::size_t index) const {
    const RealParameter& kind = real_kind(parameter);
    return tr("Reach of the fine adjustment: how far a full throw of the slider changes the "
              "setting, a share of its range from %1 to %2; for %3 now ±%4.")
        .arg(to_qstring(parameter_value_text(parameter, kind.minimum)),
             to_qstring(parameter_value_text(parameter, kind.maximum)), to_qstring(parameter.label),
             amount_text(amount(parameter, index)));
}

std::vector<std::pair<QWidget*, QString>> FineAdjustment::help_texts() const {
    std::vector<std::pair<QWidget*, QString>> texts{
        {parameter_box_, tr("Fine adjustment: the setting that the slider beside it changes in "
                            "small steps.")}};
    if (const ParameterDeclaration* parameter = chosen()) {
        texts.emplace_back(slider_, slider_help(*parameter, throw_index()));
        texts.emplace_back(throw_box_, throw_help(*parameter, throw_index()));
    }
    return texts;
}

} // namespace starbench::app
