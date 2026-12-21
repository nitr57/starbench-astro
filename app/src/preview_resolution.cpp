// SPDX-License-Identifier: GPL-3.0-or-later

#include "preview_resolution.h"

#include <QCoreApplication>

namespace starbench::app {

std::size_t resolution_stride(PreviewResolution resolution) noexcept {
    switch (resolution) {
    case PreviewResolution::half:
        return 2;
    case PreviewResolution::quarter:
        return 4;
    case PreviewResolution::eighth:
        return 8;
    case PreviewResolution::automatic:
    case PreviewResolution::full:
        break;
    }
    return 1;
}

QString resolution_key(PreviewResolution resolution) {
    switch (resolution) {
    case PreviewResolution::full:
        return QStringLiteral("full");
    case PreviewResolution::half:
        return QStringLiteral("1/2");
    case PreviewResolution::quarter:
        return QStringLiteral("1/4");
    case PreviewResolution::eighth:
        return QStringLiteral("1/8");
    case PreviewResolution::automatic:
        break;
    }
    return QStringLiteral("automatic");
}

std::optional<PreviewResolution> resolution_of_key(const QString& key) {
    for (const PreviewResolution resolution : all_preview_resolutions) {
        if (resolution_key(resolution) == key) {
            return resolution;
        }
    }
    return std::nullopt;
}

QString resolution_name(PreviewResolution resolution) {
    switch (resolution) {
    case PreviewResolution::automatic:
        return QCoreApplication::translate("starbench::app::PreviewResolution", "Automatic");
    case PreviewResolution::full:
        return QCoreApplication::translate("starbench::app::PreviewResolution", "Full");
    case PreviewResolution::half:
    case PreviewResolution::quarter:
    case PreviewResolution::eighth:
        break;
    }
    return QCoreApplication::translate("starbench::app::PreviewResolution", "1/%1")
        .arg(resolution_stride(resolution));
}

QString resolution_tip(PreviewResolution resolution) {
    switch (resolution) {
    case PreviewResolution::automatic:
        return QCoreApplication::translate(
            "starbench::app::PreviewResolution",
            "Previews first follow a change at about as many pixels as the view shows, more "
            "where a fine setting would show too little at that size; the full preview follows "
            "when the settings rest. Apply always computes the whole image.");
    case PreviewResolution::full:
        return QCoreApplication::translate(
            "starbench::app::PreviewResolution",
            "Previews compute the whole image at full resolution at every change.");
    case PreviewResolution::half:
    case PreviewResolution::quarter:
    case PreviewResolution::eighth:
        break;
    }
    return QCoreApplication::translate(
               "starbench::app::PreviewResolution",
               "Previews first follow a change at 1/%1 of the resolution, coarser where the view "
               "shows fewer pixels and finer where a fine setting would show too little at that "
               "size; the full preview follows when the settings rest. Apply always computes the "
               "whole image.")
        .arg(resolution_stride(resolution));
}

} // namespace starbench::app
