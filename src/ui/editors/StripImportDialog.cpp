#include "ui/editors/StripImportDialog.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"
#include "ui/editors/ImageProcessing.h"

#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace gmide {

class StripImportDialog::StripPreviewCanvas : public QWidget {
public:
    explicit StripPreviewCanvas(const QImage& src, QWidget* parent = nullptr)
        : QWidget(parent), m_src(src) {
        setFixedSize(qMax(1, m_src.width()), qMax(1, m_src.height()));
    }

    void setCells(const QVector<QRect>& rects) {
        m_rects = rects;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().colors().windowFace);
        if (m_src.isNull()) return;
        const QRect dst(0, 0, m_src.width(), m_src.height());
        paintTransparencyBackground(p, dst);
        p.drawImage(0, 0, m_src);

        p.setPen(QColor(255, 40, 40));
        for (const QRect& r : m_rects) {
            p.drawRect(r.adjusted(0, 0, -1, -1));
        }
    }

private:
    QImage m_src;
    QVector<QRect> m_rects;
};

StripImportDialog::StripImportDialog(const QImage& stripImage, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, true), m_source(stripImage.convertToFormat(QImage::Format_ARGB32)) {
    setWindowTitle(tr("Loading a strip image"));
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    // Client body (exact TStripForm.json 597x366)
    auto* client = contentWidget();
    client->setMinimumSize(597, 366);
    auto* root = new QHBoxLayout(client);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Left ButtonPanel (exact 209x366 coordinates)
    auto* left = new QWidget(client);
    left->setFixedSize(209, 366);

    const int defaultCellW = qMax(1, qMin(32, m_source.width()));
    const int defaultCellH = qMax(1, qMin(32, m_source.height()));
    const int defaultCols = qMax(1, m_source.width() / defaultCellW);

    auto mkRow = [&](const QString& label, int lx, int ly, int lw, int ey, int defVal, int minV) {
        auto* l = new QLabel(label, left);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        l->setGeometry(lx, ly, lw, 17);
        auto* e = new QLineEdit(QString::number(defVal), left);
        e->setGeometry(128, ey, 65, 19);
        e->setValidator(new QIntValidator(minV, 100000, e));
        e->setStyleSheet(flatEdit);
        l->setBuddy(e);
        connect(e, &QLineEdit::textChanged, this, &StripImportDialog::updatePreview);
        return e;
    };

    m_numEdit   = mkRow(tr("&number of images:"),       2,   8, 120,   8, defaultCols, 1);
    m_rowEdit   = mkRow(tr("images per &row:"),         2,  48, 120,  48, defaultCols, 1);
    m_wEdit     = mkRow(tr("image &width:"),            2,  88, 120,  88, defaultCellW, 1);
    m_hEdit     = mkRow(tr("image &height:"),           2, 112, 120, 113, defaultCellH, 1);
    m_hCellEdit = mkRow(tr("hori&zontal cell offset:"), 2, 152, 120, 149, 0, 0);
    m_vCellEdit = mkRow(tr("&vertical cell offset:"),   2, 176, 120, 176, 0, 0);
    m_xOffEdit  = mkRow(tr("horizontal &pixel offset:"),2, 216, 120, 216, 0, 0);
    m_yOffEdit  = mkRow(tr("vertical p&ixel offset:"),  2, 240, 120, 240, 0, 0);
    m_xSepEdit  = mkRow(tr("horizontal &separation:"),  2, 280, 120, 280, 0, 0);
    m_ySepEdit  = mkRow(tr("vertical s&eparation:"),    2, 304, 120, 305, 0, 0);

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TStripForm_StripForm_TPanel_ButtonPanel_TBitBtn_BitBtn1_Glyph_Data.png")),
        tr("&OK"), left);
    okBtn->setGeometry(16, 336, 75, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TStripForm_StripForm_TPanel_ButtonPanel_TBitBtn_BitBtn2_Glyph_Data.png")),
        tr("&Cancel"), left);
    cancelBtn->setGeometry(120, 336, 75, 25);

    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    root->addWidget(left, 0);

    auto* div = new QWidget(client);
    div->setFixedWidth(3);
    div->setStyleSheet(dark ? QStringLiteral("background-color: #212121;") : QStringLiteral("background-color: #C8C8C8;"));
    root->addWidget(div, 0);

    auto* scroll = new QScrollArea(client);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(dark
        ? QStringLiteral("QScrollArea { border: 1px solid #ACA899; background-color: #3A3A3A; }")
        : QStringLiteral("QScrollArea { border: 1px solid #7A7A7A; background-color: #F0F0F0; }"));
    scroll->viewport()->setStyleSheet(dark ? QStringLiteral("background-color: #3A3A3A;")
                                           : QStringLiteral("background-color: #F0F0F0;"));
    m_preview = new StripPreviewCanvas(m_source, scroll);
    scroll->setWidget(m_preview);
    root->addWidget(scroll, 1);

    applyCurrentSkin();
    resize(sizeHint());
    updatePreview();
}

void StripImportDialog::updatePreview() {
    const int num = qMax(1, m_numEdit->text().toInt());
    const int perRow = qMax(1, m_rowEdit->text().toInt());
    const int cw = qMax(1, m_wEdit->text().toInt());
    const int ch = qMax(1, m_hEdit->text().toInt());
    const int hCell = qMax(0, m_hCellEdit->text().toInt());
    const int vCell = qMax(0, m_vCellEdit->text().toInt());
    const int xOff = qMax(0, m_xOffEdit->text().toInt());
    const int yOff = qMax(0, m_yOffEdit->text().toInt());
    const int xSep = qMax(0, m_xSepEdit->text().toInt());
    const int ySep = qMax(0, m_ySepEdit->text().toInt());

    QVector<QRect> rects;
    rects.reserve(qMin(num, 2048));
    for (int i = 0; i < num && i < 2048; ++i) {
        const int c = hCell + (i % perRow);
        const int r = vCell + (i / perRow);
        const int x = xOff + c * (cw + xSep);
        const int y = yOff + r * (ch + ySep);
        rects.append(QRect(x, y, cw, ch));
    }
    m_preview->setCells(rects);
}

QVector<QImage> StripImportDialog::extractedFrames() const {
    const int num = qMax(1, m_numEdit->text().toInt());
    const int perRow = qMax(1, m_rowEdit->text().toInt());
    const int cw = qMax(1, m_wEdit->text().toInt());
    const int ch = qMax(1, m_hEdit->text().toInt());
    const int hCell = qMax(0, m_hCellEdit->text().toInt());
    const int vCell = qMax(0, m_vCellEdit->text().toInt());
    const int xOff = qMax(0, m_xOffEdit->text().toInt());
    const int yOff = qMax(0, m_yOffEdit->text().toInt());
    const int xSep = qMax(0, m_xSepEdit->text().toInt());
    const int ySep = qMax(0, m_ySepEdit->text().toInt());

    QVector<QImage> out;
    out.reserve(num);
    for (int i = 0; i < num; ++i) {
        const int c = hCell + (i % perRow);
        const int r = vCell + (i / perRow);
        const int x = xOff + c * (cw + xSep);
        const int y = yOff + r * (ch + ySep);
        QImage cell(cw, ch, QImage::Format_ARGB32);
        cell.fill(Qt::transparent);
        QPainter p(&cell);
        p.drawImage(0, 0, m_source, x, y, cw, ch);
        out.append(cell);
    }
    return out;
}

} // namespace gmide
