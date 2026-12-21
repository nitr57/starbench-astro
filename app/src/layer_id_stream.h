// SPDX-License-Identifier: GPL-3.0-or-later

// Writing and reading a LayerId with QDataStream, as the 64-bit number it is.
//
// Every header whose class has a LayerId in a signal, slot or invokable function includes this
// file. Qt builds a meta-type for such a type, and with it the functions that stream the type if
// it can be streamed; an enumeration can, through Qt's own operators for enumerations. Those hand
// the enumeration's underlying type to QDataStream, which Qt 6.4 cannot do for std::uint64_t
// where that is unsigned long: QDataStream takes quint64, which is unsigned long long, and the
// call is ambiguous. The operators below are not templates, so they are chosen instead.

#pragma once

#include <starbench/layer.h>

#include <QDataStream>
#include <QtGlobal>

namespace starbench {

inline QDataStream& operator<<(QDataStream& stream, LayerId id) {
    return stream << static_cast<quint64>(id);
}

inline QDataStream& operator>>(QDataStream& stream, LayerId& id) {
    quint64 value = 0;
    stream >> value;
    id = static_cast<LayerId>(value);
    return stream;
}

} // namespace starbench
