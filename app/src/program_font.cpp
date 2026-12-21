// SPDX-License-Identifier: GPL-3.0-or-later

#include "program_font.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>

// The resource is in a static library: it is registered by name, from outside any namespace.
static void register_font_resource() { Q_INIT_RESOURCE(program_font); }

namespace starbench::app {

QString program_font_family() { return QStringLiteral("Inter"); }

bool apply_program_font(QApplication& application) {
    register_font_resource();
    bool complete = true;
    for (const char* file :
         {"Inter-Regular.ttf", "Inter-Medium.ttf", "Inter-SemiBold.ttf", "Inter-Bold.ttf"}) {
        const int id =
            QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/") + QLatin1String(file));
        complete = complete && id >= 0 &&
                   QFontDatabase::applicationFontFamilies(id).contains(program_font_family());
    }
    if (!complete) {
        return false;
    }
    QFont font = application.font();
    font.setFamily(program_font_family());
    application.setFont(font);
    return true;
}

} // namespace starbench::app
