// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_icon_file.h"

#include "command_icons.h"
#include "file_io.h"
#include "image_session.h"

#include <starbench/version.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <variant>

namespace starbench::app {

namespace {

// Direct drags bypass the workspace's ProcessIcons collection. Image-specific settled
// values such as mask strokes belong to the original step, even for an imported icon.
bool image_specific_text(const ParameterDeclaration& parameter) {
    const auto* text = std::get_if<TextParameter>(&parameter.kind);
    return parameter.of_image && text && text->settled;
}

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::ProcessIcon)
};

const QString format_key = QStringLiteral("format");
const QString version_key = QStringLiteral("format_version");
const QString program_key = QStringLiteral("program_version");
const QString icons_key = QStringLiteral("icons");
const QString name_key = QStringLiteral("name");
const QString process_key = QStringLiteral("process");
const QString command_key = QStringLiteral("command");
const QString fields_key = QStringLiteral("fields");
const QString lists_key = QStringLiteral("lists");
const QString paths_key = QStringLiteral("paths");
const QString path_key = QStringLiteral("path");
const QString image_key = QStringLiteral("image");
const QString used_key = QStringLiteral("used");
const QString marked_key = QStringLiteral("marked");
const QString parameters_key = QStringLiteral("parameters");
const QString position_key = QStringLiteral("position");
const QString removed_key = QStringLiteral("removed_part");
const QString kept_model_key = QStringLiteral("kept_model");
const QString selection_key = QStringLiteral("selection");
const QString result_key = QStringLiteral("result");
/// The words of the file for the result of a process that makes a selection.
const QString result_selection = QStringLiteral("selection");
const QString result_mask_image = QStringLiteral("mask_image");

/// The words of the file for what becomes of the part taken out, in the order of RemovedPart.
const std::array<QString, 5> removed_words{
    QStringLiteral("discarded"), QStringLiteral("layer_added"), QStringLiteral("layer_screened"),
    QStringLiteral("image_added"), QStringLiteral("image_screened")};
/// The words of the file for what becomes of a fitted model, in the order of ModelKept.
const std::array<QString, 3> kept_model_words{
    QStringLiteral("none"), QStringLiteral("separate_image"), QStringLiteral("layer")};
/// The words of the file for how a selection combines, in the order of SelectionCombination.
const std::array<QString, 4> combination_words{QStringLiteral("replace"), QStringLiteral("add"),
                                               QStringLiteral("subtract"),
                                               QStringLiteral("intersect")};

/// The index of the word in the list, if it is one of them.
template <std::size_t count>
std::optional<int> word_index(const std::array<QString, count>& words, const QJsonValue& value) {
    const auto found = std::find(words.begin(), words.end(), value.toString());
    if (!value.isString() || found == words.end()) {
        return std::nullopt;
    }
    return static_cast<int>(found - words.begin());
}

/// Longest program version kept from a file.
constexpr qsizetype max_program_version_length = 100;

/// Most characters of a text, or of the points of a list, in the words about an icon.
constexpr qsizetype most_value_characters = 40;

/// The text on one line, shortened to most_value_characters with an ellipsis.
QString shortened(const QString& text) {
    const QString line = text.simplified();
    return line.size() <= most_value_characters
               ? line
               : line.left(most_value_characters - 1) + QChar(0x2026);
}

/// A value in words: on or off, the label of an option, a number with its unit, the number of
/// points with the points (shortened), or a text in quotation marks (shortened).
QString value_words(const ParameterDeclaration& parameter, const ParameterValue& value) {
    if (const bool* on = std::get_if<bool>(&value)) {
        return *on ? Texts::tr("on") : Texts::tr("off");
    }
    if (const auto* points = std::get_if<PointList>(&value)) {
        const QString shown = shortened(to_qstring(parameter_value_text(value)));
        return points->size() == 1 ? Texts::tr("1 point (%1)").arg(shown)
                                   : Texts::tr("%1 points (%2)").arg(points->size()).arg(shown);
    }
    if (std::holds_alternative<TextParameter>(parameter.kind)) {
        if (const auto* text = std::get_if<std::string>(&value)) {
            return Texts::tr("\u201C%1\u201D").arg(shortened(to_qstring(*text)));
        }
    }
    if (const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind)) {
        if (const auto* chosen = std::get_if<std::string>(&value)) {
            for (const ChoiceOption& option : choice_options(*choice)) {
                if (option.identifier == *chosen) {
                    return to_qstring(option.label);
                }
            }
        }
    }
    QString text;
    try {
        text = to_qstring(parameter_value_text(parameter, value));
    } catch (const ParameterError&) {
        return Texts::tr("a value of another type");
    }
    const std::string* unit = nullptr;
    if (const auto* real = std::get_if<RealParameter>(&parameter.kind)) {
        unit = &real->unit;
    } else if (const auto* integer = std::get_if<IntegerParameter>(&parameter.kind)) {
        unit = &integer->unit;
    }
    if (unit != nullptr && !unit->empty()) {
        text += QLatin1Char(' ') + to_qstring(*unit);
    }
    return text;
}

/// "Icon 3 ("Gentle stretch")", or "Icon 3" for an icon without a name.
QString icon_words(qsizetype number, const QString& name) {
    return name.isEmpty() ? Texts::tr("Icon %1").arg(number)
                          : Texts::tr("Icon %1 (\"%2\")").arg(number).arg(name);
}

/// A coordinate of a position: a whole number within the limits.
std::optional<int> coordinate(const QJsonValue& value) {
    if (!value.isDouble()) {
        return std::nullopt;
    }
    const double number = value.toDouble();
    if (!std::isfinite(number) || number != std::floor(number) ||
        std::abs(number) > process_icon_max_coordinate) {
        return std::nullopt;
    }
    return static_cast<int>(number);
}

/// Reads the single paths of a command's window into paths; what is wrong goes into wrong.
void read_paths(const IconCommand& command, const QJsonObject& texts,
                std::map<QString, QString>& paths, QStringList& wrong) {
    for (auto entry = texts.begin(); entry != texts.end(); ++entry) {
        const IconPath* path = command.find_path(entry.key());
        if (path == nullptr) {
            wrong << Texts::tr("%1 has no file or folder \"%2\"")
                         .arg(command.label(), entry.key().left(process_icon_max_name_length));
            continue;
        }
        const QString label = command.label_of(path->label);
        if (!entry.value().isString()) {
            wrong << Texts::tr("the value of %1 is not written as text").arg(label);
            continue;
        }
        if (entry.value().toString().size() > process_icon_max_path_length) {
            wrong << Texts::tr("the value of %1 is longer than %2 characters")
                         .arg(label)
                         .arg(process_icon_max_path_length);
            continue;
        }
        paths[entry.key()] = entry.value().toString();
    }
}

/// Reads the lists of files of a command's window into lists; what is wrong goes into wrong.
void read_lists(const IconCommand& command, const QJsonObject& values,
                std::map<QString, std::vector<IconListFile>>& lists, QStringList& wrong) {
    for (auto entry = values.begin(); entry != values.end(); ++entry) {
        const IconList* list = command.find_list(entry.key());
        if (list == nullptr) {
            wrong << Texts::tr("%1 has no list \"%2\"")
                         .arg(command.label(), entry.key().left(process_icon_max_name_length));
            continue;
        }
        const QString label = command.label_of(list->label);
        if (!entry.value().isArray()) {
            wrong << Texts::tr("the list %1 is not a list of files").arg(label);
            continue;
        }
        const QJsonArray files = entry.value().toArray();
        if (files.size() > process_icon_max_list_files) {
            wrong << Texts::tr("the list %1 has %2 files; at most %3 can be read")
                         .arg(label)
                         .arg(files.size())
                         .arg(process_icon_max_list_files);
            continue;
        }
        std::vector<IconListFile> read;
        read.reserve(static_cast<std::size_t>(files.size()));
        int marks = 0;
        QString problem;
        for (qsizetype i = 0; i < files.size() && problem.isEmpty(); ++i) {
            const QJsonObject file = files.at(i).toObject();
            const bool image = list->images && file.contains(image_key);
            const QJsonValue path = file.value(image ? image_key : path_key);
            const QJsonValue used = file.value(used_key);
            const QJsonValue marked = file.value(marked_key);
            if (!files.at(i).isObject() || (image && file.contains(path_key)) ||
                !path.isString() || path.toString().isEmpty() ||
                path.toString().size() > process_icon_max_path_length) {
                problem = Texts::tr("file %1 of the list %2 has no path, or one longer than %3 "
                                    "characters")
                              .arg(i + 1)
                              .arg(label)
                              .arg(process_icon_max_path_length);
            } else if ((!used.isUndefined() && (!used.isBool() || !list->used)) ||
                       (!marked.isUndefined() && (!marked.isBool() || !list->marked))) {
                problem = Texts::tr("file %1 of the list %2 has a state the list does not have")
                              .arg(i + 1)
                              .arg(label);
            } else {
                read.push_back(IconListFile{path.toString(), used.toBool(true),
                                            marked.toBool(false), image});
                marks += read.back().marked ? 1 : 0;
            }
        }
        if (problem.isEmpty() && marks > 1) {
            problem = Texts::tr("the list %1 marks more than one file").arg(label);
        }
        if (!problem.isEmpty()) {
            wrong << problem;
            continue;
        }
        lists[entry.key()] = std::move(read);
    }
}

/// Reads one icon; returns nothing and adds a problem if it is left out.
std::optional<ProcessIcon> read_icon(const QJsonValue& value, qsizetype number,
                                     const ProcessResolver& resolver, QStringList& problems) {
    if (!value.isObject()) {
        problems << Texts::tr("%1 was left out: it is not a process with its settings.")
                        .arg(icon_words(number, QString()));
        return std::nullopt;
    }
    const QJsonObject object = value.toObject();

    QString name;
    const QJsonValue name_value = object.value(name_key);
    if (!name_value.isUndefined()) {
        if (!name_value.isString()) {
            problems << Texts::tr("%1 was left out: its name is not text.")
                            .arg(icon_words(number, QString()));
            return std::nullopt;
        }
        name = clean_icon_name(name_value.toString());
    }
    const QString who = icon_words(number, name);

    // A process or a command, never both.
    const QJsonValue process_value = object.value(process_key);
    const QJsonValue command_value = object.value(command_key);
    if (!process_value.isUndefined() && !command_value.isUndefined()) {
        problems << Texts::tr("%1 was left out: it names both a process and a command.").arg(who);
        return std::nullopt;
    }
    const QJsonValue& named = command_value.isUndefined() ? process_value : command_value;
    if (!named.isString()) {
        problems << Texts::tr("%1 was left out: it does not name a process or a command.").arg(who);
        return std::nullopt;
    }
    const QString identifier = named.toString();
    const QByteArray identifier_bytes = identifier.toUtf8();
    const std::string_view identifier_view(identifier_bytes.constData(),
                                           static_cast<std::size_t>(identifier_bytes.size()));
    const Process* process = nullptr;
    const IconCommand* command = nullptr;
    if (!command_value.isUndefined()) {
        command = find_icon_command(identifier_view);
        if (command == nullptr) {
            problems << Texts::tr(
                            "%1 was left out: this version of Starbench has no command \"%2\" "
                            "whose settings an icon can keep.")
                            .arg(who, identifier.left(process_icon_max_name_length));
            return std::nullopt;
        }
    } else {
        process = resolver ? resolver(identifier_view) : find_process(identifier_view);
        if (process == nullptr) {
            problems << Texts::tr(
                            "%1 was left out: this version of Starbench has no process \"%2\".")
                            .arg(who, identifier.left(process_icon_max_name_length));
            return std::nullopt;
        }
    }
    const ProcessDeclaration& declaration =
        process != nullptr ? process->declaration() : command->declaration();
    const QString label = process != nullptr ? to_qstring(declaration.label) : command->label();
    // What the file does not list keeps the defaults, but a choice whose default changed keeps
    // the one it had before (stored_defaults): an icon written before the choice existed means
    // what it meant then.
    ParameterSet parameters =
        process != nullptr ? process->stored_parameters() : ParameterSet(declaration);

    const QJsonValue parameters_value = object.value(parameters_key);
    if (!parameters_value.isUndefined() && !parameters_value.isObject()) {
        problems << Texts::tr(
                        "%1 was left out: its settings are not a list of parameters with values.")
                        .arg(who);
        return std::nullopt;
    }
    QStringList wrong;
    const QJsonObject values = parameters_value.toObject();
    for (auto entry = values.begin(); entry != values.end(); ++entry) {
        const QString key = entry.key();
        const QByteArray key_bytes = key.toUtf8();
        const std::string_view key_view(key_bytes.constData(),
                                        static_cast<std::size_t>(key_bytes.size()));
        const ParameterDeclaration* parameter = declaration.find_parameter(key_view);
        if (parameter == nullptr) {
            wrong << Texts::tr("%1 has no parameter \"%2\"")
                         .arg(label, key.left(process_icon_max_name_length));
            continue;
        }
        if (image_specific_text(*parameter)) {
            continue;
        }
        const QJsonValue text = entry.value();
        if (!text.isString()) {
            wrong << Texts::tr("the value of %1 is not written as text, such as \"0.25\"")
                         .arg(to_qstring(parameter->label));
            continue;
        }
        if (text.toString().size() > process_icon_max_value_length) {
            wrong << Texts::tr("the value of %1 is longer than %2 characters")
                         .arg(to_qstring(parameter->label))
                         .arg(process_icon_max_value_length);
            continue;
        }
        QByteArray text_bytes = text.toString().toUtf8();
        // A value between 0 and the least positive one, which a version that did not declare it
        // kept, becomes the least positive one, so that the icon is not lost.
        if (const auto* real = std::get_if<RealParameter>(&parameter->kind)) {
            const double stored = text_bytes.toDouble();
            if (stored > 0.0 && stored < real->minimum_positive) {
                const QByteArray raised =
                    QByteArray::number(real->minimum_positive, 'g', QLocale::FloatingPointShortest);
                problems << Texts::tr("%1: %2 was raised from %3 to %4, its least value above 0.")
                                .arg(who, to_qstring(parameter->label), text.toString(),
                                     QString::fromLatin1(raised));
                text_bytes = raised;
            }
        }
        try {
            parameters.set_from_text(key_view,
                                     std::string_view(text_bytes.constData(),
                                                      static_cast<std::size_t>(text_bytes.size())));
        } catch (const ParameterError& error) {
            wrong << Texts::tr("%1: %2").arg(to_qstring(parameter->label),
                                             to_qstring(error.problem()));
        }
    }
    // The fields of a command's window, each a text; those the file does not give keep the
    // text of a new window.
    std::map<QString, QString> fields;
    std::map<QString, QString> paths;
    std::map<QString, std::vector<IconListFile>> lists;
    if (command != nullptr) {
        for (const IconField& field : command->fields) {
            fields[QString::fromLatin1(field.key)] = QString::fromUtf8(field.standard);
        }
        const QJsonValue fields_value = object.value(fields_key);
        if (!fields_value.isUndefined() && !fields_value.isObject()) {
            problems << Texts::tr("%1 was left out: the settings of its window are not a list of "
                                  "fields with texts.")
                            .arg(who);
            return std::nullopt;
        }
        const QJsonObject texts = fields_value.toObject();
        for (auto entry = texts.begin(); entry != texts.end(); ++entry) {
            const IconField* field = command->find_field(entry.key());
            if (field == nullptr) {
                wrong << Texts::tr("%1 has no setting \"%2\"")
                             .arg(label, entry.key().left(process_icon_max_name_length));
                continue;
            }
            const QString field_label = command->field_label(*field);
            if (!entry.value().isString()) {
                wrong << Texts::tr("the value of %1 is not written as text").arg(field_label);
                continue;
            }
            if (entry.value().toString().size() > field->max_length) {
                wrong << Texts::tr("the value of %1 is longer than %2 characters")
                             .arg(field_label)
                             .arg(field->max_length);
                continue;
            }
            fields[entry.key()] = entry.value().toString();
        }
        // The files the window works on, from version 1.5; a file without them holds none.
        const QJsonValue paths_value = object.value(paths_key);
        const QJsonValue lists_value = object.value(lists_key);
        if ((!paths_value.isUndefined() && !paths_value.isObject()) ||
            (!lists_value.isUndefined() && !lists_value.isObject())) {
            problems << Texts::tr("%1 was left out: the files of its window are not lists of "
                                  "files and paths.")
                            .arg(who);
            return std::nullopt;
        }
        read_paths(*command, paths_value.toObject(), paths, wrong);
        read_lists(*command, lists_value.toObject(), lists, wrong);
    }
    if (!wrong.isEmpty()) {
        problems << Texts::tr("%1 was left out: %2.").arg(who, wrong.join(QStringLiteral("; ")));
        return std::nullopt;
    }

    std::optional<QPoint> position;
    const QJsonValue position_value = object.value(position_key);
    if (!position_value.isUndefined()) {
        const QJsonObject point = position_value.toObject();
        const auto x = coordinate(point.value(QStringLiteral("x")));
        const auto y = coordinate(point.value(QStringLiteral("y")));
        if (position_value.isObject() && x && y) {
            position = QPoint(*x, *y);
        } else {
            problems << Texts::tr("%1 has no valid position; it was put in a free place.").arg(who);
        }
    }
    if (name.isEmpty()) {
        name = label;
    }
    ProcessIcon icon{process, std::move(parameters), name, position};
    if (command != nullptr) {
        icon.command = command;
        const QString destination = object.value(QStringLiteral("destination")).toString();
        if (destination == QStringLiteral("files") || destination == QStringLiteral("memory") ||
            destination == QStringLiteral("both")) {
            icon.destination = destination;
        }
        icon.fields = std::move(fields);
        icon.paths = std::move(paths);
        icon.lists = std::move(lists);
        return icon;
    }
    // The choices of the window that are no parameters; a word this version does not know is
    // reported and leaves the choice as an icon without it has it: a part taken out is discarded,
    // no model is kept, the selection is replaced.
    if (const QJsonValue removed = object.value(removed_key); !removed.isUndefined()) {
        if (const auto index = word_index(removed_words, removed)) {
            icon.removed = static_cast<RemovedPart>(*index);
        } else {
            problems << Texts::tr(
                            "%1 was read without what becomes of the part it takes out: \"%2\" is "
                            "none of the choices.")
                            .arg(who, removed.toString().left(process_icon_max_name_length));
        }
    }
    if (const QJsonValue model = object.value(kept_model_key); !model.isUndefined()) {
        if (const auto index = word_index(kept_model_words, model)) {
            icon.model = static_cast<ModelKept>(*index);
        } else {
            problems << Texts::tr(
                            "%1 was read without what becomes of the model it fits: \"%2\" is "
                            "none of the choices.")
                            .arg(who, model.toString().left(process_icon_max_name_length));
        }
    }
    if (const QJsonValue selection = object.value(selection_key); !selection.isUndefined()) {
        if (const auto index = word_index(combination_words, selection)) {
            icon.combination = static_cast<SelectionCombination>(*index);
        } else {
            problems << Texts::tr(
                            "%1 was read without how its selection combines: \"%2\" is none of "
                            "the choices.")
                            .arg(who, selection.toString().left(process_icon_max_name_length));
        }
    }
    if (const QJsonValue result = object.value(result_key); !result.isUndefined()) {
        if (result.isString() &&
            (result.toString() == result_selection || result.toString() == result_mask_image)) {
            icon.mask_image = result.toString() == result_mask_image;
        } else {
            problems << Texts::tr(
                            "%1 was read without its result: \"%2\" is none of the choices; it "
                            "makes the selection.")
                            .arg(who, result.toString().left(process_icon_max_name_length));
        }
    }
    return icon;
}

} // namespace

ProcessIcon ProcessIcon::with_defaults(const Process& process) {
    ProcessIcon icon{&process, process.default_parameters(),
                     to_qstring(process.declaration().label), std::nullopt};
    // As a new window: a process that makes a selection makes a mask image.
    icon.mask_image = process.declaration().makes_selection;
    // And the part a process takes out is kept as the window keeps it.
    if (process.takes_out(icon.parameters)) {
        icon.removed = standard_removed_part;
    }
    return icon;
}

ProcessIcon ProcessIcon::with_defaults(const IconCommand& command) {
    ProcessIcon icon{nullptr, ParameterSet(command.declaration()), command.label(), std::nullopt};
    icon.command = &command;
    for (const IconField& field : command.fields) {
        icon.fields[QString::fromLatin1(field.key)] = QString::fromUtf8(field.standard);
    }
    return icon;
}

std::string_view ProcessIcon::identifier() const {
    return process != nullptr ? std::string_view(process->declaration().identifier)
                              : command->identifier;
}

QString ProcessIcon::label() const {
    return process != nullptr ? to_qstring(process->declaration().label) : command->label();
}

ProcessStep ProcessIcon::step() const {
    return ProcessStep::from_parameters(parameters, name.toStdString());
}

QString clean_icon_name(const QString& name) {
    QString cleaned = name;
    for (QChar& c : cleaned) {
        const auto category = c.category();
        if (category == QChar::Other_Control || category == QChar::Other_Format ||
            category == QChar::Separator_Line || category == QChar::Separator_Paragraph) {
            c = QLatin1Char(' ');
        }
    }
    cleaned = cleaned.simplified();
    if (cleaned.size() > process_icon_max_name_length) {
        cleaned.truncate(process_icon_max_name_length);
        if (cleaned.back().isHighSurrogate()) {
            cleaned.chop(1);
        }
    }
    return cleaned;
}

namespace {

/// An icon of a command as an object of the file: the command, every option in its text form
/// and every field of its window.
QJsonObject command_object(const ProcessIcon& icon) {
    QJsonObject options;
    for (const ParameterDeclaration& parameter : icon.parameters.declaration().parameters) {
        options.insert(to_qstring(parameter.identifier),
                       to_qstring(icon.parameters.to_text(parameter.identifier)));
    }
    QJsonObject fields;
    for (const IconField& field : icon.command->fields) {
        const QString key = QString::fromLatin1(field.key);
        const auto found = icon.fields.find(key);
        fields.insert(key, found != icon.fields.end() ? found->second
                                                      : QString::fromUtf8(field.standard));
    }
    QJsonObject object{{name_key, icon.name},
                       {command_key, to_qstring(icon.command->identifier)},
                       {parameters_key, options},
                       {fields_key, fields}};
    // The files the window works on, only those the icon holds.
    QJsonObject paths;
    for (const IconPath& path : icon.command->paths) {
        const auto found = icon.paths.find(QString::fromLatin1(path.key));
        if (found != icon.paths.end()) {
            paths.insert(found->first, found->second);
        }
    }
    if (!icon.destination.isEmpty()) {
        object.insert(QStringLiteral("destination"), icon.destination);
    }
    if (!paths.isEmpty()) {
        object.insert(paths_key, paths);
    }
    QJsonObject lists;
    for (const IconList& list : icon.command->lists) {
        const auto found = icon.lists.find(QString::fromLatin1(list.key));
        if (found == icon.lists.end()) {
            continue;
        }
        QJsonArray files;
        for (const IconListFile& file : found->second) {
            QJsonObject entry{{file.image ? image_key : path_key, file.path}};
            if (list.used && !file.used) {
                entry.insert(used_key, false);
            }
            if (list.marked && file.marked) {
                entry.insert(marked_key, true);
            }
            files.append(entry);
        }
        lists.insert(found->first, files);
    }
    if (!lists.isEmpty()) {
        object.insert(lists_key, lists);
    }
    if (icon.position) {
        object.insert(position_key, QJsonObject{{QStringLiteral("x"), icon.position->x()},
                                                {QStringLiteral("y"), icon.position->y()}});
    }
    return object;
}

} // namespace

QByteArray write_process_icons(std::span<const ProcessIcon> icons) {
    QJsonArray array;
    for (const ProcessIcon& icon : icons) {
        if (icon.command != nullptr) {
            array.append(command_object(icon));
            continue;
        }
        // The parameters as the engine's process step holds them, each in its text form.
        const ProcessStep step = icon.step();
        const ProcessDeclaration& declaration = icon.parameters.declaration();
        QJsonObject parameters;
        for (const ParameterAssignment& assignment : step.parameters) {
            const ParameterDeclaration* parameter =
                declaration.find_parameter(assignment.parameter);
            if (image_specific_text(*parameter)) {
                continue;
            }
            parameters.insert(to_qstring(assignment.parameter),
                              to_qstring(parameter_value_text(*parameter, assignment.value)));
        }
        QJsonObject object{{name_key, icon.name},
                           {process_key, to_qstring(step.process)},
                           {parameters_key, parameters}};
        if (icon.position) {
            object.insert(position_key, QJsonObject{{QStringLiteral("x"), icon.position->x()},
                                                    {QStringLiteral("y"), icon.position->y()}});
        }
        // The choices of the window, where they differ from those of a new window.
        if (icon.removed != RemovedPart::discarded) {
            object.insert(removed_key, removed_words.at(static_cast<std::size_t>(icon.removed)));
        }
        if (icon.model != ModelKept::none) {
            object.insert(kept_model_key,
                          kept_model_words.at(static_cast<std::size_t>(icon.model)));
        }
        if (icon.combination != SelectionCombination::replace) {
            object.insert(selection_key,
                          combination_words.at(static_cast<std::size_t>(icon.combination)));
        }
        // Without the word an icon makes the selection, as icons did before the choice.
        if (icon.mask_image && icon.process->declaration().makes_selection) {
            object.insert(result_key, result_mask_image);
        }
        array.append(object);
    }
    const QJsonObject root{
        {format_key, QString::fromLatin1(process_icon_format_tag)},
        {version_key,
         QStringLiteral("%1.%2").arg(process_icon_format_major).arg(process_icon_format_minor)},
        {program_key, to_qstring(version())},
        {icons_key, array}};
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

namespace {

/// The first limit of the reader that the icon exceeds, in the words of the reader; empty if it
/// holds to them all.
QString beyond_limits(const ProcessIcon& icon) {
    const ProcessDeclaration& declaration = icon.parameters.declaration();
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        if (image_specific_text(parameter)) {
            continue;
        }
        if (to_qstring(icon.parameters.to_text(parameter.identifier)).size() >
            process_icon_max_value_length) {
            return Texts::tr("the value of %1 is longer than %2 characters")
                .arg(to_qstring(parameter.label))
                .arg(process_icon_max_value_length);
        }
    }
    if (icon.command == nullptr) {
        return {};
    }
    const IconCommand& command = *icon.command;
    for (const IconField& field : command.fields) {
        const auto found = icon.fields.find(QString::fromLatin1(field.key));
        if (found != icon.fields.end() && found->second.size() > field.max_length) {
            return Texts::tr("the value of %1 is longer than %2 characters")
                .arg(command.field_label(field))
                .arg(field.max_length);
        }
    }
    for (const IconPath& path : command.paths) {
        const auto found = icon.paths.find(QString::fromLatin1(path.key));
        if (found != icon.paths.end() && found->second.size() > process_icon_max_path_length) {
            return Texts::tr("the value of %1 is longer than %2 characters")
                .arg(command.label_of(path.label))
                .arg(process_icon_max_path_length);
        }
    }
    for (const IconList& list : command.lists) {
        const auto found = icon.lists.find(QString::fromLatin1(list.key));
        if (found == icon.lists.end()) {
            continue;
        }
        const QString label = command.label_of(list.label);
        const auto files = static_cast<qsizetype>(found->second.size());
        if (files > process_icon_max_list_files) {
            return Texts::tr("the list %1 has %2 files; at most %3 can be read")
                .arg(label)
                .arg(files)
                .arg(process_icon_max_list_files);
        }
        for (qsizetype i = 0; i < files; ++i) {
            const QString& path = found->second[static_cast<std::size_t>(i)].path;
            if (path.isEmpty() || path.size() > process_icon_max_path_length) {
                return Texts::tr("file %1 of the list %2 has no path, or one longer than %3 "
                                 "characters")
                    .arg(i + 1)
                    .arg(label)
                    .arg(process_icon_max_path_length);
            }
        }
    }
    return {};
}

/// Bytes as MiB with one decimal.
QString mebibytes(qsizetype bytes) {
    return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 1);
}

} // namespace

ProcessIconText write_process_icons_within_limits(std::span<const ProcessIcon> icons) {
    ProcessIconText result;
    if (icons.size() > process_icon_max_icons) {
        result.refusal = Texts::tr("These are %1 icons; a file of process icons holds at most %2.")
                             .arg(icons.size())
                             .arg(process_icon_max_icons);
        return result;
    }
    for (std::size_t i = 0; i < icons.size(); ++i) {
        if (const QString beyond = beyond_limits(icons[i]); !beyond.isEmpty()) {
            result.refusal =
                Texts::tr("%1 cannot be written so that it can be read again: %2.")
                    .arg(icon_words(static_cast<qsizetype>(i) + 1, icons[i].name), beyond);
            return result;
        }
    }
    QByteArray text = write_process_icons(icons);
    if (text.size() > process_icon_max_file_bytes) {
        // The icon that takes the most of it.
        std::size_t largest = 0;
        qsizetype largest_bytes = 0;
        for (std::size_t i = 0; i < icons.size(); ++i) {
            const qsizetype bytes = write_process_icons(icons.subspan(i, 1)).size();
            if (bytes > largest_bytes) {
                largest = i;
                largest_bytes = bytes;
            }
        }
        result.refusal =
            Texts::tr("The icons would take %1 MiB, more than the %2 MiB a file of "
                      "process icons can have; %3 takes %4 MiB of it.")
                .arg(mebibytes(text.size()))
                .arg(process_icon_max_file_bytes / (1024 * 1024))
                .arg(icon_words(static_cast<qsizetype>(largest) + 1, icons[largest].name))
                .arg(mebibytes(largest_bytes));
        return result;
    }
    // Whatever else the reader would not take whole (a list that marks more than one file): its
    // sentence names the icon. The icons' own processes resolve as they are.
    const ProcessIconReading reading = read_process_icons(text, [icons](std::string_view id) {
        for (const ProcessIcon& icon : icons) {
            if (icon.process != nullptr && icon.step().process == id) {
                return icon.process;
            }
        }
        return find_process(id);
    });
    if (!reading.error.isEmpty() || !reading.problems.isEmpty() ||
        reading.icons.size() != icons.size()) {
        result.refusal =
            Texts::tr("The icons cannot be written so that they can be read again. %1")
                .arg(reading.error.isEmpty() ? reading.problems.value(0) : reading.error);
        return result;
    }
    result.text = std::move(text);
    return result;
}

ProcessIconReading read_process_icons(const QByteArray& text, const ProcessResolver& resolver) {
    ProcessIconReading reading;
    if (text.size() > process_icon_max_file_bytes) {
        reading.error =
            Texts::tr("The file is larger than %1 MiB, more than a file of process icons "
                      "can be.")
                .arg(process_icon_max_file_bytes / (1024 * 1024));
        return reading;
    }
    QJsonParseError parse{};
    const QJsonDocument document = QJsonDocument::fromJson(text, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        reading.error =
            Texts::tr("The file is not a file of process icons: it is not JSON text with "
                      "an object at the top.");
        return reading;
    }
    const QJsonObject root = document.object();
    if (root.value(format_key).toString() != QString::fromLatin1(process_icon_format_tag)) {
        reading.error =
            Texts::tr("The file is not a file of process icons: its format is not named "
                      "\"%1\".")
                .arg(QString::fromLatin1(process_icon_format_tag));
        return reading;
    }
    static const QRegularExpression version_form(QStringLiteral("^([0-9]{1,6})\\.([0-9]{1,6})$"));
    const QRegularExpressionMatch version = version_form.match(root.value(version_key).toString());
    if (!version.hasMatch()) {
        reading.error = Texts::tr("The format version of the file is missing or not of the form "
                                  "\"1.0\".");
        return reading;
    }
    const int major = version.captured(1).toInt();
    if (std::pair(major, version.captured(2).toInt()) >
        std::pair(process_icon_format_major, process_icon_format_minor)) {
        reading.newer_version = version.captured(0);
    }
    if (major != process_icon_format_major) {
        reading.error = Texts::tr("The file has format version %1, which this version of Starbench "
                                  "cannot read; it reads format version %2.x.")
                            .arg(version.captured(0))
                            .arg(process_icon_format_major);
        return reading;
    }
    if (const QJsonValue program = root.value(program_key); program.isString()) {
        reading.program_version =
            clean_icon_name(program.toString()).left(max_program_version_length);
    }
    const QJsonValue icons = root.value(icons_key);
    if (!icons.isArray()) {
        reading.error =
            Texts::tr("The file is not a file of process icons: it has no list of icons.");
        return reading;
    }
    const QJsonArray array = icons.toArray();
    if (static_cast<std::size_t>(array.size()) > process_icon_max_icons) {
        reading.error = Texts::tr("The file has %1 icons; at most %2 can be read.")
                            .arg(array.size())
                            .arg(process_icon_max_icons);
        return reading;
    }
    for (qsizetype i = 0; i < array.size(); ++i) {
        if (auto icon = read_icon(array.at(i), i + 1, resolver, reading.problems)) {
            reading.icons.push_back(std::move(*icon));
        }
    }
    return reading;
}

QString newer_icon_file_text(const QString& version) {
    return Texts::tr("The file was written by a newer version of Starbench (format version %1). "
                     "What this version does not know of it was passed over, and is lost if the "
                     "icons are saved over the file.")
        .arg(version);
}

QStringList parameter_differences(const ParameterSet& parameters) {
    QStringList lines;
    for (const ParameterDeclaration& parameter : parameters.declaration().parameters) {
        const ParameterValue& value = parameters.value(parameter.identifier);
        const ParameterValue standard = parameter.default_value();
        if (value == standard) {
            continue;
        }
        lines << Texts::tr("%1: %2 instead of %3")
                     .arg(to_qstring(parameter.label), value_words(parameter, value),
                          value_words(parameter, standard));
    }
    return lines;
}

namespace {

/// The choices of the window that are no parameters, where they differ from a new window's, in
/// the words of the window's boxes.
QStringList choice_differences(const ProcessIcon& icon) {
    QStringList lines;
    if (icon.process == nullptr) {
        return lines;
    }
    switch (icon.removed) {
    case RemovedPart::discarded:
        break;
    case RemovedPart::added:
        lines << Texts::tr("The part taken out: as a layer above, added");
        break;
    case RemovedPart::screened:
        lines << Texts::tr("The part taken out: as a layer above, screened");
        break;
    case RemovedPart::image_added:
        lines << Texts::tr("The part taken out: as a separate image, added");
        break;
    case RemovedPart::image_screened:
        lines << Texts::tr("The part taken out: as a separate image, screened");
        break;
    }
    if (icon.model != ModelKept::none) {
        const auto fitted = icon.process->fitted_model(icon.process->default_parameters());
        const QString name = fitted ? to_qstring(fitted->name) : Texts::tr("The fitted model");
        lines << (icon.model == ModelKept::layer
                      ? Texts::tr("%1: as a layer that corrects").arg(name)
                      : Texts::tr("%1: as a separate image").arg(name));
    }
    switch (icon.combination) {
    case SelectionCombination::replace:
        break;
    case SelectionCombination::add:
        lines << Texts::tr("The new selection: added to the selection");
        break;
    case SelectionCombination::subtract:
        lines << Texts::tr("The new selection: subtracted from the selection");
        break;
    case SelectionCombination::intersect:
        lines << Texts::tr("The new selection: intersected with the selection");
        break;
    }
    if (icon.process->declaration().makes_selection && !icon.mask_image) {
        // A new window makes a mask image.
        lines << Texts::tr("Result: select in the target image");
    }
    return lines;
}

/// The fields of a command's window that differ from a new window's: a text in quotation marks
/// (shortened), a file by its path (whole_paths) or its name.
QStringList field_differences(const ProcessIcon& icon, bool whole_paths) {
    QStringList lines;
    if (icon.command == nullptr) {
        return lines;
    }
    const auto words = [&](const IconField& field, const QString& text) {
        if (text.isEmpty()) {
            return Texts::tr("none");
        }
        if (field.file) {
            return whole_paths ? QDir::toNativeSeparators(text) : QFileInfo(text).fileName();
        }
        return Texts::tr("\u201C%1\u201D").arg(shortened(text));
    };
    for (const IconField& field : icon.command->fields) {
        const QString standard = QString::fromUtf8(field.standard);
        const auto found = icon.fields.find(QString::fromLatin1(field.key));
        const QString text = found != icon.fields.end() ? found->second : standard;
        if (text == standard) {
            continue;
        }
        const QString label = icon.command->field_label(field);
        lines << (standard.isEmpty() ? Texts::tr("%1: %2").arg(label, words(field, text))
                                     : Texts::tr("%1: %2 instead of %3")
                                           .arg(label, words(field, text), words(field, standard)));
    }
    // The files the window works on: a list by its number of files, a path as a file is.
    for (const IconList& list : icon.command->lists) {
        const auto found = icon.lists.find(QString::fromLatin1(list.key));
        if (found == icon.lists.end()) {
            continue;
        }
        const auto count = static_cast<int>(found->second.size());
        const auto unused =
            static_cast<int>(std::count_if(found->second.begin(), found->second.end(),
                                           [](const IconListFile& file) { return !file.used; }));
        const QString label = icon.command->label_of(list.label);
        lines << (unused > 0 ? Texts::tr("%1: %n file(s), %2 not used", nullptr, count)
                                   .arg(label)
                                   .arg(unused)
                             : Texts::tr("%1: %n file(s)", nullptr, count).arg(label));
    }
    for (const IconPath& path : icon.command->paths) {
        const auto found = icon.paths.find(QString::fromLatin1(path.key));
        if (found == icon.paths.end() || found->second.trimmed().isEmpty()) {
            continue;
        }
        const QString text = found->second.trimmed();
        lines << Texts::tr("%1: %2").arg(icon.command->label_of(path.label),
                                         whole_paths ? QDir::toNativeSeparators(text)
                                                     : QFileInfo(QDir::cleanPath(text)).fileName());
    }
    return lines;
}

} // namespace

QString process_icon_description(const ProcessIcon& icon) {
    const QString label = icon.label();
    QStringList lines{icon.name};
    const QStringList differences = parameter_differences(icon.parameters) +
                                    choice_differences(icon) + field_differences(icon, true);
    if (differences.isEmpty()) {
        lines << Texts::tr("%1 with every setting at its default.").arg(label);
    } else {
        lines << Texts::tr("%1 with these settings changed from the defaults:").arg(label);
        for (const QString& line : differences) {
            lines << QStringLiteral("  ") + line;
        }
    }
    if (icon.process == nullptr && !icon.command->applies_to_image) {
        lines << Texts::tr(
                     "%1 works on files: the icon opens its window with these settings and is "
                     "not applied to an image.")
                     .arg(label);
    } else if (icon.process == nullptr) {
        if (icon.command->image_note != nullptr) {
            if (const QString note = icon.command->image_note(icon); !note.isEmpty()) {
                lines << note;
            }
        }
    } else if (const auto problem = icon.process->check(icon.parameters)) {
        lines << Texts::tr("It cannot be applied as it is: %1").arg(to_qstring(*problem));
    }
    return lines.join(QLatin1Char('\n'));
}

QString process_icon_summary(const ProcessIcon& icon) {
    const QString label = icon.label();
    const QStringList differences = parameter_differences(icon.parameters) +
                                    choice_differences(icon) + field_differences(icon, false);
    if (differences.isEmpty()) {
        return Texts::tr("%1: %2 with every setting at its default.").arg(icon.name, label);
    }
    return Texts::tr("%1: %2 with %3.")
        .arg(icon.name, label, differences.join(QStringLiteral("; ")));
}

} // namespace starbench::app
