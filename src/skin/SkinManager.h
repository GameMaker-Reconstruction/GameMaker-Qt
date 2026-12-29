#pragma once

#include "skin/ColPalette.h"

#include <QColor>
#include <QCursor>
#include <QFont>
#include <QHash>
#include <QIcon>
#include <QObject>
#include <QPixmap>
#include <QString>
#include <QStringList>

class QApplication;

namespace gmide {

struct NineSliceMargins {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

struct SkinColors {
    QColor windowFace;        // ButtonFace / Color0 (#3A3A3A in GMS, #F0F0F0 in GM8)
    QColor textPrimary;       // ButtonText / Color1
    QColor textSecondary;     // Color2
    QColor inputBackground;   // Color3 (#212121 in GMS, #FFFFFF in GM8)
    QColor darkSurface;       // Color4 / Menubar (#151515 in GMS, #F0F0F0 in GM8)
    QColor menuBackground;    // Menu (#3A3A3A in GMS, #F0F0F0 in GM8)
    QColor menuText;          // MenuText
    QColor menuBarText;       // MenuBarText (#508716 in GMGreen, #EC8444 in GMHTML5, #000000 in GM8)
    QColor accent;            // Color5 (#508716 in GMGreen, #B75214 in GMHTML5, #3399FF in GM8)
    QColor borderMuted;       // Color6 (#808080)
    QColor mdiBackground;     // Workspace canvas behind MDI windows
    QColor selectionBg;       // Selected item background in trees/lists
    QColor selectionText;     // Selected item text
    QColor titleTextActive;
    QColor titleTextInactive;
};

struct SkinBitmaps {
    bool loaded = false;

    QPixmap buttons;
    NineSliceMargins buttonsMargins{5, 4, 5, 4};

    QPixmap checkBox;
    int checkBoxFrames = 12;

    QPixmap radioButton;
    int radioButtonFrames = 8;

    QPixmap tab;
    NineSliceMargins tabMargins{4, 3, 5, 0};

    QPixmap tabPane;
    NineSliceMargins tabPaneMargins{4, 4, 4, 4};

    QPixmap comboButton;
    QPixmap header;
    QPixmap progress;
    QPixmap progressChunk;

    QPixmap scrollArrow;      // 23 frames of 17x17 (L/R/U/D x 4 states + H/V grip x 3 states)
    QPixmap scrollVThumb;     // 4 frames of 17x22
    NineSliceMargins scrollVThumbMargins{5, 5, 5, 5};
    QPixmap scrollHThumb;     // 4 frames of 22x17
    NineSliceMargins scrollHThumbMargins{5, 5, 5, 5};
    QPixmap scrollVBar;       // 4 frames of 17x17
    QPixmap scrollHBar;       // 4 frames of 17x17
    QPixmap trackThumbH;      // 5 frames of 11x21 (VCLSkin Trackbar.ThumbHorz)

    QPixmap frameTop;
    QPixmap frameBottom;
    QPixmap frameLeft;
    QPixmap frameRight;

    QPixmap closeBtn;
    QPixmap maxBtn;
    QPixmap minBtn;
    QPixmap restoreBtn;
    QPixmap mdiButtons;
};

// Manages GMS-style skins (GMGreen, GMHTML5, GM8), extracted icon packs,
// custom cursors, .col syntax palettes, and QApplication styling.
class SkinManager : public QObject {
    Q_OBJECT
public:
    static SkinManager& instance();

    void initialize(const QString& resourcesRoot);
    QString resourcesRoot() const { return m_resourcesRoot; }

    QStringList availableSkins() const;
    QString currentSkinName() const { return m_currentSkin; }
    bool isDarkSkin() const { return m_isDark; }

    const SkinColors& colors() const { return m_colors; }
    const SkinBitmaps& bitmaps() const { return m_bitmaps; }
    const ColPalette& codePalette() const { return m_colPalette; }

    // Authentic GameMaker UI font (crisp 1-bit Microsoft Sans Serif 8pt matching Delphi MS Sans Serif -11)
    static QFont uiFont(bool bold = false);
    // Authentic VCLSkin caption bar font (smooth Segoe UI 9pt)
    static QFont titleBarFont();

    void applySkin(const QString& skinName, QApplication* app);
    void applyWindowChrome(QWidget* window) const;

    // Icon accessors (authentic GMGreen green-shifted, GMHTML5 orange, and GM8 classic packs)
    QIcon iconById(int id) const;
    QIcon iconByName(const QString& name) const;
    QIcon toolbarIcon(int toolbarImageIndex) const;
    QIcon buttonIcon(int buttonImageIndex) const;
    QIcon resourceTreeIcon(int resIndex, bool bigIcons = false) const;
    QIcon eventIcon(int eventIconIndex) const;
    QIcon resourcePickerIcon() const;
    QIcon dfmGlyph(const QString& pngFileName, bool shiftGreen = true) const;
    QPixmap skinizeActionIcon(const QImage& rawLibImage) const;
    QIcon appIcon() const;
    QPixmap yoyoLogo() const;
    QCursor customCursor(const QString& cursorName) const;

signals:
    void skinChanged(const QString& skinName);

private:
    explicit SkinManager(QObject* parent = nullptr);

    void loadSkinIni(const QString& skinDir);
    void loadCursorMetadata();
    QPixmap loadSkinPixmap(const QString& filePath, bool magentaTransparent) const;
    QString buildStyleSheet() const;

    QString m_resourcesRoot;
    QString m_currentSkin = QStringLiteral("GMGreen");
    bool m_isDark = true;

    SkinColors m_colors;
    SkinBitmaps m_bitmaps;
    ColPalette m_colPalette;

    mutable QHash<QString, QIcon> m_iconCache;
    struct CursorMeta {
        int hx = 0;
        int hy = 0;
    };
    QHash<QString, CursorMeta> m_cursorMeta;
};

} // namespace gmide
