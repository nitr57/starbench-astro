// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of one process of preprocessing (starbench/preprocessing_settings.h) for one scope
// at a time, in the generated form of the process's declaration (parameter_form.h): for all
// (the groups, targets or stacks the process works on), or for one kind, group, target or stack,
// whose own settings lie over those for all.
//
// The form shows the values that hold for the scope shown (effective). A value the user changes
// for a scope narrower than all becomes an own setting of that scope where it differs from what
// the wider scopes give, and stops being one where it is changed back; a value changed for all
// changes the values for all. Each row whose value is an own setting of the scope is marked: a
// small filled diamond in the text colour, in the room kept at the left of every label (so that
// no label moves when a mark comes or goes), with a tooltip that says what all have. The label's
// menu (right click) holds As for All, which takes the own setting away; all_as_for_all takes every
// own setting of the scope away.

#pragma once

#include <starbench/preprocessing_settings.h>
#include <starbench/process.h>

#include <QWidget>

#include <map>
#include <optional>
#include <vector>

class QLabel;

namespace starbench::app {

class ParameterForm;
class SectionMemory;

class ScopedParameterForm : public QWidget {
    Q_OBJECT

  public:
    ScopedParameterForm(::starbench::preprocessing::ProcessId process, QWidget* parent = nullptr);

    [[nodiscard]] ::starbench::preprocessing::ProcessId process() const noexcept {
        return process_;
    }
    [[nodiscard]] ParameterForm& form() const noexcept { return *form_; }

    /// Shows the settings for the scopes, the wider first, the scope shown last; an empty list
    /// shows the values for all.
    void show_settings(const ::starbench::preprocessing::ProcessSettings& settings,
                       const std::vector<::starbench::preprocessing::Scope>& scopes);
    /// The settings as the user left them.
    [[nodiscard]] const ::starbench::preprocessing::ProcessSettings& settings() const {
        return *settings_;
    }
    /// The scope shown: the last of the scopes given; all for none.
    [[nodiscard]] ::starbench::preprocessing::Scope scope() const;
    /// The identifiers of the parameters that are own settings of the scope shown.
    [[nodiscard]] std::vector<std::string> own_parameters() const;
    /// Takes the own setting of the parameter of the scope shown away, as its label's As for
    /// All does.
    void as_for_all(const std::string& parameter);
    /// Takes every own setting of the scope shown away (its switch stays).
    void all_as_for_all();
    /// Sets the values shown, as a change of the user, from the parameters of a set whose
    /// declaration has the same identifiers (a process icon's); values the declaration refuses
    /// are left. Returns how many it took.
    int take_values(const ParameterSet& values);
    /// The values that hold for the scope shown.
    [[nodiscard]] ParameterSet values() const;
    /// The label of a row, for tests.
    [[nodiscard]] QLabel* label_of(const std::string& parameter) const;
    /// Whether the row's mark shows.
    [[nodiscard]] bool marked(const std::string& parameter) const;

  signals:
    /// The user changed the settings (settings() has them).
    void edited();
    /// As ParameterForm::help_requested.
    void help_requested(const QString& text);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// The values the wider scopes give the scope shown (those for all for the scope all).
    [[nodiscard]] ParameterSet wider_values() const;
    /// The settings shown again in the form, with the marks.
    void refresh();
    void update_marks();
    void form_changed();

    ::starbench::preprocessing::ProcessId process_;
    ParameterForm* form_ = nullptr;
    std::optional<::starbench::preprocessing::ProcessSettings> settings_;
    std::vector<::starbench::preprocessing::Scope> scopes_;
    /// The marks by parameter, children of the labels.
    std::map<std::string, QWidget*> marks_;
    bool showing_ = false;
};

} // namespace starbench::app
