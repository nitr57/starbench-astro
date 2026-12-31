// SPDX-License-Identifier: GPL-3.0-or-later

#include "plate_solve.h"
#include <starbench/pixel_metadata.h>

#include "background.h"
#include "catalogue_settings.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "plate_solve_window.h"
#include "process_icon_file.h"
#include "process_icon_workspace.h"
#include "source_texts.h"
#include "status_line.h"

#include <QCoreApplication>
#include <QEvent>
#include <QSettings>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

/// The history's description of the step, in English as the engine's descriptions are.
constexpr const char* step_description = "Plate Solve";

/// Hours or degrees, minutes and seconds of a value, the seconds rounded to the decimals; the
/// whole part wraps at wrap (24 hours), or is not wrapped for 0.
QString sexagesimal(double value, int decimals, int wrap, int whole_digits) {
    const double scale = std::pow(10.0, decimals);
    auto units = static_cast<long long>(std::llround(std::abs(value) * 3600.0 * scale));
    if (wrap > 0) {
        units %= static_cast<long long>(wrap) * 3600 * static_cast<long long>(scale);
    }
    const auto per_minute = static_cast<long long>(60.0 * scale);
    const long long whole = units / (60 * per_minute);
    const long long minutes = (units / per_minute) % 60;
    const double seconds = static_cast<double>(units % per_minute) / scale;
    return QStringLiteral("%1:%2:%3")
        .arg(whole, whole_digits, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, decimals > 0 ? decimals + 3 : 2, 'f', decimals, QLatin1Char('0'));
}

/// The text of a coordinate: a plain number of degrees, or sexagesimal text whose first field
/// is in hours when hours is true and the text is sexagesimal.
std::optional<double> coordinate(const QString& text, bool hours) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return std::nullopt;
    }
    const auto value = parse_sexagesimal(trimmed.toStdString());
    if (!value) {
        return std::nullopt;
    }
    const bool sexagesimal_text = trimmed.contains(QLatin1Char(':')) ||
                                  trimmed.contains(QLatin1Char(' ')) ||
                                  trimmed.contains(QLatin1Char('h'), Qt::CaseInsensitive);
    return hours && sexagesimal_text ? *value * 15.0 : *value;
}

QString number_text(double value, int decimals) { return QString::number(value, 'f', decimals); }

QString count_text(std::size_t count) { return QString::number(static_cast<qulonglong>(count)); }

QString limit_text(double limit) { return number_text(limit, 1); }

/// Where the stored tiles of a query came from: "45 sky tiles from the cache", "12 from the
/// local catalogue and 33 from the cache"; empty without any.
QString stored_tiles_text(const CatalogueProgress& figures) {
    const auto tiles = [](std::size_t count) {
        return PlateSolveCommand::tr("%n sky tile(s)", nullptr, static_cast<int>(count));
    };
    if (figures.local_tiles > 0 && figures.cached_tiles > 0) {
        return PlateSolveCommand::tr("%1 from the local catalogue and %2 from the cache")
            .arg(tiles(figures.local_tiles), tiles(figures.cached_tiles));
    }
    if (figures.local_tiles > 0) {
        return PlateSolveCommand::tr("%1 from the local catalogue").arg(tiles(figures.local_tiles));
    }
    if (figures.cached_tiles > 0) {
        return PlateSolveCommand::tr("%1 from the cache").arg(tiles(figures.cached_tiles));
    }
    return {};
}

/// Where the catalogue stars of a solution's last fit came from: "the local catalogue", "the
/// local catalogue and the cache"; "the catalogue" for one without sky tiles.
QString fit_source_text(const PlateFitStars& stars) {
    QStringList parts;
    if (stars.local_tiles > 0) {
        parts << PlateSolveCommand::tr("the local catalogue");
    }
    if (stars.cached_tiles > 0) {
        parts << PlateSolveCommand::tr("the cache");
    }
    if (stars.fetched_tiles > 0) {
        parts << PlateSolveCommand::tr("the online services");
    }
    if (parts.isEmpty()) {
        return PlateSolveCommand::tr("the catalogue");
    }
    if (parts.size() == 1) {
        return parts.front();
    }
    const QString last = parts.takeLast();
    return PlateSolveCommand::tr("%1 and %2").arg(parts.join(QStringLiteral(", ")), last);
}

/// How much of the answer under way has arrived: "230 kB of this answer", "230 kB of 512 kB".
QString answer_text(const TransferProgress& answer) {
    if (answer.total && *answer.total > 0) {
        return PlateSolveCommand::tr("%1 of %2 of this answer")
            .arg(byte_text(answer.received), byte_text(*answer.total));
    }
    return PlateSolveCommand::tr("%1 of this answer").arg(byte_text(answer.received));
}

/// While files of Gaia DR3 for bulk download are read: "Downloading Gaia's spectra for this
/// region of the sky, 77 MB, once; later runs use the stored copy. File 1 of 1, 12.40 MB of
/// 77.04 MB."
QString bulk_progress_text(const CatalogueProgress& figures) {
    const QString what = figures.step == CatalogueProgress::Step::spectra
                             ? PlateSolveCommand::tr("Downloading Gaia's spectra for this region "
                                                     "of the sky, %1, once; later runs use the "
                                                     "stored copy.")
                             : PlateSolveCommand::tr("Downloading Gaia's stars for this region "
                                                     "of the sky, %1, once; later runs use the "
                                                     "stored copy.");
    QString text = what.arg(megabytes_text(figures.bulk_bytes));
    if (figures.bulk_file_number > 0) {
        text += QLatin1Char(' ') +
                PlateSolveCommand::tr("File %1 of %2")
                    .arg(count_text(figures.bulk_file_number), count_text(figures.bulk_files));
        if (figures.answer.total && *figures.answer.total > 0) {
            text += PlateSolveCommand::tr(", %1 of %2")
                        .arg(byte_text(figures.answer.received), byte_text(*figures.answer.total));
        }
        text += QLatin1Char('.');
    }
    return text;
}

QString catalogue_progress_text(const CatalogueProgress& figures) {
    using Step = CatalogueProgress::Step;
    if (figures.bulk_files > 0 && (figures.step == Step::stars || figures.step == Step::spectra)) {
        return bulk_progress_text(figures);
    }
    const QString limit = limit_text(figures.magnitude_limit);
    const QString stored = stored_tiles_text(figures);
    const QString again =
        figures.retries > 0
            ? PlateSolveCommand::tr(" A service that could not answer was left out, and the "
                                    "next one asked.")
            : QString();
    switch (figures.step) {
    case Step::stored:
        if (figures.tiles_to_fetch == 0 && figures.local_tiles + figures.cached_tiles > 0) {
            return PlateSolveCommand::tr("Reading the stars down to G = %1: %2.")
                .arg(limit, stored);
        }
        return PlateSolveCommand::tr("Looking up the sky tiles down to G = %1 in the local "
                                     "catalogue and the cache.")
            .arg(limit);
    case Step::stars: {
        QString text =
            PlateSolveCommand::tr("Asking online for the stars down to G = %1: sky tiles "
                                  "%2 of %3 (request %4 of %5), %n star(s) received",
                                  nullptr, static_cast<int>(figures.sources))
                .arg(limit, count_text(figures.tiles_fetched), count_text(figures.tiles_to_fetch),
                     count_text(figures.request), count_text(figures.requests));
        if (figures.answer.received > 0) {
            text += PlateSolveCommand::tr(", %1").arg(answer_text(figures.answer));
        }
        text += QLatin1Char('.');
        if (!stored.isEmpty()) {
            text += PlateSolveCommand::tr(" Besides: %1.").arg(stored);
        }
        return text + again;
    }
    case Step::spectra: {
        QString text =
            PlateSolveCommand::tr("Asking online for spectra: %1 of %2 "
                                  "(request %3 of %4)")
                .arg(count_text(figures.spectra_fetched), count_text(figures.spectra_to_fetch),
                     count_text(figures.request), count_text(figures.requests));
        if (figures.answer.received > 0) {
            text += PlateSolveCommand::tr(", %1").arg(answer_text(figures.answer));
        }
        text += QLatin1Char('.');
        if (figures.stored_spectra > 0) {
            text += PlateSolveCommand::tr(" %n spectra from the cache or the local catalogue.",
                                          nullptr, static_cast<int>(figures.stored_spectra));
        }
        return text + again;
    }
    case Step::answered:
        return PlateSolveCommand::tr("The catalogue gave %n star(s) down to G = %1.", nullptr,
                                     static_cast<int>(figures.answer_sources))
            .arg(limit);
    }
    return {};
}

} // namespace

QString byte_text(std::uint64_t bytes) {
    if (bytes < 1000) {
        return PlateSolveCommand::tr("%n byte(s)", nullptr, static_cast<int>(bytes));
    }
    const double value = static_cast<double>(bytes);
    if (bytes < 1000 * 1000) {
        return PlateSolveCommand::tr("%1 kB").arg(number_text(value / 1e3, value < 1e4 ? 1 : 0));
    }
    return PlateSolveCommand::tr("%1 MB").arg(number_text(value / 1e6, value < 1e8 ? 2 : 1));
}

QString elapsed_text(std::int64_t seconds) {
    seconds = std::max<std::int64_t>(0, seconds);
    if (seconds < 60) {
        return PlateSolveCommand::tr("%1 s").arg(seconds);
    }
    return PlateSolveCommand::tr("%1 min %2 s")
        .arg(seconds / 60)
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString plate_solve_progress_text(const PlateSolveProgress& figures) {
    using Stage = PlateSolveProgress::Stage;
    switch (figures.stage) {
    case Stage::finding_stars:
        return PlateSolveCommand::tr("Finding the stars of the image.");
    case Stage::catalogue:
        return catalogue_progress_text(figures.catalogue);
    case Stage::matching:
        if (figures.field_scale <= 0.0) {
            return PlateSolveCommand::tr("Found %n star(s) in the image.", nullptr,
                                         static_cast<int>(figures.image_stars));
        }
        return PlateSolveCommand::tr("Matching the %n star(s) of the image: trial field %1 of "
                                     "%2, %3° from the hint at %4″ per pixel.",
                                     nullptr, static_cast<int>(figures.image_stars))
            .arg(count_text(figures.fields_tried + 1), count_text(figures.fields_total),
                 number_text(figures.field_distance, 2), number_text(figures.field_scale, 3));
    case Stage::fitting:
        return PlateSolveCommand::tr("Found a match with %n star(s); fitting the solution.",
                                     nullptr, static_cast<int>(figures.matched));
    case Stage::blind:
        return PlateSolveCommand::tr("Skyshot looks for the position of the %n star(s) of the "
                                     "image.",
                                     nullptr, static_cast<int>(figures.image_stars));
    }
    return {};
}

ProgressPosition plate_solve_progress_position(const PlateSolveProgress& figures) {
    // In thousandths, so that the answer under way can move the bar between two tiles.
    constexpr int steps = 1000;
    const auto share = [](double done, double total) {
        return ProgressPosition{
            static_cast<int>(std::lround(std::clamp(done / total, 0.0, 1.0) * steps)), steps};
    };
    using Step = CatalogueProgress::Step;
    const CatalogueProgress& catalogue = figures.catalogue;
    switch (figures.stage) {
    case PlateSolveProgress::Stage::catalogue:
        if (catalogue.bulk_files > 0 && catalogue.bulk_file_number > 0 && catalogue.answer.total &&
            *catalogue.answer.total > 0) {
            // The files read: those before the one under way, and its share that has arrived.
            return share(static_cast<double>(catalogue.bulk_file_number - 1) +
                             static_cast<double>(catalogue.answer.received) /
                                 static_cast<double>(*catalogue.answer.total),
                         static_cast<double>(catalogue.bulk_files));
        }
        if (catalogue.step == Step::stars && catalogue.tiles_to_fetch > 0) {
            double done = static_cast<double>(catalogue.tiles_fetched);
            const std::size_t left = catalogue.tiles_to_fetch -
                                     std::min(catalogue.tiles_fetched, catalogue.tiles_to_fetch);
            const std::size_t open =
                catalogue.requests - std::min(catalogue.request - 1, catalogue.requests);
            if (catalogue.answer.total && *catalogue.answer.total > 0 && open > 0) {
                // The tiles of the request under way, about, times the share of its answer.
                done += static_cast<double>(left) / static_cast<double>(open) *
                        static_cast<double>(catalogue.answer.received) /
                        static_cast<double>(*catalogue.answer.total);
            } else if (catalogue.requests == 1) {
                // One request whose answer has no announced length: nothing to count.
                return {};
            }
            return share(done, static_cast<double>(catalogue.tiles_to_fetch));
        }
        if (catalogue.step == Step::spectra && catalogue.spectra_to_fetch > 0) {
            return share(static_cast<double>(catalogue.spectra_fetched),
                         static_cast<double>(catalogue.spectra_to_fetch));
        }
        return {};
    case PlateSolveProgress::Stage::matching:
        if (figures.fields_total > 0 && figures.field_scale > 0.0) {
            return share(static_cast<double>(figures.fields_tried),
                         static_cast<double>(figures.fields_total));
        }
        return {};
    case PlateSolveProgress::Stage::finding_stars:
    case PlateSolveProgress::Stage::fitting:
    case PlateSolveProgress::Stage::blind:
        break;
    }
    return {};
}

QString catalogue_summary_text(const CatalogueProgress& figures) {
    QString text = PlateSolveCommand::tr("the catalogue gave %n star(s) down to G = %1", nullptr,
                                         static_cast<int>(figures.answer_sources))
                       .arg(limit_text(figures.magnitude_limit));
    QStringList parts;
    if (const QString stored = stored_tiles_text(figures); !stored.isEmpty()) {
        parts << stored;
    }
    if (figures.requests_sent > 0) {
        parts << PlateSolveCommand::tr("%1 fetched online in %n request(s) (%2)", nullptr,
                                       static_cast<int>(figures.requests_sent))
                     .arg(PlateSolveCommand::tr("%n sky tile(s)", nullptr,
                                                static_cast<int>(figures.tiles_fetched)),
                          byte_text(figures.bytes));
    }
    if (figures.spectra > 0) {
        parts << PlateSolveCommand::tr("%n spectra (%1 fetched)", nullptr,
                                       static_cast<int>(figures.spectra))
                     .arg(count_text(figures.spectra_fetched));
    }
    if (figures.retries > 0) {
        parts << PlateSolveCommand::tr("%n request(s) sent on to the next service", nullptr,
                                       static_cast<int>(figures.retries));
    }
    if (!parts.isEmpty()) {
        text += QStringLiteral(": ") + parts.join(QStringLiteral("; "));
    }
    return text;
}

QString hint_source_text(const ApproximatePointing& pointing, bool from_solution) {
    if (from_solution) {
        return PlateSolveCommand::tr("From the image's solution in its header: it is solved "
                                     "again around it.");
    }
    QStringList keywords;
    const auto add = [&](const std::string& names) {
        for (const QString& name :
             QString::fromStdString(names).split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
            keywords << name;
        }
    };
    if (pointing.centre) {
        add(pointing.centre_keywords);
    }
    if (pointing.pixel_scale) {
        add(pointing.scale_keywords);
        if (pointing.binning > 1.0 && pointing.pixel_size) {
            add(pointing.binning_keyword);
        }
    }
    if (keywords.isEmpty()) {
        return PlateSolveCommand::tr("The header gives no position and no scale: give the "
                                     "centre, and the scale if it is known.");
    }
    QString text =
        PlateSolveCommand::tr("From the header: %1.").arg(keywords.join(QStringLiteral(", ")));
    if (!pointing.centre) {
        text += QLatin1Char(' ') +
                PlateSolveCommand::tr("The header gives no position: give the centre.");
    } else if (!pointing.pixel_scale) {
        text += QLatin1Char(' ') + PlateSolveCommand::tr("The header gives no scale.");
    }
    return text;
}

QStringList longest_hint_source_texts() {
    ApproximatePointing none;
    ApproximatePointing scale_only;
    scale_only.pixel_scale = 1.0;
    scale_only.scale_keywords = "FOCALLEN/PIXSIZE1";
    scale_only.pixel_size = 3.76;
    scale_only.binning = 2.0;
    scale_only.binning_keyword = "XBINNING";
    ApproximatePointing centre_only;
    centre_only.centre = SkyPosition{};
    centre_only.centre_keywords = "OBJCTRA/OBJCTDEC";
    ApproximatePointing both = scale_only;
    both.centre = centre_only.centre;
    both.centre_keywords = centre_only.centre_keywords;
    return {hint_source_text(none, true), hint_source_text(none, false),
            hint_source_text(scale_only, false), hint_source_text(centre_only, false),
            hint_source_text(both, false)};
}

QStringList longest_plate_solve_progress_texts() {
    // Figures of a long run over a wide field from slow services.
    constexpr std::size_t many = 99999;
    constexpr std::uint64_t bytes = 999999999;
    PlateSolveProgress figures;
    QStringList texts{plate_solve_progress_text(figures)};
    figures.stage = PlateSolveProgress::Stage::catalogue;
    CatalogueProgress& catalogue = figures.catalogue;
    catalogue.magnitude_limit = 20.5;
    catalogue.local_tiles = many;
    catalogue.cached_tiles = many;
    catalogue.tiles_to_fetch = many;
    catalogue.tiles_fetched = many;
    catalogue.sources = 99999999;
    catalogue.spectra_to_fetch = many;
    catalogue.spectra_fetched = many;
    catalogue.stored_spectra = many;
    catalogue.request = many;
    catalogue.requests = many;
    catalogue.retries = 1;
    catalogue.answer = TransferProgress{bytes, bytes};
    catalogue.answer_sources = 99999999;
    for (const auto step : {CatalogueProgress::Step::stored, CatalogueProgress::Step::stars,
                            CatalogueProgress::Step::spectra, CatalogueProgress::Step::answered}) {
        catalogue.step = step;
        texts << plate_solve_progress_text(figures);
    }
    catalogue.tiles_to_fetch = 0;
    catalogue.step = CatalogueProgress::Step::stored;
    texts << plate_solve_progress_text(figures);
    figures.stage = PlateSolveProgress::Stage::matching;
    figures.image_stars = many;
    texts << plate_solve_progress_text(figures);
    figures.fields_tried = many - 1;
    figures.fields_total = many;
    figures.field_distance = 99.99;
    figures.field_scale = 999.999;
    texts << plate_solve_progress_text(figures);
    figures.stage = PlateSolveProgress::Stage::fitting;
    figures.matched = many;
    texts << plate_solve_progress_text(figures);
    return texts;
}

QString right_ascension_text(double degrees, int decimals) {
    double wrapped = std::fmod(degrees, 360.0);
    if (wrapped < 0.0) {
        wrapped += 360.0;
    }
    return sexagesimal(wrapped / 15.0, decimals, 24, 2);
}

QString declination_text(double degrees, int decimals) {
    return (degrees < 0.0 ? QStringLiteral("-") : QStringLiteral("+")) +
           sexagesimal(degrees, decimals, 0, 2);
}

std::optional<SkyPosition> parse_sky_position(const QString& right_ascension,
                                              const QString& declination) {
    const auto ra = coordinate(right_ascension, true);
    const auto dec = coordinate(declination, false);
    if (!ra || !dec || !(*ra >= 0.0 && *ra < 360.0) || !(std::abs(*dec) <= 90.0)) {
        return std::nullopt;
    }
    return SkyPosition{*ra, *dec};
}

QString solution_summary(const WorldCoordinates& solution, std::size_t width, std::size_t height) {
    const SkyPosition centre = solution.field_centre(width, height);
    const double scale = solution.pixel_scale();
    const double field_width = static_cast<double>(width) * scale / 60.0;
    const double field_height = static_cast<double>(height) * scale / 60.0;
    const int order = solution.distortion.a.order();
    QStringList lines;
    lines << PlateSolveCommand::tr("Centre: RA %1, Dec %2")
                 .arg(right_ascension_text(centre.ra), declination_text(centre.dec));
    lines << PlateSolveCommand::tr("Scale: %1″ per pixel; field %2′ × %3′")
                 .arg(number_text(scale, 4), number_text(field_width, 1),
                      number_text(field_height, 1));
    lines << (solution.mirrored() ? PlateSolveCommand::tr("Rotation: %1° east of north, mirrored")
                                  : PlateSolveCommand::tr("Rotation: %1° east of north"))
                 .arg(number_text(solution.rotation(), 2));
    lines << (order >= 2 ? PlateSolveCommand::tr("Distortion: SIP of order %1").arg(order)
                         : PlateSolveCommand::tr("Distortion: none"));
    return lines.join(QLatin1Char('\n'));
}

PlateSolveCommand::PlateSolveCommand(MainWindow& window, QThreadPool& pool, QSettings& store,
                                     const QString& cache_folder)
    : QObject(&window), main_window_(window), pool_(pool),
      access_(new CatalogueAccess(
          store, &window, cache_folder.isEmpty() ? catalogue_cache_folder() : cache_folder, this)),
      messages_(std::make_shared<Messages>()) {
    poll_ = new QTimer(this);
    poll_->setInterval(100);
    connect(poll_, &QTimer::timeout, this, &PlateSolveCommand::poll_progress);
    connect(&main_window_, &MainWindow::active_image_changed, this,
            [this] { update_window_target(); });
}

PlateSolveCommand::~PlateSolveCommand() {
    // The work owns what it uses through shared pointers and ends at its next check; what it
    // finds is not delivered any more.
    if (cancel_) {
        cancel_->store(true);
    }
}

PlateSolveWindow* PlateSolveCommand::window() const { return window_; }

PlateSolveWindow* PlateSolveCommand::open_window() {
    if (window_ != nullptr) {
        main_window_.show_tool_window(window_);
        return window_;
    }
    if (main_window_.active_image_window() == nullptr) {
        main_window_.status_line().showMessage(tr("Open an image to solve it."), 4000);
        return nullptr;
    }
    auto* window = new PlateSolveWindow;
    window_ = window;
    connect(window, &PlateSolveWindow::run_requested, this, &PlateSolveCommand::run_from_window);
    connect(window, &PlateSolveWindow::cancel_requested, this, &PlateSolveCommand::cancel);
    connect(window, &PlateSolveWindow::keep_as_icon_requested, this,
            [this, window] { main_window_.process_icons().keep(window->icon()); });
    update_window_target();
    window->set_running(running_);
    // Floating as a process window, of the size its contents need: nothing in it gains from more
    // room. Its height follows the contents as rows come and go; the progress and the result
    // share a place of a fixed height (PlateSolveWindow::size_hint_changed).
    main_window_.open_tool_window(window, QStringLiteral("plate_solve"), false);
    return window;
}

void PlateSolveCommand::update_window_target() {
    if (window_ == nullptr || running_) {
        // While it runs, the window stays with the image it solves.
        return;
    }
    ImageWindow* active = main_window_.active_image_window();
    if (active == nullptr) {
        window_->set_target(QString(), {}, {});
        return;
    }
    const Document& document = active->session().document();
    const auto visible = metadata_for_pixels(*active->session().image(), document.metadata());
    PlateSolveHint hint = hint_from_metadata(visible);
    // An image solved before is solved again around its solution.
    const auto solution = read_world_coordinates(visible).solution;
    if (solution) {
        hint.centre = solution->field_centre(document.width(), document.height());
        hint.pixel_scale = solution->pixel_scale();
        hint.scale_factors.clear();
    }
    window_->set_target(active->session().name(), hint, approximate_pointing(document.metadata()),
                        solution.has_value());
}

void PlateSolveCommand::run_from_window() {
    if (window_ == nullptr) {
        return;
    }
    QString problem;
    const auto job = window_->job(&problem);
    ImageWindow* active = main_window_.active_image_window();
    if (!job || active == nullptr) {
        window_->show_result(problem.isEmpty() ? tr("There is no image to solve.") : problem, true);
        return;
    }
    const QPointer<PlateSolveWindow> window = window_;
    solve(active->session(), *job, [window](const PlateSolveOutcome& outcome) {
        if (window != nullptr) {
            window->show_result(outcome.applied ? outcome.summary : outcome.message,
                                !outcome.applied);
        }
    });
}

bool PlateSolveCommand::apply_icon(ImageSession& session, const ProcessIcon& icon,
                                   std::function<void(const PlateSolveOutcome&)> done) {
    const auto refuse = [&](const QString& message) {
        PlateSolveOutcome outcome;
        outcome.message = message;
        done(outcome);
        return false;
    };
    if (running_) {
        // The window stays with the solve that runs.
        return refuse(tr("A plate solve runs already; wait for it or cancel it."));
    }
    // The window solves the active image: the icon's image becomes the active one.
    const std::vector<ImageWindow*> images = main_window_.image_windows();
    const auto found = std::find_if(images.begin(), images.end(), [&](ImageWindow* image) {
        return &image->session() == &session;
    });
    if (found == images.end()) {
        return refuse(tr("There is no image to solve."));
    }
    if (main_window_.active_image_window() != *found) {
        main_window_.activate(*found);
    }
    PlateSolveWindow* window = open_window();
    if (window == nullptr || window->target() != session.name()) {
        return refuse(tr("There is no image to solve."));
    }
    IconMissing missing;
    window->load_icon(icon, missing);
    QString problem;
    const auto job = window->job(&problem);
    if (!job) {
        window->show_result(problem, true);
        return refuse(problem);
    }
    const QPointer<PlateSolveWindow> shown = window;
    return solve(session, *job, [shown, done = std::move(done)](const PlateSolveOutcome& outcome) {
        if (shown != nullptr) {
            shown->show_result(outcome.applied ? outcome.summary : outcome.message,
                               !outcome.applied);
        }
        done(outcome);
    });
}

bool PlateSolveCommand::solve(ImageSession& session, const PlateSolveJob& job,
                              std::function<void(const PlateSolveOutcome&)> done) {
    // Asked by the MCP server, which gives the texts of the outcome out in English
    // (source_texts.h).
    const bool english = SourceTexts::active();
    const auto refuse = [&](const QString& message) {
        PlateSolveOutcome outcome;
        outcome.message = message;
        done(outcome);
        return false;
    };
    if (running_) {
        return refuse(tr("A plate solve runs already; wait for it or cancel it."));
    }
    if (session.busy()) {
        return refuse(
            tr("%1 is busy with a step; solve it when the step has ended.").arg(session.name()));
    }
    const Document& document = session.document();
    const std::shared_ptr<const Image> image = session.image();
    PlateSolveOptions options;
    options.distortion_order = job.distortion_order;
    options.epoch = observation_epoch(document.metadata());
    PlateSolveLimits limits;
    limits.search_radius = job.search_radius;
    limits.blind = job.blind;
    std::shared_ptr<StarCatalogue> catalogue;
    try {
        catalogue = access_->open();
    } catch (const std::exception& error) {
        return refuse(tr("The star catalogue cannot be used: %1").arg(to_qstring(error.what())));
    }

    running_ = true;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    {
        const std::lock_guard lock(messages_->mutex);
        messages_->latest = {};
        messages_->fresh = false;
        messages_->stars_recorded = false;
        messages_->stage_ends.clear();
    }
    poll_->start();
    if (window_ != nullptr) {
        window_->set_running(true);
    }
    emit running_changed(true);
    const QString name = session.name();
    solving_ = name;
    main_window_.log().info(tr("Plate solving %1.").arg(name));

    // A change of the image while the solver runs makes its solution one for another state.
    auto changed = std::make_shared<bool>(false);
    const QMetaObject::Connection watch =
        connect(&session, &ImageSession::history_changed, this, [changed] { *changed = true; });
    const QPointer<ImageSession> target(&session);
    const auto start = std::chrono::steady_clock::now();
    run_in_background<PlateSolveResult>(
        pool_, this,
        [image, catalogue, job, limits, options, cancel = cancel_,
         messages = messages_](const std::function<void(double)>& /*fraction*/) mutable {
            limits.cancel = cancel.get();
            limits.figures = [messages](const PlateSolveProgress& figures) {
                const std::lock_guard lock(messages->mutex);
                messages->latest = figures;
                messages->fresh = true;
                // The ends of the stages the console records, kept until the GUI reads them.
                if (!messages->stars_recorded && figures.image_stars > 0) {
                    messages->stars_recorded = true;
                    messages->stage_ends.push_back(figures);
                }
                if (figures.stage == PlateSolveProgress::Stage::catalogue &&
                    figures.catalogue.step == CatalogueProgress::Step::answered) {
                    messages->stage_ends.push_back(figures);
                }
            };
            return solve_plate(*image, job.hint, *catalogue, limits, options);
        },
        [this, target, name, changed, watch, start, english,
         done = std::make_shared<std::function<void(const PlateSolveOutcome&)>>(std::move(done))](
            Outcome<PlateSolveResult> outcome) {
            disconnect(watch);
            cancel_.reset();
            poll_->stop();
            // The stages that ended after the last look.
            poll_progress();
            PlateSolveOutcome ended;
            if (const auto* failure = std::get_if<Failure>(&outcome)) {
                const SourceTexts texts(english);
                ended.message =
                    failure->kind == Failure::Kind::cancelled
                        ? tr("The plate solve of %1 was cancelled.").arg(name)
                        : tr("The plate solve of %1 failed: %2").arg(name, failure->message);
            } else {
                ended.result = std::move(std::get<PlateSolveResult>(outcome));
                const PlateSolveResult& result = *ended.result;
                const double seconds =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                if (!result.solution) {
                    const SourceTexts texts(english);
                    // The engine's messages are English, as the catalogue's are.
                    ended.message =
                        tr("%1 was not solved: %2.").arg(name, to_qstring(result.message));
                } else if (target == nullptr) {
                    const SourceTexts texts(english);
                    ended.message = tr("%1 was closed before its solution was found.").arg(name);
                } else if (*changed) {
                    const SourceTexts texts(english);
                    ended.message = tr("%1 changed while it was solved; the solution is for the "
                                       "image as it was and was not written. Solve it again.")
                                        .arg(name);
                } else {
                    const PlateSolution& solution = *result.solution;
                    const Document& solved = target->document();
                    const auto visible = metadata_for_pixels(*target->image(), solved.metadata());
                    ImageMetadata metadata = visible;
                    apply_plate_solution(metadata, solution);
                    QString found;
                    {
                        const SourceTexts texts(english);
                        found =
                            tr("%1: solved at RA %2, Dec %3, %4″ per pixel, with %n star(s) "
                               "matched "
                               "and a residual of %5″ RMS, in %6 s.",
                               nullptr, static_cast<int>(solution.matches.size()))
                                .arg(name, right_ascension_text(solution.centre.ra),
                                     declination_text(solution.centre.dec),
                                     number_text(solution.pixel_scale, 4),
                                     number_text(solution.rms_arcsec, 2), number_text(seconds, 1));
                        ended.summary =
                            solution_summary(solution.coordinates, solved.width(),
                                             solved.height()) +
                            QLatin1Char('\n') +
                            tr("Matched %n star(s); residual %1″ RMS (%2 pixels)", nullptr,
                               static_cast<int>(solution.matches.size()))
                                .arg(number_text(solution.rms_arcsec, 2),
                                     number_text(solution.rms_pixels, 2)) +
                            QLatin1Char('\n') +
                            (solution.fit_stars.deepened
                                 ? tr("Catalogue stars down to G = %1 from %2 (the search went to "
                                      "G = %3)")
                                       .arg(limit_text(solution.fit_stars.depth),
                                            fit_source_text(solution.fit_stars),
                                            limit_text(solution.fit_stars.search_depth))
                                 : tr("Catalogue stars down to G = %1 from %2")
                                       .arg(limit_text(solution.fit_stars.depth),
                                            fit_source_text(solution.fit_stars))) +
                            QLatin1Char('\n') +
                            (result.blind && !std::isfinite(solution.hint_offset)
                                 ? tr("%1 found the position from the stars alone.")
                                       .arg(to_qstring(result.blind->solver))
                             : std::isfinite(solution.hint_scale_ratio)
                                 ? tr("The centre given was %1′ off; the true scale is %2 times "
                                      "the "
                                      "one given.")
                                       .arg(number_text(solution.hint_offset * 60.0, 1),
                                            number_text(solution.hint_scale_ratio, 3))
                                 : tr("The centre given was %1′ off.")
                                       .arg(number_text(solution.hint_offset * 60.0, 1)));
                    }
                    main_window_.log().info(found);
                    ended.message = found;
                    if (metadata == visible) {
                        // Solved again with the same result: the image has this solution
                        // already, and there is nothing to write or to undo.
                        ended.applied = true;
                        main_window_.log().info(
                            tr("%1: the image has this solution already; its header keywords "
                               "stay as they are.")
                                .arg(name));
                        end(ended, *done);
                        return;
                    }
                    if (target->set_metadata(
                            this, std::move(metadata), QString::fromLatin1(step_description),
                            tr("%1: the solution was written into the header keywords").arg(name),
                            true)) {
                        // Ends when the step has: then the image has its solution. Steps do not
                        // overlap, so the next step to finish is this one.
                        auto connections =
                            std::make_shared<std::array<QMetaObject::Connection, 2>>();
                        (*connections)[0] =
                            connect(target, &ImageSession::step_finished, this,
                                    [this, connections, ended,
                                     done](QObject* /*owner*/, const StepResult& step) mutable {
                                        for (const auto& connection : *connections) {
                                            disconnect(connection);
                                        }
                                        ended.applied = step.kind == StepResult::Kind::applied;
                                        if (!ended.applied) {
                                            ended.message = step.message;
                                        }
                                        end(ended, *done);
                                    });
                        // Closed during the step: it ends all the same.
                        (*connections)[1] = connect(
                            target, &QObject::destroyed, this,
                            [this, connections, ended, done, name, english]() mutable {
                                for (const auto& connection : *connections) {
                                    disconnect(connection);
                                }
                                const SourceTexts texts(english);
                                ended.message =
                                    tr("%1 was closed before its solution was written.").arg(name);
                                end(ended, *done);
                            });
                        return;
                    }
                    const SourceTexts texts(english);
                    ended.message = tr("%1 is busy with a step; the solution was not written. "
                                       "Solve it again.")
                                        .arg(name);
                }
            }
            end(ended, *done);
        });
    return true;
}

void PlateSolveCommand::end(const PlateSolveOutcome& outcome,
                            const std::function<void(const PlateSolveOutcome&)>& done) {
    running_ = false;
    if (window_ != nullptr) {
        window_->set_running(false);
    }
    if (!outcome.applied) {
        main_window_.log().warning(outcome.message);
    }
    emit running_changed(false);
    emit finished(outcome);
    done(outcome);
    update_window_target();
}

void PlateSolveCommand::cancel() {
    if (cancel_) {
        cancel_->store(true);
    }
}

QString PlateSolveCommand::progress_text() const {
    const std::lock_guard lock(messages_->mutex);
    return running_ ? plate_solve_progress_text(messages_->latest) : QString();
}

void PlateSolveCommand::poll_progress() {
    PlateSolveProgress figures;
    std::vector<PlateSolveProgress> ended;
    bool fresh = false;
    {
        const std::lock_guard lock(messages_->mutex);
        fresh = messages_->fresh;
        messages_->fresh = false;
        figures = messages_->latest;
        ended.swap(messages_->stage_ends);
    }
    // The console: one line per stage, with its figures.
    for (const PlateSolveProgress& stage : ended) {
        main_window_.log().info(
            stage.stage == PlateSolveProgress::Stage::catalogue
                ? tr("%1: %2.").arg(solving_, catalogue_summary_text(stage.catalogue))
                : tr("%1: %n star(s) found in the image.", nullptr,
                     static_cast<int>(stage.image_stars))
                      .arg(solving_));
    }
    if (!fresh) {
        return;
    }
    if (window_ != nullptr) {
        window_->show_progress(figures);
    }
    emit progress(plate_solve_progress_text(figures));
}

} // namespace starbench::app
