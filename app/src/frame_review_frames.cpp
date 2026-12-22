// SPDX-License-Identifier: GPL-3.0-or-later

#include "frame_review_frames.h"

#include "display_stretch.h"
#include "file_io.h"

#include <starbench/colour_filter_array.h>
#include <starbench/debayer.h>
#include <starbench/frame_review_rules.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/star_field.h>
#include <starbench/star_measurement.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench::app::review {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(FrameReview)
};

/// The text of a keyword, trimmed; empty where there is none or it is no text.
QString keyword_string(const ImageMetadata& metadata, const char* name) {
    const QLatin1String wanted(name);
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (QString::fromStdString(keyword.name).compare(wanted, Qt::CaseInsensitive) != 0) {
            continue;
        }
        if (const auto* text = std::get_if<std::string>(&keyword.value)) {
            return to_qstring(*text).trimmed();
        }
        return {};
    }
    return {};
}

/// The number of a keyword (a number, or a text that is one); NaN where there is none.
double keyword_number(const ImageMetadata& metadata, const char* name) {
    const QLatin1String wanted(name);
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (QString::fromStdString(keyword.name).compare(wanted, Qt::CaseInsensitive) != 0) {
            continue;
        }
        if (const auto* number = std::get_if<double>(&keyword.value)) {
            return *number;
        }
        if (const auto* whole = std::get_if<std::int64_t>(&keyword.value)) {
            return static_cast<double>(*whole);
        }
        if (const auto* text = std::get_if<std::string>(&keyword.value)) {
            bool ok = false;
            const double value = to_qstring(*text).trimmed().toDouble(&ok);
            return ok ? value : std::nan("");
        }
        return std::nan("");
    }
    return std::nan("");
}

/// A moment of a header ("2026-09-14T21:03:12.5"), read as UTC; none if it is none.
std::optional<std::int64_t> moment_of(const QString& text) {
    if (text.isEmpty()) {
        return std::nullopt;
    }
    QString cleaned = text;
    if (cleaned.endsWith(QLatin1Char('Z'))) {
        cleaned.chop(1);
    }
    QDateTime moment = QDateTime::fromString(cleaned, Qt::ISODateWithMs);
    if (!moment.isValid()) {
        moment = QDateTime::fromString(cleaned.left(10), QStringLiteral("yyyy-MM-dd"));
    }
    if (!moment.isValid()) {
        return std::nullopt;
    }
    // The offset 0 (QTimeZone::utc() is newer than the Qt the program needs).
    moment.setTimeZone(QTimeZone(0));
    return moment.toMSecsSinceEpoch();
}

void throw_if_stopped(const std::atomic<bool>& stop) {
    if (stop.load()) {
        throw ProcessCancelled();
    }
}

/// The pattern of a single-channel frame, if it is a colour mosaic.
std::optional<CfaPattern> mosaic_pattern(const ImageMetadata& metadata, std::size_t channels,
                                         std::size_t height, const ImageFileInfo* file) {
    if (channels != 1) {
        return std::nullopt;
    }
    return read_cfa_pattern(metadata, channels, height, file).pattern;
}

/// Adds the frame block row by block row into the reduced copy (see the top of the header).
class Reducer {
  public:
    Reducer(std::size_t width, std::size_t height, std::size_t channels, std::size_t step,
            std::optional<CfaPattern> pattern, MosaicLook look)
        : width_(width), height_(height), step_(step), pattern_(pattern), look_(look) {
        if (pattern_) {
            inputs_ = 1;
            outputs_ = look == MosaicLook::colour ? 3 : 1;
        } else {
            inputs_ = channels >= 3 ? 3 : 1;
            outputs_ = inputs_;
        }
        const std::size_t columns = (width + step - 1) / step;
        const std::size_t rows = (height + step - 1) / step;
        image_ = Image(columns, rows, outputs_);
        sums_.assign(outputs_ * columns, 0.0);
        counts_.assign(outputs_ * columns, 0);
    }

    [[nodiscard]] std::size_t inputs() const noexcept { return inputs_; }

    /// Adds the band of block row band: row(channel, y) gives the samples of a row of the frame.
    void add_band(std::size_t band,
                  const std::function<const float*(std::size_t, std::size_t)>& row) {
        const std::size_t columns = image_.width();
        std::fill(sums_.begin(), sums_.end(), 0.0);
        std::fill(counts_.begin(), counts_.end(), 0U);
        const std::size_t first = band * step_;
        const std::size_t last = std::min(height_, first + step_);
        for (std::size_t channel = 0; channel < inputs_; ++channel) {
            for (std::size_t y = first; y < last; ++y) {
                const float* samples = row(channel, y);
                for (std::size_t block = 0; block < columns; ++block) {
                    const std::size_t x0 = block * step_;
                    const std::size_t x1 = std::min(width_, x0 + step_);
                    for (std::size_t x = x0; x < x1; ++x) {
                        const float value = samples[x];
                        if (!std::isfinite(value)) {
                            continue;
                        }
                        std::size_t output = channel;
                        if (pattern_) {
                            output = look_ == MosaicLook::colour
                                         ? pattern_->colour_index(CfaPattern::place(x, y))
                                         : 0;
                        }
                        sums_[output * columns + block] += value;
                        ++counts_[output * columns + block];
                    }
                }
            }
        }
        for (std::size_t output = 0; output < outputs_; ++output) {
            for (std::size_t block = 0; block < columns; ++block) {
                const std::size_t count = counts_[output * columns + block];
                image_.at(block, band, output) =
                    count > 0 ? static_cast<float>(sums_[output * columns + block] /
                                                   static_cast<double>(count))
                              : std::numeric_limits<float>::quiet_NaN();
            }
        }
    }

    [[nodiscard]] Image take() { return std::move(image_); }

  private:
    std::size_t width_;
    std::size_t height_;
    std::size_t step_;
    std::optional<CfaPattern> pattern_;
    MosaicLook look_;
    std::size_t inputs_ = 1;
    std::size_t outputs_ = 1;
    Image image_;
    std::vector<double> sums_;
    std::vector<std::size_t> counts_;
};

std::pair<std::int64_t, std::int64_t> file_key(const QString& path) {
    const QFileInfo info(path);
    return {info.size(), info.lastModified().toMSecsSinceEpoch()};
}

void finish(Reduced& reduced, Image image) {
    auto statistics = image_statistics(image);
    reduced.statistics = std::move(statistics);
    reduced.image = std::make_shared<const Image>(std::move(image));
}

QJsonValue number_json(double value) {
    return std::isfinite(value) ? QJsonValue(value) : QJsonValue();
}

/// A whole number of a record: a number without a fraction that a double holds exactly, and
/// not below 0 for a count; none otherwise (also where the field is missing).
std::optional<std::int64_t> json_whole(const QJsonValue& value, bool count) {
    constexpr double exact = 9007199254740992.0; // 2^53
    const double number = value.isDouble() ? value.toDouble() : std::nan("");
    if (!std::isfinite(number) || number != std::floor(number) || std::abs(number) > exact ||
        (count && number < 0.0)) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(number);
}

/// A measured value of a record: a number, or null for one that could not be measured (NaN);
/// none where the field is missing or holds anything else.
std::optional<double> json_measured(const QJsonValue& value) {
    if (value.isNull()) {
        return std::nan("");
    }
    if (value.isDouble() && std::isfinite(value.toDouble())) {
        return value.toDouble();
    }
    return std::nullopt;
}

/// The numbers of a record of the file by its path, if the record is whole and each field of
/// its kind: a damaged record is left out, and its frame measured anew.
std::optional<std::pair<QString, KeptNumbers>> record_of(const QJsonValue& value) {
    if (!value.isObject()) {
        return std::nullopt;
    }
    const QJsonObject entry = value.toObject();
    const QJsonValue path = entry.value(QStringLiteral("path"));
    const auto size = json_whole(entry.value(QStringLiteral("size")), false);
    const auto modified = json_whole(entry.value(QStringLiteral("modified")), false);
    const auto stars = json_whole(entry.value(QStringLiteral("stars")), true);
    const auto used = json_whole(entry.value(QStringLiteral("used")), true);
    const auto measured = json_whole(entry.value(QStringLiteral("measured")), true);
    const auto last_used = json_whole(entry.value(QStringLiteral("last_used")), true);
    const auto fwhm = json_measured(entry.value(QStringLiteral("fwhm")));
    const auto eccentricity = json_measured(entry.value(QStringLiteral("eccentricity")));
    const auto background = json_measured(entry.value(QStringLiteral("background")));
    const auto noise = json_measured(entry.value(QStringLiteral("noise")));
    const auto weight = json_measured(entry.value(QStringLiteral("weight")));
    if (!path.isString() || path.toString().isEmpty() || !size || !modified || !stars || !used ||
        !measured || !last_used || !fwhm || !eccentricity || !background || !noise || !weight) {
        return std::nullopt;
    }
    KeptNumbers kept;
    FrameNumbers& frame = kept.numbers;
    frame.size = *size;
    frame.modified = *modified;
    frame.stars = static_cast<std::size_t>(*stars);
    frame.used = static_cast<std::size_t>(*used);
    frame.fwhm = *fwhm;
    frame.eccentricity = *eccentricity;
    frame.background = *background;
    frame.noise = *noise;
    frame.weight = *weight;
    kept.measured = *measured;
    kept.used = *last_used;
    return std::pair<QString, KeptNumbers>{path.toString(), kept};
}

/// A mark of Measure Anew of the file, if whole.
std::optional<std::pair<QString, KeptNumbers>> mark_of(const QJsonValue& value) {
    const QJsonObject entry = value.toObject();
    const QJsonValue path = entry.value(QStringLiteral("path"));
    const auto time = json_whole(entry.value(QStringLiteral("time")), true);
    if (!value.isObject() || !path.isString() || path.toString().isEmpty() || !time) {
        return std::nullopt;
    }
    KeptNumbers mark;
    mark.forgotten = true;
    mark.forgotten_at = *time;
    return std::pair<QString, KeptNumbers>{path.toString(), mark};
}

/// The records and marks of the file of the numbers, whole ones only; none for a file of
/// another version (whose numbers are measured anew) or none at all. Where the file is there but
/// cannot be opened or read, unreadable says why (and nothing is returned).
std::vector<std::pair<QString, KeptNumbers>> records_of_file(const QString& path, bool& other,
                                                             QString& unreadable) {
    other = false;
    unreadable.clear();
    std::vector<std::pair<QString, KeptNumbers>> records;
    if (path.isEmpty()) {
        return records;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (file.exists()) {
            unreadable = file.errorString();
        }
        return records;
    }
    const QByteArray text = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        unreadable = file.errorString();
        return records;
    }
    const QJsonObject root = QJsonDocument::fromJson(text).object();
    if (root.value(QStringLiteral("version")).toInt() != numbers_version) {
        other = true;
        return records;
    }
    for (const QJsonValue& value : root.value(QStringLiteral("frames")).toArray()) {
        if (auto record = record_of(value)) {
            records.push_back(std::move(*record));
        }
    }
    for (const QJsonValue& value : root.value(QStringLiteral("forgotten")).toArray()) {
        if (auto mark = mark_of(value)) {
            records.push_back(std::move(*mark));
        }
    }
    return records;
}

/// Forgets numbers measured before the last mark of Measure Anew of their file.
void forget_older(KeptNumbers& kept) {
    if (!kept.forgotten && kept.measured < kept.forgotten_at) {
        kept.numbers = {};
        kept.measured = 0;
        kept.forgotten = true;
    }
}

/// Takes what the file holds of a path into what is kept here: the numbers measured later (what
/// is kept here where both are as new, with the later use of the same measurement), and the
/// later mark of Measure Anew, which forgets the numbers measured before it.
void merge(std::unordered_map<QString, KeptNumbers>& kept, const QString& path,
           const KeptNumbers& stored) {
    const auto found = kept.find(path);
    if (found == kept.end()) {
        forget_older(kept.emplace(path, stored).first->second);
        return;
    }
    KeptNumbers& here = found->second;
    if (!stored.forgotten) {
        if (here.forgotten || stored.measured > here.measured) {
            here.numbers = stored.numbers;
            here.measured = stored.measured;
            here.used = stored.used;
            here.forgotten = false;
        } else if (stored.measured == here.measured) {
            here.used = std::max(here.used, stored.used);
        }
    }
    here.forgotten_at = std::max(here.forgotten_at, stored.forgotten_at);
    forget_older(here);
}

std::unordered_map<QString, HandMark>& marks() {
    static std::unordered_map<QString, HandMark> marked;
    return marked;
}

} // namespace

FrameFacts read_facts(const QString& path) {
    FrameFacts facts;
    const auto [size, modified] = file_key(path);
    facts.size = size;
    facts.modified = modified;
    const ImageFileInfo info = inspect_image_header(to_path(path));
    facts.header = browser::file_header(info, path);
    facts.moment = moment_of(keyword_string(info.metadata, "DATE-OBS"));
    if (!facts.moment) {
        facts.moment = moment_of(keyword_string(info.metadata, "DATE-LOC"));
    }
    if (const auto signal = read_psf_signal(info.metadata, info.channels)) {
        facts.psf_signal = signal->channels;
    }
    for (std::size_t channel = 0; channel < info.channels; ++channel) {
        const std::string name = (channel < 10 ? "NOISE0" : "NOISE") + std::to_string(channel);
        const double noise = keyword_number(info.metadata, name.c_str());
        facts.noise.push_back(noise > 0.0 ? noise : std::nan(""));
    }
    facts.formula_exposure = ::starbench::review::formula_exposure(info.metadata);
    facts.airmass = ::starbench::review::airmass_of(info.metadata);
    facts.focus_temperature = keyword_number(info.metadata, "FOCTEMP");
    if (!std::isfinite(facts.focus_temperature)) {
        facts.focus_temperature = keyword_number(info.metadata, "FOCUSTEM");
    }
    return facts;
}

std::pair<double, double> psf_figures(const FrameFacts& facts, const FrameNumbers* numbers) {
    const double none = std::nan("");
    const std::size_t channels = facts.psf_signal.size();
    if (channels == 0) {
        return {none, none};
    }
    double weight = 0.0;
    double snr = 0.0;
    for (std::size_t channel = 0; channel < channels; ++channel) {
        double noise = channel < facts.noise.size() ? facts.noise[channel] : none;
        if (!std::isfinite(noise) && channels == 1 && numbers != nullptr &&
            facts.header.frame.cfa_pattern.isEmpty()) {
            noise = numbers->noise;
        }
        if (!(noise > 0.0) || !std::isfinite(noise)) {
            return {none, none};
        }
        weight += psf_signal_weight(facts.psf_signal[channel], noise);
        snr += psf_snr(facts.psf_signal[channel], noise);
    }
    return {weight / static_cast<double>(channels), snr / static_cast<double>(channels)};
}

std::size_t Reduced::bytes() const noexcept {
    return image ? image->sample_count() * sizeof(float) : 0;
}

std::size_t reduction_step(std::size_t width, std::size_t height, std::size_t longest_side,
                           bool mosaic) noexcept {
    const std::size_t longest = std::max<std::size_t>(1, longest_side);
    std::size_t step = std::max<std::size_t>(1, (std::max(width, height) + longest - 1) / longest);
    if (mosaic && step % 2 != 0) {
        ++step;
    }
    return step;
}

Reduced reduce_image(const Image& image, std::size_t longest_side, MosaicLook look,
                     const ImageFileInfo* file) {
    const auto pattern = mosaic_pattern(image.metadata(), image.channels(), image.height(), file);
    Reduced reduced;
    reduced.width = image.width();
    reduced.height = image.height();
    reduced.mosaic = pattern.has_value();
    reduced.look = look;
    reduced.step = reduction_step(image.width(), image.height(), longest_side, reduced.mosaic);
    Reducer reducer(image.width(), image.height(), image.channels(), reduced.step, pattern, look);
    const std::size_t bands = (image.height() + reduced.step - 1) / reduced.step;
    for (std::size_t band = 0; band < bands; ++band) {
        reducer.add_band(band, [&image](std::size_t channel, std::size_t y) {
            return image.plane(channel).data() + y * image.width();
        });
    }
    finish(reduced, reducer.take());
    return reduced;
}

Reduced read_reduced(const QString& path, std::size_t longest_side, MosaicLook look,
                     const std::atomic<bool>& stop) {
    const auto [size, modified] = file_key(path);
    const ImageRowReader rows(to_path(path));
    const ImageFileInfo& info = rows.info();
    Reduced reduced;
    if (!rows.direct()) {
        // Compressed or tiled: decoded whole, then reduced.
        throw_if_stopped(stop);
        const Image image = load_image(to_path(path));
        throw_if_stopped(stop);
        reduced = reduce_image(image, longest_side, look, &info);
    } else {
        const auto pattern = mosaic_pattern(info.metadata, info.channels, info.height, &info);
        reduced.width = info.width;
        reduced.height = info.height;
        reduced.mosaic = pattern.has_value();
        reduced.look = look;
        reduced.step = reduction_step(info.width, info.height, longest_side, reduced.mosaic);
        Reducer reducer(info.width, info.height, info.channels, reduced.step, pattern, look);
        const std::size_t bands = (info.height + reduced.step - 1) / reduced.step;
        std::vector<float> band_samples;
        for (std::size_t band = 0; band < bands; ++band) {
            throw_if_stopped(stop);
            const std::size_t first = band * reduced.step;
            const std::size_t count = std::min(info.height, first + reduced.step) - first;
            band_samples.resize(info.channels * count * info.width);
            rows.read_rows(first, count, band_samples);
            reducer.add_band(band, [&](std::size_t channel, std::size_t y) {
                return band_samples.data() + (channel * count + (y - first)) * info.width;
            });
        }
        finish(reduced, reducer.take());
    }
    reduced.size = size;
    reduced.modified = modified;
    return reduced;
}

std::shared_ptr<const Image> read_full(const QString& path, MosaicLook look,
                                       const std::atomic<bool>& stop) {
    const ImageFileInfo info = inspect_image_header(to_path(path));
    throw_if_stopped(stop);
    Image image = load_image(to_path(path));
    throw_if_stopped(stop);
    const auto pattern = mosaic_pattern(image.metadata(), image.channels(), image.height(), &info);
    if (pattern && look == MosaicLook::colour) {
        Debayering report;
        ExecutionContext context;
        context.cancel = &stop;
        image = debayer_image(image, *pattern, DebayerMethod::bilinear, report, false, context);
    }
    return std::make_shared<const Image>(std::move(image));
}

std::vector<DisplayTransfer> review_transfers(const std::vector<ChannelStatistics>& statistics,
                                              bool linked) {
    return choose_display_stretch(true, statistics, statistics.size(), {}, linked).transfers;
}

FrameNumbers measure_image(Image image, const std::atomic<bool>& stop, unsigned threads,
                           std::size_t sample, const ImageFileInfo* file) {
    FrameNumbers numbers;
    double widths = 1.0;
    if (mosaic_pattern(image.metadata(), image.channels(), image.height(), file)) {
        // Cells of 2 x 2 pixels, so that the pattern does not show as structure.
        const std::size_t width = image.width() / 2;
        const std::size_t height = image.height() / 2;
        Image cells(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                cells.at(x, y) =
                    0.25F * (image.at(2 * x, 2 * y) + image.at(2 * x + 1, 2 * y) +
                             image.at(2 * x, 2 * y + 1) + image.at(2 * x + 1, 2 * y + 1));
            }
        }
        cells.metadata() = image.metadata();
        image = std::move(cells);
        widths = 2.0;
    }
    throw_if_stopped(stop);
    ExecutionContext context;
    context.cancel = &stop;
    context.thread_limit = threads;
    StarDetectionOptions options;
    options.sample_stars = sample;
    const StarMeasurement measurement = measure_stars(image, options, context);
    const StarFieldSummary summary = summarise_star_field(measurement);
    numbers.stars = measurement.candidates;
    numbers.used = summary.used;
    numbers.fwhm = summary.fwhm.median * widths;
    numbers.eccentricity = summary.eccentricity.median;
    numbers.background = summary.background;
    numbers.noise = summary.noise;
    numbers.weight = frame_star_weight(measurement, summary);
    return numbers;
}

FrameNumbers measure_frame(const QString& path, const std::atomic<bool>& stop, unsigned threads,
                           std::size_t sample) {
    const auto [size, modified] = file_key(path);
    const ImageFileInfo info = inspect_image_header(to_path(path));
    throw_if_stopped(stop);
    Image image = load_image(to_path(path));
    throw_if_stopped(stop);
    FrameNumbers numbers = measure_image(std::move(image), stop, threads, sample, &info);
    numbers.size = size;
    numbers.modified = modified;
    return numbers;
}

std::size_t measuring_memory(std::size_t width, std::size_t height, std::size_t channels) noexcept {
    // The frame as loaded and the planes of the detection, some 24 bytes a pixel, with room.
    return width * height * (std::max<std::size_t>(1, channels) * sizeof(float) + 28);
}

NumbersStore::NumbersStore(QString file) : file_(std::move(file)) {}

void NumbersStore::set_clock(std::function<std::int64_t()> clock) { clock_ = std::move(clock); }

std::int64_t NumbersStore::now() const {
    return clock_ ? clock_() : QDateTime::currentMSecsSinceEpoch();
}

std::int64_t NumbersStore::next_use() {
    last_use_ = std::max(now(), last_use_ + 1);
    return last_use_;
}

void NumbersStore::read() {
    if (read_) {
        return;
    }
    read_ = true;
    bool other = false;
    // A file that cannot be read now is an empty one here; save refuses to write over it.
    QString unreadable;
    for (const auto& [path, stored] : records_of_file(file_, other, unreadable)) {
        merge(kept_, path, stored);
    }
    if (other) {
        // Numbers of another measurement are measured anew; the file is written over.
        changed_ = true;
    }
}

std::optional<FrameNumbers> NumbersStore::kept(const QString& path, std::int64_t size,
                                               std::int64_t modified) {
    read();
    const auto found = kept_.find(path);
    if (found == kept_.end() || found->second.forgotten || found->second.numbers.size != size ||
        found->second.numbers.modified != modified) {
        return std::nullopt;
    }
    // Used now: kept on disk too, so that the numbers used last are those kept.
    found->second.used = next_use();
    changed_ = true;
    return found->second.numbers;
}

void NumbersStore::keep(const QString& path, const FrameNumbers& numbers) {
    read();
    KeptNumbers& entry = kept_[path];
    entry.numbers = numbers;
    // Measured after the mark of Measure Anew of this run, also where the clock went back.
    entry.measured = std::max(now(), entry.forgotten_at);
    entry.used = next_use();
    entry.forgotten = false;
    changed_ = true;
}

void NumbersStore::forget(const QStringList& paths) {
    read();
    for (const QString& path : paths) {
        KeptNumbers& entry = kept_[path];
        // After the numbers it forgets, also where the clock has not moved on since.
        const std::int64_t time =
            std::max({now(), entry.forgotten_at, entry.forgotten ? 0 : entry.measured + 1});
        entry = KeptNumbers{};
        entry.forgotten = true;
        entry.forgotten_at = time;
        entry.used = next_use();
        changed_ = true;
    }
}

void NumbersStore::clear() {
    kept_.clear();
    file_.clear();
    read_ = true;
    changed_ = false;
}

void NumbersStore::set_file(const QString& path) {
    kept_.clear();
    file_ = path;
    read_ = false;
    changed_ = false;
}

QString NumbersStore::lock_file() const { return file_ + QStringLiteral(".lock"); }

bool NumbersStore::save(QString* problem) {
    if (file_.isEmpty()) {
        return false;
    }
    if (!changed_) {
        return true;
    }
    const auto refuse = [problem](const QString& why) {
        if (problem != nullptr) {
            *problem = why;
        }
        return false;
    };
    QDir().mkpath(QFileInfo(file_).absolutePath());
    // One run at a time reads, merges and writes; a lock left by a run that ended, or held
    // longer than a save takes, is taken over.
    QLockFile lock(lock_file());
    lock.setStaleLockTime(10000);
    if (!lock.tryLock(lock_wait_)) {
        return refuse(lock.error() == QLockFile::LockFailedError
                          ? Texts::tr("The numbers of the frames were not saved: another run of "
                                      "Starbench holds %1. They are saved with the next numbers.")
                                .arg(QDir::toNativeSeparators(lock_file()))
                          : Texts::tr("The numbers of the frames were not saved: the lock file %1 "
                                      "cannot be made. They are saved with the next numbers.")
                                .arg(QDir::toNativeSeparators(lock_file())));
    }
    // What other runs of the program wrote since this one read the file, taken in path by path
    // where newer. A file that is there but cannot be read is left as it is.
    bool other = false;
    QString unreadable;
    const auto records = records_of_file(file_, other, unreadable);
    if (!unreadable.isEmpty()) {
        return refuse(Texts::tr("The numbers of the frames were not saved: %1 cannot be read "
                                "(%2). They are saved with the next numbers.")
                          .arg(QDir::toNativeSeparators(file_), unreadable));
    }
    for (const auto& [path, stored] : records) {
        merge(kept_, path, stored);
    }
    // The marks of Measure Anew for forgotten_kept_for, also beside numbers measured since, and
    // the numbers used last, at most most_numbers_kept of them.
    const std::int64_t oldest_mark = now() - forgotten_kept_for;
    std::vector<std::pair<const QString, KeptNumbers>*> entries;
    std::vector<const std::pair<const QString, KeptNumbers>*> marks;
    for (auto at = kept_.begin(); at != kept_.end();) {
        KeptNumbers& kept = at->second;
        if (kept.forgotten_at != 0 && kept.forgotten_at < oldest_mark) {
            if (kept.forgotten) {
                at = kept_.erase(at);
                continue;
            }
            kept.forgotten_at = 0;
        }
        if (!kept.forgotten) {
            entries.push_back(&*at);
        }
        if (kept.forgotten_at != 0) {
            marks.push_back(&*at);
        }
        ++at;
    }
    std::sort(entries.begin(), entries.end(), [](const auto* a, const auto* b) {
        return a->second.used != b->second.used ? a->second.used > b->second.used
                                                : a->first < b->first;
    });
    std::sort(marks.begin(), marks.end(), [](const auto* a, const auto* b) {
        return a->second.forgotten_at != b->second.forgotten_at
                   ? a->second.forgotten_at > b->second.forgotten_at
                   : a->first < b->first;
    });
    QJsonArray frames;
    for (std::size_t k = 0; k < std::min(entries.size(), most_numbers_kept); ++k) {
        const auto* entry = entries[k];
        const FrameNumbers& frame = entry->second.numbers;
        QJsonObject object;
        object.insert(QStringLiteral("path"), entry->first);
        object.insert(QStringLiteral("size"), static_cast<double>(frame.size));
        object.insert(QStringLiteral("modified"), static_cast<double>(frame.modified));
        object.insert(QStringLiteral("measured"), static_cast<double>(entry->second.measured));
        object.insert(QStringLiteral("last_used"), static_cast<double>(entry->second.used));
        object.insert(QStringLiteral("stars"), static_cast<double>(frame.stars));
        object.insert(QStringLiteral("used"), static_cast<double>(frame.used));
        object.insert(QStringLiteral("fwhm"), number_json(frame.fwhm));
        object.insert(QStringLiteral("eccentricity"), number_json(frame.eccentricity));
        object.insert(QStringLiteral("background"), number_json(frame.background));
        object.insert(QStringLiteral("noise"), number_json(frame.noise));
        object.insert(QStringLiteral("weight"), number_json(frame.weight));
        frames.append(object);
    }
    QJsonArray forgotten;
    for (const auto* mark : marks) {
        QJsonObject object;
        object.insert(QStringLiteral("path"), mark->first);
        object.insert(QStringLiteral("time"), static_cast<double>(mark->second.forgotten_at));
        forgotten.append(object);
    }
    // The numbers beyond the most kept go; a mark beside them stays.
    for (std::size_t k = most_numbers_kept; k < entries.size(); ++k) {
        KeptNumbers& dropped = entries[k]->second;
        if (dropped.forgotten_at != 0) {
            dropped.numbers = {};
            dropped.measured = 0;
            dropped.forgotten = true;
        } else {
            const QString path = entries[k]->first;
            kept_.erase(path);
        }
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), numbers_version);
    root.insert(QStringLiteral("frames"), frames);
    root.insert(QStringLiteral("forgotten"), forgotten);
    QSaveFile file(file_);
    if (!file.open(QIODevice::WriteOnly)) {
        return refuse(Texts::tr("The numbers of the frames were not saved: %1 cannot be written "
                                "(%2). They are saved with the next numbers.")
                          .arg(QDir::toNativeSeparators(file_), file.errorString()));
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    if (!file.commit()) {
        return refuse(Texts::tr("The numbers of the frames were not saved: %1 cannot be written "
                                "(%2). They are saved with the next numbers.")
                          .arg(QDir::toNativeSeparators(file_), file.errorString()));
    }
    changed_ = false;
    return true;
}

NumbersStore& numbers_store() {
    // On the thread of the windows only.
    static NumbersStore store(standard_numbers_file());
    return store;
}

std::optional<FrameNumbers> kept_numbers(const QString& path, std::int64_t size,
                                         std::int64_t modified) {
    return numbers_store().kept(path, size, modified);
}

std::optional<FrameNumbers> kept_numbers(const QString& path) {
    const auto [size, modified] = file_key(path);
    return kept_numbers(path, size, modified);
}

void keep_numbers(const QString& path, const FrameNumbers& numbers) {
    numbers_store().keep(path, numbers);
}

void forget_numbers(const QStringList& paths) { numbers_store().forget(paths); }

void forget_numbers() { numbers_store().clear(); }

QString standard_numbers_file() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
        .filePath(QStringLiteral("frame_review_numbers.json"));
}

void set_numbers_file(const QString& path) { numbers_store().set_file(path); }

QString numbers_file() { return numbers_store().file(); }

bool save_numbers(QString* problem) { return numbers_store().save(problem); }

HandMark hand_mark(const QString& path) {
    const auto found = marks().find(path);
    return found == marks().end() ? HandMark::none : found->second;
}

void set_hand_mark(const QString& path, HandMark mark) {
    if (mark == HandMark::none) {
        marks().erase(path);
    } else {
        marks()[path] = mark;
    }
}

void forget_marks() { marks().clear(); }

QString subfolder_problem(const QString& name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        return Texts::tr("Give the subfolder a name.");
    }
    if (trimmed == QLatin1String(".") || trimmed == QLatin1String("..")) {
        return Texts::tr("“.” and “..” name no subfolder of their own.");
    }
    static const QString forbidden = QStringLiteral("/\\<>:\"|?*");
    for (const QChar character : name) {
        if (forbidden.contains(character) || character.unicode() < 32) {
            return Texts::tr("A folder's name cannot hold %1.")
                .arg(character.unicode() < 32 ? Texts::tr("control characters")
                                              : QString(character));
        }
    }
    if (name != trimmed || name.endsWith(QLatin1Char('.'))) {
        return Texts::tr("A folder's name cannot begin or end with a space, nor end with a dot.");
    }
    return {};
}

QStringList folders_of(const QStringList& files) {
    QStringList folders;
    for (const QString& file : files) {
        const QString folder = QFileInfo(file).absolutePath();
        if (!folders.contains(folder)) {
            folders << folder;
        }
    }
    return folders;
}

MoveOutcome move_into_subfolder(const QStringList& files, const QString& subfolder) {
    MoveOutcome outcome;
    outcome.problem = subfolder_problem(subfolder);
    if (!outcome.problem.isEmpty()) {
        return outcome;
    }
    // Every subfolder is looked at, and made, before any file moves.
    const QStringList folders = folders_of(files);
    for (const QString& folder : folders) {
        const QFileInfo place(QDir(folder).filePath(subfolder));
        if (place.exists() && !place.isDir()) {
            outcome.problem = Texts::tr("“%1” in %2 is a file, not a folder: nothing was moved.")
                                  .arg(subfolder, browser::shown_path(folder));
            return outcome;
        }
    }
    for (const QString& folder : folders) {
        const QString place = QDir(folder).filePath(subfolder);
        if (QFileInfo(place).isDir()) {
            continue;
        }
        if (!QDir(folder).mkdir(subfolder)) {
            outcome.problem =
                Texts::tr("The subfolder “%1” cannot be made in %2: nothing was moved.")
                    .arg(subfolder, browser::shown_path(folder));
            for (const QString& made : outcome.folders_made) {
                QDir().rmdir(made);
            }
            outcome.folders_made.clear();
            return outcome;
        }
        outcome.folders_made << QDir::cleanPath(place);
    }
    for (const QString& file : files) {
        const QFileInfo source(file);
        const QString name = source.fileName();
        const QString target = QDir::cleanPath(QDir(source.absolutePath()).filePath(subfolder) +
                                               QLatin1Char('/') + name);
        if (!source.exists()) {
            outcome.refused << Texts::tr("%1: no longer there").arg(name);
            continue;
        }
        if (QFileInfo::exists(target)) {
            outcome.refused << Texts::tr("%1: “%2” holds a file of that name").arg(name, subfolder);
            continue;
        }
        QFile moving(file);
        if (!moving.rename(target)) {
            outcome.refused << Texts::tr("%1: %2").arg(name, moving.errorString());
            continue;
        }
        outcome.moved.push_back(MovedFile{QDir::cleanPath(source.absoluteFilePath()), target});
    }
    return outcome;
}

MoveOutcome move_back(const std::vector<MovedFile>& moved, const QStringList& folders_made) {
    MoveOutcome outcome;
    for (const MovedFile& file : moved) {
        const QString name = QFileInfo(file.from).fileName();
        if (!QFileInfo::exists(file.to)) {
            outcome.refused << Texts::tr("%1: no longer in the subfolder").arg(name);
            continue;
        }
        if (QFileInfo::exists(file.from)) {
            outcome.refused << Texts::tr("%1: its old place holds another file").arg(name);
            continue;
        }
        QFile moving(file.to);
        if (!moving.rename(file.from)) {
            outcome.refused << Texts::tr("%1: %2").arg(name, moving.errorString());
            continue;
        }
        outcome.moved.push_back(MovedFile{file.to, file.from});
    }
    // Only a subfolder the move made, and only if nothing else lies in it.
    for (const QString& folder : folders_made) {
        QDir().rmdir(folder);
    }
    return outcome;
}

} // namespace starbench::app::review
