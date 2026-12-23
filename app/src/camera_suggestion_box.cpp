// SPDX-License-Identifier: GPL-3.0-or-later

// What the target's header suggests for the camera (camera_suggestion_box.h).

#include "camera_suggestion_box.h"

#include "file_io.h"
#include "form_layout.h"
#include "image_session.h"
#include "parameter_form.h"
#include "style.h"

#include <starbench/document.h>
#include <starbench/process.h>

#include <QHBoxLayout>
#include <QPushButton>

#include <algorithm>
#include <string>
#include <variant>
#include <vector>

namespace starbench::app {

namespace {

QString text_of(const std::string& text) { return to_qstring(text); }

QString joined(const std::vector<std::string>& items) {
    QStringList list;
    for (const std::string& item : items) {
        list << text_of(item);
    }
    return list.join(QStringLiteral(", "));
}

/// Where a finding comes from, as the line names it: the keywords, and for a single one its
/// value.
QString source_of(const CameraSuggestion& finding) {
    QStringList keywords;
    for (const std::string& keyword : finding.keywords) {
        keywords << text_of(keyword);
    }
    QString source = keywords.join(QStringLiteral(", "));
    if (finding.keywords.size() == 1 && !finding.header_text.empty()) {
        source += QLatin1Char(' ') + text_of(finding.header_text);
    }
    return source;
}

/// The value of a setting of the finding, if it names one.
const ParameterValue* setting(const CameraSuggestion& finding, std::string_view identifier) {
    for (const auto& [name, value] : finding.settings) {
        if (name == identifier) {
            return &value;
        }
    }
    return nullptr;
}

bool says_colour(const CameraSuggestion& finding) {
    const ParameterValue* camera = setting(finding, "camera");
    const auto* option = camera != nullptr ? std::get_if<std::string>(camera) : nullptr;
    return option != nullptr && *option == "colour";
}

QString kind_line(const CameraSuggestion& finding) {
    switch (finding.status) {
    case SuggestionStatus::suggested:
        return says_colour(finding)
                   ? CameraSuggestionBox::tr("From the header: colour camera (%1).")
                         .arg(source_of(finding))
                   : CameraSuggestionBox::tr("From the header: mono camera (%1).")
                         .arg(source_of(finding));
    case SuggestionStatus::ambiguous:
        return CameraSuggestionBox::tr("The header disagrees on the kind of camera: %1.")
            .arg(joined(finding.candidates));
    case SuggestionStatus::unknown:
    case SuggestionStatus::unusable:
        break;
    }
    return {};
}

QString sensor_line(const CameraSuggestion& finding) {
    const QString camera = text_of(finding.header_text);
    switch (finding.status) {
    case SuggestionStatus::suggested:
        return CameraSuggestionBox::tr("From the header: sensor %1 (camera %2).")
            .arg(text_of(finding.suggestion), text_of(finding.matched_camera));
    case SuggestionStatus::ambiguous:
        return CameraSuggestionBox::tr("The header names the camera %1, which fits more than one "
                                       "answer: %2.")
            .arg(camera, joined(finding.candidates));
    case SuggestionStatus::unknown:
        if (finding.header_text.empty()) {
            return CameraSuggestionBox::tr("The header names no camera.");
        }
        if (!finding.matched_camera.empty()) {
            return CameraSuggestionBox::tr("The header names the camera %1, whose sensor the "
                                           "collections of curves do not have.")
                .arg(text_of(finding.matched_camera));
        }
        return CameraSuggestionBox::tr("The header names the camera %1, which the camera table "
                                       "and the collections do not know.")
            .arg(camera);
    case SuggestionStatus::unusable:
        break;
    }
    return {};
}

QString front_filter_line(const CameraSuggestion& finding) {
    const QString filter = text_of(finding.header_text);
    switch (finding.status) {
    case SuggestionStatus::suggested:
        return finding.suggestion == "none"
                   ? CameraSuggestionBox::tr("From the header: no filter in front (FILTER %1).")
                         .arg(filter)
                   : CameraSuggestionBox::tr("From the header: filter in front %1 (FILTER %2).")
                         .arg(text_of(finding.suggestion), filter);
    case SuggestionStatus::ambiguous:
        return CameraSuggestionBox::tr("The header names the filter %1, which fits several "
                                       "filters: %2.")
            .arg(filter, joined(finding.candidates));
    case SuggestionStatus::unknown:
    case SuggestionStatus::unusable:
        return CameraSuggestionBox::tr("The header names the filter %1, which the collections do "
                                       "not know as a filter in front of the camera.")
            .arg(filter);
    }
    return {};
}

QString channel_filters_line(const CameraSuggestion& finding) {
    const QString filters = text_of(finding.header_text);
    switch (finding.status) {
    case SuggestionStatus::suggested: {
        const ParameterValue* kind = setting(finding, "filters");
        const auto* option = kind != nullptr ? std::get_if<std::string>(kind) : nullptr;
        return option != nullptr && *option == "narrowband"
                   ? CameraSuggestionBox::tr("From the header: narrowband lines %1 (widths not "
                                             "recorded).")
                         .arg(text_of(finding.suggestion))
                   : CameraSuggestionBox::tr("From the header: filters %1.")
                         .arg(text_of(finding.suggestion));
    }
    case SuggestionStatus::ambiguous:
    case SuggestionStatus::unknown:
        return CameraSuggestionBox::tr("The header names the channels' filters %1, which do not "
                                       "name one filter each: choose them.")
            .arg(filters);
    case SuggestionStatus::unusable:
        if (finding.keywords.size() == 1) {
            return CameraSuggestionBox::tr("The header names one filter, %1, for three channels: "
                                           "the channels' filters are not recorded.")
                .arg(filters);
        }
        return CameraSuggestionBox::tr("The header names the channels' filters %1, which cannot "
                                       "be described together here.")
            .arg(filters);
    }
    return {};
}

} // namespace

QStringList camera_suggestion_lines(const CameraSuggestions& suggestions) {
    // What is suggested first, the sensor (which names the camera) before the rest, so that the
    // line in sight says the most.
    std::vector<const CameraSuggestion*> order;
    for (const CameraSuggestion& finding : suggestions.findings) {
        order.push_back(&finding);
    }
    const auto rank = [](const CameraSuggestion* finding) {
        if (finding->status != SuggestionStatus::suggested) {
            return 2;
        }
        return finding->topic == SuggestionTopic::sensor ? 0 : 1;
    };
    std::stable_sort(order.begin(), order.end(),
                     [&](const auto* a, const auto* b) { return rank(a) < rank(b); });
    QStringList lines;
    bool problems_said = false;
    const auto say_problems = [&] {
        for (const std::string& problem : suggestions.table_problems) {
            lines
                << CameraSuggestionBox::tr("A camera table was left out: %1").arg(text_of(problem));
        }
        problems_said = true;
    };
    for (const CameraSuggestion* found : order) {
        const CameraSuggestion& finding = *found;
        if (rank(found) == 2 && !problems_said) {
            say_problems();
        }
        QString line;
        switch (finding.topic) {
        case SuggestionTopic::camera_kind:
            line = kind_line(finding);
            break;
        case SuggestionTopic::sensor:
            line = sensor_line(finding);
            break;
        case SuggestionTopic::front_filter:
            line = front_filter_line(finding);
            break;
        case SuggestionTopic::channel_filters:
            line = channel_filters_line(finding);
            break;
        }
        if (!line.isEmpty()) {
            lines << line;
        }
    }
    if (!problems_said) {
        say_problems();
    }
    return lines;
}

CameraSuggestionBox::CameraSuggestionBox(ParameterForm& form, QWidget* parent)
    : QWidget(parent), form_(form) {
    setObjectName(QStringLiteral("camera_suggestions"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    form_layout::set_row(*row);
    // The lines keep the room of one, so that nothing moves when the target changes and the
    // window still fits a small screen: the first line is in sight, with an ellipsis where more
    // follow, and all of them are in the tooltip (SteadyText).
    lines_ = new SteadyText(this);
    lines_->setObjectName(QStringLiteral("camera_suggestion_lines"));
    lines_->setTextFormat(Qt::PlainText);
    lines_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lines_->set_least_lines(1);
    lines_->set_most_lines(1);
    QPalette colours = lines_->palette();
    colours.setColor(QPalette::WindowText, secondary_text_colour());
    lines_->setPalette(colours);
    row->addWidget(lines_, 1);
    take_ = new QPushButton(tr("Take Suggestions"), this);
    take_->setObjectName(QStringLiteral("take_camera_suggestions"));
    connect(take_, &QPushButton::clicked, this, [this] { take_suggestions(); });
    row->addWidget(take_, 0, Qt::AlignTop);

    connect(&form_, &ParameterForm::changed, this, [this] {
        if (!taking_) {
            // The user, an icon, a step of the history or Reset set the form.
            form_set_ = true;
        }
        update_button();
    });
    connect(&form_, &ParameterForm::parameters_set, this, [this] {
        if (!taking_) {
            form_set_ = true;
        }
    });
    update(false);
}

void CameraSuggestionBox::set_target(ImageSession* target) {
    if (target == target_) {
        return;
    }
    disconnect(history_connection_);
    target_ = target;
    if (target != nullptr) {
        history_connection_ =
            connect(target, &ImageSession::history_changed, this, [this] { update(false); });
    }
    update(true);
}

void CameraSuggestionBox::update(bool take_certain) {
    if (target_ == nullptr) {
        suggestions_ = {};
        lines_->setText(QString());
        update_button();
        return;
    }
    const Document& document = target_->document();
    suggestions_ = suggest_camera(document.metadata(), document.channels());
    lines_->setText(camera_suggestion_lines(suggestions_).join(QLatin1Char('\n')));
    if (take_certain && !form_set_) {
        if (!untouched_) {
            untouched_ = form_.parameters();
        }
        ParameterSet parameters = *untouched_;
        static_cast<void>(take_into(parameters, true));
        if (!(parameters == form_.parameters())) {
            taking_ = true;
            form_.set_parameters(parameters);
            taking_ = false;
        }
    }
    update_button();
}

QString CameraSuggestionBox::take_into(ParameterSet& parameters, bool certain_only) const {
    ParameterSet taken = parameters;
    take_camera_suggestions(taken, suggestions_, certain_only);
    const Process* process = find_process(parameters.declaration().identifier);
    if (target_ != nullptr && process != nullptr) {
        const Document& document = target_->document();
        const ImageSize size{document.width(), document.height(), document.channels()};
        if (const auto refusal = process->check_for(taken, size);
            refusal && !process->check_for(parameters, size)) {
            return text_of(*refusal);
        }
    }
    parameters = std::move(taken);
    return {};
}

void CameraSuggestionBox::update_button() {
    ParameterSet parameters = form_.parameters();
    const ParameterSet before = parameters;
    const QString refusal = take_into(parameters, false);
    const bool changes = !(parameters == before);
    take_->setEnabled(changes);
    QStringList settings;
    if (changes) {
        for (const ParameterDeclaration& parameter : before.declaration().parameters) {
            if (!(parameters.value(parameter.identifier) == before.value(parameter.identifier))) {
                settings << text_of(parameter.label);
            }
        }
    }
    take_->setToolTip(
        changes ? tr("Sets what the header suggests: %1.").arg(settings.join(QStringLiteral(", ")))
        : !refusal.isEmpty()
            ? tr("Nothing to take: the process would refuse this image with what the header "
                 "suggests. %1")
                  .arg(refusal)
            : tr("Nothing to take: the header suggests no setting that the "
                 "form does not have already."));
}

bool CameraSuggestionBox::take_suggestions() {
    ParameterSet parameters = form_.parameters();
    const ParameterSet before = parameters;
    static_cast<void>(take_into(parameters, false));
    if (parameters == before) {
        return false;
    }
    form_.set_parameters(parameters);
    return true;
}

} // namespace starbench::app
