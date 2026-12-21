#pragma once
#include <QJsonObject>
#include <QString>

namespace kol {
inline int wordCount(QStringView text) {
    bool word = false;
    int count = 0;
    for (const auto ch : text) {
        if (ch.isSpace()) word=false;
        else if (!word && (ch.isLetterOrNumber() || ch.isHighSurrogate())) {
            word=true;
            ++count;
        }
    }
    return count;
}

// Same inclusive numeric ranges as the file and shared collections. Dates use
// a half-open interval in local time, converted to epoch milliseconds by the UI.
inline bool matchesLibrary(const QJsonObject& row,const QJsonObject& filters) {
    if (filters.isEmpty()) return true;
    if (filters["imported"].isBool() && filters["imported"].toBool()!=row["imported"].toBool()) return false;
    const auto started=row["started"].toInteger();
    if ((filters.contains("from") && started<filters["from"].toInteger()) ||
        (filters.contains("until") && started>=filters["until"].toInteger()))
        return false;
    for (const auto* name:{"bytes","seconds","words"}) {
        const auto key=QString::fromLatin1(name);
        const auto minimum=filters[key+"Min"], maximum=filters[key+"Max"];
        if (!minimum.isDouble() && !maximum.isDouble()) continue;
        const auto value=row[key];
        if (!value.isDouble() || (minimum.isDouble() && value.toDouble()<minimum.toDouble()) ||
            (maximum.isDouble() && value.toDouble()>maximum.toDouble())) return false;
    }
    for (const auto* key:{"model","provider","app"})
        if (!row[key].toString().normalized(QString::NormalizationForm_C).contains(
                filters[key].toString().trimmed().normalized(QString::NormalizationForm_C),Qt::CaseInsensitive))
            return false;
    for (const auto* key:{"profile","status"})
        if (!filters[key].toString().isEmpty() && filters[key]!=row[key]) return false;
    const auto audio=filters["hasAudio"];
    return !audio.isBool() || row["hasAudio"]==audio;
}
} // namespace kol
