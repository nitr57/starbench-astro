// SPDX-License-Identifier: GPL-3.0-or-later

#include "scoped_parameter_form.h"

#include "file_io.h"
#include "parameter_form.h"
#include "pipeline_texts.h"
#include "spacing.h"
#include "style.h"

#include <QEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>

namespace starbench::app {

namespace pre = ::starbench::preprocessing;

namespace {

/// The room at the left of each label in which its mark is drawn.
constexpr int mark_room = spacing::step_3;
/// The size of the mark itself.
constexpr int mark_size = spacing::step_2;

/// The mark of an own setting: a small filled diamond in the text colour (the colour of a
/// disabled text while its row is disabled), so that the mark is told by its form; the accent
/// marks only the active tool, the selection, previews, the focus and the primary button
/// (docs/developer/ui-principles.md, "Look").
class OwnMark : public QWidget {
  public:
    explicit OwnMark(QWidget* parent) : QWidget(parent) {
        setFixedSize(mark_size, mark_size);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
    }

  protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal half = mark_size / 2.0;
        QPainterPath diamond;
        diamond.moveTo(half, 0.5);
        diamond.lineTo(mark_size - 0.5, half);
        diamond.lineTo(half, mark_size - 0.5);
        diamond.lineTo(0.5, half);
        diamond.closeSubpath();
        painter.fillPath(diamond, isEnabled() ? text_colour() : disabled_text_colour());
    }
};

/// Copies the values of one set into a set of another declaration with the same identifiers;
/// values the target refuses stay as they are. Returns how many it took.
int copy_values(const ParameterSet& from, ParameterSet& to) {
    int taken = 0;
    for (const ParameterDeclaration& parameter : to.declaration().parameters) {
        const bool there =
            std::any_of(from.declaration().parameters.begin(), from.declaration().parameters.end(),
                        [&](const ParameterDeclaration& each) {
                            return each.identifier == parameter.identifier;
                        });
        if (!there) {
            continue;
        }
        try {
            to.set_from_text(parameter.identifier, from.to_text(parameter.identifier));
            ++taken;
        } catch (const std::exception&) {
            // The value stays.
        }
    }
    return taken;
}

/// A value as the user reads it: the label of a choice's option, else the text.
QString shown_value(const ParameterDeclaration& parameter, const std::string& text) {
    if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
        for (const ChoiceOption& option : choice->options) {
            if (option.identifier == text) {
                return to_qstring(option.label);
            }
        }
    }
    if (std::holds_alternative<BooleanParameter>(parameter.kind)) {
        return text == "true" ? ScopedParameterForm::tr("on") : ScopedParameterForm::tr("off");
    }
    return to_qstring(text);
}

} // namespace

ScopedParameterForm::ScopedParameterForm(pre::ProcessId process, QWidget* parent)
    : QWidget(parent), process_(process) {
    form_ = new ParameterForm(pipeline::declaration(process), this);
    form_->setObjectName(QStringLiteral("settings"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(form_);
    settings_.emplace(process);

    for (const ParameterDeclaration& parameter : form_->declaration().parameters) {
        auto* label =
            form_->findChild<QLabel*>(to_qstring(parameter.identifier) + QStringLiteral("_label"));
        if (label == nullptr) {
            continue;
        }
        QMargins margins = label->contentsMargins();
        margins.setLeft(margins.left() + mark_room);
        label->setContentsMargins(margins);
        auto* mark = new OwnMark(label);
        mark->setObjectName(to_qstring(parameter.identifier) + QStringLiteral("_own"));
        marks_[parameter.identifier] = mark;
        label->installEventFilter(this);
        label->setContextMenuPolicy(Qt::CustomContextMenu);
        const std::string identifier = parameter.identifier;
        connect(label, &QWidget::customContextMenuRequested, this,
                [this, label, identifier](const QPoint& point) {
                    QMenu menu(this);
                    QAction* as_all = menu.addAction(tr("As for All"));
                    const std::vector<std::string> own = own_parameters();
                    as_all->setEnabled(std::find(own.begin(), own.end(), identifier) != own.end());
                    if (menu.exec(label->mapToGlobal(point)) == as_all) {
                        as_for_all(identifier);
                    }
                });
    }
    connect(form_, &ParameterForm::changed, this, &ScopedParameterForm::form_changed);
    connect(form_, &ParameterForm::help_requested, this, &ScopedParameterForm::help_requested);
    refresh();
}

pre::Scope ScopedParameterForm::scope() const {
    return scopes_.empty() ? pre::Scope{} : scopes_.back();
}

void ScopedParameterForm::show_settings(const pre::ProcessSettings& settings,
                                        const std::vector<pre::Scope>& scopes) {
    settings_.emplace(settings);
    scopes_.clear();
    for (const pre::Scope& scope : scopes) {
        if (scope.kind != pre::ScopeKind::all) {
            scopes_.push_back(scope);
        }
    }
    refresh();
}

std::vector<std::string> ScopedParameterForm::own_parameters() const {
    std::vector<std::string> own;
    if (scopes_.empty()) {
        return own;
    }
    if (const pre::OwnSettings* found = settings_->find_own(scope())) {
        for (const auto& [parameter, value] : found->values) {
            own.push_back(parameter);
        }
    }
    return own;
}

ParameterSet ScopedParameterForm::wider_values() const {
    std::vector<pre::Scope> wider = scopes_;
    if (!wider.empty()) {
        wider.pop_back();
    }
    try {
        return pre::effective(*settings_, wider);
    } catch (const std::exception&) {
        return settings_->all;
    }
}

ParameterSet ScopedParameterForm::values() const {
    ParameterSet shown(form_->declaration());
    try {
        copy_values(pre::effective(*settings_, scopes_), shown);
    } catch (const std::exception&) {
        copy_values(settings_->all, shown);
    }
    return shown;
}

void ScopedParameterForm::refresh() {
    showing_ = true;
    form_->set_parameters(values());
    showing_ = false;
    update_marks();
}

void ScopedParameterForm::update_marks() {
    const std::vector<std::string> own = own_parameters();
    const ParameterSet wider = wider_values();
    for (const ParameterDeclaration& parameter : form_->declaration().parameters) {
        const auto found = marks_.find(parameter.identifier);
        if (found == marks_.end()) {
            continue;
        }
        const bool is_own = std::find(own.begin(), own.end(), parameter.identifier) != own.end();
        found->second->setVisible(is_own);
        auto* label = qobject_cast<QLabel*>(found->second->parentWidget());
        if (label == nullptr) {
            continue;
        }
        QString tip;
        if (is_own) {
            QString wider_text;
            try {
                wider_text = shown_value(parameter, wider.to_text(parameter.identifier));
            } catch (const std::exception&) {
                wider_text.clear();
            }
            tip = scopes_.size() > 1
                      ? tr("An own setting; the wider settings give %1.").arg(wider_text)
                      : tr("An own setting; for all: %1.").arg(wider_text);
        }
        label->setToolTip(tip);
    }
}

void ScopedParameterForm::form_changed() {
    if (showing_ || form_->setting_all()) {
        return;
    }
    const ParameterSet now = form_->parameters();
    if (scopes_.empty()) {
        copy_values(now, settings_->all);
    } else {
        const ParameterSet wider = wider_values();
        pre::OwnSettings& own = settings_->own_settings(scope());
        for (const ParameterDeclaration& parameter : form_->declaration().parameters) {
            const std::string value = now.to_text(parameter.identifier);
            std::string given;
            try {
                given = wider.to_text(parameter.identifier);
            } catch (const std::exception&) {
                continue;
            }
            if (value != given) {
                own.values[parameter.identifier] = value;
            } else {
                own.values.erase(parameter.identifier);
            }
        }
        if (own.values.empty() && !own.on) {
            const pre::Scope gone = scope();
            std::erase_if(settings_->own,
                          [&](const pre::OwnSettings& each) { return each.scope == gone; });
        }
    }
    update_marks();
    emit edited();
}

void ScopedParameterForm::as_for_all(const std::string& parameter) {
    if (scopes_.empty()) {
        return;
    }
    const pre::Scope shown = scope();
    for (pre::OwnSettings& own : settings_->own) {
        if (own.scope == shown) {
            own.values.erase(parameter);
        }
    }
    std::erase_if(settings_->own, [&](const pre::OwnSettings& each) {
        return each.scope == shown && each.values.empty() && !each.on;
    });
    refresh();
    emit edited();
}

void ScopedParameterForm::all_as_for_all() {
    if (scopes_.empty()) {
        return;
    }
    const pre::Scope shown = scope();
    for (pre::OwnSettings& own : settings_->own) {
        if (own.scope == shown) {
            own.values.clear();
        }
    }
    std::erase_if(settings_->own, [&](const pre::OwnSettings& each) {
        return each.scope == shown && each.values.empty() && !each.on;
    });
    refresh();
    emit edited();
}

int ScopedParameterForm::take_values(const ParameterSet& values_given) {
    ParameterSet shown = values();
    const int taken = copy_values(values_given, shown);
    showing_ = true;
    form_->set_parameters(shown);
    showing_ = false;
    // As though the user had set them.
    const ParameterSet now = form_->parameters();
    if (scopes_.empty()) {
        copy_values(now, settings_->all);
        update_marks();
        emit edited();
        return taken;
    }
    const ParameterSet wider = wider_values();
    pre::OwnSettings& own = settings_->own_settings(scope());
    for (const ParameterDeclaration& parameter : form_->declaration().parameters) {
        const std::string value = now.to_text(parameter.identifier);
        if (value != wider.to_text(parameter.identifier)) {
            own.values[parameter.identifier] = value;
        } else {
            own.values.erase(parameter.identifier);
        }
    }
    update_marks();
    emit edited();
    return taken;
}

QLabel* ScopedParameterForm::label_of(const std::string& parameter) const {
    return form_->findChild<QLabel*>(to_qstring(parameter) + QStringLiteral("_label"));
}

bool ScopedParameterForm::marked(const std::string& parameter) const {
    const auto found = marks_.find(parameter);
    return found != marks_.end() && !found->second->isHidden();
}

bool ScopedParameterForm::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
        if (auto* label = qobject_cast<QLabel*>(watched)) {
            for (QWidget* mark : label->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
                if (dynamic_cast<OwnMark*>(mark) != nullptr) {
                    const int left = label->contentsMargins().left() - mark_room;
                    mark->move(std::max(0, left), (label->height() - mark_size) / 2);
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace starbench::app
