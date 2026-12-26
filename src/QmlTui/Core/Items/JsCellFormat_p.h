#pragma once

// Internal: shared QJSValue cell/node format parsing for TableView and TreeView.

#include <QmlTui/Core/Primitives/Color.h>
#include <QmlTui/Core/Primitives/Span.h>
#include <QmlTui/Core/Primitives/TextStyle.h>

#include <QHash>
#include <QJSValue>
#include <QList>
#include <QString>

namespace qmltui::detail {

inline Color resolveCachedColorString(const QString& str, QHash<QString, uint32_t>& cache) {
    if (str.isEmpty()) return Color::Invalid;
    const auto cached = cache.constFind(str);
    if (cached != cache.cend()) return Color::fromArgb32(cached.value());
    const Color parsed = Color::fromString(str);
    if (!parsed.isValid()) return Color::Invalid;
    if (cache.size() >= 256) cache.clear();
    cache.insert(str, parsed.argb32());
    return parsed;
}

inline Color resolveJsColor(const QJSValue& prop, QHash<QString, uint32_t>& cache) {
    if (prop.isUndefined()) return Color::Invalid;
    if (prop.isString()) return resolveCachedColorString(prop.toString(), cache);
    const QVariant cv = prop.toVariant(QJSValue::RetainJSObjects);
    if (cv.metaType() == QMetaType::fromType<Color>()) return cv.value<Color>();
    return resolveCachedColorString(prop.toString(), cache);
}

// Applies a JS formatter return value (Span array, Span object, or plain format
// descriptor object) into the caller's text/spans/style fields. Returns true
// when `result` was a plain descriptor object so callers can inspect any
// view-specific properties (such as TableView's `align` / `padding`).
inline bool applyJsFormatResult(const QJSValue& result, QString& text, QList<Span>& spans,
                                Color& formatFg, Color& formatBg, TextStyle& formatStyle,
                                bool& spansOverrideSelection,
                                QHash<QString, uint32_t>& colorCache) {
    if (result.isArray()) {
        QList<Span> formattedSpans;
        if (Span::tryExtractList(result.toVariant(), /*allowVariantMap=*/true, formattedSpans)) {
            spans = std::move(formattedSpans);
            spansOverrideSelection = true;
        }
        return false;
    }
    if (!result.isObject()) return false;

    const QVariant retained = result.toVariant(QJSValue::RetainJSObjects);
    if (retained.metaType() == QMetaType::fromType<Span>()) {
        const Span s = retained.value<Span>();
        text = s.text();
        if (s.color().isValid() && !s.color().isTransparent()) formatFg = s.color();
        if (s.backgroundColor().isValid() && !s.backgroundColor().isTransparent())
            formatBg = s.backgroundColor();
        formatStyle = s.style();
        spans.clear();
        return false;
    }

    const QJSValue textProp = result.property(QStringLiteral("text"));
    if (!textProp.isUndefined()) {
        text = textProp.toString();
        spans.clear();
    }
    const QJSValue spansProp = result.property(QStringLiteral("spans"));
    if (!spansProp.isUndefined()) {
        QList<Span> formattedSpans;
        if (Span::tryExtractList(spansProp.toVariant(), /*allowVariantMap=*/true, formattedSpans)) {
            spans = std::move(formattedSpans);
            spansOverrideSelection = true;
        }
    }

    formatFg = resolveJsColor(result.property(QStringLiteral("color")), colorCache);
    formatBg = resolveJsColor(result.property(QStringLiteral("backgroundColor")), colorCache);
    const bool formatGaveFg = formatFg.isValid();
    const bool formatGaveBg = formatBg.isValid();

    const auto applyFlag = [&](const QString& key, void (TextStyle::*setter)(bool)) {
        const QJSValue prop = result.property(key);
        if (!prop.isUndefined()) (formatStyle.*setter)(prop.toBool());
    };
    applyFlag(QStringLiteral("bold"), &TextStyle::setBold);
    applyFlag(QStringLiteral("dim"), &TextStyle::setDim);
    applyFlag(QStringLiteral("italic"), &TextStyle::setItalic);
    applyFlag(QStringLiteral("underline"), &TextStyle::setUnderline);
    applyFlag(QStringLiteral("reversed"), &TextStyle::setReversed);

    if (!spansOverrideSelection && !spans.isEmpty()) {
        for (Span& s : spans) {
            if (formatGaveFg) s.resetColor();
            if (formatGaveBg) s.resetBackgroundColor();
            if (!formatStyle.isEmpty()) {
                TextStyle st = s.style();
                st.applyOverlay(formatStyle);
                s.setStyle(st);
            }
        }
    }
    return true;
}

} // namespace qmltui::detail
