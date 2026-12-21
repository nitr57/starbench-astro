// SPDX-License-Identifier: GPL-3.0-or-later

// The Combine Channels window: a tool window above the main window that makes a colour image from
// one-channel images (starbench/channels.h), such as the registered stacks of a monochrome camera
// taken through red, green and blue or narrowband filters.
//
// At the top the colour space of the sources: RGB, or HSV, HSI, CIE XYZ, CIE L*a*b* or CIE
// L*c*h*, whose three components the sources then are. Below it the palette: a preset (rgb, sho,
// hoo, ...) or a custom mix. Below it the sources, one row each: the filter of the row and the
// image for it, chosen among the open one-channel images by name or from a file that is not open
// (read in the background). A preset makes one row per filter it needs and chooses for each the
// open image whose header records that filter (FILTER), or else whose name has it as a word
// ("M42_Ha"); the user changes any choice. Each row of RGB ends in the colour of its source: a
// swatch, the hue in degrees (a number and a slider: 0 red, 120 green, 240 blue) and the strength,
// from which its weights in red, green and blue follow (ChannelColour, starbench/channels.h). A
// preset fills the colours (SHO: S II red, H-alpha green, O III blue); changing a colour makes the
// mix custom. Below the sources the mix, shown on demand (Weights): a small table of weights,
// rows red, green and blue, a column per source, which the preset and the colours fill; editing a
// weight makes the mix custom and gives the row the colour of its weights, or none where a weight
// is negative, which no colour has (the row's colour controls are then off until its weights are
// a colour again). Then the lightness: an optional one-channel image whose CIE L* replaces that of
// the colour image, with a strength. In a space other than RGB there are three rows, each
// labelled with its component in the place of the filter, which a row there does not have; the
// mix names the components too, as its rows and as its columns. Choosing the space gives each
// component the open image whose name ends in its suffix, as Split Channels names its images
// ("M42_H"), or else the image its row had. The palette, the weights (each component takes its
// image with the weight 1) and adding or removing rows do not apply and are disabled with their
// values, and so is the lightness in CIE XYZ, L*a*b* and L*c*h*, whose Y or L* is the lightness
// itself; the RGB rows and mix come back when RGB is chosen again. Images opened while the window
// is open go into the rows that have none yet, by the same rules as above. At the right
// a small picture of the result, computed from reduced sources (at most 240 pixels on their
// longer side, means of blocks of pixels) and shown with the display stretch the image window
// would suggest. A message line says what keeps the combination from being made, such as a row
// without an image or images of different sizes; the control under the pointer describes itself
// in its tooltip.
//
// An open image is used as the window shows it, without the display stretch: its composite, with
// all its layers. Combine computes on a thread of the pool and hands the result, a document
// with its render, to the function given (the main window opens it as a new image, unsaved).

#pragma once

#include "source_texts.h"

#include <starbench/channels.h>
#include <starbench/image.h>

#include <QImage>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSlider;
class QThreadPool;
class QVBoxLayout;

namespace starbench::app {

class DecimalSpinBox;
class HelpTip;
class SteadyText;
class ImageWindow;
struct RenderedDocument;

/// An image the window can take as a source: an open image or a file.
struct ChannelCandidate {
    /// "window:<address>" or "file:<path>": stays the same while the image or file is listed.
    QString key;
    /// The image's name, or the file name.
    QString name;
    /// The open image, or null for a file.
    QPointer<ImageWindow> window;
    /// The file, for a file; empty for an open image.
    QString file_path;
    /// The samples: the composite of an open image, the file's image once it is read (null while
    /// it is read, or if it could not be).
    std::shared_ptr<const Image> image;
    /// The header of an open image: its document's, since the composite has none (the image
    /// window's bar and the colour calibration read the astrometric solution of the result from
    /// it). Null for a file, whose image has its own.
    std::shared_ptr<const ImageMetadata> metadata;
    /// Why the file could not be read; empty otherwise.
    QString problem;
};

/// The filter the name of an image has as a word (recognise_channel_filter), such as "Ha" in
/// "M42_Ha_300s.fits"; a single letter counts only as the last word of several, as "R" in "M42_R"
/// (the names Split Channels gives). Nothing if none, or more than one.
[[nodiscard]] std::optional<ChannelFilter> filter_in_name(const QString& name);

/// The component of a colour space whose suffix (ColourComponentInfo::suffix) the name has as the
/// last of several words, as Split Channels names its images: 2 for "M42_V" in HSV. The case
/// counts, as it tells "M42_b" (b*) from "M42_B" (blue). Nothing in RGB, where filter_in_name
/// finds the channels.
[[nodiscard]] std::optional<std::size_t> component_in_name(const QString& name, ColourSpace space);

/// Every n-th pixel of an image in both directions (the middle one of each block of n x n), so
/// that its longer side has at most longest pixels; the image itself if it is small enough. Used
/// for the picture of the result: picked pixels keep the noise of the full image, which means of
/// the blocks would smooth away, and with it the display stretch its window suggests (the
/// suggestion clips the shadows by the spread of the background).
[[nodiscard]] Image reduced_image(const Image& image, std::size_t longest);

/// The means of the same blocks as reduced_image; samples without a value are left out of a
/// block's mean (NaN if it has none). The picture shows these, with the display stretch that the
/// statistics of the picked pixels suggest: as the image window shows the full image reduced.
[[nodiscard]] Image block_mean_image(const Image& image, std::size_t longest);

/// The two reductions of a source of the picture.
struct ReducedImages {
    Image picked;
    Image mean;
};

/// The name of a colour space as the program shows it.
[[nodiscard]] QString colour_space_label(ColourSpace space);
/// The name of a component of a colour space: a row of the sources and of the mix.
[[nodiscard]] QString colour_component_label(ColourSpace space, std::size_t component);

/// What the window computes for Combine: the result as a document with its render, its name and
/// what it was made from.
struct ChannelResult {
    std::shared_ptr<RenderedDocument> document;
    /// The name for the new image, such as "SHO" or "LRGB".
    QString name;
    /// What the image was made from, as the start of its history says it: "the combination of
    /// Ha, OIII and SII".
    ImageOrigin origin;
    /// For the console: the channels and their sources, and the time it took.
    QString report;
    /// For the console: why the sources' astrometric solution was not carried over (the
    /// engine's sentences, result_metadata.h); empty when there is nothing to say.
    QStringList notes;
};

/// A combination of one-channel images as Combine makes it: the sources, the mix, the colour
/// space and the lightness.
struct ChannelCombination {
    /// The sources and their headers (the document's of an open image, whose composite has
    /// none; null for an image with its own) and names.
    std::vector<std::shared_ptr<const Image>> images;
    std::vector<std::shared_ptr<const ImageMetadata>> headers;
    QStringList names;
    /// The filters of the sources, for the name of the result in RGB (channel_mix_letters).
    std::vector<ChannelFilter> filters;
    ChannelMix mix;
    ColourSpace space = ColourSpace::rgb;
    /// The one-channel image whose CIE L* replaces the lightness, with its header and name and
    /// the strength (replace_lightness); null for none.
    std::shared_ptr<const Image> lightness;
    std::shared_ptr<const ImageMetadata> lightness_header;
    QString lightness_name;
    double strength = 1.0;
};

/// The texts of a combination: the name of the result ("SHO", "LHSV"), what it was made from as
/// the start of its history says it, and the console's description of the mix.
struct ChannelCombinationTexts {
    QString name;
    QString origin;
    QString report;
};
[[nodiscard]] ChannelCombinationTexts
channel_combination_texts(const ChannelCombination& combination);

/// Combines on a thread of the pool as Combine does (combine_channels, then replace_lightness
/// with a lightness image). done is called on the GUI thread while context lives: with the
/// result (its report with the time it took), or nothing and the reason (the engine's message).
void combine_channel_images(
    QThreadPool& pool, QObject* context, ChannelCombination combination,
    std::function<void(std::optional<ChannelResult> result, const QString& problem)> done);

class ChannelCombineWindow : public QWidget {
    Q_OBJECT

  public:
    /// pool runs the reading of files and the combination; finished receives each result.
    ChannelCombineWindow(QThreadPool& pool, std::function<void(ChannelResult)> finished,
                         QWidget* parent = nullptr);
    ~ChannelCombineWindow() override;

    ChannelCombineWindow(const ChannelCombineWindow&) = delete;
    ChannelCombineWindow& operator=(const ChannelCombineWindow&) = delete;
    ChannelCombineWindow(ChannelCombineWindow&&) = delete;
    ChannelCombineWindow& operator=(ChannelCombineWindow&&) = delete;

    /// The open images; the one-channel ones are offered. Choices of images that are no longer
    /// open are cleared.
    void set_open_images(const std::vector<ImageWindow*>& windows);
    /// Reads the files and offers them as sources; files listed already are left out.
    void add_files(const QStringList& paths);
    /// Whether files are being read.
    [[nodiscard]] bool reading() const noexcept { return reads_ > 0; }

    /// The images offered, in the order of the lists: open images first, then files.
    [[nodiscard]] const std::vector<ChannelCandidate>& candidates() const noexcept {
        return candidates_;
    }

    /// Chooses the colour space of the sources.
    void choose_space(ColourSpace space);
    [[nodiscard]] ColourSpace space() const noexcept { return space_; }

    /// Chooses a preset by its identifier, or the custom mix with an empty text.
    void choose_preset(const QString& identifier);
    /// The identifier of the chosen preset, or an empty text for a custom mix.
    [[nodiscard]] QString preset() const;

    /// The source rows: their filters and the keys of their images (empty for none).
    [[nodiscard]] std::vector<ChannelFilter> filters() const;
    [[nodiscard]] QStringList chosen_keys() const;
    /// Adds a source row with the filter; removes a row.
    void add_source(ChannelFilter filter);
    void remove_source(int row);
    /// Chooses the image of a row by its key; an empty key for none.
    void choose_image(int row, const QString& key);
    void set_filter(int row, ChannelFilter filter);

    /// The weights of the table, and setting one (which makes the mix custom).
    [[nodiscard]] ChannelMix mix() const;
    void set_weight(std::size_t channel, int source, double weight);

    /// The colour of each source row as its controls show it: that of its weights
    /// (channel_colour_of_weights), with the hue the row was given where the strength is 0;
    /// nothing for a row whose weights are no colour (a negative weight).
    [[nodiscard]] std::vector<std::optional<ChannelColour>> colours() const;
    /// Gives a row a colour, as its controls do: its weights become those of the colour, and the
    /// mix custom. In RGB only.
    void set_colour(int row, const ChannelColour& colour);
    /// Shows or hides the table of weights.
    void show_weights(bool shown);
    [[nodiscard]] bool weights_shown() const;

    /// The lightness: whether it is replaced, by which image (a key) and with what strength.
    void set_lightness(bool on, const QString& key = {}, double strength = 1.0);

    /// What keeps the combination from being made, for the user; empty if it can be made.
    [[nodiscard]] QString problem() const;
    /// The text of the message line.
    [[nodiscard]] QString message() const;
    /// Starts the combination, as Combine does; false (with the message) if it cannot be made
    /// or one runs already.
    bool combine();
    [[nodiscard]] bool combining() const noexcept { return combining_; }

    /// The picture of the result; null while there is none.
    [[nodiscard]] QImage preview() const { return preview_; }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    struct Row {
        /// The component of the row in a space other than RGB, in the place of the filter, which
        /// is hidden there; hidden in RGB.
        QLabel* component = nullptr;
        QComboBox* filter = nullptr;
        QComboBox* image = nullptr;
        /// The colour of the source, in RGB only: its swatch, hue (a number and a slider) and
        /// strength; the saturation of its weights is kept when the hue or strength changes.
        QLabel* swatch = nullptr;
        DecimalSpinBox* hue = nullptr;
        QSlider* hue_slider = nullptr;
        DecimalSpinBox* strength = nullptr;
        double saturation = 1.0;
        /// Whether the row's weights are a colour.
        bool coloured = true;
        QPushButton* remove = nullptr;
    };

    void build();
    void refresh_open_images();
    void rebuild_rows(const std::vector<ChannelFilter>& filters, const QStringList& keys);
    /// The table for the rows, with the weights of keep where it has them, 0 elsewhere.
    void rebuild_weights(std::optional<ChannelMix> keep = std::nullopt);
    void fill_image_combo(QComboBox& combo, const QString& key) const;
    void refill_image_combos();
    void apply_preset_weights();
    /// Gives every row the colour of its weights.
    void colours_from_weights();
    /// The weights of a row from its colour controls, after the user changed them.
    void colour_edited(std::size_t row);
    void update_swatch(const Row& row) const;
    /// Shows or hides the table of weights by the check box; outside RGB it is always shown.
    void update_weights_visibility();
    /// Labels, enables and disables what depends on the colour space.
    void update_space_controls();
    /// Whether the lightness can be replaced in the chosen space, and is.
    [[nodiscard]] bool lightness_applies() const;
    [[nodiscard]] bool lightness_used() const;
    void image_chosen(QComboBox* combo);
    void choose_files(QComboBox* combo);
    [[nodiscard]] const ChannelCandidate* candidate(const QString& key) const;
    /// The filter of a candidate: the one its header records, or else the one in its name.
    [[nodiscard]] std::optional<ChannelFilter>
    candidate_filter(const ChannelCandidate& entry) const;
    /// Whether a candidate is meant for a source row: in RGB, whether its filter is the row's
    /// filter; in another space, whether its name names the row's component (component_in_name).
    [[nodiscard]] bool meant_for(const ChannelCandidate& entry, std::size_t row,
                                 ChannelFilter filter) const;
    /// The key of the first candidate meant for the row that is not taken, among the keys of
    /// among if given; an empty key if there is none.
    [[nodiscard]] QString suggested_key(std::size_t row, ChannelFilter filter,
                                        const QStringList& taken,
                                        const QStringList* among = nullptr) const;
    /// Gives each row without an image the first of the candidates of the keys that is meant
    /// for it.
    void fill_empty_rows(const QStringList& keys);
    void update_state();
    void update_preview();
    void help(QWidget* widget, const QString& text);

    QThreadPool& pool_;
    std::function<void(ChannelResult)> finished_;
    std::vector<ChannelCandidate> candidates_;
    std::vector<QPointer<ImageWindow>> open_windows_;
    std::vector<Row> rows_;
    /// Weights by channel and row, as the table shows them.
    std::vector<std::array<DecimalSpinBox*, colour_channel_count>> weights_;
    /// Reduced images for the picture, by the image they were made from.
    std::map<const Image*,
             std::pair<std::weak_ptr<const Image>, std::shared_ptr<const ReducedImages>>>
        reduced_;
    ColourSpace space_ = ColourSpace::rgb;
    /// The rows and the mix of RGB while another space is chosen.
    std::vector<ChannelFilter> rgb_filters_;
    QStringList rgb_keys_;
    ChannelMix rgb_mix_;
    int reads_ = 0;
    bool combining_ = false;
    /// Set while the window fills controls itself, so that their signals change nothing.
    bool filling_ = false;
    QImage preview_;

    QComboBox* space_box_ = nullptr;
    QComboBox* palette_ = nullptr;
    QGridLayout* source_grid_ = nullptr;
    QPushButton* add_button_ = nullptr;
    QCheckBox* weights_toggle_ = nullptr;
    QGridLayout* weight_grid_ = nullptr;
    QCheckBox* lightness_ = nullptr;
    QComboBox* lightness_image_ = nullptr;
    DecimalSpinBox* strength_ = nullptr;
    QLabel* picture_ = nullptr;
    SteadyText* message_ = nullptr;
    HelpTip* explanation_ = nullptr;
    QPushButton* combine_button_ = nullptr;
};

} // namespace starbench::app
