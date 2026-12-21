// SPDX-License-Identifier: GPL-3.0-or-later

#include "channel_commands.h"

#include "background.h"
#include "channel_dialog.h"
#include "channel_split_window.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_window.h"
#include "source_texts.h"
#include "status_line.h"
#include "tool_panel.h"

#include <starbench/channels.h>
#include <starbench/dual_band.h>
#include <starbench/lrgb_combine.h>
#include <starbench/pixel_math_images.h>
#include <starbench/result_metadata.h>
#include <starbench/sample_range.h>
#include <starbench/sky_mosaic.h>

#include <QAction>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>

#include <algorithm>
#include <any>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

QString channel_word(std::size_t channel) {
    switch (channel) {
    case 0:
        return ChannelCommands::tr("red");
    case 1:
        return ChannelCommands::tr("green");
    default:
        return ChannelCommands::tr("blue");
    }
}

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

/// A result the engine made from the composite of an image, which has no header, gets the
/// image's header as result_metadata gives it for a result of the same pixels (every keyword,
/// the astrometric solution too), before the HISTORY entries the engine wrote.
void take_header(Image& result, const ImageMetadata& header, std::size_t width,
                 std::size_t height) {
    const MetadataSource source{&header, {}, width, height};
    ImageMetadata made =
        result_metadata(std::span(&source, 1), result.width(), result.height()).metadata;
    const auto& written = result.metadata().keywords;
    made.keywords.insert(made.keywords.end(), written.begin(), written.end());
    result.metadata().keywords = std::move(made.keywords);
}

} // namespace

ChannelCommands::ChannelCommands(MainWindow& window, QMenu& menu)
    : QObject(&window), window_(window) {
    setObjectName(QStringLiteral("channel_commands"));
    menu_ = menu.addMenu(tr("C&hannels"));
    menu_->setObjectName(QStringLiteral("channels_menu"));
    // Each entry runs its command of the list of processes, whose summary is its status tip.
    const auto add = [this](const QString& text, std::string_view identifier) {
        QAction* action = menu_->addAction(text, this, [this, identifier] { run(identifier); });
        action->setObjectName(to_qstring(identifier));
        action->setStatusTip(find_entry(identifier).summary());
        return action;
    };
    combine_ = add(tr("&Combine Channels..."), "combine_channels");
    menu_->addSeparator();
    split_ = add(tr("&Split Channels..."), "split_channels");
    luminance_ = add(tr("Extract L&uminance"), "extract_luminance");
    connect(menu_, &QMenu::aboutToShow, this, &ChannelCommands::update_actions);
    connect(&window_, &MainWindow::active_image_changed, this, &ChannelCommands::update_actions);
    update_actions();
}

bool ChannelCommands::run(std::string_view identifier) {
    const CatalogueCommand* command = find_command(identifier);
    if (command == nullptr) {
        return false;
    }
    bool acted = true;
    if (identifier == "combine_channels") {
        open_combine_window();
    } else if (identifier == "split_channels") {
        acted = open_split_window() != nullptr;
    } else if (identifier == "extract_luminance") {
        acted = extract_active(false);
    } else {
        return false;
    }
    if (acted) {
        window_.tool_panel().note_used(*command);
    }
    return acted;
}

void ChannelCommands::update_actions() {
    ImageWindow* active = window_.active_image_window();
    const bool colour = active != nullptr && active->session().image() &&
                        active->session().image()->channels() == colour_channel_count;
    split_->setEnabled(colour);
    luminance_->setEnabled(colour);
}

ImageWindow* ChannelCommands::active_colour_image() {
    // Said in the status line and in the console: a command that does nothing must say why
    // where it is still read after the status line has moved on.
    const auto refuse = [this](const QString& text) {
        window_.status_line().showMessage(text, 8000);
        window_.log().warning(text);
        return nullptr;
    };
    ImageWindow* active = window_.active_image_window();
    if (active == nullptr) {
        return refuse(tr("There is no image to take apart."));
    }
    const std::shared_ptr<const Image>& image = active->session().image();
    if (!image || image->channels() != colour_channel_count) {
        return refuse(tr("%1 is not a colour image: it has %n channel(s).", nullptr,
                         image ? static_cast<int>(image->channels()) : 0)
                          .arg(active->session().name()));
    }
    return active;
}

ImageWindow* ChannelCommands::open_result(RenderedDocument document, const QString& base,
                                          const ImageOrigin& origin) {
    return window_.open_made_image(std::move(document), base, origin);
}

ChannelCombineWindow* ChannelCommands::combine_window() const { return combine_window_; }

ChannelCombineWindow* ChannelCommands::open_combine_window() {
    if (combine_window_ != nullptr) {
        window_.show_tool_window(combine_window_);
        return combine_window_;
    }
    auto* combine_window = new ChannelCombineWindow(
        window_.pool_, [this](ChannelResult result) { finished(std::move(result)); });
    combine_window_ = combine_window;
    combine_window->set_open_images(window_.image_windows());
    // Floating as a process window, at the size its contents ask for and resizable by hand.
    window_.open_tool_window(combine_window, QStringLiteral("combine_channels"), true,
                             combine_window->sizeHint());
    // The lists follow the open images.
    connect(&window_.workspace(), &QMdiArea::subWindowActivated, combine_window, [this] {
        if (combine_window_ != nullptr) {
            combine_window_->set_open_images(window_.image_windows());
        }
    });
    return combine_window;
}

ImageWindow* ChannelCommands::finished(ChannelResult result, const QString& base) {
    ImageWindow* opened = open_result(std::move(*result.document),
                                      base.isEmpty() ? result.name : base, result.origin);
    window_.log().info(
        tr("Combined channels as %1: %2.").arg(opened->session().name(), result.report));
    for (const QString& note : result.notes) {
        window_.log().warning(tr("%1: %2").arg(opened->session().name(), note));
    }
    return opened;
}

void ChannelCommands::combine(ChannelCombination combination, const QString& base, bool english,
                              Joined done) {
    // The name and history of the new image are in the user's language, the texts given to done
    // follow english: the description of the mix too.
    const TranslatedTexts translated;
    QString english_report;
    if (english) {
        // Texts of the Combine Channels window, which a scope reaches only when asked to.
        const SourceTexts texts(true, SourceTexts::Reach::everywhere);
        english_report = channel_combination_texts(combination).report;
    }
    ++running_;
    combine_channel_images(
        window_.pool_, this, std::move(combination),
        [this, base, english, english_report,
         done = std::move(done)](std::optional<ChannelResult> result, const QString& problem) {
            --running_;
            if (!result) {
                const SourceTexts texts(english);
                done({}, tr("The channels could not be combined: %1").arg(problem), {});
                return;
            }
            const QStringList notes = result->notes;
            QString report = result->report;
            if (english) {
                // The report ends with the time it took: "<mix> in <seconds> s".
                const QString seconds = report.section(QLatin1Char(' '), -2, -2);
                const SourceTexts texts(true, SourceTexts::Reach::everywhere);
                report = ChannelCombineWindow::tr("%1 in %2 s").arg(english_report, seconds);
            }
            ImageWindow* opened = finished(std::move(*result), base);
            const SourceTexts texts(english);
            done({opened}, tr("Combined channels as %1: %2.").arg(opened->session().name(), report),
                 notes);
        });
}

bool ChannelCommands::makes_new_images(std::string_view identifier) {
    return identifier == lrgb_process_identifier || identifier == dual_band_identifier ||
           identifier == pixel_math_identifier || identifier == join_fields_identifier;
}

void ChannelCommands::make_new_images(ProcessWindow& window) {
    if (!window.makes_new_image() || !makes_new_images(window.process().declaration().identifier)) {
        return;
    }
    const QPointer<ProcessWindow> guarded(&window);
    const QString process = to_qstring(window.process().declaration().label);
    // Pixel Math's report holds only what its new image holds outside 0 to 1, which is a
    // problem to show.
    const bool range_report = window.process().declaration().identifier == pixel_math_identifier;
    make_new_images(window.target(), window.process(), window.form().parameters(), QString(), false,
                    [this, guarded, process, range_report](const std::vector<ImageWindow*>& opened,
                                                           const QString& text,
                                                           const QStringList& report) {
                        const bool warned = range_report && !report.isEmpty();
                        const QString entry = tr("%1: %2").arg(process, text);
                        if (opened.empty() || warned) {
                            window_.log().warning(entry);
                        } else {
                            window_.log().info(entry);
                        }
                        if (guarded) {
                            guarded->show_new_image_outcome(text, opened.empty(), warned);
                        }
                    });
}

void ChannelCommands::make_new_images(ImageSession* source, const Process& process,
                                      const ParameterSet& parameters, const QString& base,
                                      bool english, Joined done) {
    // The names and histories of the new images are in the user's language; only the texts
    // given to done follow english.
    const TranslatedTexts translated;
    const std::string_view identifier = process.declaration().identifier;
    if (identifier == lrgb_process_identifier) {
        make_lrgb_image(parameters, base, english, std::move(done));
    } else if (identifier == dual_band_identifier) {
        separate_dual_band(source, parameters, base, english, std::move(done));
    } else if (identifier == pixel_math_identifier) {
        make_pixel_math_image(source, parameters, base, english, std::move(done));
    } else if (identifier == join_fields_identifier) {
        join(parameters, std::move(done), base, english);
    } else {
        const SourceTexts texts(english);
        done({}, tr("%1 makes no new images.").arg(to_qstring(process.declaration().label)), {});
    }
}

void ChannelCommands::join(const ParameterSet& parameters, Joined done, const QString& base,
                           bool english) {
    // The name and history of the mosaic are in the user's language; only the texts given to
    // done follow english.
    const TranslatedTexts translated;
    // The fields as they are now, with their documents' headers (a render has none).
    std::vector<FieldImage> fields;
    QStringList names;
    for (const std::string& name : field_names(parameters.text(fields_parameter))) {
        const ImageSession* session = window_.open_session_named(QString::fromStdString(name));
        if (session == nullptr || !session->image()) {
            const SourceTexts texts(english);
            done({},
                 tr("The mosaic was not made: the field %1 is not open.")
                     .arg(QString::fromStdString(name)),
                 {});
            return;
        }
        fields.push_back(
            FieldImage{name, session->image(),
                       std::make_shared<const ImageMetadata>(session->document().metadata())});
        names << QString::fromStdString(name);
    }
    if (fields.empty()) {
        const SourceTexts texts(english);
        done({}, tr("The mosaic was not made: choose the fields to join."), {});
        return;
    }
    const auto origin = ImageOrigin::from(
        [&] { return tr("the mosaic of %1").arg(names.join(QStringLiteral(", "))); });
    const QString& origin_said = english ? origin.english : origin.shown;
    const auto start = std::chrono::steady_clock::now();
    auto notes = std::make_shared<std::vector<std::string>>();
    struct Made {
        std::shared_ptr<RenderedDocument> mosaic;
        std::shared_ptr<RenderedDocument> coverage;
        std::shared_ptr<RenderedDocument> field_index;
        std::vector<std::string> report;
    };
    ++running_;
    run_in_background<std::shared_ptr<Made>>(
        window_.pool_, this,
        [fields = std::move(fields), parameters,
         notes](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.progress = progress;
            context.cautions = [&notes](std::string_view note) { notes->emplace_back(note); };
            JoinedFields joined = starbench::join_fields(fields, join_options(parameters), context);
            auto made = std::make_shared<Made>();
            made->report = join_report_lines(joined.report);
            made->mosaic = std::make_shared<RenderedDocument>(
                make_rendered_document(std::move(joined.mosaic)));
            if (!joined.coverage.empty()) {
                made->coverage = std::make_shared<RenderedDocument>(
                    make_rendered_document(std::move(joined.coverage)));
                made->field_index = std::make_shared<RenderedDocument>(
                    make_rendered_document(std::move(joined.field_index)));
            }
            return made;
        },
        [this, done = std::move(done), origin, origin_said, notes, start, base,
         english](Outcome<std::shared_ptr<Made>> outcome) {
            --running_;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                const SourceTexts texts(english);
                done({}, tr("The mosaic was not made: %1").arg(failure->message), {});
                return;
            }
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            Made& made = *std::get<std::shared_ptr<Made>>(outcome);
            std::vector<ImageWindow*> opened{open_result(
                std::move(*made.mosaic), base.isEmpty() ? QStringLiteral("Mosaic") : base, origin)};
            const QString name = opened.front()->session().name();
            if (made.coverage) {
                opened.push_back(open_result(
                    std::move(*made.coverage), name + QStringLiteral("_coverage"),
                    ImageOrigin::from([&] { return tr("the coverage of %1").arg(name); })));
                opened.push_back(open_result(
                    std::move(*made.field_index), name + QStringLiteral("_fields"),
                    ImageOrigin::from([&] { return tr("the field index of %1").arg(name); })));
            }
            QStringList report;
            for (const std::string& line : made.report) {
                report << QString::fromStdString(line);
                window_.log().info(tr("%1: %2").arg(name, report.back()));
            }
            for (const std::string& note : *notes) {
                report << QString::fromStdString(note);
                window_.log().warning(tr("%1: %2").arg(name, report.back()));
            }
            const QString text = [&] {
                const SourceTexts texts(english);
                return tr("Made %1 from %2 in %3 s.")
                    .arg(name, origin_said)
                    .arg(seconds, 0, 'f', 2);
            }();
            done(opened, text, report);
        });
}

void ChannelCommands::make_pixel_math_image(ImageSession* source, const ParameterSet& parameters,
                                            const QString& base, bool english, Joined done) {
    if (source == nullptr || !source->image()) {
        const SourceTexts texts(english);
        done({}, tr("There is no image to compute the new image from."), {});
        return;
    }
    // The target and the images the expression names as they are now, the target with its
    // document's header (a render has none).
    const std::shared_ptr<const Image> image = source->image();
    auto header = std::make_shared<const ImageMetadata>(source->document().metadata());
    const QString name = source->name();
    using Read = std::map<std::string, std::shared_ptr<const Image>, std::less<>>;
    auto images = std::make_shared<Read>();
    for (const std::string& read : find_process(pixel_math_identifier)->images_read(parameters)) {
        const ImageSession* session = window_.open_session_named(QString::fromStdString(read));
        if (session == nullptr || !session->image()) {
            const SourceTexts texts(english);
            done({},
                 tr("The new image was not made: %1")
                     .arg(to_qstring(pixel_math_missing_image(read))),
                 {});
            return;
        }
        images->emplace(read, session->image());
    }
    const auto start = std::chrono::steady_clock::now();
    ++running_;
    // What the new image holds outside 0 to 1 (starbench/sample_range.h), read on the GUI thread
    // only after the work has ended.
    using Range = std::shared_ptr<const SampleRangeFindings>;
    auto range = std::make_shared<Range>();
    using Result = std::shared_ptr<RenderedDocument>;
    run_in_background<Result>(
        window_.pool_, this,
        [image, header, images, parameters, range](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.progress = progress;
            context.images = [images](std::string_view read) -> std::shared_ptr<const Image> {
                const auto found = images->find(read);
                return found == images->end() ? nullptr : found->second;
            };
            context.findings = [range](const std::any& found) {
                if (const auto* findings = std::any_cast<Range>(&found)) {
                    *range = *findings;
                }
            };
            Image made = pixel_math_new_image(*image, parameters, context);
            take_header(made, *header, image->width(), image->height());
            return std::make_shared<RenderedDocument>(make_rendered_document(std::move(made)));
        },
        [this, done = std::move(done), name, start, base, english, range](Outcome<Result> outcome) {
            --running_;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                const SourceTexts texts(english);
                done({}, tr("The new image was not made: %1").arg(failure->message), {});
                return;
            }
            ImageWindow* opened = open_result(
                std::move(*std::get<Result>(outcome)),
                base.isEmpty() ? QStringLiteral("%1_pixel_math").arg(name_without_extension(name))
                               : base,
                ImageOrigin::from([&] { return tr("the Pixel Math result of %1").arg(name); }));
            const SourceTexts texts(english);
            QString text = tr("Made %1 from %2 in %3 s; %2 stays as it is.")
                               .arg(opened->session().name(), name)
                               .arg(seconds_since(start), 0, 'f', 2);
            // Samples outside 0 to 1: below the line, and the engine's cautions in the report.
            QStringList report;
            if (*range != nullptr) {
                if (const QString warning = ProcessWindow::sample_range_message(**range);
                    !warning.isEmpty()) {
                    text += QLatin1Char('\n') + warning;
                }
                for (const std::string& caution : (*range)->warnings) {
                    report << to_qstring(caution);
                }
            }
            // As data for a caller that reads it while done runs (new_image_findings).
            if (*range != nullptr) {
                new_image_findings_ = *range;
            }
            done({opened}, text, report);
            new_image_findings_.reset();
        });
}

void ChannelCommands::make_lrgb_image(const ParameterSet& parameters, const QString& base,
                                      bool english, Joined done) {
    // The images the settings name, as they are now, with their documents' headers (a render
    // has none).
    struct Named {
        std::shared_ptr<const Image> image;
        std::shared_ptr<const ImageMetadata> header;
    };
    auto images = std::make_shared<std::map<std::string, Named, std::less<>>>();
    QStringList names;
    for (const std::string& name : find_process(lrgb_process_identifier)->images_read(parameters)) {
        const ImageSession* session = window_.open_session_named(QString::fromStdString(name));
        if (session == nullptr || !session->image()) {
            const SourceTexts texts(english);
            done({},
                 tr("The new image was not made: it reads the image %1, which is not open.")
                     .arg(QString::fromStdString(name)),
                 {});
            return;
        }
        images->emplace(name, Named{session->image(), std::make_shared<const ImageMetadata>(
                                                          session->document().metadata())});
        names << QString::fromStdString(name);
    }
    const auto origin = ImageOrigin::from(
        [&] { return tr("the LRGB combination of %1").arg(names.join(QStringLiteral(", "))); });
    const QString& origin_said = english ? origin.english : origin.shown;
    const auto start = std::chrono::steady_clock::now();
    auto notes = std::make_shared<std::vector<std::string>>();
    ++running_;
    run_in_background<std::shared_ptr<RenderedDocument>>(
        window_.pool_, this,
        [images, parameters, notes](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.progress = progress;
            context.messages = [&notes](std::string_view note) { notes->emplace_back(note); };
            context.images = [images](std::string_view name) -> std::shared_ptr<const Image> {
                const auto found = images->find(name);
                return found == images->end() ? nullptr : found->second.image;
            };
            const HeaderSource headers = [images](std::string_view name) -> const ImageMetadata* {
                const auto found = images->find(name);
                return found == images->end() ? nullptr : found->second.header.get();
            };
            Image result = lrgb_combine(parameters, context, headers);
            return std::make_shared<RenderedDocument>(make_rendered_document(std::move(result)));
        },
        [this, done = std::move(done), origin, origin_said, notes, start, base,
         english](Outcome<std::shared_ptr<RenderedDocument>> outcome) {
            --running_;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                const SourceTexts texts(english);
                done({}, tr("The new image was not made: %1").arg(failure->message), {});
                return;
            }
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            ImageWindow* opened =
                open_result(std::move(*std::get<std::shared_ptr<RenderedDocument>>(outcome)),
                            base.isEmpty() ? QStringLiteral("LRGB") : base, origin);
            QStringList report;
            for (const std::string& note : *notes) {
                report << QString::fromStdString(note);
                window_.log().warning(tr("%1: %2").arg(opened->session().name(), report.back()));
            }
            const QString text = [&] {
                const SourceTexts texts(english);
                return tr("Made %1 from %2 in %3 s.")
                    .arg(opened->session().name(), origin_said)
                    .arg(seconds, 0, 'f', 2);
            }();
            done({opened}, text, report);
        });
}

ChannelSplitWindow* ChannelCommands::split_window() const { return split_window_; }

void ChannelCommands::update_split_window() {
    if (split_window_ == nullptr) {
        return;
    }
    ImageWindow* active = window_.active_image_window();
    const bool colour = active != nullptr && active->session().image() &&
                        active->session().image()->channels() == colour_channel_count;
    split_window_->set_source(colour ? active->session().name() : QString());
}

ChannelSplitWindow* ChannelCommands::open_split_window() {
    if (active_colour_image() == nullptr) {
        return nullptr;
    }
    if (split_window_ != nullptr) {
        window_.show_tool_window(split_window_);
        return split_window_;
    }
    auto* split_window = new ChannelSplitWindow([this](const ChannelSplitRequest& request) {
        QStringList names;
        for (const QString& name : request.names) {
            names << name;
        }
        split_active(request.space, request.wanted, names);
    });
    split_window_ = split_window;
    update_split_window();
    // Floating as a process window, of the size its contents need: nothing in it gains from
    // more room.
    window_.open_tool_window(split_window, QStringLiteral("split_channels"), false);
    // The image that is split is the active one.
    connect(&window_, &MainWindow::active_image_changed, split_window,
            [this] { update_split_window(); });
    return split_window;
}

bool ChannelCommands::split_active(ColourSpace space, std::array<bool, colour_channel_count> wanted,
                                   const QStringList& given) {
    ImageWindow* source = active_colour_image();
    if (source == nullptr) {
        return false;
    }
    const std::shared_ptr<const Image> image = source->session().image();
    auto header = std::make_shared<const ImageMetadata>(source->session().document().metadata());
    const QString name = source->session().name();
    const auto start = std::chrono::steady_clock::now();
    ++running_;
    window_.status_line().showMessage(tr("Splitting %1...").arg(name));
    using Documents = std::shared_ptr<std::vector<RenderedDocument>>;
    run_in_background<Documents>(
        window_.pool_, this,
        [image, header, space,
         text = name.toStdString()](const std::function<void(double)>& /*progress*/) {
            auto documents = std::make_shared<std::vector<RenderedDocument>>();
            for (Image& channel : split_channels(*image, text, space)) {
                take_header(channel, *header, image->width(), image->height());
                documents->push_back(make_rendered_document(std::move(channel)));
            }
            return documents;
        },
        [this, name, space, wanted, given, start](Outcome<Documents> outcome) {
            --running_;
            window_.status_line().clearMessage();
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                window_.log().error(tr("%1 could not be split: %2").arg(name, failure->message));
                return;
            }
            std::vector<RenderedDocument>& documents = *std::get<Documents>(outcome);
            const QString base = name_without_extension(name);
            QStringList names;
            for (std::size_t c = 0; c < documents.size(); ++c) {
                if (!wanted[c]) {
                    continue;
                }
                const QString given_name = c < static_cast<std::size_t>(given.size())
                                               ? given[static_cast<int>(c)]
                                               : QString();
                const auto origin = ImageOrigin::from([&] {
                    return space == ColourSpace::rgb
                               ? tr("the %1 channel of %2").arg(channel_word(c), name)
                               : tr("%1 of %2 in %3")
                                     .arg(colour_component_label(space, c), name,
                                          colour_space_label(space));
                });
                ImageWindow* opened = open_result(
                    std::move(documents[c]),
                    !given_name.isEmpty()
                        ? given_name
                        : QStringLiteral("%1_%2").arg(
                              base, to_qstring(colour_space_info(space).components[c].suffix)),
                    origin);
                names << opened->session().name();
            }
            window_.log().info(tr("Split %1 into %2 in %3 s.")
                                   .arg(name, names.join(QStringLiteral(", ")))
                                   .arg(seconds_since(start), 0, 'f', 2));
        });
    return true;
}

bool ChannelCommands::extract_active(bool lightness) {
    ImageWindow* source = active_colour_image();
    if (source == nullptr) {
        return false;
    }
    const std::shared_ptr<const Image> image = source->session().image();
    auto header = std::make_shared<const ImageMetadata>(source->session().document().metadata());
    const QString name = source->session().name();
    const LuminanceKind kind = lightness ? LuminanceKind::lightness : LuminanceKind::luminance;
    const auto start = std::chrono::steady_clock::now();
    ++running_;
    using Document = std::shared_ptr<RenderedDocument>;
    run_in_background<Document>(
        window_.pool_, this,
        [image, header, kind,
         text = name.toStdString()](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.progress = progress;
            Image extracted = extract_luminance(*image, text, kind, context);
            take_header(extracted, *header, image->width(), image->height());
            return std::make_shared<RenderedDocument>(make_rendered_document(std::move(extracted)));
        },
        [this, name, lightness, start](Outcome<Document> outcome) {
            --running_;
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                window_.log().error(tr("The %1 of %2 could not be extracted: %3")
                                        .arg(lightness ? tr("lightness") : tr("luminance"), name,
                                             failure->message));
                return;
            }
            const QString base = name_without_extension(name);
            ImageWindow* opened =
                lightness
                    ? open_result(
                          std::move(*std::get<Document>(outcome)), tr("%1_lightness").arg(base),
                          ImageOrigin::from([&] { return tr("the lightness of %1").arg(name); }))
                    : open_result(
                          std::move(*std::get<Document>(outcome)), tr("%1_luminance").arg(base),
                          ImageOrigin::from([&] { return tr("the luminance of %1").arg(name); }));
            window_.log().info(tr("Extracted %1 from %2 in %3 s.")
                                   .arg(opened->session().name(), name)
                                   .arg(seconds_since(start), 0, 'f', 2));
        });
    return true;
}

void ChannelCommands::separate_dual_band(ImageSession* source, const ParameterSet& parameters,
                                         const QString& base, bool english, Joined done) {
    if (source == nullptr) {
        const SourceTexts texts(english);
        done({}, tr("There is no image to separate."), {});
        return;
    }
    const std::shared_ptr<const Image> image = source->image();
    const QString name = source->name();
    if (!image || image->channels() != colour_channel_count) {
        const SourceTexts texts(english);
        done({},
             tr("%1 is not a colour image: it has %n channel(s).", nullptr,
                image ? static_cast<int>(image->channels()) : 0)
                 .arg(name),
             {});
        return;
    }
    auto header = std::make_shared<const ImageMetadata>(source->document().metadata());
    const auto start = std::chrono::steady_clock::now();
    ++running_;
    window_.status_line().showMessage(tr("Separating H-alpha and O III of %1...").arg(name));
    struct Lines {
        std::vector<RenderedDocument> documents;
        std::vector<std::string> report;
    };
    using Result = std::shared_ptr<Lines>;
    run_in_background<Result>(
        window_.pool_, this,
        [image, header, parameters,
         text = name.toStdString()](const std::function<void(double)>& progress) {
            ExecutionContext context;
            context.progress = progress;
            DualBandSeparation separated =
                starbench::separate_dual_band(*image, text, parameters, context);
            auto lines = std::make_shared<Lines>();
            lines->report = dual_band_report(separated.solution);
            for (Image* line : {&separated.h_alpha, &separated.oiii}) {
                take_header(*line, *header, image->width(), image->height());
                // The line's own filter, not the dual-band filter of the image's header.
                auto& keywords = line->metadata().keywords;
                const auto last = std::find_if(
                    keywords.rbegin(), keywords.rend(),
                    [](const HeaderKeyword& keyword) { return keyword.name == "FILTER"; });
                if (last != keywords.rend()) {
                    const HeaderKeyword own = *last;
                    std::erase_if(keywords, [](const HeaderKeyword& keyword) {
                        return keyword.name == "FILTER";
                    });
                    keywords.push_back(own);
                }
                lines->documents.push_back(make_rendered_document(std::move(*line)));
            }
            return lines;
        },
        [this, done = std::move(done), name, start, given = base,
         english](Outcome<Result> outcome) {
            --running_;
            window_.status_line().clearMessage();
            if (auto* failure = std::get_if<Failure>(&outcome)) {
                const SourceTexts texts(english);
                done({},
                     tr("H-alpha and O III of %1 were not separated: %2")
                         .arg(name, failure->message),
                     {});
                return;
            }
            Lines& lines = *std::get<Result>(outcome);
            const QString stem = given.isEmpty() ? name_without_extension(name) : given;
            ImageWindow* h_alpha =
                open_result(std::move(lines.documents[0]), QStringLiteral("%1_Ha").arg(stem),
                            ImageOrigin::from([&] { return tr("H-alpha of %1").arg(name); }));
            ImageWindow* oiii =
                open_result(std::move(lines.documents[1]), QStringLiteral("%1_OIII").arg(stem),
                            ImageOrigin::from([&] { return tr("O III of %1").arg(name); }));
            // The engine's sentences are English, as its messages are.
            QStringList report;
            for (const std::string& sentence : lines.report) {
                report << to_qstring(sentence);
                window_.log().info(report.back());
            }
            const SourceTexts texts(english);
            done({h_alpha, oiii},
                 tr("Separated %1 into %2 and %3 in %4 s.")
                     .arg(name, h_alpha->session().name(), oiii->session().name())
                     .arg(seconds_since(start), 0, 'f', 2),
                 report);
        });
}

} // namespace starbench::app
