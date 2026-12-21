// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.h"

#include "astro_detective.h"
#include "background.h"
#include "channel_dialog.h"
#include "channel_matching.h"
#include "image_comparison.h"
#include "image_session.h"
#include "image_window.h"
#include "live_comparison.h"
#include "log.h"
#include "narrowband_studio.h"
#include "observation_tools.h"
#include "sky_simulator.h"
#include "stack_analysis.h"
#include "status_line.h"

#include <QMenuBar>

namespace starbench::app {

void MainWindow::build_astronomy_menu(QMenu& view) {
    auto* menu = menuBar()->addMenu(tr("&Astronomy"));
    menu->setObjectName(QStringLiteral("astronomy_menu"));

    // Keep a single tool per action, also when the same action appears in another menu.
    const auto add = [this, menu](const QString& name, const QString& title, QSize size,
                                  auto make) {
        auto* action = menu->addAction(
            title, this, [this, name, size, make, tool = QPointer<QWidget>()]() mutable {
                if (tool) {
                    show_tool_window(tool);
                    return;
                }
                tool = make();
                open_tool_window(tool, name, true, size);
            });
        action->setObjectName(name);
        return action;
    };
    const auto follow = [this](auto* tool) {
        const auto refresh = [this, tool] {
            tool->set_windows(image_windows(), active_image_window());
        };
        connect(this, &MainWindow::open_images_changed, tool, refresh);
        refresh();
        return tool;
    };
    auto* compare = add(QStringLiteral("live_comparison"), tr("Live Comparison…"), {900, 600},
                        [follow] { return follow(new LiveComparison); });
    view.insertAction(comparison_->menu()->menuAction(), compare);
    add(QStringLiteral("quality_monitor"), tr("Image Quality Monitor…"), {700, 420},
        [this] { return new QualityMonitor(*this, pool_); });
    add(QStringLiteral("exposure_analysis"), tr("Exposure Analysis…"), {480, 340},
        [this] { return new ExposureAnalysis(*this); });
    add(QStringLiteral("sky_simulator"), tr("Light Pollution Simulator…"), {750, 660},
        [this] { return new SkySimulator(*this, pool_); });
    menu->addSeparator();
    auto* studio =
        add(QStringLiteral("narrowband_studio"), tr("Narrowband Studio…"), {980, 740}, [this] {
            auto* tool = new NarrowbandStudio(pool_, [this](ChannelResult result) {
                open_made_image(std::move(*result.document), result.name, result.origin);
                log().info(result.report);
                for (const auto& note : result.notes) {
                    log().warning(note);
                }
            });
            const auto refresh = [this, tool] { tool->set_open_images(image_windows()); };
            connect(this, &MainWindow::open_images_changed, tool, refresh);
            refresh();
            return tool;
        });
    if (auto* channels = findChild<QMenu*>(QStringLiteral("channels_menu"))) {
        channels->addAction(studio);
    }
    // The producing worker transfers ownership of its pixels. Measuring a full-size result
    // for the display can take time too, so do that on the pool before opening the window.
    const auto publish = [this](std::shared_ptr<Image> pixels, const QString& name) {
        run_in_background<RenderedDocument>(
            pool_, this,
            [pixels = std::move(pixels)](const auto&) {
                return make_rendered_document(std::move(*pixels));
            },
            [this, name](Outcome<RenderedDocument> result) {
                if (auto* made = std::get_if<RenderedDocument>(&result)) {
                    open_made_image(std::move(*made), name, {name, name});
                } else {
                    const auto message = failure_message(std::get<Failure>(result));
                    log().warning(message);
                    status_line().showMessage(message, 8000);
                }
            });
    };
    add(QStringLiteral("hdr_composition"), tr("HDR Composition…"), {580, 420},
        [this, follow, publish] { return follow(new ChannelMatching(true, pool_, publish)); });
    add(QStringLiteral("psf_matching"), tr("PSF Matching…"), {580, 380},
        [this, follow, publish] { return follow(new ChannelMatching(false, pool_, publish)); });
    menu->addSeparator();
    add(QStringLiteral("split_stack"), tr("Split Stack…"), {690, 540},
        [this, publish] { return new StackAnalysis(false, pool_, publish); });
    add(QStringLiteral("comet_stacking"), tr("Comet Stacking…"), {690, 600},
        [this, publish] { return new StackAnalysis(true, pool_, publish); });
    add(QStringLiteral("astro_detective"), tr("Astro Detective…"), {960, 680},
        [this, follow, publish] { return follow(new AstroDetective(pool_, publish)); });
}

} // namespace starbench::app
