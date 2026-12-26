#pragma once

// Internal: shared QVariant-to-Color extraction using Qt 6 QMetaType APIs.

#include <QmlTui/Core/Primitives/Color.h>

#include <QMetaType>
#include <QString>
#include <QVariant>

namespace qmltui::detail {

// Extracts a Color directly from a QVariant holding qmltui::Color or QString.
// Returns Color::Invalid for unrecognized types or invalid color strings.
inline Color extractColorFromVariant(const QVariant& value) {
    if (value.metaType() == QMetaType::fromType<Color>()) return value.value<Color>();
    if (value.metaType() == QMetaType::fromType<QString>())
        return Color::fromString(value.toString());
    return Color::Invalid;
}

// Extracts a Color from value, falling back to Color::resolve(value.toString(), fallbackArgb)
// for other convertible variant types.
inline Color extractColorOrResolve(const QVariant& value, uint32_t fallbackArgb = 0xFFFFFFFFu) {
    if (value.metaType() == QMetaType::fromType<Color>()) return value.value<Color>();
    if (value.metaType() == QMetaType::fromType<QString>())
        return Color::fromString(value.toString());
    return Color::fromArgb32(Color::resolve(value.toString(), fallbackArgb));
}

// Resolves a Color variant to ARGB32, using fallbackArgb when invalid.
inline uint32_t resolveColorVariantArgb(const QVariant& value,
                                        uint32_t fallbackArgb = 0xFFFFFFFFu) {
    const Color parsed = extractColorFromVariant(value);
    if (parsed.isValid()) return parsed.argb32();
    return Color::resolve(value.toString(), fallbackArgb);
}

} // namespace qmltui::detail
