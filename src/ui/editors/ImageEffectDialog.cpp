#include "ui/editors/ImageEffectDialog.h"
#include "skin/SkinManager.h"
#include "ui/editors/ImageProcessing.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QGroupBox>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QToolButton>
#include <cmath>

namespace gmide {

// ============================================================================
// Internal Helper Widgets (PreviewCanvas, HueSwatchBox, ColorSwatchBox, GradientKindButton)
// ============================================================================
class ImageEffectDialog::PreviewCanvas : public QWidget {
public:
    PreviewCanvas(bool clickable, QWidget* parent = nullptr)
        : QWidget(parent), m_clickable(clickable) {
        setFixedSize(200, 200);
        if (clickable) {
            setCursor(Qt::CrossCursor);
        }
    }

    void setImage(const QImage& img) {
        m_img = img;
        const int cw = qMax(200, img.width());
        const int ch = qMax(200, img.height());
        setFixedSize(cw, ch);
        update();
    }

    std::function<void(const QColor&)> onPixelClicked;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        // Authentic GMS TChangeForm light grey viewport background (#C0C0C0)
        p.fillRect(rect(), QColor(192, 192, 192));
        if (m_img.isNull()) return;
        const int ox = qMax(0, (width() - m_img.width()) / 2);
        const int oy = qMax(0, (height() - m_img.height()) / 2);
        const QRect imgRect(ox, oy, m_img.width(), m_img.height());
        paintTransparencyBackground(p, imgRect);
        p.drawImage(ox, oy, m_img);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (!m_clickable || e->button() != Qt::LeftButton || m_img.isNull()) {
            QWidget::mousePressEvent(e);
            return;
        }
        const int ox = qMax(0, (width() - m_img.width()) / 2);
        const int oy = qMax(0, (height() - m_img.height()) / 2);
        const int ix = e->pos().x() - ox;
        const int iy = e->pos().y() - oy;
        if (ix >= 0 && iy >= 0 && ix < m_img.width() && iy < m_img.height()) {
            const QRgb px = m_img.pixel(ix, iy);
            if (onPixelClicked) {
                onPixelClicked(QColor(qRed(px), qGreen(px), qBlue(px)));
            }
        }
    }

private:
    QImage m_img;
    bool m_clickable = false;
};

class ImageEffectDialog::HueSwatchBox : public QWidget {
public:
    explicit HueSwatchBox(QWidget* parent = nullptr) : QWidget(parent) {}

    void setHue255(int h255) {
        m_hue255 = qBound(0, h255, 255);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const int deg = qRound(m_hue255 * 360.0 / 256.0) % 360;
        const QColor fill = QColor::fromHsv(deg, 255, 255);
        p.fillRect(rect().adjusted(1, 1, -1, -1), fill);
        p.setPen(Qt::black);
        p.drawRect(rect().adjusted(0, 0, -1, -1));

        // Exact TChangeForm HueValueLabel position (Left=307 - 287 = 20, Top=18 - 12 = 6)
        p.setFont(SkinManager::uiFont());
        const double luma = 0.299 * fill.red() + 0.587 * fill.green() + 0.114 * fill.blue();
        p.setPen(luma > 165.0 ? Qt::black : Qt::white);
        p.drawText(QRect(19, 0, width() - 22, height()), Qt::AlignVCenter | Qt::AlignLeft, QString::number(m_hue255));
    }

private:
    int m_hue255 = 0;
};

class ImageEffectDialog::ColorSwatchBox : public QWidget {
public:
    explicit ColorSwatchBox(const QColor& initial, QWidget* parent = nullptr)
        : QWidget(parent), m_color(initial) {
        setCursor(Qt::PointingHandCursor);
    }

    void setColor(const QColor& c) {
        m_color = c;
        update();
    }
    QColor color() const { return m_color; }
    std::function<void(const QColor&)> onChanged;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect().adjusted(1, 1, -1, -1), m_color);
        p.setPen(Qt::black);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) {
            const QColor c = QColorDialog::getColor(m_color, window(), QObject::tr("Select Color"));
            if (c.isValid()) {
                m_color = c;
                update();
                if (onChanged) onChanged(c);
            }
        }
    }

private:
    QColor m_color;
};

class ImageEffectDialog::GradientKindButton : public QToolButton {
public:
    GradientKindButton(int kind, const QColor* c1, const QColor* c2, QWidget* parent = nullptr)
        : QToolButton(parent), m_kind(kind), m_c1(c1), m_c2(c2) {
        setCheckable(true);
        setFixedSize(36, 36);
    }

    void refreshPreview() { update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = SkinManager::instance().isDarkSkin();
        const QColor accent = SkinManager::instance().colors().accent;
        p.fillRect(rect(), isChecked() ? QColor(28, 28, 28) : (dark ? QColor(68, 68, 68) : QColor(225, 225, 225)));
        p.setPen(isChecked() ? accent : (dark ? QColor(110, 110, 110) : QColor(130, 130, 130)));
        p.drawRect(rect().adjusted(0, 0, -1, -1));

        // Render 26x26 live preview of this exact gradient kind using current Color1 & Color2
        QImage preview(26, 26, QImage::Format_ARGB32);
        preview.fill(Qt::white);
        preview = ImageOps::gradientFillGms(preview, *m_c1, *m_c2, 255, m_kind, true, true);
        p.drawImage(5, 5, preview);
        p.setPen(Qt::black);
        p.drawRect(4, 4, 27, 27);
    }

private:
    int m_kind = 0;
    const QColor* m_c1 = nullptr;
    const QColor* m_c2 = nullptr;
};

// ============================================================================
// ImageEffectDialog (Exact 1:1 Delphi TChangeForm)
// ============================================================================
namespace {

QString modeWindowTitle(ImageEffectDialog::Mode mode) {
    switch (mode) {
    case ImageEffectDialog::Shift:           return ImageEffectDialog::tr("Shift the Image");
    case ImageEffectDialog::MirrorFlip:      return ImageEffectDialog::tr("Mirror or Flip the Image");
    case ImageEffectDialog::Rotate:          return ImageEffectDialog::tr("Rotate the Image");
    case ImageEffectDialog::Scale:           return ImageEffectDialog::tr("Scale the Image");
    case ImageEffectDialog::Skew:            return ImageEffectDialog::tr("Skew the Image");
    case ImageEffectDialog::Erase:           return ImageEffectDialog::tr("Erase the Image");
    case ImageEffectDialog::BlackAndWhite:   return ImageEffectDialog::tr("Convert to Black and White");
    case ImageEffectDialog::Colorize:        return ImageEffectDialog::tr("Colorize the Image");
    case ImageEffectDialog::ColorizePartial: return ImageEffectDialog::tr("Colorize Part of the Image");
    case ImageEffectDialog::Intensity:       return ImageEffectDialog::tr("Change the Value and Saturation");
    case ImageEffectDialog::Invert:          return ImageEffectDialog::tr("Invert the Colors");
    case ImageEffectDialog::MakeOpaque:      return ImageEffectDialog::tr("Make the Image Opaque");
    case ImageEffectDialog::EraseColor:      return ImageEffectDialog::tr("Erase a Color");
    case ImageEffectDialog::SmoothEdges:     return ImageEffectDialog::tr("Smooth the Edges");
    case ImageEffectDialog::Opacity:         return ImageEffectDialog::tr("Change the Opacity");
    case ImageEffectDialog::Fade:            return ImageEffectDialog::tr("Fade the Image");
    case ImageEffectDialog::Blur:            return ImageEffectDialog::tr("Blur the Image");
    case ImageEffectDialog::Sharpen:         return ImageEffectDialog::tr("Sharpen the Image");
    case ImageEffectDialog::Outline:         return ImageEffectDialog::tr("Create an Outline");
    case ImageEffectDialog::Shadow:          return ImageEffectDialog::tr("Add a Shadow");
    case ImageEffectDialog::Glow:            return ImageEffectDialog::tr("Add a Glow");
    case ImageEffectDialog::Buttonize:       return ImageEffectDialog::tr("Buttonize the Image");
    case ImageEffectDialog::GradientFill:    return ImageEffectDialog::tr("Gradient Fill");
    }
    return ImageEffectDialog::tr("Transform Image");
}

bool modeSupportsEyedropper(ImageEffectDialog::Mode mode) {
    switch (mode) {
    case ImageEffectDialog::Erase:
    case ImageEffectDialog::ColorizePartial:
    case ImageEffectDialog::EraseColor:
    case ImageEffectDialog::Fade:
    case ImageEffectDialog::Outline:
    case ImageEffectDialog::Shadow:
    case ImageEffectDialog::Glow:
    case ImageEffectDialog::Buttonize:
        return true;
    default:
        return false;
    }
}

} // namespace

QSlider* ImageEffectDialog::makeTrackBar(QWidget* parent, int x, int y, int w, int h, int minV, int maxV, int pos, int freq) {
    auto* sl = new QSlider(Qt::Horizontal, parent);
    sl->setRange(minV, maxV);
    sl->setValue(pos);
    sl->setTickPosition(QSlider::TicksBelow);
    sl->setTickInterval(freq);
    sl->setGeometry(x, y, w, h);
    return sl;
}

QLineEdit* ImageEffectDialog::makeValueEdit(QWidget* parent, int x, int y, int w, int h, int minV, int maxV, int val) {
    auto* ed = new QLineEdit(QString::number(val), parent);
    ed->setValidator(new QIntValidator(minV, maxV, ed));
    ed->setGeometry(x, y, w, h);
    if (SkinManager::instance().isDarkSkin()) {
        ed->setStyleSheet(QStringLiteral(
            "QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }"));
    }
    return ed;
}

void ImageEffectDialog::linkSliderAndEdit(QSlider* slider, QLineEdit* edit, int minV, int maxV) {
    connect(slider, &QSlider::valueChanged, this, [this, edit](int v) {
        if (m_syncing) return;
        m_syncing = true;
        edit->setText(QString::number(v));
        m_syncing = false;
        refreshPreview();
    });
    connect(edit, &QLineEdit::textEdited, this, [this, slider, minV, maxV](const QString& txt) {
        if (m_syncing) return;
        bool ok = false;
        const int v = txt.toInt(&ok);
        if (!ok) return;
        m_syncing = true;
        slider->setValue(qBound(minV, v, maxV));
        m_syncing = false;
        refreshPreview();
    });
}

ImageEffectDialog::ImageEffectDialog(Mode mode,
                                     const QImage& previewSource,
                                     bool allowApplyAll,
                                     const QColor& defaultColor1,
                                     const QColor& defaultColor2,
                                     QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_mode(mode),
      m_source(previewSource.convertToFormat(QImage::Format_ARGB32)),
      m_allowApplyAll(allowApplyAll),
      m_color1(defaultColor1),
      m_color2(defaultColor2) {
    setWindowTitle(modeWindowTitle(mode));
    // TChangeForm uses bsDialog without a titlebar icon (matching GMS 1.4 reference)
    setWindowIcon(QIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    auto* body = contentWidget();

    // =========================================================================
    // Top Original / New Preview Panes (exact TChangeForm.json pixel geometry)
    // =========================================================================
    auto* lblOrig = new QLabel(tr("Original"), body);
    lblOrig->setAlignment(Qt::AlignCenter);
    lblOrig->setGeometry(16, 8, 202, 21);

    auto* lblNew = new QLabel(tr("New"), body);
    lblNew->setAlignment(Qt::AlignCenter);
    lblNew->setGeometry(234, 8, 202, 21);

    const QString scrollBoxStyle = QStringLiteral(
        "QScrollArea { background-color: #C0C0C0; border: 1px solid #808080; }");

    auto* origBox = new QScrollArea(body);
    origBox->setGeometry(14, 29, 204, 204);
    origBox->setStyleSheet(scrollBoxStyle);
    m_origCanvas = new PreviewCanvas(modeSupportsEyedropper(mode), origBox);
    m_origCanvas->setImage(m_source);
    m_origCanvas->onPixelClicked = [this](const QColor& c) { onOriginalPixelClicked(c); };
    origBox->setWidget(m_origCanvas);

    auto* newBox = new QScrollArea(body);
    newBox->setGeometry(232, 29, 204, 204);
    newBox->setStyleSheet(scrollBoxStyle);
    m_newCanvas = new PreviewCanvas(false, newBox);
    newBox->setWidget(m_newCanvas);

    // Sync scrollbars between Original and New preview boxes
    connect(origBox->horizontalScrollBar(), &QScrollBar::valueChanged,
            newBox->horizontalScrollBar(), &QScrollBar::setValue);
    connect(origBox->verticalScrollBar(), &QScrollBar::valueChanged,
            newBox->verticalScrollBar(), &QScrollBar::setValue);
    connect(newBox->horizontalScrollBar(), &QScrollBar::valueChanged,
            origBox->horizontalScrollBar(), &QScrollBar::setValue);
    connect(newBox->verticalScrollBar(), &QScrollBar::valueChanged,
            origBox->verticalScrollBar(), &QScrollBar::setValue);

    // =========================================================================
    // Parameter GroupBox (exact coordinates from TChangeForm.json per Mode)
    // =========================================================================
    const QString flatGroupStyle = dark
        ? QStringLiteral("QGroupBox { border: 1px solid #8E8E8E; border-radius: 3px; margin-top: 0px; padding-top: 0px; }")
        : QStringLiteral("QGroupBox { border: 1px solid #A0A0A0; border-radius: 3px; margin-top: 0px; padding-top: 0px; }");

    auto makeParamGroup = [&](int h) {
        auto* grp = new QGroupBox(body);
        grp->setStyleSheet(flatGroupStyle);
        grp->setGeometry(14, 243, 422, h);
        return grp;
    };

    auto addRightLabel = [](QWidget* p, const QString& txt, int x, int y, int w, int h) {
        auto* l = new QLabel(txt, p);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        l->setGeometry(x, y, w, h);
        return l;
    };

    int groupH = 0;

    switch (m_mode) {
    case Shift: {
        groupH = 127;
        auto* grp = makeParamGroup(groupH);
        const int limX = qMax(255, m_source.width());
        const int limY = qMax(255, m_source.height());
        addRightLabel(grp, tr("Horizontal:"), 22, 18, 58, 15);
        m_shiftXBar = makeTrackBar(grp, 81, 15, 201, 33, -limX, limX, 0, qMax(16, limX / 8));
        auto* ex = makeValueEdit(grp, 288, 15, 49, 19, -limX, limX, 0);
        linkSliderAndEdit(m_shiftXBar, ex, -limX, limX);

        addRightLabel(grp, tr("Vertical:"), 22, 62, 58, 15);
        m_shiftYBar = makeTrackBar(grp, 81, 57, 201, 33, -limY, limY, 0, qMax(16, limY / 8));
        auto* ey = makeValueEdit(grp, 288, 57, 49, 19, -limY, limY, 0);
        linkSliderAndEdit(m_shiftYBar, ey, -limY, limY);

        m_wrapHCheck = new QCheckBox(tr("Wrap Horizontally"), grp);
        m_wrapHCheck->setGeometry(59, 96, 130, 17);
        m_wrapVCheck = new QCheckBox(tr("Wrap Vertically"), grp);
        m_wrapVCheck->setGeometry(250, 96, 130, 17);
        connect(m_wrapHCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_wrapVCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case MirrorFlip: {
        groupH = 39;
        auto* grp = makeParamGroup(groupH);
        m_mirrorHCheck = new QCheckBox(tr("Mirror Horizontally"), grp);
        m_mirrorHCheck->setChecked(true);
        m_mirrorHCheck->setGeometry(58, 12, 135, 17);
        m_flipVCheck = new QCheckBox(tr("Flip Vertically"), grp);
        m_flipVCheck->setGeometry(249, 12, 135, 17);
        connect(m_mirrorHCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_flipVCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Rotate: {
        groupH = 97;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Angle:"), 22, 18, 58, 15);
        m_rotBar = makeTrackBar(grp, 81, 15, 201, 33, 0, 359, 90, 45);
        m_rotEdit = makeValueEdit(grp, 288, 15, 49, 19, 0, 359, 90);
        linkSliderAndEdit(m_rotBar, m_rotEdit, 0, 359);

        auto* b90 = new QPushButton(tr("90 degrees"), grp);
        b90->setGeometry(32, 54, 75, 25);
        auto* b180 = new QPushButton(tr("180 degrees"), grp);
        b180->setGeometry(117, 54, 75, 25);
        auto* b270 = new QPushButton(tr("270 degrees"), grp);
        b270->setGeometry(207, 54, 75, 25);
        connect(b90, &QPushButton::clicked, this, [this]() { m_rotBar->setValue(90); });
        connect(b180, &QPushButton::clicked, this, [this]() { m_rotBar->setValue(180); });
        connect(b270, &QPushButton::clicked, this, [this]() { m_rotBar->setValue(270); });

        m_clockCheck = new QCheckBox(tr("Clockwise"), grp);
        m_clockCheck->setChecked(true);
        m_clockCheck->setGeometry(304, 58, 86, 17);
        connect(m_clockCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Scale: {
        groupH = 97;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Percentage:"), 14, 18, 66, 15);
        m_scaleBar = makeTrackBar(grp, 81, 15, 201, 33, 1, 400, 100, 50);
        m_scaleEdit = makeValueEdit(grp, 288, 15, 49, 19, 1, 400, 100);
        linkSliderAndEdit(m_scaleBar, m_scaleEdit, 1, 400);

        auto* bHalf = new QPushButton(tr("Halve"), grp);
        bHalf->setGeometry(32, 54, 75, 25);
        auto* bDbl = new QPushButton(tr("Double"), grp);
        bDbl->setGeometry(117, 54, 75, 25);
        connect(bHalf, &QPushButton::clicked, this, [this]() { m_scaleBar->setValue(50); });
        connect(bDbl, &QPushButton::clicked, this, [this]() { m_scaleBar->setValue(200); });

        m_scaleHCheck = new QCheckBox(tr("Horizontal"), grp);
        m_scaleHCheck->setChecked(true);
        m_scaleHCheck->setGeometry(241, 58, 76, 17);
        m_scaleVCheck = new QCheckBox(tr("Vertical"), grp);
        m_scaleVCheck->setChecked(true);
        m_scaleVCheck->setGeometry(320, 58, 76, 17);
        connect(m_scaleHCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_scaleVCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Skew: {
        groupH = 97;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Horizontal:"), 22, 18, 58, 15);
        m_skewXBar = makeTrackBar(grp, 81, 15, 201, 33, -255, 255, 0, 32);
        auto* ex = makeValueEdit(grp, 288, 15, 49, 19, -255, 255, 0);
        linkSliderAndEdit(m_skewXBar, ex, -255, 255);

        addRightLabel(grp, tr("Vertical:"), 22, 62, 58, 15);
        m_skewYBar = makeTrackBar(grp, 81, 57, 201, 33, -255, 255, 0, 32);
        auto* ey = makeValueEdit(grp, 288, 54, 49, 19, -255, 255, 0);
        linkSliderAndEdit(m_skewYBar, ey, -255, 255);
        break;
    }

    case Erase: {
        groupH = 105;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Color:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);
        m_colorBtn1->onChanged = [this](const QColor& c) { m_color1 = c; refreshPreview(); };

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(87, 44, 300, 14);

        addRightLabel(grp, tr("Opacity (alpha):"), 1, 66, 77, 15);
        m_eraseAlphaBar = makeTrackBar(grp, 79, 63, 201, 33, 0, 255, 0, 16);
        auto* ea = makeValueEdit(grp, 286, 63, 49, 19, 0, 255, 0);
        linkSliderAndEdit(m_eraseAlphaBar, ea, 0, 255);
        break;
    }

    case Colorize: {
        groupH = 82;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Hue:"), 3, 18, 77, 15);
        m_hueBar = makeTrackBar(grp, 86, 14, 201, 33, 0, 255, 0, 16);
        m_hueBox = new HueSwatchBox(grp);
        m_hueBox->setGeometry(287, 12, 82, 29);
        m_hueBox->setHue255(0);

        m_shiftHueCheck = new QCheckBox(tr("Shift the hue"), grp);
        m_shiftHueCheck->setGeometry(96, 53, 120, 17);

        connect(m_hueBar, &QSlider::valueChanged, this, [this](int v) {
            m_hueBox->setHue255(v);
            refreshPreview();
        });
        connect(m_shiftHueCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case ColorizePartial: {
        groupH = 186;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("New Hue:"), 3, 18, 77, 15);
        m_newHueBar = makeTrackBar(grp, 86, 14, 201, 33, 0, 255, 0, 16);
        m_newHueBox = new HueSwatchBox(grp);
        m_newHueBox->setGeometry(293, 12, 82, 29);
        m_newHueBox->setHue255(0);

        addRightLabel(grp, tr("Old Hue:"), 3, 66, 77, 15);
        m_oldHueBar = makeTrackBar(grp, 86, 62, 201, 33, 0, 255, 0, 16);
        m_oldHueBox = new HueSwatchBox(grp);
        m_oldHueBox->setGeometry(293, 61, 82, 29);
        m_oldHueBox->setHue255(0);

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(96, 96, 300, 14);

        addRightLabel(grp, tr("Tolerance:"), 26, 122, 58, 15);
        m_tolHueBar = makeTrackBar(grp, 89, 119, 201, 33, 0, 128, 16, 16);
        auto* et = makeValueEdit(grp, 296, 119, 49, 19, 0, 128, 16);
        linkSliderAndEdit(m_tolHueBar, et, 0, 128);

        m_shiftPartialCheck = new QCheckBox(tr("Shift the hue"), grp);
        m_shiftPartialCheck->setGeometry(96, 158, 120, 17);

        connect(m_newHueBar, &QSlider::valueChanged, this, [this](int v) {
            m_newHueBox->setHue255(v);
            refreshPreview();
        });
        connect(m_oldHueBar, &QSlider::valueChanged, this, [this](int v) {
            m_oldHueBox->setHue255(v);
            refreshPreview();
        });
        connect(m_shiftPartialCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Intensity: {
        groupH = 104;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Value:"), 22, 18, 58, 15);
        m_valBar = makeTrackBar(grp, 81, 15, 201, 33, 0, 255, 127, 16);
        auto* ev = makeValueEdit(grp, 288, 15, 49, 19, 0, 255, 127);
        linkSliderAndEdit(m_valBar, ev, 0, 255);

        addRightLabel(grp, tr("Saturation:"), 22, 70, 58, 15);
        m_satBar = makeTrackBar(grp, 81, 65, 201, 33, 0, 255, 127, 16);
        auto* es = makeValueEdit(grp, 288, 65, 49, 19, 0, 255, 127);
        linkSliderAndEdit(m_satBar, es, 0, 255);
        break;
    }

    case EraseColor: {
        groupH = 105;
        auto* grp = makeParamGroup(groupH);
        // Default to bottom-left pixel color matching GameMaker's Erase a Color convention
        if (!m_source.isNull()) {
            const QRgb bl = m_source.pixel(0, m_source.height() - 1);
            if (qAlpha(bl) > 0) m_color1 = QColor(qRed(bl), qGreen(bl), qBlue(bl));
        }
        addRightLabel(grp, tr("Color:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);
        m_colorBtn1->onChanged = [this](const QColor& c) { m_color1 = c; refreshPreview(); };

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(87, 44, 300, 14);

        addRightLabel(grp, tr("Tolerance:"), 1, 66, 77, 15);
        m_backTolBar = makeTrackBar(grp, 79, 63, 201, 33, 0, 255, 0, 16);
        auto* eb = makeValueEdit(grp, 286, 63, 49, 19, 0, 255, 0);
        linkSliderAndEdit(m_backTolBar, eb, 0, 255);
        break;
    }

    case Opacity: {
        groupH = 82;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Opacity (alpha):"), 3, 18, 77, 15);
        m_opacityBar = makeTrackBar(grp, 81, 15, 201, 33, 0, 255, 127, 16);
        auto* eo = makeValueEdit(grp, 288, 15, 49, 19, 0, 255, 127);
        linkSliderAndEdit(m_opacityBar, eo, 0, 255);

        m_opacityRelCheck = new QCheckBox(tr("Relative"), grp);
        m_opacityRelCheck->setChecked(true);
        m_opacityRelCheck->setGeometry(96, 53, 110, 17);
        connect(m_opacityRelCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Fade: {
        groupH = 100;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Color:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);
        m_colorBtn1->onChanged = [this](const QColor& c) { m_color1 = c; refreshPreview(); };

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(87, 44, 300, 14);

        addRightLabel(grp, tr("Amount:"), 22, 66, 58, 15);
        m_fadeAmtBar = makeTrackBar(grp, 81, 63, 201, 33, 0, 255, 127, 16);
        auto* ef = makeValueEdit(grp, 288, 63, 49, 19, 0, 255, 127);
        linkSliderAndEdit(m_fadeAmtBar, ef, 0, 255);
        break;
    }

    case Blur: {
        groupH = 81;
        auto* grp = makeParamGroup(groupH);
        const char* names[3] = {"Small", "Medium", "Large"};
        const int ys[3] = {12, 35, 58};
        for (int i = 0; i < 3; ++i) {
            m_blurRad[i] = new QRadioButton(tr(names[i]), grp);
            m_blurRad[i]->setGeometry(40, ys[i], 113, 17);
            connect(m_blurRad[i], &QRadioButton::toggled, this, &ImageEffectDialog::refreshPreview);
        }
        m_blurRad[0]->setChecked(true);

        m_blurColorsCheck = new QCheckBox(tr("Blur Colors"), grp);
        m_blurColorsCheck->setChecked(true);
        m_blurColorsCheck->setGeometry(185, 12, 130, 17);
        m_blurAlphaCheck = new QCheckBox(tr("Blur Transparency"), grp);
        m_blurAlphaCheck->setChecked(true);
        m_blurAlphaCheck->setGeometry(185, 35, 145, 17);
        connect(m_blurColorsCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_blurAlphaCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Sharpen: {
        groupH = 81;
        auto* grp = makeParamGroup(groupH);
        const char* names[3] = {"Subtle", "Strong", "Special"};
        const int ys[3] = {12, 35, 58};
        for (int i = 0; i < 3; ++i) {
            m_sharpRad[i] = new QRadioButton(tr(names[i]), grp);
            m_sharpRad[i]->setGeometry(40, ys[i], 113, 17);
            connect(m_sharpRad[i], &QRadioButton::toggled, this, &ImageEffectDialog::refreshPreview);
        }
        m_sharpRad[0]->setChecked(true);

        m_sharpColorsCheck = new QCheckBox(tr("Sharpen Colors"), grp);
        m_sharpColorsCheck->setChecked(true);
        m_sharpColorsCheck->setGeometry(185, 12, 160, 17);
        m_sharpAlphaCheck = new QCheckBox(tr("Sharpen Transparency"), grp);
        m_sharpAlphaCheck->setGeometry(185, 35, 160, 17);
        connect(m_sharpColorsCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_sharpAlphaCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Outline: {
        groupH = 139;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Color:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);
        m_colorBtn1->onChanged = [this](const QColor& c) { m_color1 = c; refreshPreview(); };

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(87, 44, 300, 14);

        addRightLabel(grp, tr("Thickness:"), 1, 66, 77, 15);
        m_outlineBar = makeTrackBar(grp, 79, 63, 201, 33, 1, 12, 1, 1);
        auto* eo = makeValueEdit(grp, 286, 63, 49, 19, 1, 12, 1);
        linkSliderAndEdit(m_outlineBar, eo, 1, 12);

        m_outlineInsideCheck = new QCheckBox(tr("Place inside image"), grp);
        m_outlineInsideCheck->setGeometry(19, 103, 122, 17);
        m_outlineRemoveCheck = new QCheckBox(tr("Remove the image"), grp);
        m_outlineRemoveCheck->setGeometry(146, 103, 132, 17);
        m_outlineSmoothCheck = new QCheckBox(tr("Smooth"), grp);
        m_outlineSmoothCheck->setGeometry(289, 103, 110, 17);
        connect(m_outlineInsideCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_outlineRemoveCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_outlineSmoothCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Shadow: {
        groupH = 218;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Color:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);
        m_colorBtn1->onChanged = [this](const QColor& c) { m_color1 = c; refreshPreview(); };

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(87, 44, 300, 14);

        addRightLabel(grp, tr("Opacity (alpha):"), 1, 66, 77, 15);
        m_shadowAlphaBar = makeTrackBar(grp, 79, 63, 201, 33, 0, 255, 128, 16);
        auto* ea = makeValueEdit(grp, 286, 63, 49, 19, 0, 255, 128);
        linkSliderAndEdit(m_shadowAlphaBar, ea, 0, 255);

        addRightLabel(grp, tr("Horizontal:"), 3, 110, 77, 15);
        m_shadowXBar = makeTrackBar(grp, 81, 110, 201, 33, -255, 255, 4, 32);
        auto* ex = makeValueEdit(grp, 288, 107, 49, 19, -255, 255, 4);
        linkSliderAndEdit(m_shadowXBar, ex, -255, 255);

        addRightLabel(grp, tr("Vertical:"), 3, 154, 77, 15);
        m_shadowYBar = makeTrackBar(grp, 81, 149, 201, 33, -255, 255, 4, 32);
        auto* ey = makeValueEdit(grp, 288, 149, 49, 19, -255, 255, 4);
        linkSliderAndEdit(m_shadowYBar, ey, -255, 255);

        m_shadowSoftCheck = new QCheckBox(tr("Soft shadow"), grp);
        m_shadowSoftCheck->setChecked(true);
        m_shadowSoftCheck->setGeometry(86, 188, 121, 17);
        connect(m_shadowSoftCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Glow: {
        groupH = 171;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Color:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);
        m_colorBtn1->onChanged = [this](const QColor& c) { m_color1 = c; refreshPreview(); };

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(87, 44, 300, 14);

        addRightLabel(grp, tr("Opacity (alpha):"), 1, 66, 77, 15);
        m_glowAlphaBar = makeTrackBar(grp, 79, 63, 201, 33, 0, 255, 128, 16);
        auto* ea = makeValueEdit(grp, 286, 63, 49, 19, 0, 255, 128);
        linkSliderAndEdit(m_glowAlphaBar, ea, 0, 255);

        addRightLabel(grp, tr("Thickness:"), 1, 106, 77, 15);
        m_glowThickBar = makeTrackBar(grp, 79, 103, 201, 33, 1, 32, 4, 2);
        auto* et = makeValueEdit(grp, 286, 103, 49, 19, 1, 32, 4);
        linkSliderAndEdit(m_glowThickBar, et, 1, 32);

        m_glowInsideCheck = new QCheckBox(tr("Place inside image"), grp);
        m_glowInsideCheck->setGeometry(87, 142, 130, 17);
        connect(m_glowInsideCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case Buttonize: {
        groupH = 173;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Color:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);
        m_colorBtn1->onChanged = [this](const QColor& c) { m_color1 = c; refreshPreview(); };

        auto* hint = new QLabel(tr("(you can also click on the original image to change this)"), grp);
        hint->setGeometry(87, 44, 300, 14);

        addRightLabel(grp, tr("Opacity (alpha):"), 1, 66, 77, 15);
        m_btnAlphaBar = makeTrackBar(grp, 79, 63, 201, 33, 0, 255, 128, 16);
        auto* ea = makeValueEdit(grp, 286, 63, 49, 19, 0, 255, 128);
        linkSliderAndEdit(m_btnAlphaBar, ea, 0, 255);

        addRightLabel(grp, tr("Thickness:"), 1, 106, 77, 15);
        m_btnThickBar = makeTrackBar(grp, 79, 103, 201, 33, 1, 64, 8, 4);
        auto* et = makeValueEdit(grp, 286, 103, 49, 19, 1, 64, 8);
        linkSliderAndEdit(m_btnThickBar, et, 1, 64);

        m_btnSmoothCheck = new QCheckBox(tr("Smooth Edges"), grp);
        m_btnSmoothCheck->setGeometry(86, 142, 121, 17);
        connect(m_btnSmoothCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case GradientFill: {
        groupH = 220;
        auto* grp = makeParamGroup(groupH);
        addRightLabel(grp, tr("Color1:"), 19, 20, 62, 21);
        m_colorBtn1 = new ColorSwatchBox(m_color1, grp);
        m_colorBtn1->setGeometry(87, 20, 93, 21);

        addRightLabel(grp, tr("Color2:"), 219, 20, 62, 21);
        m_colorBtn2 = new ColorSwatchBox(m_color2, grp);
        m_colorBtn2->setGeometry(287, 20, 93, 21);

        auto refreshGradBtns = [this]() {
            for (int i = 0; i < 12; ++i) {
                if (m_gradButtons[i]) m_gradButtons[i]->refreshPreview();
            }
            refreshPreview();
        };
        m_colorBtn1->onChanged = [this, refreshGradBtns](const QColor& c) { m_color1 = c; refreshGradBtns(); };
        m_colorBtn2->onChanged = [this, refreshGradBtns](const QColor& c) { m_color2 = c; refreshGradBtns(); };

        addRightLabel(grp, tr("Opacity (alpha):"), 1, 58, 77, 15);
        m_gradAlphaBar = makeTrackBar(grp, 79, 55, 201, 33, 0, 255, 255, 16);
        auto* ea = makeValueEdit(grp, 286, 55, 49, 19, 0, 255, 255);
        linkSliderAndEdit(m_gradAlphaBar, ea, 0, 255);

        addRightLabel(grp, tr("Kind:"), 3, 106, 77, 15);
        // Exact 12 Kind0..11Btn coordinates from TChangeForm.json
        struct KindPos { int kind; int x; int y; };
        static constexpr KindPos kPos[12] = {
            {0, 90, 94},  {4, 132, 94},  {1, 174, 94},  {5, 216, 94},  {6, 258, 94},  {7, 300, 94},
            {3, 90, 136}, {2, 132, 136}, {8, 174, 136}, {9, 216, 136}, {10, 258, 136},{11, 300, 136}
        };
        auto* bg = new QButtonGroup(grp);
        bg->setExclusive(true);
        for (int i = 0; i < 12; ++i) {
            auto* b = new GradientKindButton(kPos[i].kind, &m_color1, &m_color2, grp);
            b->setGeometry(kPos[i].x, kPos[i].y, 36, 36);
            b->setChecked(kPos[i].kind == m_gradKind);
            bg->addButton(b, kPos[i].kind);
            m_gradButtons[i] = b;
            connect(b, &QToolButton::toggled, this, [this, k = kPos[i].kind](bool on) {
                if (on) {
                    m_gradKind = k;
                    refreshPreview();
                }
            });
        }

        m_gradReplaceCheck = new QCheckBox(tr("Replace"), grp);
        m_gradReplaceCheck->setChecked(true);
        m_gradReplaceCheck->setGeometry(89, 187, 145, 17);
        m_gradChangeAlphaCheck = new QCheckBox(tr("Change Transparency"), grp);
        m_gradChangeAlphaCheck->setGeometry(247, 187, 160, 17);
        connect(m_gradReplaceCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        connect(m_gradChangeAlphaCheck, &QCheckBox::toggled, this, &ImageEffectDialog::refreshPreview);
        break;
    }

    case BlackAndWhite:
    case Invert:
    case MakeOpaque:
    case SmoothEdges:
        groupH = 0;
        break;
    }

    // =========================================================================
    // Bottom Controls: AllCheck + OkBtn + CancelBtn (exact TChangeForm.json)
    // =========================================================================
    int y = (groupH > 0) ? (243 + groupH + 10) : 240;

    if (m_allowApplyAll) {
        m_allCheck = new QCheckBox(tr("Apply to all images in the sprite"), body);
        m_allCheck->setChecked(true);
        m_allCheck->setGeometry(16, y, 249, 17);
        y += 27;
    }

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TChangeForm_ChangeForm_TBitBtn_OkBtn_Glyph_Data.png")),
        tr("OK"), body);
    okBtn->setGeometry(16, y, 96, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TChangeForm_ChangeForm_TBitBtn_CancelBtn_Glyph_Data.png")),
        tr("Cancel"), body);
    cancelBtn->setGeometry(140, y, 96, 25);

    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    body->setFixedSize(450, y + 25 + 14);
    applyCurrentSkin();
    setFixedSize(sizeHint());

    refreshPreview();
}

bool ImageEffectDialog::applyToAll() const {
    return m_allCheck && m_allCheck->isChecked();
}

void ImageEffectDialog::onOriginalPixelClicked(const QColor& c) {
    if (m_mode == ColorizePartial && m_oldHueBar) {
        int h = 0, s = 0, v = 0;
        c.getHsv(&h, &s, &v);
        if (h >= 0) {
            const int h255 = qBound(0, qRound(h * 256.0 / 360.0) & 255, 255);
            m_oldHueBar->setValue(h255);
        }
        return;
    }
    if (m_colorBtn1) {
        m_color1 = c;
        m_colorBtn1->setColor(c);
        refreshPreview();
    }
}

void ImageEffectDialog::refreshPreview() {
    if (m_newCanvas) {
        m_newCanvas->setImage(applyTo(m_source));
    }
}

QImage ImageEffectDialog::applyTo(const QImage& src) const {
    if (src.isNull()) return src;

    switch (m_mode) {
    case Shift:
        return ImageOps::shift(src,
                               m_shiftXBar ? m_shiftXBar->value() : 0,
                               m_shiftYBar ? m_shiftYBar->value() : 0,
                               m_wrapHCheck && m_wrapHCheck->isChecked(),
                               m_wrapVCheck && m_wrapVCheck->isChecked());

    case MirrorFlip: {
        QImage out = src;
        if (m_mirrorHCheck && m_mirrorHCheck->isChecked()) out = ImageOps::mirrorHorizontal(out);
        if (m_flipVCheck && m_flipVCheck->isChecked()) out = ImageOps::flipVertical(out);
        return out;
    }

    case Rotate: {
        const double ang = m_rotBar ? double(m_rotBar->value()) : 90.0;
        const bool cw = m_clockCheck && m_clockCheck->isChecked();
        return ImageOps::rotate(src, cw ? -ang : ang, false, true);
    }

    case Scale: {
        const double pct = (m_scaleBar ? m_scaleBar->value() : 100) / 100.0;
        const double sx = (m_scaleHCheck && m_scaleHCheck->isChecked()) ? pct : 1.0;
        const double sy = (m_scaleVCheck && m_scaleVCheck->isChecked()) ? pct : 1.0;
        return ImageOps::scale(src, sx, sy, true);
    }

    case Skew:
        return ImageOps::skew(src,
                              m_skewXBar ? double(m_skewXBar->value()) : 0.0,
                              m_skewYBar ? double(m_skewYBar->value()) : 0.0,
                              true);

    case Erase:
        return ImageOps::eraseFill(src, m_color1, m_eraseAlphaBar ? m_eraseAlphaBar->value() : 0);

    case BlackAndWhite:
        return ImageOps::blackAndWhite(src);

    case Colorize:
        return ImageOps::colorizeGms(src,
                                     m_hueBar ? m_hueBar->value() : 0,
                                     m_shiftHueCheck && m_shiftHueCheck->isChecked());

    case ColorizePartial:
        return ImageOps::colorizePartialGms(src,
                                            m_newHueBar ? m_newHueBar->value() : 0,
                                            m_oldHueBar ? m_oldHueBar->value() : 0,
                                            m_tolHueBar ? m_tolHueBar->value() : 16,
                                            m_shiftPartialCheck && m_shiftPartialCheck->isChecked());

    case Intensity:
        return ImageOps::intensityGms(src,
                                      m_valBar ? m_valBar->value() : 127,
                                      m_satBar ? m_satBar->value() : 127);

    case Invert:
        return ImageOps::invert(src);

    case MakeOpaque:
        return ImageOps::makeOpaque(src);

    case EraseColor:
        return ImageOps::eraseColor(src, m_color1, m_backTolBar ? m_backTolBar->value() : 0);

    case SmoothEdges:
        return ImageOps::smoothEdges(src);

    case Opacity:
        return ImageOps::setOpacity(src,
                                    m_opacityBar ? m_opacityBar->value() : 127,
                                    m_opacityRelCheck && m_opacityRelCheck->isChecked());

    case Fade:
        return ImageOps::fade(src, m_color1, (m_fadeAmtBar ? m_fadeAmtBar->value() : 127) / 255.0);

    case Blur: {
        int lvl = 0;
        if (m_blurRad[1] && m_blurRad[1]->isChecked()) lvl = 1;
        else if (m_blurRad[2] && m_blurRad[2]->isChecked()) lvl = 2;
        return ImageOps::blurGms(src, lvl,
                                 m_blurColorsCheck && m_blurColorsCheck->isChecked(),
                                 m_blurAlphaCheck && m_blurAlphaCheck->isChecked());
    }

    case Sharpen: {
        int lvl = 0;
        if (m_sharpRad[1] && m_sharpRad[1]->isChecked()) lvl = 1;
        else if (m_sharpRad[2] && m_sharpRad[2]->isChecked()) lvl = 2;
        return ImageOps::sharpenGms(src, lvl,
                                    m_sharpColorsCheck && m_sharpColorsCheck->isChecked(),
                                    m_sharpAlphaCheck && m_sharpAlphaCheck->isChecked());
    }

    case Outline:
        return ImageOps::outlineGms(src,
                                    m_color1,
                                    m_outlineBar ? m_outlineBar->value() : 1,
                                    m_outlineInsideCheck && m_outlineInsideCheck->isChecked(),
                                    m_outlineRemoveCheck && m_outlineRemoveCheck->isChecked(),
                                    m_outlineSmoothCheck && m_outlineSmoothCheck->isChecked());

    case Shadow:
        return ImageOps::shadow(src,
                                m_color1,
                                m_shadowXBar ? m_shadowXBar->value() : 4,
                                m_shadowYBar ? m_shadowYBar->value() : 4,
                                (m_shadowAlphaBar ? m_shadowAlphaBar->value() : 128) / 255.0,
                                m_shadowSoftCheck && m_shadowSoftCheck->isChecked());

    case Glow:
        return ImageOps::glowGms(src,
                                 m_color1,
                                 m_glowAlphaBar ? m_glowAlphaBar->value() : 128,
                                 m_glowThickBar ? m_glowThickBar->value() : 4,
                                 m_glowInsideCheck && m_glowInsideCheck->isChecked());

    case Buttonize:
        return ImageOps::buttonizeGms(src,
                                      m_color1,
                                      m_btnAlphaBar ? m_btnAlphaBar->value() : 128,
                                      m_btnThickBar ? m_btnThickBar->value() : 8,
                                      m_btnSmoothCheck && m_btnSmoothCheck->isChecked());

    case GradientFill:
        return ImageOps::gradientFillGms(src,
                                         m_color1,
                                         m_color2,
                                         m_gradAlphaBar ? m_gradAlphaBar->value() : 255,
                                         m_gradKind,
                                         m_gradReplaceCheck && m_gradReplaceCheck->isChecked(),
                                         m_gradChangeAlphaCheck && m_gradChangeAlphaCheck->isChecked());
    }
    return src;
}

} // namespace gmide
