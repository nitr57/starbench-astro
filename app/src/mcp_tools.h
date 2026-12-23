// SPDX-License-Identifier: GPL-3.0-or-later

// The tools of the MCP server: what an assistant can do with the images the user has open.
//
// - list_images (with the step that runs on a busy image: what, since when, where, who started
//   it, whether it can be stopped, what it waits for); open_image, save_image (to a .png, .jpg
//   or .jpeg file an export as File > Export writes it, starbench/image_export.h), close_image
//   (with cancel_step, after stopping the image's step; cancelled meanwhile, it closes nothing);
//   rename_image, duplicate_image (a copy of
//   an image in a new window, as File > Duplicate makes it);
// - cancel_step: stops the step that runs on an image whoever started it, as Cancel in its
//   window does, and answers when it has ended or after a bounded wait with what is still true;
// - step_result: the answer of the call of this server that ran the last step on an image, kept
//   from the step's end until the next step on the image starts (see Background below), or what
//   runs on it now, after a bounded wait;
// - image_statistics (exact, from the engine), get_sample_values, line_profile (the values along
//   a line and across it, starbench/line_profile.h);
// - image_header: the header keywords of an image, with the records the file writer adds, who
//   reads which keyword, and the image's typed properties; edit_image_header applies a list of
//   header edits as one step, as the process Image Header does (starbench/header_keywords.h);
// - inspect_stars: the stars of an image, their figures and what they say about the optics
//   (starbench/star_field.h), as Star Measurement and Aberration Inspector show them;
// - inspect_illumination: how evenly an image is illuminated, and with its master flat whether
//   the flat corrected too much or too little (starbench/illumination.h), as Field Illumination
//   shows it;
// - list_processes, describe_process (compact by default), apply_process (every process of the
//   engine's list, with parameters checked by the engine; generated from the declarations, no
//   code per process; new_image makes new images through ChannelCommands as the process windows
//   do, keep_removed keeps the part a process takes out as the window's setting does);
// - make_selection, change_selection, select_shape (a rectangle, ellipse or polygon);
// - history, undo, redo;
// - render_view: a PNG of the image as the program shows it (starbench/display.h);
// - list_layers, add_adjustment_layer, add_group, add_layer_from_image (the composite of another
//   open image as a pixel layer), set_mask_from_image (the grey of another open image as the
//   mask of a layer), change_layer, flatten_image: the layers of an image, as the
//   layers panel and the Layer menu show and change them (layer_actions.h); every change is a
//   step of the history; new_image_from_layer opens the pixels of one layer as a new image, as
//   Layer > New Image from Layer does, and changes nothing in the image;
// - combine_channels: one-channel images into a colour image, as Combine Channels makes it
//   (channel_dialog.h, ChannelCommands::combine);
// - join_fields: the mosaic of open images on one sky grid as a new image, as Join Fields makes
//   it (starbench/sky_mosaic.h); match_fields: those images brought to one brightness and
//   background, each in a step of its own history, as Match Fields applied to all fields does
//   (starbench/field_matching.h);
// - paint_stroke: a stroke of the brush or the eraser on the active layer or its mask
//   (paint_tools.h); clone_stroke: a stroke of the clone stamp (clone_stamp.h); paint_gradient
//   and fill: a gradient or one value on it (gradient_tool.h);
// - select_similar: the pixels similar to one, as the magic wand selects them (magic_wand.h).
// - transform_layer: moves, scales, rotates or flips a layer, as the move tool and Layer >
//   Transform do (move_tool.h, transform_window.h).
// - plate_solve: finds the astrometric solution of an image and writes it into its header
//   keywords, as Plate Solve does (plate_solve.h); list_images gives an image's solution.
// - calibrate_frames: calibrates light frame files with master files into a folder, as the
//   Calibration window does (calibration_window.h); the open images are not touched.
// - register_frames: aligns frame files onto a reference by their stars into a folder, with a
//   registration record if asked for, as the Star Alignment window does
//   (star_alignment_window.h); the open images are not touched.
// - normalise_frames: writes the local normalisation data of registered frame files into a
//   folder, as the Local Normalisation window does (local_normalisation_window.h); the open
//   images are not touched.
// - integrate_frames: integrates registered frame files and opens the result and its rejection
//   maps as new images, as File > Integration does (integration_run.h); no file is written.
// - cosmetic_correct_frames and debayer_frames: correct the defective pixels of frame files and
//   debayer raw colour frame files into a folder, as the Cosmetic Correction and Debayer windows
//   do (starbench/cosmetic_correction.h, starbench/debayer.h); the open images are not touched.
// - drizzle_frames: drizzles the frames of a registration record into a file and its weight
//   map, as the Drizzle Integration window does (drizzle_window.h); the open images are not
//   touched.
// - preprocessing_arrangement, preprocessing_check and preprocessing_run: an arrangement of
//   preprocessing made from frame files and folders or changed (its settings for all and own
//   settings of a group, target or stack, written to a file if asked), its plan with the findings
//   of the checks, and its run into its output folder from raw frames to stacks, as the
//   Preprocessing window does (starbench/preprocessing_plan.h, preprocessing_run.h); the open
//   images are not touched.
//
// Images are named by the argument "image" (and "source" of change_selection,
// add_layer_from_image and set_mask_from_image): their id, a number given in the order they open
// and never given twice, or their name (ImageSession::name), which the main window keeps unique
// among the open images without regard to case.
//
// The user stays in charge: every call is written to the console log, saying who asks for what
// on which image. Only the questions of run_result that repeat while the run goes on get no line
// of their own: the first says so, and the one that brings the answer has a line. Changes go
// through the image's session (image_session.h) as the user's own steps do: they are steps of the
// history that the user can undo, they are refused while the image is busy, and their outcome is
// the session's own message. Saving never replaces a file unless the call says so, and closing an
// image with unsaved changes needs an explicit flag.
//
// Every result that opens images names them in "opened_images": [{"id", "name"}]. Everything a
// call returns is English whatever language the interface shows: each call runs in a SourceTexts
// scope (source_texts.h), while the console lines the tools write stay in the user's language.
//
// Threads. The tools live on the GUI thread. Steps, opening and saving run on worker threads
// through the session; a render for render_view runs on the workspace's thread pool. A call
// finishes when its work has finished, through the callback that McpToolbox::call takes.
//
// Cancellation. A call whose work can stop early returns a way to cancel it: steps of a session
// that check for it, the frame tools, integration, drizzle and plate solving; cancelling one
// cancels only the steps the call itself started. The others return none and run to their end:
// open_image, close_image, duplicate_image, new_image_from_layer, combine_channels, join_fields,
// apply_process with new_image, make_selection with an image as result, save_image (a save
// cannot be stopped once it writes) and every call that answers at once. An error that escapes a
// tool is the call's failure, never the server's.
//
// The rule for calls whose client stops waiting: the server sets no time limit on a call. A call
// stops its work only when its client cancels it, as its protocol revision defines cancelling
// (mcp_protocol.h: notifications/cancelled, or in revision 2026-07-28 closing the connection).
// A client that only times out or goes away without cancelling (revisions with a session) leaves
// its step running: the step's result lands in the image's history, which is cheaper than doing
// the work again, and list_images shows the step meanwhile, which cancel_step stops. A "timed
// out" message is the client's own; this server never answers so.
//
// Background. apply_process, make_selection (with a selection as result) and save_image take
// background: true, which answers the call as soon as its step has started (or waits for its turn
// on the graphics card) with the image and what runs; refusals come at once as without it. The
// other tools run short steps, or no step of one image: new_image and mask_image make new images,
// match_fields runs a step on each field, plate_solve solves before its step, and the frame tools
// and integration run on no image. A background file run has its own run_id for run_result
// and cancel_run. Every call that runs a step on an image (follow_steps) and is still running when
// its tool returns has its answer kept when it ends, with a background start or without one (a call
// whose client stopped waiting): one answer per image, as large as the answer itself (a few
// kilobytes), until the next step on that image starts, whoever starts it, or the image closes.
// A fetch does not drop it, since the answer to step_result can be lost as the first answer was;
// the next step drops it, since its statistics and history position describe a state that is
// gone then.
// A step_result that waits answers with the end of the step that ran when it began, also one
// that is not kept because the next step started at once (settling_), naming that next step.

#pragma once

#include "mcp_protocol.h"
#include "mcp_workspace.h"

#include <QDateTime>
#include <QJsonArray>
#include <QMetaObject>
#include <QObject>
#include <QPointer>

#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace starbench::app {

class ImageSession;
struct StepResult;

class McpTools : public QObject, public McpToolbox {
    Q_OBJECT

  public:
    /// The longest side of a picture of render_view, in pixels.
    static constexpr int largest_render = 2048;
    /// The largest PNG of render_view, in bytes.
    static constexpr qsizetype largest_png = 8 << 20;
    /// Most pixels on a side of get_sample_values.
    static constexpr int largest_sample_region = 16;
    /// The samples of line_profile when most_samples is not given.
    static constexpr int default_profile_samples = 500;
    /// The length of a cross profile of line_profile when cross_length is not given, in pixels.
    static constexpr double default_cross_length = 40.0;
    /// The smallest width, spacing and cross length of line_profile, in pixels.
    static constexpr double smallest_profile_step = 0.01;
    /// The largest spacing and cross length of line_profile, in pixels.
    static constexpr double largest_profile_length = 1e6;
    /// The largest distance along the path of a cross profile of line_profile, in pixels.
    static constexpr double largest_cross_at = 1e9;
    /// Most steps of one undo or redo call.
    static constexpr int most_moves = 100;
    /// Most corners of a polygon of select_shape.
    static constexpr int most_shape_points = 100000;
    /// Most points of a stroke of paint_stroke and clone_stroke.
    static constexpr int most_stroke_points = 100000;
    /// How long cancel_step and close_image with cancel_step wait for a step to end before they
    /// answer, in seconds, unless the call says otherwise; and the longest a call may ask for.
    static constexpr int default_stop_wait = 10;
    static constexpr int longest_stop_wait = 60;
    /// How long step_result waits for a running step to end unless the call says otherwise, and
    /// the longest a call may ask for, in seconds.
    static constexpr int default_result_wait = 10;
    static constexpr int longest_result_wait = 60;

    /// The workspace must outlive the tools.
    explicit McpTools(McpWorkspace& workspace, QObject* parent = nullptr);
    ~McpTools() override;

    McpTools(const McpTools&) = delete;
    McpTools& operator=(const McpTools&) = delete;
    McpTools(McpTools&&) = delete;
    McpTools& operator=(McpTools&&) = delete;

    [[nodiscard]] QJsonArray definitions() const override { return definitions_; }
    std::function<void()> call(const QString& name, const QJsonObject& arguments,
                               const McpClient& client,
                               std::function<void(McpToolResult)> done) override;
    void unknown_tool(const QString& name, const McpClient& client) override;

    /// The instructions for assistants, for the server's description.
    [[nodiscard]] static QString instructions();
    /// How many answers are kept for step_result (one at most per open image); for tests.
    [[nodiscard]] std::size_t kept_answers() const noexcept { return kept_.size(); }

  signals:
    /// A call whose answer is kept for the image (step_result) has ended; the answer is kept
    /// unless a step started on the image meanwhile or the image closed.
    void answer_settled(int image);
    void run_settled(const QString& id);

  private:
    class Call;
    using Tool = void (McpTools::*)(Call& call);

    /// The answer of a call that ran a step on an image, for step_result.
    struct KeptAnswer {
        McpToolResult result;
        /// The summary of the answer: its text without the JSON text that follows it.
        QString summary;
        QString tool;
        QString client;
        bool background = false;
        QDateTime started;
        QDateTime ended;
        /// How often step_result has given it.
        int fetches = 0;
        /// Drop it when the next step on the image starts and when the image closes.
        std::vector<QMetaObject::Connection> connections;
    };

    struct FileRun {
        QString id;
        QString tool;
        std::function<void()> cancel;
        std::optional<McpToolResult> answer;
        bool stopping = false;
        /// The clients whose first question for the answer is in the console.
        std::set<QString> asked;
        [[nodiscard]] McpToolResult status() const;
    };
    void detach_run(Call& call);
    void run_result(Call& call);
    void list_images(Call& call);
    void open_image(Call& call);
    void save_image(Call& call);
    void close_image(Call& call);
    /// Closes the image of the session once it is not busy (close_image).
    void close_session(Call& call, int id, ImageSession& session, bool discard);
    /// Stops the step that runs on an image, whoever started it, and answers when it has ended
    /// or after a bounded wait (cancel_step).
    void cancel_step(Call& call);
    /// The kept answer of the last step on an image that a call ran, or what runs, after a
    /// bounded wait (step_result).
    void step_result(Call& call);
    void rename_image(Call& call);
    void duplicate_image(Call& call);
    void image_statistics(Call& call);
    void image_header(Call& call);
    void edit_image_header(Call& call);
    void inspect_stars(Call& call);
    void inspect_illumination(Call& call);
    void list_processes(Call& call);
    void describe_process(Call& call);
    void apply_process(Call& call);
    void make_selection(Call& call);
    void change_selection(Call& call);
    /// A selection from a rectangle, an ellipse or a polygon (Document::select_shape).
    void select_shape(Call& call);
    /// apply_process, or make_selection (a process that makes a selection, with a combination).
    void run_process(Call& call, bool selection);
    void history(Call& call);
    void undo(Call& call);
    void redo(Call& call);
    void move_in_history(Call& call, bool back);
    void render_view(Call& call);
    void get_sample_values(Call& call);
    void line_profile(Call& call);
    void list_layers(Call& call);
    void add_adjustment_layer(Call& call);
    void add_group(Call& call);
    void add_layer_from_image(Call& call);
    void set_mask_from_image(Call& call);
    void change_layer(Call& call);
    void flatten_image(Call& call);
    void new_image_from_layer(Call& call);
    /// The mosaic of open images on one sky grid (McpWorkspace::join_fields).
    void combine_channels(Call& call);
    void join_fields(Call& call);
    /// The fields of a mosaic matched, each in a step of its own history, as Apply to All
    /// Fields of Match Fields does.
    void match_fields(Call& call);
    void selection_as_image(Call& call);
    /// Opens a mask image of image (McpWorkspace::new_mask_image) and finishes the call with it.
    /// apply_process with new_image: the new images of Pixel Math, LRGB Combination, Dual-Band
    /// Separation or Join Fields (McpWorkspace::make_new_images), from image where there is one.
    void make_new_images(Call& call, const std::optional<McpImage>& image, const Process& process,
                         const ParameterSet& parameters, const QString& name);
    void make_mask_image(Call& call, const McpImage& image, const Process* process,
                         const ParameterSet* parameters);
    /// A stroke of the brush or the eraser (Document::paint_stroke, Document::erase_stroke).
    void paint_stroke(Call& call);
    /// A stroke of the clone stamp (Document::clone_stroke).
    void clone_stroke(Call& call);
    /// A gradient (Document::paint_gradient), a fill (Document::fill) and a selection of the
    /// pixels similar to one (Document::select_similar).
    void paint_gradient(Call& call);
    void fill(Call& call);
    void select_similar(Call& call);
    /// A move, scale, rotation or flip of a layer (Document::transform_layer).
    void transform_layer(Call& call);
    void plate_solve(Call& call);
    /// Calibrates light frame files with masters into a folder (calibrate_frames).
    void calibrate_frames(Call& call);
    /// Models a master bias file without its noise into a file (make_superbias).
    void combine_frames(Call& call);
    void make_superbias(Call& call);
    /// Aligns frame files by their stars into a folder (register_frames, star_alignment_run.h).
    void register_frames(Call& call);
    /// Normalises registered frame files locally into a folder (normalise_frames).
    void normalise_frames(Call& call);
    /// An integration of registered frames (McpWorkspace::integrate).
    void integrate_frames(Call& call);
    /// Cosmetic correction and debayering of frame files into a folder.
    void cosmetic_correct_frames(Call& call);
    void debayer_frames(Call& call);
    /// Drizzles the frames of a registration record into a file (drizzle_frames, drizzle_run.h).
    void drizzle_frames(Call& call);
    /// Preprocessing (starbench/preprocessing_plan.h, preprocessing_run.h): an arrangement made
    /// or changed (and written to a file), its plan with the findings of the checks, and its run
    /// on the device of the Device menu with the report.
    void preprocessing_arrangement(Call& call);
    void preprocessing_check(Call& call);
    void preprocessing_run(Call& call);

    /// The image named by the argument "image" (its id or its name), or nothing after failing
    /// the call.
    [[nodiscard]] std::optional<McpImage> image_argument(Call& call);
    /// What list_images and other tools say about an image.
    [[nodiscard]] static QJsonObject image_info(const McpImage& image);
    /// What list_layers and the other layer tools say about the layers of an image.
    [[nodiscard]] static QJsonObject layers_info(int id, const ImageSession& session);
    /// Follows the layer step that the call runs on the session (follow_steps): the call ends
    /// with the step's message, the layer it acted on and the layers, and the members of extra
    /// (as_grey of add_layer_from_image).
    static void follow_layer_step(Call& call, int id, ImageSession& session, const QString& action,
                                  const QJsonObject& extra = {});
    /// Writes a refused call into the console.
    void log_refusal(const McpClient& client, const QString& tool, const QString& reason);
    /// Logs the call as a refusal and fails it.
    void refuse(Call& call, const QString& reason);
    /// Runs work of the call: an exception that leaves it stops the call's step, if one runs,
    /// and fails the call (unless it has finished), so that no exception leaves a tool.
    static void contain(Call& call, const std::function<void()>& work);
    /// Follows the steps that the call runs on the session: finished(result) receives how each
    /// ended, refused(reason) a refusal (by default the call fails with it); the end of the
    /// session fails the call, and cancelling the call cancels its running step.
    static void follow_steps(Call& call, ImageSession& session,
                             std::function<void(const StepResult&)> finished,
                             std::function<void(const QString&)> refused = {});
    /// Waits for the step that runs on the session to end, whoever runs it: ended receives how
    /// it ended, or nothing when it still runs after the limit (never sooner); once, unless the
    /// call has finished. The end of the session fails the call; cancelling the call ends it at
    /// once, and ended is not called.
    static void await_step_end(Call& call, ImageSession& session, std::chrono::milliseconds limit,
                               std::function<void(const std::optional<StepResult>&)> ended);
    /// What list_images says about the step that runs on an image; empty when none runs.
    [[nodiscard]] static QJsonObject step_info(const ImageSession& session);
    /// Calls then once the deadline has passed (a precise timer, and the deadline looked at
    /// besides, so never sooner), unless the call is destroyed first.
    static void at_deadline(Call& call, std::chrono::steady_clock::time_point deadline,
                            std::function<void()> then);
    /// After the tool of the call has returned: if a step of the call runs on an image, its
    /// answer is kept for step_result when the call ends; with background, the client is
    /// answered now with what runs. Returns whether the client has been answered.
    bool settle_running_call(Call& call);
    /// The answer kept for the image of that id, as step_result gives it; and_now adds what is
    /// true now to its structured content and its first sentence (the step that runs since).
    [[nodiscard]] McpToolResult
    kept_answer(int id, KeptAnswer& kept,
                const std::function<void(QJsonObject&, QString&)>& and_now) const;
    /// Keeps the answer for the image of the session; drops the one before.
    void keep_answer(int id, ImageSession& session, KeptAnswer kept);
    void drop_answer(int id);

    McpWorkspace& workspace_;
    QJsonArray definitions_;
    std::map<QString, Tool> tools_;
    /// The kept answers, by image id (ids are never given twice).
    std::map<int, KeptAnswer> kept_;
    std::map<QString, std::shared_ptr<FileRun>> runs_;
    std::deque<QString> completed_;
    /// The running calls whose answers will be kept, by image id.
    std::map<int, QPointer<Call>> pending_;
    /// While answer_settled is emitted: the answer that settled, kept or not.
    KeptAnswer* settling_ = nullptr;
};

} // namespace starbench::app
