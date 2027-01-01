// SPDX-License-Identifier: GPL-3.0-or-later

// The controls of a process's parameters, generated from its declaration: one row per parameter,
// in sections by the groups of the parameters.
//
// Sections: parameters of one group (ParameterDeclaration::group) that follow each other are
// shown under a header with the group as its title and a chevron at its left, the section title
// of every section (section_title.h). A click on the title or the chevron, or Space or Enter on
// the header, folds the section away to its header and unfolds it again, the rows below sliding
// to their places in a height transition (FoldTransition). A section whose parameters are advanced
// starts folded, and so does one whose group the declaration names in folded_groups; advanced
// parameters without a group are shown at the end, in a section "Fine tuning" that starts
// folded. Parameters without a group that are not advanced are shown first
// where they are declared, without a header. All sections share one grid, so that the labels,
// the number fields and the sliders of every section stand in the same columns. With a
// SectionMemory, what the user folds or unfolds is remembered per process (section_memory.h).
// The form's width is the one it needs with every section unfolded, so that a window keeps its
// width when a section is folded or unfolded.
//
// The rows lie in a scroll area below the stretch editor, if there is one. While they get the
// height they need it cannot be seen: no frame, no background, no scroll bar, the size hints of
// the rows. A process window allows them to scroll (allow_scrolling): the form's minimum height
// is then that of the stretch editor at its least with a little of the rows, so that a window
// whose host keeps it within the room it has (the workspace, or the screen of a floating
// window) gets lower than its rows need only when they do not fit. Given less height than its
// own layout needs, the form takes it from the rows first, which then scroll with a scroll bar
// at their right, while the stretch editor stays in view at its least height; a section the user
// unfolds is scrolled into view.
//
// Controls by type:
// - real: a spin box with the declared range, step, decimals and unit, and a slider (linear or
//   logarithmic, as declared) after it;
// - integer: a spin box with the declared range, step and unit, and a slider after it;
// - boolean: a check box;
// - choice: a combo box with the options' labels (for a choice whose options change while the
//   program runs, those of the moment the form was made, listed again by refresh_choices). A
//   choice whose options have groups (ChoiceOption::group, such as the makers of sensors and
//   filters) is chosen in two steps, one setting all the same: a combo box of the groups, named
//   "<identifier>_maker", in which an option without a group stands on its own, and one of the
//   options of the chosen group, named as the parameter; each agrees with the value whichever
//   way it is set. Options that do not belong in the list (OptionOffer::on_request) are listed
//   together under "Others", under the titles of their groups; a hidden option
//   (OptionOffer::hidden) only while it is the value. A list of more than 24 entries can be
//   searched.
//
// A row reads label, number, slider: the number fields stand in one column of one width, the
// widest any of them needs for the longest value of its range, with their digits at the right,
// and the sliders take the rest of the width in the column after it. Check boxes, combo boxes
// and the other controls of a row start at the left edge of the numbers' column.
// - point list: a curve editor (curve_editor.h), below its label; the point lists of the targets
//   of one process (PointListParameter::stage, the curves of Curves) share one editor without a
//   label, whose row of buttons chooses the curve it edits, and the choice that says what the
//   first of them stands for (its input_choice, acts_on) has no row: the form always gives it
//   its default, and a set that names another option has the first list's points moved to the
//   list of that target, the meaning such a set had. A list of a target the image does not take
//   (CurveEditor::target_enabled) is given as the straight line while the editor keeps it;
// - text: an expression editor (expression_editor.h), below its label; for the name of another
//   image (TextParameter::names_image), a combo box of the open images (set_image_names) that
//   lists them again each time it opens, with "None" while none is chosen (always, for an image
//   the process can do without, TextParameter::image_optional) and a name that is not open
//   marked "(not open)", kept until another is chosen; for the names of several images
//   (TextParameter::names_images), a list below its label of the open images with a tick box
//   each, the ticked ones first in the order of the value, a name that is not open marked. A
//   text that the process settles itself (TextParameter::settled, the imported curves kept with
//   the settings) has no row and no section: the form keeps the value it is given. A text that
//   holds a matrix (TextParameter::holds_matrix, the weights of Convolution) gets a matrix
//   editor (matrix_editor.h) below its label, a grid of number fields with a switch to the
//   text.
//
// Convolution gets in addition a view of its kernel (kernel_view.h) below the choice of the
// kernel, the weights the computation uses, with the kernel's size.
//
// A stretch that maps every sample through one curve (midtone_stretch,
// generalised_hyperbolic_stretch; the table is in stretch_editor.cpp) gets in addition a
// stretch editor above the rows: the histogram of the target with the curve, handles bound to
// the parameters that are brightness values, and the histogram of the result. So does the
// selection from a range of values (brightness_selection), with the histogram of the values its
// limits apply to and the weights as the curve.
//
// Two parameters that are the ends of a range (the limits of brightness_selection; the table is
// in parameter_form.cpp) get a check box "Link limits" below the second: while it is on, moving
// either end, in its row or by its handle, moves the other by as much, so that the width of the
// range stays; at the end of the allowed range both stop. It is a setting of the window, not a
// parameter. The rows stay;
// the editor and the rows show the same values, whichever of them the user changes. Where the
// table says so (generalised_hyperbolic_stretch), a row "Fine adjustment" (fine_adjustment.h)
// at the end of the section of the symmetry point, the parameter it starts on, changes one real
// parameter in small steps; it sets values as the stretch editor does, kept between the
// neighbours of a handle.
//
// A parameter that the current values do not use (ParameterDeclaration::used_when, such as a
// parameter of one kind of curve while another is chosen) keeps its row in its section,
// disabled, with its value; its help says when it is used. Where the condition says so
// (ParameterCondition::hide, such as the filters of a mono camera while a colour camera is
// described) the row is not shown at all while it means nothing, and layout_changed() is
// emitted when rows come or go; the form's width counts every row. A point list whose curve a
// choice chooses (PointListParameter::curve_choice) is drawn with the curve of the chosen option,
// which follows every change of the choice at once.
//
// Every control's object name is the parameter's identifier; sliders are named
// "<identifier>_slider" and labels "<identifier>_label". The header of a section is named
// "section_" and its group in lower case with underscores for other characters, such as
// "section_fine_tuning". The widget of the rows and their grid are named "rows", the scroll area
// "rows_area".
//
// Values set with set_parameters are kept exactly: a spin box shows a real rounded to its
// decimals, but while the user does not change it, the parameter keeps the value that was set,
// so that a step opened again from the history or from a process icon gives back exactly the
// parameters it had.

#pragma once

#include "expression_editor.h"

#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/tone_range.h>

#include <starbench/image.h>

#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class QAbstractButton;
class QComboBox;
class QGridLayout;
class QLabel;
class QScrollArea;
class QVBoxLayout;

namespace starbench::app {

class CurveEditor;
class FineAdjustment;
class FoldTransition;
class KernelView;
class MatrixEditor;
class MultiscaleEditor;
class SectionMemory;
class StretchEditor;
struct StretchEdit;

class ParameterForm : public QWidget {
    Q_OBJECT

  public:
    explicit ParameterForm(const ProcessDeclaration& declaration, QWidget* parent = nullptr);
    ~ParameterForm() override;

    ParameterForm(const ParameterForm&) = delete;
    ParameterForm& operator=(const ParameterForm&) = delete;
    ParameterForm(ParameterForm&&) = delete;
    ParameterForm& operator=(ParameterForm&&) = delete;

    [[nodiscard]] const ProcessDeclaration& declaration() const noexcept { return declaration_; }

    /// The values of the controls. A control whose text is being edited into something that is
    /// not an allowed value contributes its last allowed value; problems() says which.
    [[nodiscard]] ParameterSet parameters() const;

    /// Sets every control from the set, which must belong to this declaration; one changed()
    /// follows if a value changed, a choice too, and parameters_set() in any case.
    void set_parameters(const ParameterSet& parameters);
    /// Whether the changed() being emitted is that of set_parameters (or reset): values set all
    /// at once, not one control the user changed.
    [[nodiscard]] bool setting_all() const noexcept { return setting_all_; }

    /// Sets every control to its default.
    void reset();

    /// Lists the options of the choices whose options change while the program runs
    /// (ChoiceParameter::current_options) again, such as after a curve was imported; each keeps
    /// its value. A value that is no longer among the options stays shown as "(not available)",
    /// with a problem, until another is chosen.
    void refresh_choices();

    /// Values typed into controls that the engine does not accept, as "<label>: <problem>".
    [[nodiscard]] QStringList problems() const;

    [[nodiscard]] MultiscaleEditor* multiscale_editor() const noexcept { return multiscale_; }

    /// The stretch editor above the rows, or null for a process without one.
    [[nodiscard]] StretchEditor* stretch_editor() const noexcept { return stretch_; }
    /// The fine adjustment, or null for a process without one.
    [[nodiscard]] FineAdjustment* fine_adjustment() const noexcept { return fine_; }
    /// The editor of the curves of several targets, or null for a process without one.
    [[nodiscard]] CurveEditor* target_editor() const noexcept { return targets_; }
    /// While the editor of the targets shows where its range acts ("Show Range", for a process
    /// whose curves have a range, PointListParameter::range): the parameters of Range Selection
    /// that select what the range takes in (starbench/tone_range.h, range_selection_of), for the
    /// window to preview instead of the process, so that the image shows the range as a
    /// selection; nothing otherwise. range_view_changed says when it changes.
    [[nodiscard]] std::optional<ParameterSet> range_selection() const;
    /// Whether the window can show the range so (not the window of an adjustment layer); yes at
    /// first.
    void set_range_view_available(bool available);

    /// Where the combo boxes of parameters that name another image (TextParameter::names_image)
    /// get the names of the open images, in the order to list them; asked each time such a box
    /// opens. Without it they list none.
    void set_image_names(std::function<QStringList()> names);
    /// The names of the open images as set_image_names gives them now; none without it.
    [[nodiscard]] QStringList image_names() const;
    /// Where the view of the kernel (KernelView) finds the open image of a name, for the size of
    /// a kernel image. Without it the view does not show that size.
    void set_image_source(std::function<std::shared_ptr<const Image>(const QString&)> source);
    /// The view of the kernel, or null for a process without one.
    [[nodiscard]] KernelView* kernel_view() const noexcept { return kernel_view_; }
    /// Shows the entries at the top of the lists of the text editors that have one (the open
    /// images an expression can name), in a group with the title; see
    /// ExpressionEditor::set_inserted_entries.
    void set_inserted_entries(const QString& title, const QList<InsertedEntry>& entries);

    /// The image the process acts on, or null: point list editors and the stretch editor draw
    /// its histogram. composite: it is what an adjustment layer receives
    /// (ExecutionContext::composite).
    void set_target_image(std::shared_ptr<const Image> image, bool composite = false);
    /// The samples (one per channel) of the pixel under the pointer in the image window of the
    /// target, or nothing; point list editors and the stretch editor mark them when asked to.
    /// With the pixel (column, row), the stretch editor of a selection marks the value there.
    void show_pointer_samples(const std::optional<std::vector<float>>& samples,
                              std::optional<std::pair<std::size_t, std::size_t>> pixel = {});
    /// Marks where in a text the problem lies (ParameterProblem::position), or takes the marks
    /// away for nothing or a problem without a place.
    void mark_problem(const std::optional<ParameterProblem>& problem);
    /// Reports text changes that wait for typing to pause now.
    void flush_pending_changes();

    /// The sections in their order, each by its group (for the advanced parameters without a
    /// group, "Fine tuning"); empty for a form without sections.
    [[nodiscard]] QStringList sections() const;
    /// The header of the section, or null for a group that has none.
    [[nodiscard]] QAbstractButton* section_header(const QString& group) const;
    /// Whether the section is folded; false for a group that has no section.
    [[nodiscard]] bool section_folded(const QString& group) const;
    /// Folds or unfolds the section, as a click on its header does, but without remembering it.
    void fold_section(const QString& group, bool folded);
    /// The group of the section that holds the parameter's row; empty for none. Windows name a
    /// section by a parameter of it, since its group is a title in the user's language.
    [[nodiscard]] QString section_of_parameter(const QString& identifier) const;
    /// What the section holds, said at the right of its title while it is folded
    /// (SectionTitle::set_summary); empty for nothing.
    void set_section_summary(const QString& group, const QString& summary);
    /// The summary of the section, as set_section_summary gave it.
    [[nodiscard]] QString section_summary(const QString& group) const;
    /// Hides the section, its title and its rows, or shows it again (folded or open as it was):
    /// for a section that only settings of an earlier version use.
    void hide_section(const QString& group, bool hidden);
    /// Whether the section is hidden.
    [[nodiscard]] bool section_hidden(const QString& group) const;
    /// Hides the row of the parameter for good; it keeps its value, which set_parameters and
    /// reset still set: for a choice that the window offers in a control of its own (the method
    /// of Gradient Removal's window).
    void hide_parameter(const QString& identifier);
    /// The sections that are folded only to save room (ProcessDeclaration::folded_groups) and
    /// about which the user has not decided: a window with room for them shows them open.
    [[nodiscard]] QStringList sections_folded_for_room() const;
    /// Folds or unfolds every section, without remembering it.
    void fold_all_sections(bool folded);
    /// Unfolds every folded section that holds a parameter whose value is not its default, so
    /// that the settings of a step opened again are in sight; not remembered.
    void unfold_changed_sections();
    /// Folds the sections as the memory has them for this process, and remembers in it what the
    /// user folds or unfolds from now on. The memory must outlive the form.
    void remember_sections(SectionMemory& memory);

    /// Whether the form has a part that gains from more room, such as a plot or a text field:
    /// it grows with the height it is given. Without one, the form needs only its size hint.
    [[nodiscard]] bool gains_from_room() const;

    /// Lets the rows scroll where the form gets less height than they need, below the stretch
    /// editor, which stays in view; lowers the form's minimum height accordingly. For a form
    /// whose window is kept within the room it has.
    void allow_scrolling();
    /// Whether the rows have less height than they need now and scroll.
    [[nodiscard]] bool rows_scroll() const;
    /// Scrolls the rows so that as much of the open section is in view as fits, its header first.
    void show_section_rows(const QString& group);
    /// Puts a line of the window's own above the rows, a section's spacing apart, in their scroll
    /// area: it scrolls with them where the window has too little room for both (the credit
    /// line of a process window). The form takes it over.
    void set_leading_line(QWidget* line);
    /// The same below the rows, for what a window shows of its own below its settings and that can
    /// be higher than the window has room for (what a run of a colour calibration or of Match
    /// Fields found). Tab goes from the last row to the part.
    void set_trailing_part(QWidget* part);
    /// Scrolls the rows so that as much of the part below them is in view as fits, from one of its
    /// widgets on; while the form is hidden (a minimised window), once it is shown.
    void show_trailing_part(QWidget* from);
    /// Scrolls back to the first row.
    void show_first_row();

    /// Adds a row of the window's own, such as a choice that is not a parameter, at the end of
    /// the rows that are shown at first (the last section that starts unfolded, or the rows
    /// without a section), above the sections that start folded: the label in the column of the
    /// labels, the field in that of the controls. With after_parameter, the identifier of a
    /// parameter of the form, the row goes directly below that parameter's row, in its section.
    /// Returns the label.
    QLabel* add_row(const QString& label, QWidget* field, const QString& after_parameter = {});

    /// The explanation of a parameter's row: its label, help, range and default.
    [[nodiscard]] static QString help_text(const ParameterDeclaration& parameter);
    /// The parameter whose label and help a row shows: for a row of a single channel's stretch,
    /// which shows in the place of the row of all channels while the stretch editor edits that
    /// channel, the parameter of all channels, so that its longer texts do not widen the window
    /// (the channel is named in the row's accessible name and description); any other parameter
    /// itself.
    [[nodiscard]] const ParameterDeclaration&
    shown_parameter(const ParameterDeclaration& parameter) const;

    /// While the rows may scroll, the height the form needs at its width is its size hint
    /// rather than a height for its width: a box layout takes the height for the width of an
    /// item as its least height, and would take the room of the other parts of the window (a
    /// panel, its texts) before the rows scroll.
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;
    [[nodiscard]] bool hasHeightForWidth() const override;

  signals:
    /// A value or a problem changed.
    void changed();
    /// set_parameters (or reset) set the form, whether a value changed or not.
    void parameters_set();
    /// The pointer moved onto a control (text: its help) or off it (empty text).
    void help_requested(const QString& text);
    /// A section was folded or unfolded.
    void sections_toggled();
    /// The form wants another height for another reason, such as a reference that was shown.
    void layout_changed();
    /// "Show Range" of the editor of the targets was switched (see range_selection).
    void range_view_changed();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    struct Control;
    struct Section;

    /// Adds the control of the parameter at the row; returns the number of rows it takes.
    int add_control(const ParameterDeclaration& parameter, QGridLayout& grid, int row);
    /// Sets the rows of the range of the targets' curves to the range a handle or Reset Range of
    /// their editor gave, with one notification.
    void apply_range(const ToneRange& range);
    /// Adds the control of a point list of a target (PointListParameter::stage): the editor of
    /// all targets at the first of them, which takes one row; returns the rows it takes.
    int add_target_control(Control& control, QGridLayout& grid, int row);
    /// The choice that says what x of the first list of the targets stands for, which the
    /// editor's buttons replace, or an empty text.
    [[nodiscard]] std::string targets_input_choice() const;
    /// Adds the two combo boxes of a choice whose options have groups at the row, for the
    /// control; returns the first, for the label.
    QComboBox* add_two_step_choice(Control& control, const ChoiceParameter& choice,
                                   const QString& help, QGridLayout& grid, int row);
    /// Adds the combo box of a parameter that names another image (TextParameter::names_image)
    /// at the row, for the control.
    void add_image_chooser(Control& control, const QString& help, QGridLayout& grid, int row);
    /// Adds the list of a parameter that names several other images
    /// (TextParameter::names_images) at the row and the row below, for the control.
    void add_image_list(Control& control, const QString& help, QGridLayout& grid, int row);
    /// Adds the matrix editor of a text that holds a matrix (TextParameter::holds_matrix) at the
    /// row and the row below, for the control.
    void add_matrix_editor(Control& control, const QString& help, QGridLayout& grid, int row);
    /// Starts a section of the group at the row, with a header if the group is not empty;
    /// returns the number of rows the header takes. A section of advanced parameters says so.
    int add_section(const QString& group, const QString& title, bool folded_at_first, bool advanced,
                    QGridLayout& grid, int row);
    [[nodiscard]] Section* find_section(const QString& group) const;
    /// The section of the parameter's row, or null.
    [[nodiscard]] Section* section_of(const std::string& parameter) const;
    /// The grid row after the last row of the section.
    [[nodiscard]] int end_row(const Section& section) const;
    void set_folded(Section& section, bool folded);
    /// The accessible description of a section's title: folded or open, and its summary.
    static void describe(Section& section);
    /// A click on the header of the section: folds or unfolds it and remembers it.
    void toggle_by_user(Section& section);
    /// The widths the form needs with every section unfolded.
    void measure_unfolded_width();
    /// Tells the scroll area that the rows changed: their hints, and whether they grow.
    void rows_changed();
    void watch_for_help(QWidget* widget, const QString& text);
    void update_problem(Control& control, const QString& text);
    /// The problem of a value as the engine states it for set, or an empty text.
    [[nodiscard]] QString value_problem(const ParameterDeclaration& parameter,
                                        const ParameterValue& value) const;
    void notify_changed();
    /// Sets the parameters the stretch editor or the fine adjustment edited, as one change.
    void apply_edits(const std::vector<StretchEdit>& edits);
    /// Shows the values of the controls in the stretch editor and the fine adjustment, if there
    /// are, enables the rows of the parameters that the values use, and gives the curve editors
    /// the curve the values choose.
    void update_dependent_parts();
    /// Gives the parts of the fine adjustment their current explanations.
    void watch_fine_adjustment();
    /// With Link limits on, moves the end of the range that did not change by as much as the
    /// one that did.
    void follow_link();
    /// Sets the controls of the parameters that the option of the choice also sets
    /// (ChoiceOption::also_sets), without a notification of their own.
    void set_companions(const ParameterDeclaration& parameter, const QString& option);
    [[nodiscard]] Control* control_of(std::string_view parameter) const;

    const ProcessDeclaration& declaration_;
    /// The rows, their grid and the scroll area around them.
    QWidget* rows_ = nullptr;
    QGridLayout* grid_ = nullptr;
    /// The layout of the rows' widget: a leading line above the grid and a part below it, if any.
    QVBoxLayout* rows_stack_ = nullptr;
    QScrollArea* area_ = nullptr;
    QWidget* trailing_part_ = nullptr;
    /// Where the part is to come into view from once the form is shown.
    QPointer<QWidget> awaited_part_;
    /// The height transition of folding over the rows in view.
    FoldTransition* transition_ = nullptr;
    /// Whether the rows may scroll (allow_scrolling).
    bool scrolling_ = false;
    std::vector<std::unique_ptr<Control>> controls_;
    StretchEditor* stretch_ = nullptr;
    FineAdjustment* fine_ = nullptr;
    /// The editor of the point lists of targets, or null.
    CurveEditor* targets_ = nullptr;
    MultiscaleEditor* multiscale_ = nullptr;
    /// The view of the kernel, or null.
    KernelView* kernel_view_ = nullptr;
    /// The parts of the form in their order: sections with a header, and runs of rows without
    /// one, which never fold.
    std::vector<std::unique_ptr<Section>> sections_;
    SectionMemory* memory_ = nullptr;
    /// The number fields before sliders, which have one width.
    std::vector<QWidget*> number_fields_;
    /// The widths of measure_unfolded_width.
    int unfolded_width_ = 0;
    int unfolded_minimum_width_ = 0;
    /// Whether set_parameters is setting the controls, and whether a value changed meanwhile.
    bool setting_ = false;
    bool changed_while_setting_ = false;
    bool setting_all_ = false;
    /// "Link limits" and the parameters it links, or null; their values after the last change.
    QAbstractButton* link_ = nullptr;
    std::string link_first_;
    std::string link_second_;
    std::optional<std::pair<double, double>> linked_values_;
    /// See set_image_names.
    std::function<QStringList()> image_names_;
};

} // namespace starbench::app
