// SPDX-License-Identifier: GPL-3.0-or-later

#include "colour_profiles.h"

#include "direct_processes.h"
#include "file_io.h"
#include "image_session.h"
#include "log.h"
#include "main_window.h"
#include "status_line.h"

#include <starbench/display.h>
#include <starbench/process.h>

#include <QCoreApplication>
#include <QFontMetrics>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>

#include <algorithm>
#include <memory>
#include <utility>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::ColourProfiles)
};

/// The most images the box names; the others are counted.
constexpr std::size_t images_named{6};
/// The width of an image's or a profile's name in the box, in average characters: a longer one
/// is cut in the middle, so that the box fits a small screen.
constexpr int name_characters{32};
/// How long the status line shows a message, as for the other steps of the main window.
constexpr int message_milliseconds{10000};

/// The name a profile gives itself, in quotation marks.
QString profile_name(const ColourProfile& profile) {
    return profile.name.empty() ? Texts::tr("without a name")
                                : Texts::tr("“%1”").arg(to_qstring(profile.name));
}

/// Why a profile cannot be converted (ColourProfile::reason) in the language of the program.
QString reason_text(ColourProfileProblem problem) {
    switch (problem) {
    case ColourProfileProblem::damaged:
        return Texts::tr("The profile is damaged: a part of it is missing or cannot be read.");
    case ColourProfileProblem::version:
        return Texts::tr("Starbench reads versions 2 and 4 of the format, and the profile has "
                         "another one.");
    case ColourProfileProblem::colour_space:
        return Texts::tr("The profile describes other colours than RGB, such as CMYK or grey.");
    case ColourProfileProblem::tables:
        return Texts::tr("The profile converts with tables, which Starbench does not read.");
    case ColourProfileProblem::connection_space:
        return Texts::tr("The profile does not convert to CIE XYZ, which Starbench needs.");
    case ColourProfileProblem::incomplete:
        return Texts::tr("The profile lacks a colorant or a tone curve.");
    case ColourProfileProblem::curve:
        return Texts::tr("A tone curve of the profile cannot be used.");
    case ColourProfileProblem::colorants:
        return Texts::tr("The colorants of the profile do not span a colour space.");
    case ColourProfileProblem::none:
        break;
    }
    return {};
}

} // namespace

std::optional<ForeignProfile> foreign_profile(const ImageMetadata& metadata, std::size_t channels,
                                              std::span<const ChannelStatistics> statistics) {
    std::optional<ColourProfile> profile = image_colour_profile(metadata, channels);
    if (!profile || profile->kind == ColourProfileKind::srgb) {
        return std::nullopt;
    }
    ForeignProfile foreign{std::move(*profile), ForeignProfile::Case::not_convertible};
    if (foreign.profile.kind == ColourProfileKind::not_convertible) {
        return foreign;
    }
    // More than half of the samples above 1, as the process finds it (data_numbers_by_count).
    if (std::any_of(statistics.begin(), statistics.end(),
                    [](const ChannelStatistics& channel) { return channel.median > 1.0; })) {
        foreign.kind = ForeignProfile::Case::data_numbers;
        return foreign;
    }
    // The automatic display stretch leaves such an image for one of two reasons: its background is
    // at the target or above, as after a stretch, or it lies at 0 or below, as in a linear image
    // whose background was taken off or that is mostly empty.
    const DisplayStretchSettings automatic;
    const std::vector<DisplayTransfer> transfers = suggest_display_transfers(statistics, automatic);
    const std::size_t shown = std::min<std::size_t>(3, transfers.size());
    double median_sum = 0.0;
    std::size_t measured = 0;
    bool left = true;
    for (std::size_t c = 0; c < shown; ++c) {
        left = left && transfers[c] == DisplayTransfer{};
        if (statistics[c].finite_count != 0) {
            median_sum += statistics[c].median;
            ++measured;
        }
    }
    const bool bright =
        measured > 0 && median_sum / static_cast<double>(measured) >= automatic.background_target;
    foreign.kind = left && bright ? ForeignProfile::Case::stretched : ForeignProfile::Case::linear;
    return foreign;
}

std::optional<ForeignProfile> foreign_profile(const ImageSession& session) {
    const std::shared_ptr<const Statistics> statistics = session.document_shown().statistics;
    return foreign_profile(session.document().metadata(), session.document().channels(),
                           statistics != nullptr ? std::span<const ChannelStatistics>(*statistics)
                                                 : std::span<const ChannelStatistics>());
}

QString foreign_profile_note(const QString& image, const ForeignProfile& foreign) {
    // Both names in one call: either may hold "%1".
    const QString profile = profile_name(foreign.profile);
    switch (foreign.kind) {
    case ForeignProfile::Case::stretched:
        return Texts::tr("%1 has a colour profile other than sRGB: %2. Starbench shows colours as "
                         "sRGB, so they look wrong until Convert to sRGB has converted the image.")
            .arg(image, profile);
    case ForeignProfile::Case::linear:
        return Texts::tr("%1 has a colour profile other than sRGB: %2. The image looks linear, "
                         "and the tone curve of a profile does not fit linear data. If the image "
                         "is stretched already, apply Convert to sRGB.")
            .arg(image, profile);
    case ForeignProfile::Case::data_numbers:
        return Texts::tr("%1 has a colour profile other than sRGB: %2. Its samples are data "
                         "numbers, which Convert to sRGB does not take: scale the image to 0 to 1 "
                         "first.")
            .arg(image, profile);
    case ForeignProfile::Case::not_convertible:
        break;
    }
    return Texts::tr("%1 has a colour profile that Convert to sRGB cannot convert: %2. %3")
        .arg(image, profile, reason_text(foreign.profile.problem));
}

QString export_profile_text(const ColourProfile& profile) {
    if (profile.kind == ColourProfileKind::not_convertible) {
        return Texts::tr("The image has a colour profile other than sRGB: %1. The exported file "
                         "says sRGB, so its colours look wrong. Convert to sRGB cannot convert "
                         "the image. %2")
            .arg(profile_name(profile), reason_text(profile.problem));
    }
    return Texts::tr("The image has a colour profile other than sRGB: %1. The exported file says "
                     "sRGB, so its colours look wrong. Once the image is stretched, apply "
                     "Convert to sRGB and export it again.")
        .arg(profile_name(profile));
}

// --- The offer --------------------------------------------------------------------------------

ColourProfileOffer::ColourProfileOffer(MainWindow& window) : QObject(&window), window_(window) {}

void ColourProfileOffer::add(ImageSession& session, const ColourProfile& profile) {
    entries_.push_back(
        Entry{&session, session.document().metadata().icc_profile, profile_name(profile)});
    // A closed image leaves the box, a renamed one is named as it is called now.
    connect(&session, &QObject::destroyed, this, &ColourProfileOffer::update_text);
    connect(&session, &ImageSession::name_changed, this, &ColourProfileOffer::update_text,
            Qt::UniqueConnection);
    if (box_ != nullptr) {
        update_text();
        return;
    }
    auto* box = new QMessageBox(QMessageBox::Question, tr("Open"), QString(), QMessageBox::NoButton,
                                &window_);
    box->setObjectName(QStringLiteral("convert_colour_profile"));
    box->setTextFormat(Qt::PlainText);
    box->setAttribute(Qt::WA_DeleteOnClose);
    // No name here: this label takes its format from its text.
    box->setInformativeText(tr("Starbench shows colours as sRGB, so they look wrong until they "
                               "are converted. The conversion can be undone."));
    QPushButton* convert = box->addButton(tr("Convert to sRGB"), QMessageBox::AcceptRole);
    QPushButton* leave = box->addButton(tr("Leave as It Is"), QMessageBox::RejectRole);
    box->setDefaultButton(convert);
    box->setEscapeButton(leave);
    connect(box, &QMessageBox::finished, this, [this, box] { finished(box->clickedButton()); });
    box_ = box;
    convert_ = convert;
    update_text();
    box->open();
}

void ColourProfileOffer::update_text() {
    std::erase_if(entries_, [](const Entry& entry) { return entry.session.isNull(); });
    if (box_ == nullptr) {
        return;
    }
    if (entries_.empty()) {
        // Every image it named is closed.
        box_->reject();
        return;
    }
    const QFontMetrics metrics = box_->fontMetrics();
    const auto cut = [&](const QString& name) {
        return metrics.elidedText(name, Qt::ElideMiddle,
                                  metrics.averageCharWidth() * name_characters);
    };
    if (entries_.size() == 1) {
        box_->setText(
            tr("%1 has a colour profile other than sRGB: %2.")
                .arg(cut(entries_.front().session->name()), cut(entries_.front().profile)));
        return;
    }
    QStringList lines{tr("%n images have a colour profile other than sRGB:", nullptr,
                         static_cast<int>(entries_.size()))};
    // One more is named rather than counted alone.
    const std::size_t named = entries_.size() <= images_named + 1 ? entries_.size() : images_named;
    for (std::size_t i = 0; i < named; ++i) {
        lines << tr("%1: %2").arg(cut(entries_[i].session->name()), cut(entries_[i].profile));
    }
    if (named < entries_.size()) {
        lines << tr("and %n more", nullptr, static_cast<int>(entries_.size() - named));
    }
    box_->setText(lines.join(QLatin1Char('\n')));
}

void ColourProfileOffer::finished(const QAbstractButton* clicked) {
    const bool convert = clicked != nullptr && clicked == convert_;
    // An image opened from here on gets a box of its own.
    box_ = nullptr;
    convert_ = nullptr;
    const std::vector<Entry> entries = std::exchange(entries_, {});
    for (const Entry& entry : entries) {
        if (entry.session == nullptr) {
            continue;
        }
        disconnect(entry.session, nullptr, this, nullptr);
        if (!convert) {
            continue;
        }
        if (entry.session->document().metadata().icc_profile != entry.bytes) {
            // Converted meanwhile, or changed otherwise: the answer was about another profile.
            const QString text = tr("%1 was not converted: it no longer has the colour profile it "
                                    "was opened with.")
                                     .arg(entry.session->name());
            window_.log().info(text);
            window_.status_line().showMessage(text, message_milliseconds);
            continue;
        }
        window_.direct_processes().apply(*find_process("convert_to_srgb"), *entry.session);
    }
}

} // namespace starbench::app
