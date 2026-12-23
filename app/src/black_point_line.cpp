// SPDX-License-Identifier: GPL-3.0-or-later

#include "black_point_line.h"

#include "numbers.h"
#include "parameter_form.h"
#include "style.h"

#include <QPalette>
#include <QStringList>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <ios>
#include <locale>
#include <sstream>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::app {

namespace {

/// The short name of a black point's subject in the figures: R, G, B, the channel's number,
/// "linked", "luminance".
QString subject_name(const std::string& subject) {
    if (subject == "red") {
        return BlackPointLine::tr("R");
    }
    if (subject == "green") {
        return BlackPointLine::tr("G");
    }
    if (subject == "blue") {
        return BlackPointLine::tr("B");
    }
    if (subject == "linked") {
        return BlackPointLine::tr("linked");
    }
    if (subject == "luminance") {
        return BlackPointLine::tr("luminance");
    }
    constexpr std::string_view channel = "channel ";
    if (subject.starts_with(channel)) {
        return QString::fromStdString(subject.substr(channel.size()));
    }
    return QString::fromStdString(subject);
}

/// A share from 0 to 1 in percent, the number alone (BlackPointLine::percent).
QString percent_number(double share) {
    const double value = 100.0 * share;
    int decimals = 2;
    if (value > 0.0 && value < 1.0) {
        decimals = std::max(2, 1 - static_cast<int>(std::floor(std::log10(value))));
    }
    return number_locale().toString(value, 'f', decimals);
}

} // namespace

BlackPointLine::BlackPointLine(ParameterForm& form, QWidget* parent)
    : SteadyText(parent), form_(form) {
    setObjectName(QStringLiteral("black_point_clipping"));
    setFont(fixed_width_font(font()));
    setToolTip(help_text());
    set_least_lines(1);
    // The longest figures it shows, so that the window keeps its size: three channels, and the
    // luminance mode, each with a count of nine digits and a share of 1 in 100 million (not
    // both at once in an image, but each the longest of its kind).
    constexpr std::uint64_t most = 999'999'999;
    constexpr std::uint64_t many = most * 100'000'000;
    const BlackPointClipping colour{{{.subject = "red", .clipped = most, .counted = many},
                                     {.subject = "green", .clipped = most, .counted = many},
                                     {.subject = "blue", .clipped = most, .counted = many}}};
    const BlackPointClipping luminance{
        {{.subject = "linked", .clipped = most, .counted = many},
         {.subject = "luminance", .clipped = most, .counted = many}}};
    set_possible_texts({figures(colour), figures(luminance), tr("no image"), tr("measuring")});
    computation_ = [this](std::shared_ptr<const Image> image, ParameterSet parameters,
                          std::shared_ptr<std::atomic<bool>> cancel,
                          std::function<void(Outcome<BlackPointClipping>)> done) {
        run_in_background<BlackPointClipping>(
            *QThreadPool::globalInstance(), this,
            [image = std::move(image), parameters = std::move(parameters),
             cancel = std::move(cancel),
             composite = composite_](const std::function<void(double)>& /*progress*/) {
                ExecutionContext context;
                context.cancel = cancel.get();
                context.composite = composite;
                return statistical_stretch_clipping(*image, parameters, context);
            },
            std::move(done));
    };
    connect(&form_, &ParameterForm::changed, this, &BlackPointLine::follow);
    show_figures(tr("no image"), true);
}

BlackPointLine::~BlackPointLine() {
    // A measurement that runs stops early; its result is not delivered.
    if (cancel_) {
        cancel_->store(true);
    }
}

QString BlackPointLine::label_text() { return tr("Clipped to black"); }

QString BlackPointLine::help_text() {
    return tr("Clipped to black: how many of the samples above 0 lie at or below the black point "
              "with these settings, and their share, on the target image as its window shows "
              "it; bound to an adjustment layer, on what the layer receives from the layers "
              "below it. These samples become black, and what they held is lost. With the "
              "channels each on their own, a count per channel; linked, one over all channels; "
              "with Luminance, one for the linked stretch and one for the luminance, and a "
              "sample turns black where both clip it. The counts are of samples, one per "
              "channel of a pixel, and for the luminance of pixels. Samples at or below 0 are "
              "black already and do not count. \"nothing\": no sample is clipped.");
}

QString BlackPointLine::percent(double share) { return tr("%1 %").arg(percent_number(share)); }

QString BlackPointLine::clip_text(const BlackPointClip& clip) {
    if (clip.clipped == 0) {
        return tr("nothing");
    }
    // As the clipping line of the stretch editors writes it: the count, then the share.
    return tr("%1 (%2 %)")
        .arg(number_locale().toString(static_cast<qulonglong>(clip.clipped)),
             percent_number(clip.share()));
}

QString BlackPointLine::figures(const BlackPointClipping& clipping) {
    const std::vector<BlackPointClip>& points = clipping.black_points;
    if (points.size() == 1) {
        return clip_text(points.front());
    }
    QStringList parts;
    for (const BlackPointClip& clip : points) {
        parts << tr("%1: %2").arg(subject_name(clip.subject), clip_text(clip));
    }
    return parts.join(QStringLiteral(" \u00b7 "));
}

void BlackPointLine::set_image(std::shared_ptr<const Image> image, bool composite) {
    image_ = std::move(image);
    composite_ = composite;
    unmeasured_.clear();
    follow();
    end_waiting();
}

void BlackPointLine::set_unmeasured(const QString& reason) {
    image_ = nullptr;
    unmeasured_ = reason;
    follow();
    end_waiting();
}

void BlackPointLine::set_waiting() {
    waiting_ = true;
    // What is shown is dimmed until the image is there; show_figures keeps it so meanwhile.
    setText(shown_ || running_ ? state_text_ : tr("measuring"));
    QPalette colours = palette();
    colours.setColor(QPalette::WindowText, muted_text_colour());
    setPalette(colours);
}

void BlackPointLine::end_waiting() {
    if (!std::exchange(waiting_, false)) {
        return;
    }
    if (!running_) {
        // Nothing to measure (the image measured before, or none): the state's text holds.
        show_figures(state_text_, true);
    }
}

void BlackPointLine::set_computation(Computation computation) {
    computation_ = std::move(computation);
}

void BlackPointLine::showEvent(QShowEvent* event) {
    SteadyText::showEvent(event);
    follow();
}

std::string BlackPointLine::key() const {
    const ParameterSet parameters = form_.parameters();
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::hexfloat << parameters.real("shadow_clipping") << ' '
           << parameters.choice("channels") << ' ' << composite_ << ' '
           << unmeasured_.toStdString();
    return stream.str();
}

void BlackPointLine::follow() {
    if (!isVisible()) {
        // Measured when it is shown.
        return;
    }
    const std::string now = key();
    if (generation_ > 0 && image_ == measured_image_ && now == measured_key_) {
        return;
    }
    ++generation_;
    measured_image_ = image_;
    measured_key_ = now;
    if (running_) {
        // Superseded: it stops, and finished starts the measurement of this state.
        cancel_->store(true);
    }
    if (image_ == nullptr) {
        shown_.reset();
        if (unmeasured_.isEmpty()) {
            setToolTip(help_text());
            show_figures(tr("no image"), true);
        } else {
            setToolTip(unmeasured_);
            show_figures(QStringLiteral("\u2013"), true);
        }
        return;
    }
    // The figures shown stay, dimmed, until the new ones are there.
    show_figures(state_text_.isEmpty() || !shown_ ? tr("measuring") : state_text_, false);
    if (!running_) {
        start();
    }
}

void BlackPointLine::start() {
    running_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    const std::uint64_t generation = generation_;
    computation_(
        image_, form_.parameters(), cancel_,
        [this, generation](Outcome<BlackPointClipping> outcome) { finished(generation, outcome); });
}

void BlackPointLine::finished(std::uint64_t generation,
                              const Outcome<BlackPointClipping>& outcome) {
    running_ = false;
    if (generation != generation_) {
        // The state changed meanwhile: measure the state of now, if there is an image.
        if (image_ != nullptr) {
            start();
        }
        return;
    }
    if (const auto* clipping = std::get_if<BlackPointClipping>(&outcome)) {
        if (clipping->black_points.empty()) {
            // Below an adjustment layer such a sky is no refusal: the layer changes nothing.
            shown_.reset();
            setToolTip(tr("The sky is at or above white, so the image stays as it is."));
            show_figures(QStringLiteral("\u2013"), true);
            return;
        }
        shown_ = *clipping;
        setToolTip(help_text());
        show_figures(figures(*clipping), true);
        return;
    }
    // The process would refuse the image: a dash, and its words in the tooltip.
    shown_.reset();
    const Failure& failure = std::get<Failure>(outcome);
    setToolTip(failure.message.isEmpty() ? help_text() : failure.message);
    show_figures(QStringLiteral("\u2013"), true);
}

void BlackPointLine::show_figures(const QString& text, bool current) {
    state_text_ = text;
    setText(text);
    QPalette colours = palette();
    colours.setColor(QPalette::WindowText,
                     current && !waiting_ ? text_colour() : muted_text_colour());
    setPalette(colours);
}

} // namespace starbench::app
