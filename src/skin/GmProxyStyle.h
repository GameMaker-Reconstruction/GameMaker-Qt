#pragma once

#include <QProxyStyle>

namespace gmide {

class SkinManager;

// Renders authentic VCLSkin 9-slice bitmaps (buttons, checkboxes, radio buttons,
// tabs, combobox arrows) unpacked from GMGreen.skn / GMHTML5.skn on Qt6 Widgets.
class GmProxyStyle : public QProxyStyle {
    Q_OBJECT
public:
    GmProxyStyle(QStyle* baseStyle, SkinManager* skinManager);

    void drawPrimitive(PrimitiveElement element,
                       const QStyleOption* option,
                       QPainter* painter,
                       const QWidget* widget = nullptr) const override;

    void drawControl(ControlElement element,
                     const QStyleOption* option,
                     QPainter* painter,
                     const QWidget* widget = nullptr) const override;

    void drawComplexControl(ComplexControl control,
                            const QStyleOptionComplex* option,
                            QPainter* painter,
                            const QWidget* widget = nullptr) const override;

    int pixelMetric(PixelMetric metric,
                    const QStyleOption* option = nullptr,
                    const QWidget* widget = nullptr) const override;

    QSize sizeFromContents(ContentsType type,
                           const QStyleOption* option,
                           const QSize& contentsSize,
                           const QWidget* widget = nullptr) const override;

    QRect subElementRect(SubElement element,
                         const QStyleOption* option,
                         const QWidget* widget = nullptr) const override;

    int styleHint(StyleHint hint,
                  const QStyleOption* option = nullptr,
                  const QWidget* widget = nullptr,
                  QStyleHintReturn* returnData = nullptr) const override;

    static void drawNineSlice(QPainter* painter,
                              const QRect& target,
                              const QPixmap& strip,
                              int frameIndex,
                              int frameCount,
                              int left,
                              int top,
                              int right,
                              int bottom);

private:
    SkinManager* m_skin = nullptr;
};

} // namespace gmide
