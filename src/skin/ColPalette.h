#pragma once

#include <QColor>
#include <QString>
#include <array>

namespace gmide {

// Exact 17-entry code editor color table matching GMS/GM8 *.col files
// (GMGreen.col, GMHTML5.col, GM8.col). Colors are stored as Win32 BGR DWORDs.
struct ColPalette {
    static constexpr int kColorCount = 17;

    // Indices match TPreferencesForm -> ColorList ordering in GMS 1.4
    enum Slot {
        NormalText = 0,
        Keywords = 1,
        Values = 2,
        Comments = 3,
        Strings = 4,
        Constants = 5,
        Functions = 6,
        BuiltInVars = 7,
        ResourceNames = 8,
        Background = 9,
        CurrentLine = 10,
        Selection = 11,
        LineNumbersText = 12,
        LineNumbersBg = 13,
        ErrorText = 14,
        MatchedBracket = 15,
        FindHighlight = 16
    };

    std::array<QColor, kColorCount> colors;

    ColPalette();
    bool loadFromFile(const QString& xmlPath);
    bool saveToFile(const QString& xmlPath) const;

    static QColor fromDelphiColorRef(uint32_t bgr);
    static uint32_t toDelphiColorRef(const QColor& c);
    static QString slotName(int index);
};

} // namespace gmide
