#include "ui/editors/RoomEditorForm.h"
#include "skin/VclWindowFrame.h"
#include "skin/SkinManager.h"
#include "ui/dialogs/KeyBindingsRuntime.h"
#include "ui/editors/CodeActionEditorForm.h"
#include "ui/editors/ImageProcessing.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleValidator>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QStyleOptionTab>
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <functional>

namespace gmide {

namespace {

constexpr double kZoomSteps[] = {0.125, 0.25, 0.33, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0};

QColor bgrToQColor(quint32 bgr) {
    return QColor(int(bgr & 0xFFu), int((bgr >> 8) & 0xFFu), int((bgr >> 16) & 0xFFu));
}

quint32 qColorToBgr(const QColor& c) {
    return quint32(c.red()) | (quint32(c.green()) << 8) | (quint32(c.blue()) << 16);
}

QColor gmsInstanceColor(quint32 argb) {
    return QColor(int(argb & 0xFFu), int((argb >> 8) & 0xFFu), int((argb >> 16) & 0xFFu));
}

int gmsInstanceAlpha(quint32 argb) {
    return int((argb >> 24) & 0xFFu);
}

quint32 makeGmsInstanceColor(const QColor& rgb, int alpha255) {
    return (quint32(qBound(0, alpha255, 255)) << 24) | qColorToBgr(rgb);
}

QPixmap loadDefaultNoSpritePixmap() {
    static QPixmap cached;
    if (cached.isNull()) {
        const QString p = SkinManager::instance().resourcesRoot() +
                          QStringLiteral("/imagelists/gms/_pictures/"
                                         "TRoomForm_RoomForm_TPanel_Panel4_TPanel_ImagePanel_TImage_DefaultImage_Picture_Data.png");
        QImage img(p);
        if (!img.isNull()) {
            img = img.convertToFormat(QImage::Format_ARGB32);
            // Classic Delphi TImage Transparent=True uses bottom-left pixel color as transparent key
            if (img.width() > 0 && img.height() > 0) {
                const QRgb key = img.pixel(0, img.height() - 1);
                if (qAlpha(key) == 255) {
                    for (int y = 0; y < img.height(); ++y) {
                        auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
                        for (int x = 0; x < img.width(); ++x) {
                            if (row[x] == key) row[x] = 0;
                        }
                    }
                }
            }
            cached = QPixmap::fromImage(img);
        }
        if (cached.isNull()) {
            cached = QPixmap(16, 16);
            cached.fill(Qt::transparent);
            QPainter pp(&cached);
            pp.setBrush(QColor(0, 128, 255));
            pp.setPen(Qt::white);
            pp.drawEllipse(1, 1, 13, 13);
            pp.drawText(QRect(0, 0, 16, 16), Qt::AlignCenter, QStringLiteral("?"));
        }
    }
    return cached;
}

const SpriteResource* resolveObjectSprite(const Project* project, const QString& objName) {
    if (!project || objName.isEmpty()) return nullptr;
    QString cur = objName;
    QSet<QString> visited;
    while (!cur.isEmpty() && !visited.contains(cur)) {
        visited.insert(cur);
        const ObjectResource* obj = project->objects.findByName(cur);
        if (!obj) return nullptr;
        if (!obj->spriteName.isEmpty()) {
            if (const SpriteResource* sp = project->sprites.findByName(obj->spriteName)) {
                return sp;
            }
        }
        cur = obj->parentName;
    }
    return nullptr;
}

int resolveObjectDepth(const Project* project, const QString& objName) {
    if (!project || objName.isEmpty()) return 0;
    if (const ObjectResource* obj = project->objects.findByName(objName)) {
        return obj->depth;
    }
    return 0;
}

bool resolveObjectVisible(const Project* project, const QString& objName) {
    if (!project || objName.isEmpty()) return true;
    if (const ObjectResource* obj = project->objects.findByName(objName)) {
        return obj->visible;
    }
    return true;
}

QImage tintImage(const QImage& src, const QColor& tint) {
    if (tint == Qt::white || src.isNull()) return src;
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const int tr = tint.red();
    const int tg = tint.green();
    const int tb = tint.blue();
    for (int y = 0; y < out.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgb px = row[x];
            const int a = qAlpha(px);
            if (a == 0) continue;
            row[x] = qRgba((qRed(px) * tr) / 255, (qGreen(px) * tg) / 255, (qBlue(px) * tb) / 255, a);
        }
    }
    return out;
}

void styleColorButton(QPushButton* btn, const QColor& c) {
    btn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: %1; border: 1px solid #000000; padding: 0px; }")
                           .arg(c.name()));
}

QLabel* makeSunkenValuePanel(const QString& text, QWidget* parent) {
    auto* lbl = new QLabel(text, parent);
    lbl->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    lbl->setContentsMargins(4, 0, 4, 0);
    lbl->setAutoFillBackground(true);
    const bool dark = SkinManager::instance().isDarkSkin();
    lbl->setStyleSheet(QStringLiteral(
        "QLabel { background-color: %1; color: %2; border: 1px solid %3; }")
                           .arg(dark ? QStringLiteral("#212121") : QStringLiteral("#FFFFFF"),
                                dark ? QStringLiteral("#DDDDDD") : QStringLiteral("#000000"),
                                dark ? QStringLiteral("#6E6E6E") : QStringLiteral("#808080")));
    return lbl;
}

QMenu* buildResourcePickerMenu(const Project* project,
                               ResourceCategory cat,
                               const QString& noneLabel,
                               const std::function<void(const QString&)>& onPick,
                               QWidget* parent) {
    auto* menu = new QMenu(parent);
    auto& skin = SkinManager::instance();

    if (!noneLabel.isEmpty()) {
        QAction* noneAct = menu->addAction(noneLabel);
        QObject::connect(noneAct, &QAction::triggered, parent, [onPick]() { onPick(QString()); });
        menu->addSeparator();
    }

    if (!project) return menu;

    auto iconFor = [&](const QString& name) -> QIcon {
        auto makeBlank = []() {
            QPixmap blank(16, 16);
            blank.fill(Qt::transparent);
            return QIcon(blank);
        };
        if (cat == ResourceCategory::Objects) {
            if (const SpriteResource* sp = resolveObjectSprite(project, name)) {
                if (!sp->frames.isEmpty()) {
                    return QIcon(QPixmap::fromImage(sp->frames.first().scaled(16, 16, Qt::KeepAspectRatio, Qt::FastTransformation)));
                }
            }
            return makeBlank();
        }
        if (cat == ResourceCategory::Backgrounds) {
            if (const BackgroundResource* bg = project->backgrounds.findByName(name)) {
                if (!bg->image.isNull()) {
                    return QIcon(QPixmap::fromImage(bg->image.scaled(16, 16, Qt::KeepAspectRatio, Qt::FastTransformation)));
                }
            }
            return makeBlank();
        }
        return QIcon();
    };

    const ResourceTreeNode* tree = project->findCategoryTree(cat);
    std::function<void(QMenu*, const QVector<ResourceTreeNode>&)> populate =
        [&](QMenu* m, const QVector<ResourceTreeNode>& nodes) {
            for (const auto& n : nodes) {
                if (n.isGroup) {
                    QMenu* sub = m->addMenu(skin.resourceTreeIcon(1), n.name);
                    populate(sub, n.children);
                } else {
                    const QString resName = n.name;
                    QAction* act = m->addAction(iconFor(resName), resName);
                    QObject::connect(act, &QAction::triggered, parent, [onPick, resName]() { onPick(resName); });
                }
            }
        };

    if (tree && !tree->children.isEmpty()) {
        populate(menu, tree->children);
    } else if (cat == ResourceCategory::Objects) {
        for (const QString& name : project->objects.activeNames()) {
            QAction* act = menu->addAction(iconFor(name), name);
            QObject::connect(act, &QAction::triggered, parent, [onPick, name]() { onPick(name); });
        }
    } else if (cat == ResourceCategory::Backgrounds) {
        for (const QString& name : project->backgrounds.activeNames()) {
            QAction* act = menu->addAction(iconFor(name), name);
            QObject::connect(act, &QAction::triggered, parent, [onPick, name]() { onPick(name); });
        }
    }
    return menu;
}

QRectF instanceWorldRect(const Project* project, const RoomInstance& inst) {
    int w = 16;
    int h = 16;
    int ox = 0;
    int oy = 0;
    if (const SpriteResource* sp = resolveObjectSprite(project, inst.objName)) {
        if (!sp->frames.isEmpty()) {
            w = qMax(1, sp->frames.first().width());
            h = qMax(1, sp->frames.first().height());
            ox = sp->originX;
            oy = sp->originY;
        }
    }
    QTransform xf;
    xf.translate(inst.x, inst.y);
    xf.rotate(-inst.rotation);
    xf.scale(inst.scaleX, inst.scaleY);
    xf.translate(-ox, -oy);
    const QPolygonF poly = xf.map(QPolygonF(QRectF(0, 0, w, h)));
    return poly.boundingRect();
}

bool pointInHalfOpenRect(const QRectF& r, const QPointF& pt) {
    return pt.x() >= r.left() && pt.x() < r.right() &&
           pt.y() >= r.top() && pt.y() < r.bottom();
}

bool hitTestInstance(const Project* project, const RoomInstance& inst, const QPointF& roomPt) {
    if (qFuzzyIsNull(inst.rotation)) {
        return pointInHalfOpenRect(instanceWorldRect(project, inst), roomPt);
    }
    int w = 16;
    int h = 16;
    int ox = 0;
    int oy = 0;
    if (const SpriteResource* sp = resolveObjectSprite(project, inst.objName)) {
        if (!sp->frames.isEmpty()) {
            w = qMax(1, sp->frames.first().width());
            h = qMax(1, sp->frames.first().height());
            ox = sp->originX;
            oy = sp->originY;
        }
    }
    QTransform xf;
    xf.translate(inst.x, inst.y);
    xf.rotate(-inst.rotation);
    xf.scale(inst.scaleX, inst.scaleY);
    xf.translate(-ox, -oy);
    bool invOk = false;
    const QTransform inv = xf.inverted(&invOk);
    if (!invOk) {
        return pointInHalfOpenRect(QRectF(inst.x - 8, inst.y - 8, 16, 16), roomPt);
    }
    const QPointF local = inv.map(roomPt);
    return local.x() >= 0.0 && local.x() < double(w) &&
           local.y() >= 0.0 && local.y() < double(h);
}

QRectF tileWorldRect(const RoomTile& tile) {
    const double w = tile.w * tile.scaleX;
    const double h = tile.h * tile.scaleY;
    const double x1 = qMin(double(tile.x), tile.x + w);
    const double y1 = qMin(double(tile.y), tile.y + h);
    return QRectF(x1, y1, qAbs(w), qAbs(h));
}

bool instanceUnderliesPoint(const Project* project, const RoomInstance& inst, const QPoint& pt) {
    if (inst.x == pt.x() && inst.y == pt.y()) {
        return true;
    }
    return hitTestInstance(project, inst, QPointF(pt));
}

bool tileUnderliesPoint(const RoomTile& tile, const QPoint& pt) {
    if (tile.x == pt.x() && tile.y == pt.y()) {
        return true;
    }
    return pointInHalfOpenRect(tileWorldRect(tile), QPointF(pt));
}

void drawRoomBackgroundLayer(QPainter& p,
                             const Project* project,
                             const RoomResource& room,
                             const RoomBackground& layer) {
    if (!layer.visible || layer.bgName.isEmpty() || !project) return;
    const BackgroundResource* bg = project->backgrounds.findByName(layer.bgName);
    if (!bg || bg->image.isNull()) return;
    const int rw = qMax(1, room.width);
    const int rh = qMax(1, room.height);
    const QImage& img = bg->image;
    if (layer.stretch) {
        p.drawImage(QRect(0, 0, rw, rh), img);
        return;
    }
    const int iw = img.width();
    const int ih = img.height();
    if (iw <= 0 || ih <= 0) return;

    if (layer.tileH || layer.tileV) {
        QBrush brush(img);
        brush.setTransform(QTransform::fromTranslate(layer.x, layer.y));
        const QRectF fillArea(layer.tileH ? 0.0 : double(layer.x),
                              layer.tileV ? 0.0 : double(layer.y),
                              layer.tileH ? double(rw) : double(iw),
                              layer.tileV ? double(rh) : double(ih));
        p.fillRect(fillArea, brush);
        return;
    }

    p.drawImage(layer.x, layer.y, img);
}

} // namespace

// ============================================================================
// Exact 1:1 TInstancePropertiesForm (235x230 client)
// ============================================================================
InstancePropertiesDialog::InstancePropertiesDialog(const QString& title,
                                                   double scaleX,
                                                   double scaleY,
                                                   double rotation,
                                                   quint32 colourArgb,
                                                   bool allowRotation,
                                                   QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_scaleX(scaleX),
      m_scaleY(scaleY),
      m_rotation(rotation),
      m_colourArgb(colourArgb) {
    setWindowTitle(title);
    setClientFixedSize(235, 230);
    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    auto* flipX = new QCheckBox(tr("Flip X"), body);
    flipX->setGeometry(24, 22, 97, 17);
    flipX->setChecked(scaleX < 0.0);

    auto* flipY = new QCheckBox(tr("Flip Y"), body);
    flipY->setGeometry(127, 22, 97, 17);
    flipY->setChecked(scaleY < 0.0);

    auto* lbl1 = new QLabel(tr("Scale X"), body);
    lbl1->setGeometry(24, 48, 50, 17);
    auto* sxEdit = new QLineEdit(QString::number(qAbs(scaleX), 'g', 5), body);
    sxEdit->setGeometry(80, 48, 121, 19);
    sxEdit->setValidator(new QDoubleValidator(-9999.0, 9999.0, 4, sxEdit));

    auto* lbl2 = new QLabel(tr("Scale Y"), body);
    lbl2->setGeometry(24, 75, 50, 17);
    auto* syEdit = new QLineEdit(QString::number(qAbs(scaleY), 'g', 5), body);
    syEdit->setGeometry(80, 76, 121, 19);
    syEdit->setValidator(new QDoubleValidator(-9999.0, 9999.0, 4, syEdit));

    auto* lbl3 = new QLabel(tr("Rotation"), body);
    lbl3->setGeometry(24, 103, 50, 17);
    auto* rotEdit = new QLineEdit(QString::number(rotation, 'g', 5), body);
    rotEdit->setGeometry(80, 101, 121, 19);
    rotEdit->setValidator(new QDoubleValidator(-36000.0, 36000.0, 4, rotEdit));
    rotEdit->setEnabled(allowRotation);
    lbl3->setEnabled(allowRotation);

    auto* lbl4 = new QLabel(tr("Colour"), body);
    lbl4->setGeometry(24, 129, 50, 17);
    QColor curCol = gmsInstanceColor(colourArgb);
    auto* colEdit = new QLineEdit(QString::number(qColorToBgr(curCol)), body);
    colEdit->setGeometry(80, 126, 121, 19);
    auto* colBtn = new QToolButton(body);
    colBtn->setGeometry(207, 126, 23, 22);
    colBtn->setToolTip(tr("Click to change colour"));
    const QIcon pickGlyph = skin.dfmGlyph(
        QStringLiteral("TInstancePropertiesForm_InstancePropertiesForm_TSpeedButton_SpeedButton1_Glyph_Data.png"));
    if (!pickGlyph.isNull()) {
        colBtn->setIcon(pickGlyph);
        colBtn->setIconSize(QSize(16, 16));
    } else {
        colBtn->setText(QStringLiteral("..."));
    }

    auto* lbl5 = new QLabel(tr("Alpha"), body);
    lbl5->setGeometry(24, 157, 50, 17);
    auto* alphaEdit = new QLineEdit(QString::number(gmsInstanceAlpha(colourArgb)), body);
    alphaEdit->setGeometry(80, 154, 121, 19);
    alphaEdit->setValidator(new QIntValidator(0, 255, alphaEdit));

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(64, 197, 75, 25);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(155, 197, 75, 25);

    connect(colBtn, &QToolButton::clicked, this, [this, colEdit]() {
        const QColor start = bgrToQColor(colEdit->text().toUInt());
        const QColor picked = QColorDialog::getColor(start, this, tr("Select Colour"));
        if (picked.isValid()) {
            colEdit->setText(QString::number(qColorToBgr(picked)));
        }
    });

    connect(okBtn, &QPushButton::clicked, this, [this, flipX, flipY, sxEdit, syEdit, rotEdit, colEdit, alphaEdit]() {
        double sx = sxEdit->text().toDouble();
        double sy = syEdit->text().toDouble();
        if (sx == 0.0) sx = 1.0;
        if (sy == 0.0) sy = 1.0;
        m_scaleX = flipX->isChecked() ? -qAbs(sx) : qAbs(sx);
        m_scaleY = flipY->isChecked() ? -qAbs(sy) : qAbs(sy);
        m_rotation = rotEdit->text().toDouble();
        const quint32 bgr = colEdit->text().toUInt() & 0xFFFFFFu;
        const int alpha = qBound(0, alphaEdit->text().toInt(), 255);
        m_colourArgb = (quint32(alpha) << 24) | bgr;
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
}

// ============================================================================
// Exact 1:1 TInstanceOrder (384x391 client)
// ============================================================================
InstanceOrderDialog::InstanceOrderDialog(const QVector<RoomInstance>& instances,
                                         const Project* project,
                                         const AppSettings& settings,
                                         QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_instances(instances),
      m_project(project),
      m_settings(settings) {
    setWindowTitle(tr("Instance Order"));
    setClientFixedSize(384, 391);
    auto* body = contentWidget();
    auto& skin = SkinManager::instance();

    m_list = new QListWidget(body);
    m_list->setGeometry(8, 8, 182, 344);
    m_list->setToolTip(tr("List of Instances"));

    // Order group (exact 196, 8, 134x76)
    auto* orderGrp = new QGroupBox(tr("Order"), body);
    orderGrp->setGeometry(196, 8, 134, 76);

    auto makeOrderBtn = [&](int x, int y, const QString& tip, const QString& glyphName, int delta) {
        auto* btn = new QPushButton(orderGrp);
        btn->setGeometry(x, y, 22, 25);
        btn->setToolTip(tip);
        const QIcon ic = skin.dfmGlyph(glyphName);
        if (!ic.isNull()) {
            btn->setIcon(ic);
            btn->setIconSize(QSize(16, 16));
        }
        connect(btn, &QPushButton::clicked, this, [this, delta]() { moveSelectedBy(delta); });
        return btn;
    };

    makeOrderBtn(3, 12, tr("Move instance up list"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instUp_Glyph_Data.png"), -1);
    makeOrderBtn(3, 43, tr("Move instance down list"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instDown_Glyph_Data.png"), 1);
    makeOrderBtn(37, 12, tr("Move instance up 5 places"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instUp5_Glyph_Data.png"), -5);
    makeOrderBtn(37, 43, tr("Move instance down 5 places"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instDown5_Glyph_Data.png"), 5);
    makeOrderBtn(72, 12, tr("Move instance up 10 places"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instUp10_Glyph_Data.png"), -10);
    makeOrderBtn(72, 43, tr("Move instance down 10 places"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instDown10_Glyph_Data.png"), 10);
    makeOrderBtn(106, 12, tr("Move instance to top"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instTop_Glyph_Data.png"), -1000000);
    makeOrderBtn(106, 43, tr("Move instance to bottom"),
                 QStringLiteral("TInstanceOrder_InstanceOrder_TGroupBox_InstanceOrder_TBitBtn_instBottom_Glyph_Data.png"), 1000000);

    // Find group (exact 196, 104, 180x83)
    auto* findGrp = new QGroupBox(tr("Find:"), body);
    findGrp->setGeometry(196, 104, 180, 83);
    m_searchEdit = new QLineEdit(findGrp);
    m_searchEdit->setGeometry(8, 20, 164, 19);
    auto* nextBtn = new QPushButton(tr("Next"), findGrp);
    nextBtn->setGeometry(8, 45, 75, 25);
    auto* prevBtn = new QPushButton(tr("Previous"), findGrp);
    prevBtn->setGeometry(97, 45, 75, 25);
    connect(nextBtn, &QPushButton::clicked, this, [this]() { findInstance(true); });
    connect(prevBtn, &QPushButton::clicked, this, [this]() { findInstance(false); });
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this]() { findInstance(true); });

    // Instance Actions group (exact 228, 199, 110x153)
    auto* actGrp = new QGroupBox(tr("Instance Actions"), body);
    actGrp->setGeometry(228, 199, 110, 153);
    auto* editObjBtn = new QPushButton(tr("Edit Object"), actGrp);
    editObjBtn->setGeometry(16, 24, 81, 25);
    auto* removeBtn = new QPushButton(tr("Remove"), actGrp);
    removeBtn->setGeometry(16, 56, 81, 25);
    auto* renameBtn = new QPushButton(tr("Rename"), actGrp);
    renameBtn->setGeometry(16, 87, 81, 25);
    auto* codeBtn = new QPushButton(tr("Creation Code"), actGrp);
    codeBtn->setGeometry(16, 118, 81, 25);

    connect(editObjBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_list->currentRow();
        if (row >= 0 && row < m_instances.size()) {
            m_openObjectRequested = m_instances[row].objName;
            accept();
        }
    });
    connect(removeBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_list->currentRow();
        if (row >= 0 && row < m_instances.size()) {
            m_instances.removeAt(row);
            rebuildList(qMin(row, m_instances.size() - 1));
        }
    });
    connect(renameBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_list->currentRow();
        if (row < 0 || row >= m_instances.size()) return;
        VclTextPromptDialog dlg(tr("Rename Object Instance"), tr("Instance Name:"), this);
        if (dlg.exec() == QDialog::Accepted) {
            const QString nm = dlg.text().trimmed();
            if (!nm.isEmpty()) {
                m_instances[row].name = nm;
                rebuildList(row);
            }
        }
    });
    connect(codeBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_list->currentRow();
        if (row < 0 || row >= m_instances.size()) return;
        auto& inst = m_instances[row];
        const QString title = tr("Creation Code: %1 (%2)")
                                  .arg(inst.objName, inst.name.isEmpty() ? QString::number(inst.id) : inst.name);
        QString code = inst.creationCode;
        QString who = QStringLiteral("self");
        if (CodeActionEditorForm::editModal(title, code, who, false, m_project, m_settings, this)) {
            inst.creationCode = code;
        }
    });

    auto* okBtn = new QPushButton(tr("OK"), body);
    okBtn->setGeometry(8, 356, 81, 27);
    okBtn->setDefault(true);
    auto* cancelBtn = new QPushButton(tr("Cancel"), body);
    cancelBtn->setGeometry(109, 356, 81, 27);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    rebuildList(m_instances.isEmpty() ? -1 : 0);
}

void InstanceOrderDialog::rebuildList(int selectRow) {
    m_list->clear();
    for (const auto& inst : m_instances) {
        const QString idStr = inst.name.isEmpty() ? QString::number(inst.id) : inst.name;
        m_list->addItem(QStringLiteral("%1 (%2)").arg(inst.objName, idStr));
    }
    if (selectRow >= 0 && selectRow < m_list->count()) {
        m_list->setCurrentRow(selectRow);
    }
}

void InstanceOrderDialog::moveSelectedBy(int delta) {
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_instances.size()) return;
    const int dst = qBound(0, row + delta, m_instances.size() - 1);
    if (dst == row) return;
    RoomInstance moved = m_instances.takeAt(row);
    m_instances.insert(dst, moved);
    rebuildList(dst);
}

void InstanceOrderDialog::findInstance(bool forward) {
    const QString needle = m_searchEdit->text().trimmed();
    if (needle.isEmpty() || m_instances.isEmpty()) return;
    const int count = m_instances.size();
    const int start = m_list->currentRow();
    for (int step = 1; step <= count; ++step) {
        const int idx = forward ? ((start + step) % count) : ((start - step + count * 2) % count);
        if (m_list->item(idx)->text().contains(needle, Qt::CaseInsensitive)) {
            m_list->setCurrentRow(idx);
            return;
        }
    }
}

// ============================================================================
// Exact 1:1 TRoomControlsForm (472x239 client)
// ============================================================================
RoomControlsDialog::RoomControlsDialog(QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false) {
    setWindowTitle(tr("Room Controls"));
    setClientFixedSize(472, 239);
    auto* body = contentWidget();

    auto* objHeader = new QLabel(tr("Object editor:"), body);
    objHeader->setGeometry(8, 9, 100, 13);
    objHeader->setFont(SkinManager::uiFont(true));
    auto* objGrp = new QGroupBox(body);
    objGrp->setGeometry(8, 28, 225, 205);

    const QPair<int, QString> objLines[] = {
        {11, tr("Left mouse button =  Move / Add")},
        {30, tr("LMB + <Alt> =  No snap")},
        {49, tr("LMB + <Shift> =  Multi-Select")},
        {68, tr("LMB + <Ctrl> =  Add on top")},
        {87, tr("LMB + <Shift> + <Ctrl> =  Add multiple")},
        {106, tr("LMB + <Space> =  Scroll")},
        {141, tr("Right mouse button =  Menu")},
        {160, tr("RMB + <Ctrl> =  Delete")},
        {179, tr("RMB + <Shift> =  Delete multiple")},
    };
    for (const auto& ln : objLines) {
        auto* l = new QLabel(ln.second, objGrp);
        l->setGeometry(11, ln.first, 205, 15);
    }

    auto* tileHeader = new QLabel(tr("Tile editor:"), body);
    tileHeader->setGeometry(247, 8, 100, 13);
    tileHeader->setFont(SkinManager::uiFont(true));
    auto* tileGrp = new QGroupBox(body);
    tileGrp->setGeometry(247, 28, 217, 205);

    const QPair<int, QString> tileLines[] = {
        {11, tr("Left mouse button =  Move / Add")},
        {30, tr("LMB + <Alt> =  No snap")},
        {49, tr("LMB + <Ctrl> =  Add on top")},
        {68, tr("LMB + <Shift> =  Add multiple")},
        {87, tr("LMB + <Space> =  Scroll")},
        {141, tr("Right mouse button =  Menu")},
        {160, tr("RMB + <Shift> =  Delete multiple")},
    };
    for (const auto& ln : tileLines) {
        auto* l = new QLabel(ln.second, tileGrp);
        l->setGeometry(9, ln.first, 200, 15);
    }
}

static void drawXorFrame(QPainter& p, const QRect& outer, int thickness) {
    if (!outer.isValid() || outer.width() <= 0 || outer.height() <= 0 || thickness <= 0) return;
    const int t = qMin(thickness, qMin(outer.width(), outer.height()));
    const int x = outer.left();
    const int y = outer.top();
    const int w = outer.width();
    const int h = outer.height();

    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
    if (2 * t >= w || 2 * t >= h) {
        p.fillRect(outer, Qt::white);
    } else {
        p.fillRect(x, y, w, t, Qt::white);
        p.fillRect(x, y + h - t, w, t, Qt::white);
        p.fillRect(x, y + t, t, h - 2 * t, Qt::white);
        p.fillRect(x + w - t, y + t, t, h - 2 * t, Qt::white);
    }
    p.restore();
}

// ============================================================================
// Exact Win32 TCS_MULTILINE + VCLSkin TabBar:
//   - Dynamically wraps into 1..N rows based on available width
//   - Runs Win32 row-balancing pass to minimize width variance across rows
//   - Rotates active tab's row cyclically to the BOTTOM touching the tab pane
//   - Single row stays left-aligned at natural tab widths; multi-row justifies
//   - Paints authentic VCLSkin tab.png 9-slice bitmaps via GmProxyStyle
// ============================================================================
class RoomEditorForm::MultiLineTabBar : public QWidget {
public:
    explicit MultiLineTabBar(QWidget* parent = nullptr) : QWidget(parent) {
        setMouseTracking(true);
        setFocusPolicy(Qt::ClickFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    int addTab(const QString& label) {
        m_labels.append(label);
        recomputeLayout();
        return m_labels.size() - 1;
    }

    void setTabLabel(int index, const QString& label) {
        if (index < 0 || index >= m_labels.size()) return;
        if (m_labels[index] != label) {
            m_labels[index] = label;
            recomputeLayout();
            update();
        }
    }

    int currentIndex() const { return m_current; }

    void setCurrentIndex(int index) {
        if (index < 0 || index >= m_labels.size()) return;
        if (m_current != index) {
            m_current = index;
            recomputeLayout();
            update();
        }
    }

    std::function<void(int)> onCurrentChanged;

    QSize sizeHint() const override {
        return QSize(120, qMax(22, m_computedHeight));
    }

    QSize minimumSizeHint() const override {
        return QSize(40, qMax(22, m_computedHeight));
    }

protected:
    static constexpr int kRowHeight = 20;

    int naturalTabWidth(int idx) const {
        QString plain = m_labels[idx];
        plain.remove(QLatin1Char('&'));
        const QFontMetrics fm(SkinManager::uiFont());
        return fm.horizontalAdvance(plain) + 18;
    }

    void recomputeLayout() {
        m_rects.resize(m_labels.size());
        m_drawOrder.clear();
        const int n = m_labels.size();
        if (n == 0) {
            m_computedHeight = kRowHeight + 2;
            setFixedHeight(m_computedHeight);
            return;
        }

        const int availW = qMax(48, width() - 2);
        QVector<int> natW(n);
        for (int i = 0; i < n; ++i) natW[i] = naturalTabWidth(i);

        // 1. Greedy row packing
        QVector<QVector<int>> rows;
        QVector<int> cur;
        int curW = 0;
        for (int i = 0; i < n; ++i) {
            if (!cur.isEmpty() && curW + natW[i] > availW) {
                rows.append(cur);
                cur.clear();
                curW = 0;
            }
            cur.append(i);
            curW += natW[i];
        }
        if (!cur.isEmpty()) rows.append(cur);

        // 2. Win32 TCS_MULTILINE row-balancing pass (minimizes row width imbalance)
        auto rowSum = [&](const QVector<int>& row) {
            int s = 0;
            for (int idx : row) s += natW[idx];
            return s;
        };
        if (rows.size() >= 2) {
            bool moved = true;
            for (int iter = 0; iter < 8 && moved; ++iter) {
                moved = false;
                for (int r = 0; r + 1 < rows.size(); ++r) {
                    if (rows[r].size() <= 1) continue;
                    const int lastTab = rows[r].last();
                    const int s1 = rowSum(rows[r]);
                    const int s2 = rowSum(rows[r + 1]);
                    const int ns1 = s1 - natW[lastTab];
                    const int ns2 = s2 + natW[lastTab];
                    if (ns2 <= availW && qAbs(ns1 - ns2) < qAbs(s1 - s2)) {
                        rows[r].removeLast();
                        rows[r + 1].prepend(lastTab);
                        moved = true;
                    }
                }
            }
        }

        // 3. Rotate rows cyclically so the row containing m_current is at the BOTTOM
        int activeRow = 0;
        for (int r = 0; r < rows.size(); ++r) {
            if (rows[r].contains(m_current)) {
                activeRow = r;
                break;
            }
        }
        QVector<QVector<int>> orderedRows;
        orderedRows.reserve(rows.size());
        for (int k = 1; k <= rows.size(); ++k) {
            orderedRows.append(rows[(activeRow + k) % rows.size()]);
        }

        // 4. Compute exact tab rects (single row = natural left-aligned; multi-row = justified)
        const bool multiRow = (orderedRows.size() > 1);
        const int topMargin = 2;
        for (int r = 0; r < orderedRows.size(); ++r) {
            const auto& row = orderedRows[r];
            const int y = topMargin + r * (kRowHeight - 1);
            const int sumNat = rowSum(row);
            const int extraTotal = multiRow ? qMax(0, availW - sumNat) : 0;
            const int extraEach = multiRow && !row.isEmpty() ? (extraTotal / row.size()) : 0;
            int rem = multiRow && !row.isEmpty() ? (extraTotal % row.size()) : 0;

            int x = 1;
            for (int k = 0; k < row.size(); ++k) {
                const int tabIdx = row[k];
                int w = natW[tabIdx];
                if (multiRow) {
                    if (row.size() == 1) {
                        w = availW;
                    } else if (sumNat > availW) {
                        // Scale down proportionally when single-tab row is tighter than natural text
                        w = qMax(18, (natW[tabIdx] * availW) / qMax(1, sumNat));
                        if (k == row.size() - 1) w = qMax(18, 1 + availW - x);
                    } else {
                        w += extraEach + (rem > 0 ? 1 : 0);
                        if (rem > 0) --rem;
                    }
                }
                const int h = (r == orderedRows.size() - 1) ? (kRowHeight + 1) : kRowHeight;
                m_rects[tabIdx] = QRect(x, y, w, h);
                x += w;
                if (tabIdx != m_current) {
                    m_drawOrder.append(tabIdx);
                }
            }
        }
        // Paint active tab last so its top accent & bottom merge overlap neighbors cleanly
        if (m_current >= 0 && m_current < n) {
            m_drawOrder.append(m_current);
        }

        const int newH = topMargin + orderedRows.size() * (kRowHeight - 1) + 2;
        if (newH != m_computedHeight) {
            m_computedHeight = newH;
            setFixedHeight(m_computedHeight);
            updateGeometry();
        }
    }

    void resizeEvent(QResizeEvent* ev) override {
        QWidget::resizeEvent(ev);
        recomputeLayout();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), SkinManager::instance().colors().windowFace);

        p.setFont(SkinManager::uiFont());
        for (int idx : m_drawOrder) {
            const bool selected = (idx == m_current);
            const bool hovered = (idx == m_hover);
            QRect tr = m_rects[idx];
            if (selected) {
                tr = tr.adjusted(-1, -1, 1, 1);
            }

            QStyleOptionTab opt;
            opt.initFrom(this);
            opt.shape = QTabBar::RoundedNorth;
            opt.rect = tr;
            opt.state = QStyle::State_Enabled;
            if (selected) opt.state |= QStyle::State_Selected | QStyle::State_Active;

            style()->drawControl(QStyle::CE_TabBarTabShape, &opt, &p, this);

            if (SkinManager::instance().isDarkSkin()) {
                p.setPen(selected ? QColor(255, 255, 255) : QColor(221, 221, 221));
            } else {
                p.setPen(QColor(0, 0, 0));
            }
            p.drawText(tr.adjusted(2, selected ? 2 : 1, -2, 0),
                       Qt::AlignCenter | Qt::TextShowMnemonic,
                       m_labels[idx]);
        }
    }

    int hitTab(const QPoint& pos) const {
        for (int i = m_drawOrder.size() - 1; i >= 0; --i) {
            const int idx = m_drawOrder[i];
            if (m_rects[idx].contains(pos)) return idx;
        }
        return -1;
    }

    void mouseMoveEvent(QMouseEvent* ev) override {
        const int h = hitTab(ev->pos());
        if (h != m_hover) {
            m_hover = h;
            update();
        }
    }

    void leaveEvent(QEvent*) override {
        if (m_hover != -1) {
            m_hover = -1;
            update();
        }
    }

    void mousePressEvent(QMouseEvent* ev) override {
        if (ev->button() != Qt::LeftButton) return;
        const int idx = hitTab(ev->pos());
        if (idx >= 0 && idx != m_current) {
            m_current = idx;
            recomputeLayout();
            update();
            if (onCurrentChanged) onCurrentChanged(idx);
        }
    }

private:
    QStringList m_labels;
    QVector<QRect> m_rects;
    QVector<int> m_drawOrder;
    int m_current = 0;
    int m_hover = -1;
    int m_computedHeight = kRowHeight + 2;
};

// ============================================================================
// Object Preview Widget inside TabObjects ScrollBox1 (222x128)
// ============================================================================
class RoomEditorForm::ObjectPreviewWidget : public QWidget {
public:
    explicit ObjectPreviewWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setPixmap(const QPixmap& pm) {
        m_pm = pm;
        update();
    }

    void setClickHandler(std::function<void()> cb) {
        m_onClick = std::move(cb);
    }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && m_onClick) {
            m_onClick();
            e->accept();
            return;
        }
        QWidget::mousePressEvent(e);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = SkinManager::instance().isDarkSkin();
        p.fillRect(rect(), dark ? QColor(58, 58, 58) : QColor(240, 240, 240));
        if (!m_pm.isNull()) {
            QPixmap drawPm = m_pm;
            if (drawPm.width() > width() - 8 || drawPm.height() > height() - 8) {
                drawPm = drawPm.scaled(width() - 8, height() - 8, Qt::KeepAspectRatio, Qt::FastTransformation);
            }
            const QRect imgRect(4, 4, drawPm.width(), drawPm.height());
            paintTransparencyBackground(p, imgRect);
            p.drawPixmap(imgRect.topLeft(), drawPm);
        }
    }

private:
    QPixmap m_pm;
    std::function<void()> m_onClick;
};

// ============================================================================
// Interactive Tileset Picker Canvas inside TabTiles ScrollBox2
// ============================================================================
class RoomEditorForm::TileSelectorCanvas : public QWidget {
public:
    explicit TileSelectorCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setMouseTracking(true);
    }

    void setBackground(const BackgroundResource* bg) {
        m_bg = bg;
        if (bg && !bg->image.isNull()) {
            setFixedSize(qMax(120, bg->image.width() + 4), qMax(120, bg->image.height() + 4));
            const int tw = bg->isTileset ? qMax(1, bg->tileWidth) : bg->image.width();
            const int th = bg->isTileset ? qMax(1, bg->tileHeight) : bg->image.height();
            const int ox = bg->isTileset ? qMax(0, bg->tileHOffset) : 0;
            const int oy = bg->isTileset ? qMax(0, bg->tileVOffset) : 0;
            m_sel = QRect(ox, oy, qMin(tw, bg->image.width() - ox), qMin(th, bg->image.height() - oy));
        } else {
            setFixedSize(200, 180);
            m_sel = QRect(0, 0, 16, 16);
        }
        if (onSelectionChanged) onSelectionChanged(m_sel);
        update();
    }

    QRect selectedRect() const { return m_sel; }
    std::function<void(const QRect&)> onSelectionChanged;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = SkinManager::instance().isDarkSkin();
        p.fillRect(rect(), dark ? QColor(33, 33, 33) : QColor(192, 192, 192));
        if (!m_bg || m_bg->image.isNull()) return;

        paintTransparencyBackground(p, QRect(0, 0, m_bg->image.width(), m_bg->image.height()));
        p.drawImage(0, 0, m_bg->image);

        // Draw subtle tile grid if tileset
        if (m_bg->isTileset && m_bg->tileWidth > 1 && m_bg->tileHeight > 1) {
            p.setPen(QColor(0, 0, 0, 80));
            const int stepX = qMax(1, m_bg->tileWidth + m_bg->tileHSep);
            const int stepY = qMax(1, m_bg->tileHeight + m_bg->tileVSep);
            for (int y = m_bg->tileVOffset; y + m_bg->tileHeight <= m_bg->image.height(); y += stepY) {
                for (int x = m_bg->tileHOffset; x + m_bg->tileWidth <= m_bg->image.width(); x += stepX) {
                    p.drawRect(x, y, m_bg->tileWidth - 1, m_bg->tileHeight - 1);
                }
            }
        }

        // Draw active tile selection rectangle (exact GMS 1.4 sub_7D993C: 3px pmXor clWhite bsClear)
        if (m_sel.isValid()) {
            p.save();
            p.setClipRect(0, 0, m_bg->image.width(), m_bg->image.height());
            drawXorFrame(p, m_sel.adjusted(-1, -1, 1, 1), 3);
            p.restore();
        }
    }

    QRect tileCellAt(const QPoint& pt) const {
        if (!m_bg || m_bg->image.isNull()) return QRect(0, 0, 16, 16);
        const int iw = m_bg->image.width();
        const int ih = m_bg->image.height();
        if (!m_bg->isTileset) {
            return QRect(0, 0, iw, ih);
        }
        const int px = qBound(0, pt.x(), qMax(0, iw - 1));
        const int py = qBound(0, pt.y(), qMax(0, ih - 1));
        const int tw = qMax(1, m_bg->tileWidth);
        const int th = qMax(1, m_bg->tileHeight);
        const int stepX = qMax(1, tw + m_bg->tileHSep);
        const int stepY = qMax(1, th + m_bg->tileVSep);
        const int cx = qMax(0, (px - m_bg->tileHOffset) / stepX);
        const int cy = qMax(0, (py - m_bg->tileVOffset) / stepY);
        const int x = qBound(0, m_bg->tileHOffset + cx * stepX, qMax(0, iw - 1));
        const int y = qBound(0, m_bg->tileVOffset + cy * stepY, qMax(0, ih - 1));
        return QRect(x, y, qMin(tw, iw - x), qMin(th, ih - y));
    }

    void mousePressEvent(QMouseEvent* ev) override {
        if (ev->button() != Qt::LeftButton || !m_bg || m_bg->image.isNull()) return;
        const QPoint p = ev->pos();
        m_dragging = true;
        m_freeDrag = (ev->modifiers() & Qt::AltModifier) != 0;
        m_multiDrag = (ev->modifiers() & Qt::ControlModifier) != 0;
        if (m_freeDrag) {
            m_dragAnchorPt = QPoint(qBound(0, p.x(), m_bg->image.width() - 1),
                                    qBound(0, p.y(), m_bg->image.height() - 1));
            m_sel = QRect(m_dragAnchorPt, QSize(1, 1));
        } else {
            m_dragAnchorCell = tileCellAt(p);
            m_sel = m_dragAnchorCell;
        }
        if (onSelectionChanged) onSelectionChanged(m_sel);
        update();
    }

    void mouseMoveEvent(QMouseEvent* ev) override {
        if (!m_dragging || !m_bg || m_bg->image.isNull()) return;
        const QPoint p = ev->pos();
        if (m_freeDrag) {
            const int x2 = qBound(0, p.x(), m_bg->image.width());
            const int y2 = qBound(0, p.y(), m_bg->image.height());
            m_sel = QRect(m_dragAnchorPt, QPoint(x2, y2)).normalized();
            if (m_sel.width() < 1) m_sel.setWidth(1);
            if (m_sel.height() < 1) m_sel.setHeight(1);
        } else if (m_multiDrag) {
            m_sel = m_dragAnchorCell.united(tileCellAt(p));
        } else {
            m_sel = tileCellAt(p);
        }
        if (onSelectionChanged) onSelectionChanged(m_sel);
        update();
    }

    void mouseReleaseEvent(QMouseEvent*) override {
        m_dragging = false;
    }

private:
    const BackgroundResource* m_bg = nullptr;
    QRect m_sel{0, 0, 16, 16};
    bool m_dragging = false;
    bool m_freeDrag = false;
    bool m_multiDrag = false;
    QPoint m_dragAnchorPt;
    QRect m_dragAnchorCell;
};

// ============================================================================
// Interactive Live Minimap Widget (bottom-left Panel2, 250x189)
// ============================================================================
class RoomEditorForm::MinimapWidget : public QWidget {
public:
    explicit MinimapWidget(RoomEditorForm* owner, QWidget* parent = nullptr)
        : QWidget(parent), m_owner(owner) {
        setMinimumHeight(80);
    }

protected:
    QRectF roomDrawRect() const {
        const double rw = qMax(1, m_owner->m_room.width);
        const double rh = qMax(1, m_owner->m_room.height);
        const double pad = 4.0;
        const double availW = qMax(10.0, width() - pad * 2.0);
        const double availH = qMax(10.0, height() - pad * 2.0);
        const double sc = qMin(availW / rw, availH / rh);
        const double dw = rw * sc;
        const double dh = rh * sc;
        return QRectF((width() - dw) * 0.5, (height() - dh) * 0.5, dw, dh);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const bool dark = SkinManager::instance().isDarkSkin();
        p.fillRect(rect(), dark ? QColor(33, 33, 33) : QColor(128, 128, 128));

        const QRectF r = roomDrawRect();
        const int rw = qMax(1, m_owner->m_room.width);
        const int rh = qMax(1, m_owner->m_room.height);
        const double sx = r.width() / rw;
        const double sy = r.height() / rh;

        p.save();
        p.setClipRect(r);
        p.translate(r.topLeft());
        p.scale(sx, sy);

        const QColor bgCol = m_owner->m_room.showBgColor ? bgrToQColor(m_owner->m_room.bgColor) : QColor(160, 160, 160);
        p.fillRect(0, 0, rw, rh, bgCol);

        // 1. Non-foreground backgrounds (matching RoomCanvas tiling & stretching)
        if (m_owner->m_showBackgrounds && m_owner->m_project) {
            for (int i = 0; i < 8; ++i) {
                if (!m_owner->m_room.backgrounds[i].foreground) {
                    drawRoomBackgroundLayer(p, m_owner->m_project, m_owner->m_room, m_owner->m_room.backgrounds[i]);
                }
            }
        }

        // 2. Depth-sorted tiles + instances (descending depth = back-to-front)
        struct DrawEntry {
            int depth = 0;
            bool isTile = false;
            int index = 0;
        };
        QVector<DrawEntry> drawList;
        drawList.reserve(m_owner->m_room.tiles.size() + m_owner->m_room.instances.size());

        if (m_owner->m_showTiles && m_owner->m_project) {
            for (int i = 0; i < m_owner->m_room.tiles.size(); ++i) {
                const auto& t = m_owner->m_room.tiles[i];
                if (m_owner->activeTabIndex() == 2 &&
                    m_owner->m_hideOtherTileLayers && t.depth != m_owner->m_activeTileDepth) {
                    continue;
                }
                drawList.append({t.depth, true, i});
            }
        }
        if (m_owner->m_showObjects) {
            for (int i = 0; i < m_owner->m_room.instances.size(); ++i) {
                const auto& inst = m_owner->m_room.instances[i];
                if (!m_owner->m_showInvisible && !resolveObjectVisible(m_owner->m_project, inst.objName)) {
                    continue;
                }
                drawList.append({resolveObjectDepth(m_owner->m_project, inst.objName), false, i});
            }
        }
        std::stable_sort(drawList.begin(), drawList.end(), [](const DrawEntry& a, const DrawEntry& b) {
            return a.depth > b.depth;
        });

        const QPixmap noSp = loadDefaultNoSpritePixmap();
        for (const auto& entry : drawList) {
            if (entry.isTile) {
                const auto& t = m_owner->m_room.tiles[entry.index];
                if (t.w <= 0 || t.h <= 0) continue;
                const BackgroundResource* bg = m_owner->m_project->backgrounds.findByName(t.bgName);
                p.save();
                p.setOpacity(gmsInstanceAlpha(t.colour) / 255.0);
                p.translate(t.x, t.y);
                p.scale(t.scaleX, t.scaleY);
                if (bg && !bg->image.isNull()) {
                    const QColor tint = gmsInstanceColor(t.colour);
                    if (tint != Qt::white) {
                        const QImage slice = tintImage(bg->image.copy(t.xo, t.yo, t.w, t.h), tint);
                        if (!slice.isNull()) p.drawImage(0, 0, slice);
                    } else {
                        p.drawImage(QRectF(0, 0, t.w, t.h), bg->image, QRectF(t.xo, t.yo, t.w, t.h));
                    }
                } else {
                    p.fillRect(QRectF(0, 0, t.w, t.h), QColor(120, 180, 120, 180));
                }
                p.restore();
            } else {
                const auto& inst = m_owner->m_room.instances[entry.index];
                const SpriteResource* sp = resolveObjectSprite(m_owner->m_project, inst.objName);
                p.save();
                p.setOpacity(gmsInstanceAlpha(inst.colour) / 255.0);
                p.translate(inst.x, inst.y);
                p.rotate(-inst.rotation);
                p.scale(inst.scaleX, inst.scaleY);
                if (sp && !sp->frames.isEmpty()) {
                    const QImage& frame = sp->frames.first();
                    const QColor tint = gmsInstanceColor(inst.colour);
                    if (tint != Qt::white) {
                        p.drawImage(-sp->originX, -sp->originY, tintImage(frame, tint));
                    } else {
                        p.drawImage(-sp->originX, -sp->originY, frame);
                    }
                } else if (m_owner->m_showNoSprite) {
                    p.drawPixmap(0, 0, noSp);
                }
                p.restore();
            }
        }

        // 3. Foregrounds
        if (m_owner->m_showForegrounds && m_owner->m_project) {
            for (int i = 0; i < 8; ++i) {
                if (m_owner->m_room.backgrounds[i].foreground) {
                    drawRoomBackgroundLayer(p, m_owner->m_project, m_owner->m_room, m_owner->m_room.backgrounds[i]);
                }
            }
        }
        p.restore();

        // Border around room
        p.setPen(QColor(0, 0, 0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r);

        // Current viewport indicator rectangle (only when zoomed/panned partially inside room)
        const QSize vp = m_owner->canvasViewportSize();
        if (vp.isValid() && !vp.isEmpty()) {
            const double z = m_owner->m_zoom;
            const double vx = -m_owner->m_pan.x() / z;
            const double vy = -m_owner->m_pan.y() / z;
            const double vw = vp.width() / z;
            const double vh = vp.height() / z;
            if (vx > 0.5 || vy > 0.5 || vx + vw < rw - 0.5 || vy + vh < rh - 0.5) {
                const QRectF vr(r.left() + vx * sx, r.top() + vy * sy, vw * sx, vh * sy);
                // Exact GMS 1.4 sub_7E58F8: 2px pmXor clWhite bsClear viewport rectangle
                drawXorFrame(p, vr.intersected(r).toAlignedRect(), 2);
            }
        }
    }

    void scrollToPoint(const QPoint& pt) {
        const QSize vp = m_owner->canvasViewportSize();
        if (!vp.isValid() || vp.isEmpty()) return;
        const QRectF r = roomDrawRect();
        const double rx = (pt.x() - r.left()) / qMax(1.0, r.width()) * m_owner->m_room.width;
        const double ry = (pt.y() - r.top()) / qMax(1.0, r.height()) * m_owner->m_room.height;
        const double z = m_owner->m_zoom;
        m_owner->m_pan = QPointF(vp.width() * 0.5 - rx * z, vp.height() * 0.5 - ry * z);
        m_owner->m_panInitialized = true;
        m_owner->syncCanvasScrollBars();
        m_owner->refreshCanvasAndMinimap();
    }

    void mousePressEvent(QMouseEvent* ev) override {
        if (ev->button() == Qt::LeftButton) {
            m_dragging = true;
            scrollToPoint(ev->pos());
        }
    }
    void mouseMoveEvent(QMouseEvent* ev) override {
        if (m_dragging) scrollToPoint(ev->pos());
    }
    void mouseReleaseEvent(QMouseEvent*) override { m_dragging = false; }

private:
    RoomEditorForm* m_owner = nullptr;
    bool m_dragging = false;
};

// ============================================================================
// Main Interactive Room Canvas (Objects, Tiles, Backgrounds, Views, Grid)
// ============================================================================
class RoomEditorForm::RoomCanvas : public QWidget {
public:
    explicit RoomCanvas(RoomEditorForm* owner, QWidget* parent = nullptr)
        : QWidget(parent), m_owner(owner) {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

protected:
    void resizeEvent(QResizeEvent* ev) override {
        QWidget::resizeEvent(ev);
        if (!m_owner->m_panInitialized && isVisible() && width() > 20 && height() > 20) {
            m_owner->centerRoomInViewport();
        } else {
            m_owner->syncCanvasScrollBars();
        }
    }

    void showEvent(QShowEvent* ev) override {
        QWidget::showEvent(ev);
        if (!m_owner->m_panInitialized && width() > 20 && height() > 20) {
            m_owner->centerRoomInViewport();
        }
    }

    QPointF widgetToRoom(const QPointF& pt) const {
        return QPointF((pt.x() - m_owner->m_pan.x()) / m_owner->m_zoom,
                       (pt.y() - m_owner->m_pan.y()) / m_owner->m_zoom);
    }

    QPointF roomToWidget(const QPointF& rp) const {
        return QPointF(rp.x() * m_owner->m_zoom + m_owner->m_pan.x(),
                       rp.y() * m_owner->m_zoom + m_owner->m_pan.y());
    }

    struct SpriteGeom {
        int w = 16;
        int h = 16;
        int ox = 0;
        int oy = 0;
    };

    SpriteGeom instanceSpriteGeom(const RoomInstance& inst) const {
        SpriteGeom g;
        if (const SpriteResource* sp = resolveObjectSprite(m_owner->m_project, inst.objName)) {
            if (!sp->frames.isEmpty()) {
                g.w = qMax(1, sp->frames.first().width());
                g.h = qMax(1, sp->frames.first().height());
                g.ox = sp->originX;
                g.oy = sp->originY;
            }
        }
        return g;
    }

    // Returns the 4 world-space corners of an instance: 0=TL, 1=TR, 2=BL, 3=BR
    QVector<QPointF> instanceWorldCorners(const RoomInstance& inst) const {
        const SpriteGeom g = instanceSpriteGeom(inst);
        QTransform xf;
        xf.translate(inst.x, inst.y);
        xf.rotate(-inst.rotation);
        xf.scale(inst.scaleX, inst.scaleY);
        xf.translate(-g.ox, -g.oy);
        return {
            xf.map(QPointF(0, 0)),
            xf.map(QPointF(g.w, 0)),
            xf.map(QPointF(0, g.h)),
            xf.map(QPointF(g.w, g.h)),
        };
    }

    // Returns the 4 world-space corners of a tile: 0=TL, 1=TR, 2=BL, 3=BR
    QVector<QPointF> tileWorldCorners(const RoomTile& tile) const {
        const double x0 = tile.x;
        const double y0 = tile.y;
        const double x1 = tile.x + tile.w * tile.scaleX;
        const double y1 = tile.y + tile.h * tile.scaleY;
        return {
            QPointF(x0, y0),
            QPointF(x1, y0),
            QPointF(x0, y1),
            QPointF(x1, y1),
        };
    }

    bool hitSelectedInstanceCorner(const QPointF& widgetPt, int& outInstIdx, int& outCorner) const {
        if (!m_owner->m_profile.hasRoomInstanceTransforms) return false;
        auto checkInst = [&](int idx) -> bool {
            if (idx < 0 || idx >= m_owner->m_room.instances.size()) return false;
            const auto& inst = m_owner->m_room.instances[idx];
            if (inst.locked) return false;
            const auto corners = instanceWorldCorners(inst);
            for (int c = 0; c < 4; ++c) {
                const QPointF sp = roomToWidget(corners[c]);
                if (qAbs(widgetPt.x() - sp.x()) <= 6.0 && qAbs(widgetPt.y() - sp.y()) <= 6.0) {
                    outInstIdx = idx;
                    outCorner = c;
                    return true;
                }
            }
            return false;
        };
        if (m_owner->m_primaryInstance >= 0 && checkInst(m_owner->m_primaryInstance)) return true;
        for (int idx : m_owner->m_selectedInstances) {
            if (idx != m_owner->m_primaryInstance && checkInst(idx)) return true;
        }
        return false;
    }

    bool hitSelectedTileCorner(const QPointF& widgetPt, int& outCorner) const {
        if (!m_owner->m_profile.hasRoomInstanceTransforms) return false;
        const int idx = m_owner->m_selectedTile;
        if (idx < 0 || idx >= m_owner->m_room.tiles.size()) return false;
        const auto& tile = m_owner->m_room.tiles[idx];
        if (tile.locked || tile.depth != m_owner->m_activeTileDepth) return false;
        const auto corners = tileWorldCorners(tile);
        for (int c = 0; c < 4; ++c) {
            const QPointF sp = roomToWidget(corners[c]);
            if (qAbs(widgetPt.x() - sp.x()) <= 6.0 && qAbs(widgetPt.y() - sp.y()) <= 6.0) {
                outCorner = c;
                return true;
            }
        }
        return false;
    }

    Qt::CursorShape cursorForCorner(int corner, double rotationDeg) const {
        // Base diagonal for 0(TL)/3(BR) is SizeFDiag; 1(TR)/2(BL) is SizeBDiag
        bool fdiag = (corner == 0 || corner == 3);
        // Flip diagonal when rotated near 90° or 270°
        double a = std::fmod(std::fmod(rotationDeg, 180.0) + 180.0, 180.0);
        if (a > 45.0 && a < 135.0) fdiag = !fdiag;
        return fdiag ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
    }

    void drawGmsSelectionBox(QPainter& p, const QVector<QPointF>& worldCorners, bool locked, bool showHandles) const {
        if (worldCorners.size() != 4) return;
        // Order perimeter polygon: TL(0) -> TR(1) -> BR(3) -> BL(2)
        const QPointF s0 = roomToWidget(worldCorners[0]);
        const QPointF s1 = roomToWidget(worldCorners[1]);
        const QPointF s2 = roomToWidget(worldCorners[2]);
        const QPointF s3 = roomToWidget(worldCorners[3]);
        const QPoint p0(qRound(s0.x()), qRound(s0.y()));
        const QPoint p1(qRound(s1.x()), qRound(s1.y()));
        const QPoint p2(qRound(s2.x()), qRound(s2.y()));
        const QPoint p3(qRound(s3.x()), qRound(s3.y()));
        const QPolygon poly({p0, p1, p3, p2});

        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setBrush(Qt::NoBrush);
        if (locked) {
            QPen pen(QColor(255, 72, 72), 0);
            pen.setCosmetic(true);
            p.setPen(pen);
            p.drawPolygon(poly);
        } else {
            // Exact GMS 1.4 TRoomForm (sub_7DE724): 1px cosmetic pmXor + clWhite + bsClear
            p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
            QPen pen(Qt::white, 0);
            pen.setCosmetic(true);
            p.setPen(pen);
            p.drawPolygon(poly);

            // Exact GMS 1.4 hollow 8x8 corner handles: Rectangle(cx-4, cy-4, cx+4, cy+4)
            if (showHandles) {
                const QPoint pts[4] = {p0, p1, p2, p3};
                for (const QPoint& pt : pts) {
                    p.drawRect(QRect(pt.x() - 4, pt.y() - 4, 7, 7));
                }
            }
        }
        p.restore();
    }

    QPoint snapRoomPoint(const QPointF& rp, bool ignoreSnap) const {
        if (ignoreSnap) return QPoint(qRound(rp.x()), qRound(rp.y()));
        const int hs = qMax(1, m_owner->m_room.hSnap);
        const int vs = qMax(1, m_owner->m_room.vSnap);
        if (m_owner->m_room.isometric) {
            // Standard GM isometric diamond snap
            const int halfW = qMax(1, hs / 2);
            const int halfH = qMax(1, vs / 2);
            const int col = qFloor(rp.x() / halfW);
            const int row = qFloor(rp.y() / halfH);
            const int sx = col * halfW;
            const int sy = ((col & 1) == (row & 1)) ? row * halfH : (row + 1) * halfH;
            return QPoint(sx, sy);
        }
        return QPoint(qFloor(rp.x() / hs) * hs, qFloor(rp.y() / vs) * vs);
    }

    int hitTopInstance(const QPointF& rp) const {
        for (int i = m_owner->m_room.instances.size() - 1; i >= 0; --i) {
            if (hitTestInstance(m_owner->m_project, m_owner->m_room.instances[i], rp)) {
                return i;
            }
        }
        return -1;
    }

    int hitTopTile(const QPointF& rp) const {
        for (int i = m_owner->m_room.tiles.size() - 1; i >= 0; --i) {
            const auto& t = m_owner->m_room.tiles[i];
            if (t.depth != m_owner->m_activeTileDepth) continue;
            if (pointInHalfOpenRect(tileWorldRect(t), rp)) {
                return i;
            }
        }
        return -1;
    }

    void drawBackgroundLayer(QPainter& p, const RoomBackground& layer) const {
        drawRoomBackgroundLayer(p, m_owner->m_project, m_owner->m_room, layer);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        // Exact GMS 1.4 16x16 checkerboard workspace background outside the room
        static QPixmap checkerTile;
        if (checkerTile.isNull()) {
            checkerTile = QPixmap(32, 32);
            QPainter cp(&checkerTile);
            cp.fillRect(0, 0, 16, 16, QColor(170, 170, 170));
            cp.fillRect(16, 16, 16, 16, QColor(170, 170, 170));
            cp.fillRect(16, 0, 16, 16, QColor(119, 119, 119));
            cp.fillRect(0, 16, 16, 16, QColor(119, 119, 119));
        }
        p.drawTiledPixmap(rect(), checkerTile);

        const int rw = qMax(1, m_owner->m_room.width);
        const int rh = qMax(1, m_owner->m_room.height);
        const double z = m_owner->m_zoom;

        p.save();
        p.translate(m_owner->m_pan);
        p.scale(z, z);

        // Clip room interior for backgrounds & room clear color
        p.save();
        p.setClipRect(0, 0, rw, rh);
        if (m_owner->m_room.showBgColor) {
            p.fillRect(0, 0, rw, rh, bgrToQColor(m_owner->m_room.bgColor));
        } else {
            p.fillRect(0, 0, rw, rh, QColor(160, 160, 160));
        }

        // 1. Non-foreground backgrounds
        if (m_owner->m_showBackgrounds) {
            for (int i = 0; i < 8; ++i) {
                if (!m_owner->m_room.backgrounds[i].foreground) {
                    drawBackgroundLayer(p, m_owner->m_room.backgrounds[i]);
                }
            }
        }
        p.restore();

        // 2. Depth-sorted tiles + instances (descending depth = back-to-front)
        struct DrawEntry {
            int depth = 0;
            bool isTile = false;
            int index = 0;
        };
        QVector<DrawEntry> drawList;
        drawList.reserve(m_owner->m_room.tiles.size() + m_owner->m_room.instances.size());

        if (m_owner->m_showTiles) {
            for (int i = 0; i < m_owner->m_room.tiles.size(); ++i) {
                const auto& t = m_owner->m_room.tiles[i];
                if (m_owner->activeTabIndex() == 2 &&
                    m_owner->m_hideOtherTileLayers && t.depth != m_owner->m_activeTileDepth) {
                    continue;
                }
                drawList.append({t.depth, true, i});
            }
        }
        if (m_owner->m_showObjects) {
            for (int i = 0; i < m_owner->m_room.instances.size(); ++i) {
                const auto& inst = m_owner->m_room.instances[i];
                if (!m_owner->m_showInvisible && !resolveObjectVisible(m_owner->m_project, inst.objName)) {
                    continue;
                }
                drawList.append({resolveObjectDepth(m_owner->m_project, inst.objName), false, i});
            }
        }
        std::stable_sort(drawList.begin(), drawList.end(), [](const DrawEntry& a, const DrawEntry& b) {
            return a.depth > b.depth;
        });

        const QPixmap noSpritePm = loadDefaultNoSpritePixmap();
        for (const auto& entry : drawList) {
            if (entry.isTile) {
                const auto& t = m_owner->m_room.tiles[entry.index];
                if (!m_owner->m_project) continue;
                const BackgroundResource* bg = m_owner->m_project->backgrounds.findByName(t.bgName);
                if (!bg || bg->image.isNull()) continue;
                QImage slice = bg->image.copy(t.xo, t.yo, t.w, t.h);
                if (slice.isNull()) continue;
                const QColor tint = gmsInstanceColor(t.colour);
                if (tint != Qt::white) slice = tintImage(slice, tint);
                p.save();
                p.setOpacity(gmsInstanceAlpha(t.colour) / 255.0);
                p.translate(t.x, t.y);
                p.scale(t.scaleX, t.scaleY);
                p.drawImage(0, 0, slice);
                p.restore();
            } else {
                const auto& inst = m_owner->m_room.instances[entry.index];
                const SpriteResource* sp = resolveObjectSprite(m_owner->m_project, inst.objName);
                p.save();
                p.setOpacity(gmsInstanceAlpha(inst.colour) / 255.0);
                p.translate(inst.x, inst.y);
                p.rotate(-inst.rotation);
                p.scale(inst.scaleX, inst.scaleY);
                if (sp && !sp->frames.isEmpty()) {
                    const QImage& frame = sp->frames.first();
                    const QColor tint = gmsInstanceColor(inst.colour);
                    if (tint != Qt::white) {
                        p.drawImage(-sp->originX, -sp->originY, tintImage(frame, tint));
                    } else {
                        p.drawImage(-sp->originX, -sp->originY, frame);
                    }
                } else if (m_owner->m_showNoSprite) {
                    p.drawPixmap(0, 0, noSpritePm);
                }
                p.restore();

                // Highlight objects with creation code (GMS 1.4 TRoomForm: red pmMerge + 5px red border)
                if (m_owner->m_highlightCreationCode && !inst.creationCode.trimmed().isEmpty()) {
                    const QRectF br = instanceWorldRect(m_owner->m_project, inst);
                    p.save();
                    p.setCompositionMode(QPainter::CompositionMode_Lighten);
                    p.setPen(QPen(QColor(255, 0, 0), 5.0 / z));
                    p.setBrush(QColor(255, 0, 0));
                    p.drawRect(br);
                    p.restore();

                    // Crisp red outer outline so highlights stay visible even on pure white areas
                    p.save();
                    p.setPen(QPen(QColor(255, 0, 0, 220), 1.5 / z));
                    p.setBrush(Qt::NoBrush);
                    p.drawRect(br);
                    p.restore();
                }
            }
        }

        // 3. Foregrounds
        if (m_owner->m_showForegrounds) {
            p.save();
            p.setClipRect(0, 0, rw, rh);
            for (int i = 0; i < 8; ++i) {
                if (m_owner->m_room.backgrounds[i].foreground) {
                    drawBackgroundLayer(p, m_owner->m_room.backgrounds[i]);
                }
            }
            p.restore();
        }

        // 4. Grid (rectangular or isometric) - exact GMS 1.4 TRoomForm (pmXor + clWhite, 1px unscaled)
        // Each line bitwise-inverts destination RGB (dst ^ 0xFFFFFF), so horizontal/vertical crossings
        // XOR twice and restore the underlying pixel ("hollow" intersections).
        if (m_owner->m_showGrid) {
            const int hs = qMax(1, m_owner->m_room.hSnap);
            const int vs = qMax(1, m_owner->m_room.vSnap);
            const double stepX = double(hs) * z;
            const double stepY = double(vs) * z;
            if (qRound(stepX) >= 8 && qRound(stepY) >= 8) {
                const QTransform worldToScreen = p.transform();
                const int rx0 = qRound(worldToScreen.dx());
                const int ry0 = qRound(worldToScreen.dy());
                const int rx1 = qRound(worldToScreen.dx() + double(rw) * z);
                const int ry1 = qRound(worldToScreen.dy() + double(rh) * z);
                const QRect visRect = QRect(rx0, ry0, rx1 - rx0, ry1 - ry0).intersected(rect());
                if (!visRect.isEmpty()) {
                    const int vx0 = visRect.left();
                    const int vx1 = visRect.left() + visRect.width();
                    const int vy0 = visRect.top();
                    const int vy1 = visRect.top() + visRect.height();

                    p.save();
                    p.resetTransform();
                    p.setRenderHint(QPainter::Antialiasing, false);
                    p.setClipRect(visRect);
                    p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
                    QPen gridPen(Qt::white, 0);
                    gridPen.setCosmetic(true);
                    p.setPen(gridPen);

                    if (m_owner->m_room.isometric) {
                        const double slope = stepY / stepX;
                        const int kSlashMin = int(std::floor((double(vy0 - ry0) + slope * double(vx0 - rx0)) / stepY - 0.5)) - 1;
                        const int kSlashMax = int(std::ceil((double(vy1 - ry0) + slope * double(vx1 - rx0)) / stepY - 0.5)) + 1;
                        for (int k = kSlashMin; k <= kSlashMax; ++k) {
                            const double yAtRx0 = double(ry0) + (double(k) + 0.5) * stepY;
                            const double y0 = yAtRx0 - slope * double(vx0 - rx0);
                            const double y1 = yAtRx0 - slope * double(vx1 - rx0);
                            p.drawLine(QPointF(vx0, y0), QPointF(vx1, y1));
                        }
                        const int kBackMin = int(std::floor((double(vy0 - ry0) - slope * double(vx1 - rx0)) / stepY - 0.5)) - 1;
                        const int kBackMax = int(std::ceil((double(vy1 - ry0) - slope * double(vx0 - rx0)) / stepY - 0.5)) + 1;
                        for (int k = kBackMin; k <= kBackMax; ++k) {
                            const double yAtRx0 = double(ry0) + (double(k) + 0.5) * stepY;
                            const double y0 = yAtRx0 + slope * double(vx0 - rx0);
                            const double y1 = yAtRx0 + slope * double(vx1 - rx0);
                            p.drawLine(QPointF(vx0, y0), QPointF(vx1, y1));
                        }
                    } else {
                        const int kyStart = qMax(0, int(std::floor(double(vy0 - ry0) / stepY)) - 1);
                        for (int ky = kyStart;; ++ky) {
                            const int sy = ry0 + qRound(double(ky) * stepY);
                            if (sy >= vy1) break;
                            if (sy >= vy0) {
                                p.drawLine(vx0, sy, vx1, sy);
                            }
                        }
                        const int kxStart = qMax(0, int(std::floor(double(vx0 - rx0) / stepX)) - 1);
                        for (int kx = kxStart;; ++kx) {
                            const int sx = rx0 + qRound(double(kx) * stepX);
                            if (sx >= vx1) break;
                            if (sx >= vx0) {
                                p.drawLine(sx, vy0, sx, vy1);
                            }
                        }
                    }
                    p.restore();
                }
            }
        }

        // 4.5. Placement ghost preview (objects tab / tiles tab)
        if (m_hoverInside && !m_panning && !m_spaceDown && !m_draggingInstances && !m_draggingTile &&
            m_scalingInstance < 0 && !m_scalingTile && !m_marqueeActive && !m_rightDeleting &&
            !m_hoverResizeHandle) {
            const int tabIdx = m_owner->activeTabIndex();
            const QPoint ghostPos = snapRoomPoint(m_hoverRoomPos, m_altDown);
            if (tabIdx == 0 && !m_owner->m_activeObjName.isEmpty() && m_owner->m_showObjects) {
                const SpriteResource* sp = resolveObjectSprite(m_owner->m_project, m_owner->m_activeObjName);
                p.save();
                p.setOpacity(0.5);
                if (sp && !sp->frames.isEmpty()) {
                    p.drawImage(ghostPos.x() - sp->originX, ghostPos.y() - sp->originY, sp->frames.first());
                } else if (m_owner->m_showNoSprite) {
                    p.drawPixmap(ghostPos.x(), ghostPos.y(), noSpritePm);
                }
                p.restore();
            } else if (tabIdx == 2 && !m_owner->m_activeTileset.isEmpty() &&
                       m_owner->m_selectedTileRect.isValid() && m_owner->m_showTiles && m_owner->m_project) {
                if (const BackgroundResource* bg = m_owner->m_project->backgrounds.findByName(m_owner->m_activeTileset);
                    bg && !bg->image.isNull()) {
                    const QImage slice = bg->image.copy(m_owner->m_selectedTileRect);
                    if (!slice.isNull()) {
                        p.save();
                        p.setOpacity(0.5);
                        p.drawImage(ghostPos.x(), ghostPos.y(), slice);
                        p.restore();
                    }
                }
            }
        }

        // 5. Views overlay (exact GMS 1.4 sub_7DFFBC: 3px solid black outer + 1px solid white inner)
        if (m_owner->m_showViews && m_owner->m_room.enableViews) {
            p.save();
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setBrush(Qt::NoBrush);
            QPen blackPen(Qt::black, 3);
            blackPen.setCosmetic(true);
            p.setPen(blackPen);
            for (int i = 0; i < 8; ++i) {
                const auto& v = m_owner->m_room.views[i];
                if (!v.visible) continue;
                p.drawRect(QRect(v.xView, v.yView, v.wView, v.hView));
            }
            QPen whitePen(Qt::white, 1);
            whitePen.setCosmetic(true);
            p.setPen(whitePen);
            for (int i = 0; i < 8; ++i) {
                const auto& v = m_owner->m_room.views[i];
                if (!v.visible) continue;
                p.drawRect(QRect(v.xView, v.yView, v.wView, v.hView));
            }
            p.restore();
        }

        // 7. Marquee multi-select box
        if (m_marqueeActive) {
            const QRectF mr = QRectF(m_marqueeStart, m_marqueeEnd).normalized();
            p.setPen(QPen(QColor(0, 160, 255), 1.0 / z, Qt::DashLine));
            p.setBrush(QColor(0, 160, 255, 40));
            p.drawRect(mr);
        }

        p.restore();

        // 6. Exact GMS 1.4 screen-space crisp 1px white selection box + 4 corner resize handles
        if (m_owner->activeTabIndex() != 2) {
            for (int idx : m_owner->m_selectedInstances) {
                if (idx < 0 || idx >= m_owner->m_room.instances.size()) continue;
                const auto& inst = m_owner->m_room.instances[idx];
                const bool showHandles = !inst.locked && m_owner->m_profile.hasRoomInstanceTransforms;
                drawGmsSelectionBox(p, instanceWorldCorners(inst), inst.locked, showHandles);
            }
        }
        if (m_owner->activeTabIndex() == 2 &&
            m_owner->m_selectedTile >= 0 && m_owner->m_selectedTile < m_owner->m_room.tiles.size()) {
            const auto& tile = m_owner->m_room.tiles[m_owner->m_selectedTile];
            if (tile.depth == m_owner->m_activeTileDepth) {
                const bool showHandles = !tile.locked && m_owner->m_profile.hasRoomInstanceTransforms;
                drawGmsSelectionBox(p, tileWorldCorners(tile), tile.locked, showHandles);
            }
        }
    }

    QPoint snapDragPoint(const QPointF& rp, bool ignoreSnap) const {
        if (ignoreSnap) {
            return QPoint(qRound(rp.x()), qRound(rp.y()));
        }
        if (m_owner->m_room.isometric) {
            return snapRoomPoint(rp, false);
        }
        const int hs = qMax(1, m_owner->m_room.hSnap);
        const int vs = qMax(1, m_owner->m_room.vSnap);
        return QPoint(qRound(rp.x() / double(hs)) * hs, qRound(rp.y() / double(vs)) * vs);
    }

    bool deleteUnderlyingInstancesAt(const QVector<QPoint>& points, const QSet<quint32>& excludeIds) {
        if (!m_owner->m_deleteUnderlyingObjCheck->isChecked() || points.isEmpty()) {
            return false;
        }
        bool removedAny = false;
        for (int i = m_owner->m_room.instances.size() - 1; i >= 0; --i) {
            const auto& inst = m_owner->m_room.instances[i];
            if (inst.locked || excludeIds.contains(inst.id)) continue;
            bool under = false;
            for (const QPoint& pt : points) {
                if (instanceUnderliesPoint(m_owner->m_project, inst, pt)) {
                    under = true;
                    break;
                }
            }
            if (under) {
                m_owner->m_room.instances.removeAt(i);
                removedAny = true;
            }
        }
        return removedAny;
    }

    bool deleteUnderlyingTilesAt(const QPoint& pt, quint32 excludeId) {
        if (!m_owner->m_deleteUnderlyingTileCheck->isChecked()) {
            return false;
        }
        bool removedAny = false;
        for (int i = m_owner->m_room.tiles.size() - 1; i >= 0; --i) {
            const auto& t = m_owner->m_room.tiles[i];
            if (t.locked || t.id == excludeId || t.depth != m_owner->m_activeTileDepth) continue;
            if (tileUnderliesPoint(t, pt)) {
                m_owner->m_room.tiles.removeAt(i);
                removedAny = true;
            }
        }
        return removedAny;
    }

    void placeInstanceAt(const QPoint& pos, bool deleteUnderlyingNow, bool skipIfSameAsLastPainted) {
        if (m_owner->m_activeObjName.isEmpty()) return;
        if (skipIfSameAsLastPainted && m_hasLastPaintedPos && pos == m_lastPaintedPos) {
            return;
        }
        if (deleteUnderlyingNow) {
            deleteUnderlyingInstancesAt({pos}, {});
        }
        RoomInstance inst;
        inst.objName = m_owner->m_activeObjName;
        inst.x = pos.x();
        inst.y = pos.y();
        inst.id = m_owner->allocateInstanceId();
        inst.name = m_owner->generateInstanceName();
        m_owner->m_room.instances.append(inst);
        m_owner->m_selectedInstances.clear();
        m_owner->m_primaryInstance = m_owner->m_room.instances.size() - 1;
        m_owner->m_selectedInstances.insert(m_owner->m_primaryInstance);
        m_hasLastPaintedPos = true;
        m_lastPaintedPos = pos;
        m_owner->setDirty(true);
        m_owner->refreshObjectTabInspector();
        m_owner->refreshCanvasAndMinimap();
    }

    void placeTileAt(const QPoint& pos, bool deleteUnderlyingNow, bool skipIfSameAsLastPainted) {
        if (m_owner->m_activeTileset.isEmpty() || !m_owner->m_selectedTileRect.isValid()) return;
        if (skipIfSameAsLastPainted && m_hasLastPaintedPos && pos == m_lastPaintedPos) {
            return;
        }
        if (deleteUnderlyingNow) {
            deleteUnderlyingTilesAt(pos, 0);
        }
        RoomTile tile;
        tile.bgName = m_owner->m_activeTileset;
        tile.x = pos.x();
        tile.y = pos.y();
        tile.xo = m_owner->m_selectedTileRect.x();
        tile.yo = m_owner->m_selectedTileRect.y();
        tile.w = m_owner->m_selectedTileRect.width();
        tile.h = m_owner->m_selectedTileRect.height();
        tile.depth = m_owner->m_activeTileDepth;
        tile.id = m_owner->allocateTileId();
        tile.name = m_owner->generateTileName();
        m_owner->m_room.tiles.append(tile);
        m_owner->m_selectedTile = m_owner->m_room.tiles.size() - 1;
        m_owner->m_tileXEdit->setText(QString::number(tile.x));
        m_owner->m_tileYEdit->setText(QString::number(tile.y));
        m_hasLastPaintedPos = true;
        m_lastPaintedPos = pos;
        m_owner->setDirty(true);
        m_owner->refreshCanvasAndMinimap();
    }

    void mousePressEvent(QMouseEvent* ev) override {
        setFocus();
        // Middle-mouse or Space+LMB panning
        if (ev->button() == Qt::MiddleButton || (ev->button() == Qt::LeftButton && m_spaceDown)) {
            m_panning = true;
            m_panLastGlobal = ev->globalPosition().toPoint();
            setCursor(Qt::ClosedHandCursor);
            return;
        }

        const QPointF rp = widgetToRoom(ev->position());
        const bool alt = (ev->modifiers() & Qt::AltModifier) != 0;
        const bool shift = (ev->modifiers() & Qt::ShiftModifier) != 0;
        const bool ctrl = (ev->modifiers() & Qt::ControlModifier) != 0;
        const bool onTilesTab = (m_owner->activeTabIndex() == 2);

        if (ev->button() == Qt::RightButton) {
            if (onTilesTab) {
                const int hit = hitTopTile(rp);
                if (ctrl || shift) {
                    if (hit >= 0) {
                        m_owner->pushUndoSnapshot();
                        if (shift) {
                            for (int i = m_owner->m_room.tiles.size() - 1; i >= 0; --i) {
                                const auto& t = m_owner->m_room.tiles[i];
                                if (!t.locked && t.depth == m_owner->m_activeTileDepth &&
                                    pointInHalfOpenRect(tileWorldRect(t), rp)) {
                                    m_owner->m_room.tiles.removeAt(i);
                                }
                            }
                        } else if (!m_owner->m_room.tiles[hit].locked) {
                            m_owner->m_room.tiles.removeAt(hit);
                        }
                        m_owner->m_selectedTile = -1;
                        m_owner->setDirty(true);
                        m_owner->refreshCanvasAndMinimap();
                    }
                    m_rightDeleting = shift;
                } else {
                    m_owner->showTileContextMenu(ev->globalPosition().toPoint(),
                                                 QPoint(qFloor(rp.x()), qFloor(rp.y())), hit);
                }
            } else {
                const int hit = hitTopInstance(rp);
                if (ctrl || shift) {
                    if (hit >= 0) {
                        m_owner->pushUndoSnapshot();
                        if (shift) {
                            for (int i = m_owner->m_room.instances.size() - 1; i >= 0; --i) {
                                if (!m_owner->m_room.instances[i].locked &&
                                    hitTestInstance(m_owner->m_project, m_owner->m_room.instances[i], rp)) {
                                    m_owner->m_room.instances.removeAt(i);
                                }
                            }
                        } else if (!m_owner->m_room.instances[hit].locked) {
                            m_owner->m_room.instances.removeAt(hit);
                        }
                        m_owner->m_selectedInstances.clear();
                        m_owner->m_primaryInstance = -1;
                        m_owner->setDirty(true);
                        m_owner->refreshObjectTabInspector();
                        m_owner->refreshCanvasAndMinimap();
                    }
                    m_rightDeleting = shift;
                } else {
                    m_owner->showInstanceContextMenu(ev->globalPosition().toPoint(), snapRoomPoint(rp, alt), hit);
                }
            }
            return;
        }

        if (ev->button() != Qt::LeftButton) return;

        if (onTilesTab) {
            int tileCorner = -1;
            if (!ctrl && !shift && hitSelectedTileCorner(ev->position(), tileCorner)) {
                auto& tile = m_owner->m_room.tiles[m_owner->m_selectedTile];
                m_owner->pushUndoSnapshot();
                m_scalingTile = true;
                m_scaleCorner = tileCorner;
                const auto corners = tileWorldCorners(tile);
                m_scaleAnchorWorld = corners[3 - tileCorner];
                m_scaleOrigW = qMax(1, tile.w);
                m_scaleOrigH = qMax(1, tile.h);
                m_scaleOrigSX = tile.scaleX;
                m_scaleOrigSY = tile.scaleY;
                return;
            }
            const int hit = hitTopTile(rp);
            if (!ctrl && !shift && (m_owner->m_activeTileset.isEmpty() || hit >= 0)) {
                m_owner->m_selectedTile = hit;
                if (hit >= 0 && !m_owner->m_room.tiles[hit].locked) {
                    m_owner->pushUndoSnapshot();
                    m_draggingTile = true;
                    m_placedNewOnPress = false;
                    m_dragMoved = false;
                    m_dragStartRoom = rp;
                    m_tileOrigPos = QPoint(m_owner->m_room.tiles[hit].x, m_owner->m_room.tiles[hit].y);
                }
                if (hit >= 0) {
                    m_owner->m_tileXEdit->setText(QString::number(m_owner->m_room.tiles[hit].x));
                    m_owner->m_tileYEdit->setText(QString::number(m_owner->m_room.tiles[hit].y));
                }
                update();
            } else if (!m_owner->m_activeTileset.isEmpty()) {
                m_owner->pushUndoSnapshot();
                const QPoint pos = snapRoomPoint(rp, alt);
                placeTileAt(pos, /*deleteUnderlyingNow=*/shift, /*skipIfSameAsLastPainted=*/false);
                m_paintingTiles = shift;
                if (!shift && m_owner->m_selectedTile >= 0 &&
                    m_owner->m_selectedTile < m_owner->m_room.tiles.size()) {
                    m_draggingTile = true;
                    m_placedNewOnPress = true;
                    m_dragMoved = false;
                    m_dragStartRoom = rp;
                    m_tileOrigPos = pos;
                }
            }
            return;
        }

        // Objects mode: check 4 corner scaling handles on selected instance FIRST!
        int scaleInstIdx = -1;
        int scaleCorner = -1;
        if (!ctrl && hitSelectedInstanceCorner(ev->position(), scaleInstIdx, scaleCorner)) {
            const auto& inst = m_owner->m_room.instances[scaleInstIdx];
            const SpriteGeom g = instanceSpriteGeom(inst);
            const auto corners = instanceWorldCorners(inst);
            m_owner->pushUndoSnapshot();
            m_owner->m_primaryInstance = scaleInstIdx;
            m_scalingInstance = scaleInstIdx;
            m_scaleCorner = scaleCorner;
            m_scaleAnchorWorld = corners[3 - scaleCorner];
            m_scaleOrigW = g.w;
            m_scaleOrigH = g.h;
            m_scaleOrigOx = g.ox;
            m_scaleOrigOy = g.oy;
            m_scaleOrigRot = inst.rotation;
            m_scaleOrigSX = inst.scaleX;
            m_scaleOrigSY = inst.scaleY;
            setCursor(cursorForCorner(scaleCorner, inst.rotation));
            return;
        }

        // Objects mode
        if (shift && !ctrl) {
            // Marquee multi-select
            m_marqueeActive = true;
            m_marqueeStart = rp;
            m_marqueeEnd = rp;
            update();
            return;
        }

        const int hit = hitTopInstance(rp);
        if (!ctrl && (hit >= 0 || m_owner->m_activeObjName.isEmpty())) {
            if (hit >= 0) {
                if (!m_owner->m_selectedInstances.contains(hit)) {
                    m_owner->m_selectedInstances.clear();
                    m_owner->m_selectedInstances.insert(hit);
                }
                m_owner->m_primaryInstance = hit;
                m_owner->refreshObjectTabInspector();

                if (!m_owner->m_room.instances[hit].locked) {
                    m_owner->pushUndoSnapshot();
                    m_draggingInstances = true;
                    m_placedNewOnPress = false;
                    m_dragMoved = false;
                    m_dragStartRoom = rp;
                    m_dragOrigPositions.clear();
                    for (int idx : m_owner->m_selectedInstances) {
                        if (idx >= 0 && idx < m_owner->m_room.instances.size() && !m_owner->m_room.instances[idx].locked) {
                            m_dragOrigPositions.insert(idx, QPoint(m_owner->m_room.instances[idx].x,
                                                                   m_owner->m_room.instances[idx].y));
                        }
                    }
                }
            } else {
                m_owner->m_selectedInstances.clear();
                m_owner->m_primaryInstance = -1;
                m_owner->refreshObjectTabInspector();
            }
            update();
            return;
        }

        // Add new instance (either empty spot with active object, or Ctrl+LMB on top)
        // Exact GMS 1.4: Shift+Ctrl paints continuously (deleting underlying immediately);
        // single placement allows immediate drag before release and deletes underlying on release.
        if (!m_owner->m_activeObjName.isEmpty()) {
            m_owner->pushUndoSnapshot();
            const QPoint pos = snapRoomPoint(rp, alt);
            const bool multiPaint = (ctrl && shift);
            placeInstanceAt(pos, /*deleteUnderlyingNow=*/multiPaint, /*skipIfSameAsLastPainted=*/false);
            m_paintingObjects = multiPaint;
            if (!multiPaint && m_owner->m_primaryInstance >= 0 &&
                m_owner->m_primaryInstance < m_owner->m_room.instances.size()) {
                m_draggingInstances = true;
                m_placedNewOnPress = true;
                m_dragMoved = false;
                m_dragStartRoom = rp;
                m_dragOrigPositions.clear();
                m_dragOrigPositions.insert(m_owner->m_primaryInstance, pos);
            }
        }
    }

    void mouseMoveEvent(QMouseEvent* ev) override {
        if (m_panning) {
            const QPoint gp = ev->globalPosition().toPoint();
            const QPoint delta = gp - m_panLastGlobal;
            m_panLastGlobal = gp;
            m_owner->m_pan += QPointF(delta.x(), delta.y());
            m_owner->m_panInitialized = true;
            m_owner->syncCanvasScrollBars();
            m_owner->refreshCanvasAndMinimap();
            return;
        }

        const QPointF rp = widgetToRoom(ev->position());
        const bool alt = (ev->modifiers() & Qt::AltModifier) != 0;
        const bool shift = (ev->modifiers() & Qt::ShiftModifier) != 0;
        const bool onTilesTab = (m_owner->activeTabIndex() == 2);
        const QPoint prevGhostPos = snapRoomPoint(m_hoverRoomPos, m_altDown);
        const bool wasHovering = m_hoverInside;
        m_hoverInside = true;
        m_hoverRoomPos = rp;
        m_altDown = alt;

        auto snapNearest = [&](const QPointF& pt) -> QPointF {
            if (alt) return pt;
            const int hs = qMax(1, m_owner->m_room.hSnap);
            const int vs = qMax(1, m_owner->m_room.vSnap);
            return QPointF(qRound(pt.x() / hs) * hs, qRound(pt.y() / vs) * vs);
        };

        if (m_scalingInstance >= 0 && m_scalingInstance < m_owner->m_room.instances.size()) {
            auto& inst = m_owner->m_room.instances[m_scalingInstance];
            const QPointF target = snapNearest(rp);
            const QPointF deltaWorld = target - m_scaleAnchorWorld;

            // Rotate world delta into instance's unrotated local axes
            const double rad = qDegreesToRadians(m_scaleOrigRot);
            const double cs = std::cos(rad);
            const double sn = std::sin(rad);
            const double localDx = deltaWorld.x() * cs - deltaWorld.y() * sn;
            const double localDy = deltaWorld.x() * sn + deltaWorld.y() * cs;

            const double dxSign = (m_scaleCorner == 1 || m_scaleCorner == 3) ? 1.0 : -1.0;
            const double dySign = (m_scaleCorner == 2 || m_scaleCorner == 3) ? 1.0 : -1.0;

            double newSX = localDx / (dxSign * m_scaleOrigW);
            double newSY = localDy / (dySign * m_scaleOrigH);
            if (qAbs(newSX) < 0.05) newSX = (newSX < 0.0 ? -0.05 : 0.05);
            if (qAbs(newSY) < 0.05) newSY = (newSY < 0.0 ? -0.05 : 0.05);

            if (shift && qAbs(m_scaleOrigSX) > 1e-4) {
                const double ratio = qAbs(m_scaleOrigSY / m_scaleOrigSX);
                newSY = (newSY < 0.0 ? -1.0 : 1.0) * qAbs(newSX) * ratio;
            }

            newSX = std::round(newSX * 100.0) / 100.0;
            newSY = std::round(newSY * 100.0) / 100.0;

            const int oppCorner = 3 - m_scaleCorner;
            const double oppX = (oppCorner == 1 || oppCorner == 3) ? double(m_scaleOrigW) : 0.0;
            const double oppY = (oppCorner == 2 || oppCorner == 3) ? double(m_scaleOrigH) : 0.0;
            const double lx = (oppX - m_scaleOrigOx) * newSX;
            const double ly = (oppY - m_scaleOrigOy) * newSY;
            // Inverse rotate (-rot) back to world
            const double wx = lx * cs + ly * sn;
            const double wy = -lx * sn + ly * cs;

            inst.scaleX = newSX;
            inst.scaleY = newSY;
            inst.x = qRound(m_scaleAnchorWorld.x() - wx);
            inst.y = qRound(m_scaleAnchorWorld.y() - wy);

            m_owner->setDirty(true);
            m_owner->refreshObjectTabInspector();
            m_owner->refreshCanvasAndMinimap();
            return;
        }

        if (m_scalingTile && m_owner->m_selectedTile >= 0 && m_owner->m_selectedTile < m_owner->m_room.tiles.size()) {
            auto& tile = m_owner->m_room.tiles[m_owner->m_selectedTile];
            const QPointF target = snapNearest(rp);
            const QPointF delta = target - m_scaleAnchorWorld;
            const double dxSign = (m_scaleCorner == 1 || m_scaleCorner == 3) ? 1.0 : -1.0;
            const double dySign = (m_scaleCorner == 2 || m_scaleCorner == 3) ? 1.0 : -1.0;
            double newSX = delta.x() / (dxSign * m_scaleOrigW);
            double newSY = delta.y() / (dySign * m_scaleOrigH);
            if (qAbs(newSX) < 0.05) newSX = (newSX < 0.0 ? -0.05 : 0.05);
            if (qAbs(newSY) < 0.05) newSY = (newSY < 0.0 ? -0.05 : 0.05);
            newSX = std::round(newSX * 100.0) / 100.0;
            newSY = std::round(newSY * 100.0) / 100.0;

            const int oppCorner = 3 - m_scaleCorner;
            const double oppX = (oppCorner == 1 || oppCorner == 3) ? double(m_scaleOrigW) * newSX : 0.0;
            const double oppY = (oppCorner == 2 || oppCorner == 3) ? double(m_scaleOrigH) * newSY : 0.0;
            tile.scaleX = newSX;
            tile.scaleY = newSY;
            tile.x = qRound(m_scaleAnchorWorld.x() - oppX);
            tile.y = qRound(m_scaleAnchorWorld.y() - oppY);
            m_owner->m_tileXEdit->setText(QString::number(tile.x));
            m_owner->m_tileYEdit->setText(QString::number(tile.y));
            m_owner->setDirty(true);
            m_owner->refreshCanvasAndMinimap();
            return;
        }

        if (m_marqueeActive) {
            m_marqueeEnd = rp;
            update();
        } else if (m_draggingInstances && !m_dragOrigPositions.isEmpty()) {
            const QPointF rawDelta = rp - m_dragStartRoom;
            bool anyChanged = false;
            for (auto it = m_dragOrigPositions.constBegin(); it != m_dragOrigPositions.constEnd(); ++it) {
                const int idx = it.key();
                if (idx >= 0 && idx < m_owner->m_room.instances.size()) {
                    const QPoint target = (m_placedNewOnPress && m_dragOrigPositions.size() == 1)
                                              ? snapRoomPoint(rp, alt)
                                              : snapDragPoint(QPointF(it.value()) + rawDelta, alt);
                    auto& inst = m_owner->m_room.instances[idx];
                    if (inst.x != target.x() || inst.y != target.y()) {
                        inst.x = target.x();
                        inst.y = target.y();
                        anyChanged = true;
                        m_dragMoved = true;
                    }
                }
            }
            if (anyChanged) {
                m_owner->setDirty(true);
                m_owner->refreshObjectTabInspector();
                m_owner->refreshCanvasAndMinimap();
            }
        } else if (m_draggingTile && m_owner->m_selectedTile >= 0 &&
                   m_owner->m_selectedTile < m_owner->m_room.tiles.size()) {
            const QPoint target = m_placedNewOnPress
                                      ? snapRoomPoint(rp, alt)
                                      : snapDragPoint(QPointF(m_tileOrigPos) + (rp - m_dragStartRoom), alt);
            auto& t = m_owner->m_room.tiles[m_owner->m_selectedTile];
            if (t.x != target.x() || t.y != target.y()) {
                t.x = target.x();
                t.y = target.y();
                m_dragMoved = true;
                m_owner->m_tileXEdit->setText(QString::number(t.x));
                m_owner->m_tileYEdit->setText(QString::number(t.y));
                m_owner->setDirty(true);
                m_owner->refreshCanvasAndMinimap();
            }
        } else if (m_paintingObjects && (ev->buttons() & Qt::LeftButton)) {
            placeInstanceAt(snapRoomPoint(rp, alt), /*deleteUnderlyingNow=*/true, /*skipIfSameAsLastPainted=*/true);
        } else if (m_paintingTiles && (ev->buttons() & Qt::LeftButton)) {
            placeTileAt(snapRoomPoint(rp, alt), /*deleteUnderlyingNow=*/true, /*skipIfSameAsLastPainted=*/true);
        } else if (m_rightDeleting && (ev->buttons() & Qt::RightButton)) {
            if (onTilesTab) {
                bool removedAny = false;
                for (int i = m_owner->m_room.tiles.size() - 1; i >= 0; --i) {
                    const auto& t = m_owner->m_room.tiles[i];
                    if (!t.locked && t.depth == m_owner->m_activeTileDepth &&
                        pointInHalfOpenRect(tileWorldRect(t), rp)) {
                        m_owner->m_room.tiles.removeAt(i);
                        removedAny = true;
                    }
                }
                if (removedAny) {
                    m_owner->m_selectedTile = -1;
                    m_owner->setDirty(true);
                }
            } else {
                for (int i = m_owner->m_room.instances.size() - 1; i >= 0; --i) {
                    if (!m_owner->m_room.instances[i].locked &&
                        hitTestInstance(m_owner->m_project, m_owner->m_room.instances[i], rp)) {
                        m_owner->m_room.instances.removeAt(i);
                        m_owner->setDirty(true);
                    }
                }
            }
            m_owner->refreshCanvasAndMinimap();
        }

        // Update hover resize cursor when pointing at a selected corner handle
        const bool prevResizeHover = m_hoverResizeHandle;
        m_hoverResizeHandle = false;
        if (!m_draggingInstances && !m_draggingTile && !m_marqueeActive && !m_spaceDown) {
            int hInst = -1;
            int hCorner = -1;
            if (!onTilesTab && hitSelectedInstanceCorner(ev->position(), hInst, hCorner)) {
                m_hoverResizeHandle = true;
                setCursor(cursorForCorner(hCorner, m_owner->m_room.instances[hInst].rotation));
            } else if (onTilesTab && hitSelectedTileCorner(ev->position(), hCorner)) {
                m_hoverResizeHandle = true;
                setCursor(cursorForCorner(hCorner, 0.0));
            } else {
                unsetCursor();
            }
        }

        const QPoint curGhostPos = snapRoomPoint(rp, alt);
        if (!wasHovering || curGhostPos != prevGhostPos || m_hoverResizeHandle != prevResizeHover) {
            const int tabIdx = m_owner->activeTabIndex();
            if ((tabIdx == 0 && !m_owner->m_activeObjName.isEmpty()) ||
                (tabIdx == 2 && !m_owner->m_activeTileset.isEmpty())) {
                update();
            }
        }

        // Update status bar & creation code tooltip
        QString hoverDesc;
        QString idDesc;
        if (onTilesTab) {
            const int hit = hitTopTile(rp);
            if (hit >= 0) {
                const auto& t = m_owner->m_room.tiles[hit];
                hoverDesc = QStringLiteral("tile: %1 (d:%2)").arg(t.bgName).arg(t.depth);
                idDesc = QStringLiteral("id: %1").arg(t.name.isEmpty() ? QString::number(t.id) : t.name);
            }
        } else {
            const int hit = hitTopInstance(rp);
            if (hit >= 0) {
                const auto& inst = m_owner->m_room.instances[hit];
                hoverDesc = QStringLiteral("object: %1").arg(inst.objName);
                idDesc = QStringLiteral("id: %1").arg(inst.name.isEmpty() ? QString::number(inst.id) : inst.name);
                if (m_owner->m_showCreationTooltip && !inst.creationCode.trimmed().isEmpty()) {
                    QToolTip::showText(ev->globalPosition().toPoint(),
                                       QStringLiteral("%1 (%2)\n---\n%3")
                                           .arg(inst.objName, inst.name, inst.creationCode.left(300)),
                                       this);
                } else {
                    QToolTip::hideText();
                }
            } else {
                QToolTip::hideText();
            }
        }
        m_owner->updateStatusBar(qRound(rp.x()), qRound(rp.y()), hoverDesc, idDesc);
    }

    void mouseReleaseEvent(QMouseEvent*) override {
        if (m_panning) {
            m_panning = false;
            unsetCursor();
        }
        if (m_marqueeActive) {
            m_marqueeActive = false;
            const QRectF mr = QRectF(m_marqueeStart, m_marqueeEnd).normalized();
            m_owner->m_selectedInstances.clear();
            m_owner->m_primaryInstance = -1;
            for (int i = 0; i < m_owner->m_room.instances.size(); ++i) {
                if (instanceWorldRect(m_owner->m_project, m_owner->m_room.instances[i]).intersects(mr)) {
                    m_owner->m_selectedInstances.insert(i);
                    m_owner->m_primaryInstance = i;
                }
            }
            m_owner->refreshObjectTabInspector();
            update();
        }
        // Exact GMS 1.4 ObjMouseUp / TileMouseUp: delete underlying unlocked instances/tiles at drop position
        if (m_draggingInstances && (m_placedNewOnPress || m_dragMoved) &&
            m_owner->m_deleteUnderlyingObjCheck->isChecked() && !m_dragOrigPositions.isEmpty()) {
            QSet<quint32> draggedIds;
            QVector<QPoint> dropPoints;
            const quint32 primaryId = (m_owner->m_primaryInstance >= 0 &&
                                       m_owner->m_primaryInstance < m_owner->m_room.instances.size())
                                          ? m_owner->m_room.instances[m_owner->m_primaryInstance].id
                                          : 0;
            for (auto it = m_dragOrigPositions.constBegin(); it != m_dragOrigPositions.constEnd(); ++it) {
                const int idx = it.key();
                if (idx >= 0 && idx < m_owner->m_room.instances.size()) {
                    const auto& inst = m_owner->m_room.instances[idx];
                    draggedIds.insert(inst.id);
                    dropPoints.append(QPoint(inst.x, inst.y));
                }
            }
            if (deleteUnderlyingInstancesAt(dropPoints, draggedIds)) {
                m_owner->m_selectedInstances.clear();
                m_owner->m_primaryInstance = -1;
                for (int i = 0; i < m_owner->m_room.instances.size(); ++i) {
                    const quint32 id = m_owner->m_room.instances[i].id;
                    if (draggedIds.contains(id)) {
                        m_owner->m_selectedInstances.insert(i);
                        if (id == primaryId || m_owner->m_primaryInstance < 0) {
                            m_owner->m_primaryInstance = i;
                        }
                    }
                }
                m_owner->setDirty(true);
                m_owner->refreshObjectTabInspector();
                m_owner->refreshCanvasAndMinimap();
            }
        }
        if (m_draggingTile && (m_placedNewOnPress || m_dragMoved) &&
            m_owner->m_deleteUnderlyingTileCheck->isChecked() &&
            m_owner->m_selectedTile >= 0 && m_owner->m_selectedTile < m_owner->m_room.tiles.size()) {
            const auto& tile = m_owner->m_room.tiles[m_owner->m_selectedTile];
            const quint32 draggedTileId = tile.id;
            const QPoint dropPt(tile.x, tile.y);
            if (deleteUnderlyingTilesAt(dropPt, draggedTileId)) {
                m_owner->m_selectedTile = -1;
                for (int i = 0; i < m_owner->m_room.tiles.size(); ++i) {
                    if (m_owner->m_room.tiles[i].id == draggedTileId) {
                        m_owner->m_selectedTile = i;
                        break;
                    }
                }
                m_owner->setDirty(true);
                m_owner->refreshCanvasAndMinimap();
            }
        }

        m_scalingInstance = -1;
        m_scalingTile = false;
        m_draggingInstances = false;
        m_draggingTile = false;
        m_placedNewOnPress = false;
        m_dragMoved = false;
        m_paintingObjects = false;
        m_paintingTiles = false;
        m_hasLastPaintedPos = false;
        m_rightDeleting = false;
        update();
    }

    void leaveEvent(QEvent* ev) override {
        if (m_hoverInside) {
            m_hoverInside = false;
            m_hoverResizeHandle = false;
            update();
        }
        QWidget::leaveEvent(ev);
    }

    void wheelEvent(QWheelEvent* ev) override {
        const int dy = ev->angleDelta().y();
        if (dy == 0) {
            ev->ignore();
            return;
        }
        const QPointF cursor = ev->position();
        const QPointF roomPt = widgetToRoom(cursor);
        const double cur = m_owner->m_zoom;
        int curIdx = 5;
        double bestDiff = 999.0;
        constexpr int nSteps = int(sizeof(kZoomSteps) / sizeof(kZoomSteps[0]));
        for (int i = 0; i < nSteps; ++i) {
            const double d = qAbs(kZoomSteps[i] - cur);
            if (d < bestDiff) {
                bestDiff = d;
                curIdx = i;
            }
        }
        const int nextIdx = qBound(0, curIdx + (dy > 0 ? 1 : -1), nSteps - 1);
        m_owner->setZoomAround(kZoomSteps[nextIdx], cursor, roomPt);
        m_hoverRoomPos = widgetToRoom(cursor);
        ev->accept();
    }

    void keyPressEvent(QKeyEvent* ev) override {
        if (ev->key() == Qt::Key_Alt && !ev->isAutoRepeat()) {
            m_altDown = true;
            if (m_hoverInside) update();
        }
        if (ev->key() == Qt::Key_Space && !ev->isAutoRepeat()) {
            m_spaceDown = true;
            setCursor(Qt::OpenHandCursor);
            if (m_hoverInside) update();
            ev->accept();
            return;
        }
        if (ev->key() == Qt::Key_Delete) {
            m_owner->deleteSelectedEntities();
            ev->accept();
            return;
        }
        QWidget::keyPressEvent(ev);
    }

    void keyReleaseEvent(QKeyEvent* ev) override {
        if (ev->key() == Qt::Key_Alt && !ev->isAutoRepeat()) {
            m_altDown = false;
            if (m_hoverInside) update();
        }
        if (ev->key() == Qt::Key_Space && !ev->isAutoRepeat()) {
            m_spaceDown = false;
            if (!m_panning) unsetCursor();
            if (m_hoverInside) update();
            ev->accept();
            return;
        }
        QWidget::keyReleaseEvent(ev);
    }

private:
    RoomEditorForm* m_owner = nullptr;
    bool m_hoverInside = false;
    QPointF m_hoverRoomPos;
    bool m_altDown = false;
    bool m_hoverResizeHandle = false;
    bool m_spaceDown = false;
    bool m_panning = false;
    QPoint m_panLastGlobal;
    bool m_marqueeActive = false;
    QPointF m_marqueeStart;
    QPointF m_marqueeEnd;
    bool m_draggingInstances = false;
    bool m_draggingTile = false;
    bool m_placedNewOnPress = false;
    bool m_dragMoved = false;
    QPointF m_dragStartRoom;
    QHash<int, QPoint> m_dragOrigPositions;
    QPoint m_tileOrigPos;
    bool m_paintingObjects = false;
    bool m_paintingTiles = false;
    bool m_hasLastPaintedPos = false;
    QPoint m_lastPaintedPos;
    bool m_rightDeleting = false;

    // 4-corner live scaling state
    int m_scalingInstance = -1;
    bool m_scalingTile = false;
    int m_scaleCorner = -1;
    QPointF m_scaleAnchorWorld;
    int m_scaleOrigW = 16;
    int m_scaleOrigH = 16;
    int m_scaleOrigOx = 0;
    int m_scaleOrigOy = 0;
    double m_scaleOrigRot = 0.0;
    double m_scaleOrigSX = 1.0;
    double m_scaleOrigSY = 1.0;
};

// ============================================================================
// RoomEditorForm Implementation
// ============================================================================
RoomEditorForm::RoomEditorForm(const QString& resourceKey,
                               const RoomResource& initialRoom,
                               const Project* project,
                               const AppSettings& settings,
                               QWidget* parent)
    : ResourceEditorWindow(resourceKey, parent),
      m_project(project),
      m_settings(settings),
      m_profile(DialectFeatureProfile::forDialect(project ? project->dialect : ProjectDialect::GMS14)),
      m_originalName(initialRoom.name),
      m_room(initialRoom) {
    setWindowTitle(tr("Room Properties: %1").arg(m_room.name));
    resize(972, m_profile.hasPhysics ? 561 : 534);

    // Initialize ID counters above existing max
    m_nextInstId = project ? qMax(100001u, project->lastInstanceId + 1) : 100001u;
    for (const auto& inst : m_room.instances) {
        if (inst.id >= m_nextInstId) m_nextInstId = inst.id + 1;
    }
    m_nextTileId = project ? qMax(10000001u, project->lastTileId + 1) : 10000001u;
    for (const auto& t : m_room.tiles) {
        if (t.id >= m_nextTileId) m_nextTileId = t.id + 1;
    }

    // Restore makerSettings visibility flags if present
    if (m_room.makerSettings.isSet) {
        m_showGrid = m_room.makerSettings.showGrid;
        m_showObjects = m_room.makerSettings.showObjects;
        m_showTiles = m_room.makerSettings.showTiles;
        m_showBackgrounds = m_room.makerSettings.showBackgrounds;
        m_showForegrounds = m_room.makerSettings.showForegrounds;
        m_showViews = m_room.makerSettings.showViews;
    }

    auto* rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    buildToolbar();
    rootLay->addWidget(m_toolBar, 0);

    auto* mainSplit = new QSplitter(Qt::Horizontal, this);
    mainSplit->setChildrenCollapsible(false);
    mainSplit->setHandleWidth(4);

    auto* leftHost = new QWidget(mainSplit);
    leftHost->setMinimumWidth(85);
    buildLeftPanel(leftHost);

    auto* rightHost = new QWidget(mainSplit);
    rightHost->setMinimumWidth(100);
    buildRightPanel(rightHost);

    mainSplit->addWidget(leftHost);
    mainSplit->addWidget(rightHost);
    mainSplit->setSizes({258, 714});
    mainSplit->setStretchFactor(0, 0);
    mainSplit->setStretchFactor(1, 1);
    rootLay->addWidget(mainSplit, 1);

    // Keyboard shortcuts matching TRoomForm SpecialKeys (bound dynamically to KeyBindings "RoomForm")
    auto bindKey = [&](const char* entryName, const QKeySequence& fallback, const std::function<void()>& fn) {
        auto* sc = new QShortcut(fallback, this);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, fn);
        if (entryName && entryName[0] != '\0') {
            KeyBindingsRuntime::instance().bindShortcut(
                QStringLiteral("RoomForm"), QLatin1String(entryName), sc, fallback);
        }
    };
    bindKey("key_undo", QKeySequence::Undo, [this]() { performUndo(); });
    bindKey("CopySelection2", QKeySequence::Copy, [this]() { copySelectedInstances(); });
    bindKey("PasteSelection2", QKeySequence::Paste, [this]() { pasteClipboardInstances(QPoint(m_room.hSnap, m_room.vSnap)); });
    auto toggleGrid = [this]() {
        m_showGrid = !m_showGrid;
        if (m_actGrid) m_actGrid->setChecked(m_showGrid);
        refreshCanvasAndMinimap();
    };
    bindKey("ToggleGrid1", QKeySequence(Qt::CTRL | Qt::Key_G), toggleGrid);
    bindKey("SelectAllInstances1", QKeySequence(Qt::CTRL | Qt::Key_A), [this]() {
        m_selectedInstances.clear();
        for (int i = 0; i < m_room.instances.size(); ++i) m_selectedInstances.insert(i);
        m_primaryInstance = m_room.instances.isEmpty() ? -1 : m_room.instances.size() - 1;
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    });
    auto toggleHighlightCreationCode = [this]() {
        m_highlightCreationCode = !m_highlightCreationCode;
        if (m_actHighlightCreationCode) {
            QSignalBlocker blk(m_actHighlightCreationCode);
            m_actHighlightCreationCode->setChecked(m_highlightCreationCode);
        }
        refreshCanvasAndMinimap();
    };
    bindKey("HighlightObjectswithCreationCode1", QKeySequence(Qt::Key_C), toggleHighlightCreationCode);
    bindKey("ResetZoom1", QKeySequence(Qt::CTRL | Qt::Key_0), [this]() {
        m_zoom = 1.0;
        centerRoomInViewport();
    });
    bindKey("ZoomOut1", QKeySequence(Qt::CTRL | Qt::Key_Minus), [this]() { setZoom(m_zoom / 1.5); });
    bindKey("ZoomIn1", QKeySequence(Qt::CTRL | Qt::Key_Equal), [this]() { setZoom(m_zoom * 1.5); });

    // Transform SpecialKeys (Flip / Scale / Rotate selected instances or tile)
    auto flipSelected = [this](bool horiz) {
        bool changed = false;
        if (!m_selectedInstances.isEmpty()) {
            pushUndoSnapshot();
            for (int idx : m_selectedInstances) {
                if (idx >= 0 && idx < m_room.instances.size() && !m_room.instances[idx].locked) {
                    if (horiz) m_room.instances[idx].scaleX = -m_room.instances[idx].scaleX;
                    else       m_room.instances[idx].scaleY = -m_room.instances[idx].scaleY;
                    changed = true;
                }
            }
        } else if (m_selectedTile >= 0 && m_selectedTile < m_room.tiles.size() && !m_room.tiles[m_selectedTile].locked) {
            pushUndoSnapshot();
            if (horiz) m_room.tiles[m_selectedTile].scaleX = -m_room.tiles[m_selectedTile].scaleX;
            else       m_room.tiles[m_selectedTile].scaleY = -m_room.tiles[m_selectedTile].scaleY;
            changed = true;
        }
        if (changed) {
            setDirty(true);
            refreshObjectTabInspector();
            refreshCanvasAndMinimap();
        }
    };
    auto scaleSelected = [this](double factor) {
        bool changed = false;
        if (!m_selectedInstances.isEmpty()) {
            pushUndoSnapshot();
            for (int idx : m_selectedInstances) {
                if (idx >= 0 && idx < m_room.instances.size() && !m_room.instances[idx].locked) {
                    m_room.instances[idx].scaleX *= factor;
                    m_room.instances[idx].scaleY *= factor;
                    changed = true;
                }
            }
        } else if (m_selectedTile >= 0 && m_selectedTile < m_room.tiles.size() && !m_room.tiles[m_selectedTile].locked) {
            pushUndoSnapshot();
            m_room.tiles[m_selectedTile].scaleX *= factor;
            m_room.tiles[m_selectedTile].scaleY *= factor;
            changed = true;
        }
        if (changed) {
            setDirty(true);
            refreshObjectTabInspector();
            refreshCanvasAndMinimap();
        }
    };
    auto rotateSelected = [this](double deltaDeg) {
        if (m_selectedInstances.isEmpty()) return;
        bool changed = false;
        pushUndoSnapshot();
        for (int idx : m_selectedInstances) {
            if (idx >= 0 && idx < m_room.instances.size() && !m_room.instances[idx].locked) {
                double r = std::fmod(m_room.instances[idx].rotation + deltaDeg, 360.0);
                if (r < 0.0) r += 360.0;
                m_room.instances[idx].rotation = r;
                changed = true;
            }
        }
        if (changed) {
            setDirty(true);
            refreshObjectTabInspector();
            refreshCanvasAndMinimap();
        }
    };
    bindKey("FlipTileorInstanceonYAxis1", QKeySequence(Qt::Key_F), [flipSelected]() { flipSelected(false); });
    bindKey("FlipTileorInstanceonXAxis1", QKeySequence(Qt::Key_M), [flipSelected]() { flipSelected(true); });
    bindKey("ScaleTileorInstanceUp1", QKeySequence(Qt::Key_Minus), [scaleSelected]() { scaleSelected(1.1); });
    bindKey("ScaleTileorInstanceDown1", QKeySequence(Qt::Key_Plus), [scaleSelected]() { scaleSelected(1.0 / 1.1); });
    bindKey("RotateInstanceClockwise1", QKeySequence(Qt::Key_Slash), [rotateSelected]() { rotateSelected(-1.0); });
    bindKey("RotateInstanceCounterClockwise1", QKeySequence(Qt::Key_Asterisk), [rotateSelected]() { rotateSelected(1.0); });
    bindKey("RotateInstanceClockwiseby51", QKeySequence(Qt::Key_8), [rotateSelected]() { rotateSelected(-5.0); });
    bindKey("RotateInstanceCounterClockwiseby51", QKeySequence(Qt::Key_9), [rotateSelected]() { rotateSelected(5.0); });
    bindKey("RotateInstanceClockwiseby101", QKeySequence(Qt::Key_5), [rotateSelected]() { rotateSelected(-10.0); });
    bindKey("RotateInstanceCounterClockwiseby101", QKeySequence(Qt::Key_6), [rotateSelected]() { rotateSelected(10.0); });

    // ObjectPopup & TilePopup keyboard shortcuts (e.g. default ObjectDelete1 = Alt+D, plus any user-bound shortcuts)
    bindKey("ObjectDelete1", QKeySequence(Qt::ALT | Qt::Key_D), [this]() {
        if (!m_selectedInstances.isEmpty()) deleteSelectedEntities();
    });
    bindKey("EditObject1", QKeySequence(), [this]() {
        if (m_primaryInstance >= 0 && m_primaryInstance < m_room.instances.size()) {
            emit openResourceRequested(ResourceCategory::Objects, m_room.instances[m_primaryInstance].objName);
        }
    });
    bindKey("ObjectCreationCode1", QKeySequence(), [this]() {
        if (m_primaryInstance >= 0 && m_primaryInstance < m_room.instances.size()) {
            editInstanceCreationCode(m_primaryInstance);
        }
    });
    bindKey("InstanceProperties1", QKeySequence(), [this]() {
        if (m_profile.hasRoomInstanceTransforms && m_primaryInstance >= 0 && m_primaryInstance < m_room.instances.size()) {
            editInstanceProperties(m_primaryInstance);
        }
    });
    bindKey("SnaptoGrid1", QKeySequence(), [this]() {
        if (m_selectedInstances.isEmpty()) return;
        pushUndoSnapshot();
        const int hs = qMax(1, m_room.hSnap);
        const int vs = qMax(1, m_room.vSnap);
        for (int idx : m_selectedInstances) {
            if (idx >= 0 && idx < m_room.instances.size() && !m_room.instances[idx].locked) {
                m_room.instances[idx].x = qRound(double(m_room.instances[idx].x) / hs) * hs;
                m_room.instances[idx].y = qRound(double(m_room.instances[idx].y) / vs) * vs;
            }
        }
        setDirty(true);
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    });
    bindKey("ObjectLock1", QKeySequence(), [this]() {
        if (m_primaryInstance >= 0 && m_primaryInstance < m_room.instances.size()) {
            m_room.instances[m_primaryInstance].locked = !m_room.instances[m_primaryInstance].locked;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });
    bindKey("CopyInstanceName1", QKeySequence(), [this]() {
        if (m_primaryInstance >= 0 && m_primaryInstance < m_room.instances.size()) {
            const auto& inst = m_room.instances[m_primaryInstance];
            QApplication::clipboard()->setText(inst.name.isEmpty() ? QString::number(inst.id) : inst.name);
        }
    });
    bindKey("TileDelete1", QKeySequence(), [this]() {
        if (m_selectedTile >= 0 && m_selectedTile < m_room.tiles.size()) deleteSelectedEntities();
    });
    bindKey("TileProperties1", QKeySequence(), [this]() {
        if (m_profile.hasRoomInstanceTransforms && m_selectedTile >= 0 && m_selectedTile < m_room.tiles.size()) {
            editTileProperties(m_selectedTile);
        }
    });
    bindKey("TileSnapToGrid1", QKeySequence(), [this]() {
        if (m_selectedTile < 0 || m_selectedTile >= m_room.tiles.size() || m_room.tiles[m_selectedTile].locked) return;
        pushUndoSnapshot();
        const int hs = qMax(1, m_room.hSnap);
        const int vs = qMax(1, m_room.vSnap);
        m_room.tiles[m_selectedTile].x = qRound(double(m_room.tiles[m_selectedTile].x) / hs) * hs;
        m_room.tiles[m_selectedTile].y = qRound(double(m_room.tiles[m_selectedTile].y) / vs) * vs;
        setDirty(true);
        refreshCanvasAndMinimap();
    });
    bindKey("TileLocked1", QKeySequence(), [this]() {
        if (m_selectedTile >= 0 && m_selectedTile < m_room.tiles.size()) {
            m_room.tiles[m_selectedTile].locked = !m_room.tiles[m_selectedTile].locked;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });

    loadUiFromModel();
    setDirty(false);
    KeyBindingsRuntime::instance().autoBindFormAnchors(QStringLiteral("RoomForm"), this);
    if (m_canvas) {
        m_canvas->setFocus();
    }
}

void RoomEditorForm::buildToolbar() {
    auto& skin = SkinManager::instance();
    m_toolBar = new QToolBar(this);
    m_toolBar->setMovable(false);
    m_toolBar->setFloatable(false);
    m_toolBar->setIconSize(QSize(16, 16));
    m_toolBar->setFixedHeight(27);

    auto* actOk = m_toolBar->addAction(skin.toolbarIcon(18), tr("OK"));
    actOk->setToolTip(tr("Close the form, saving the changes"));
    connect(actOk, &QAction::triggered, this, &ResourceEditorWindow::acceptAndClose);

    m_toolBar->addSeparator();

    m_actUndo = m_toolBar->addAction(skin.toolbarIcon(4), tr("Undo"));
    m_actUndo->setToolTip(tr("Undo the last change in the room"));
    m_actUndo->setEnabled(false);
    connect(m_actUndo, &QAction::triggered, this, &RoomEditorForm::performUndo);

    m_toolBar->addSeparator();

    auto* actClear = m_toolBar->addAction(skin.toolbarIcon(47), tr("Clear"));
    actClear->setToolTip(tr("Clear all instances from the room"));
    connect(actClear, &QAction::triggered, this, &RoomEditorForm::onClearRoom);

    auto* actShift = m_toolBar->addAction(skin.toolbarIcon(21), tr("Shift"));
    actShift->setToolTip(tr("Shift all instances by a specified amount"));
    connect(actShift, &QAction::triggered, this, &RoomEditorForm::onShiftRoom);

    if (!m_profile.hasPhysics) {
        auto* actSortX = m_toolBar->addAction(skin.toolbarIcon(83), tr("Sort X"));
        actSortX->setToolTip(tr("Sort instances by X coordinate"));
        connect(actSortX, &QAction::triggered, this, [this]() { onSortInstances(true); });

        auto* actSortY = m_toolBar->addAction(skin.toolbarIcon(82), tr("Sort Y"));
        actSortY->setToolTip(tr("Sort instances by Y coordinate"));
        connect(actSortY, &QAction::triggered, this, [this]() { onSortInstances(false); });
    }

    auto* actLock = m_toolBar->addAction(skin.toolbarIcon(62), tr("Lock All"));
    actLock->setToolTip(tr("Lock all instances"));
    connect(actLock, &QAction::triggered, this, [this]() { onLockAll(true); });

    auto* actUnlock = m_toolBar->addAction(skin.toolbarIcon(88), tr("Unlock All"));
    actUnlock->setToolTip(tr("Unlock all instances"));
    connect(actUnlock, &QAction::triggered, this, [this]() { onLockAll(false); });

    // Snap X / Snap Y inline controls (exact TRoomForm toolbar, fixed compact width)
    auto* snapHost = new QWidget(m_toolBar);
    snapHost->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto* snapLay = new QHBoxLayout(snapHost);
    snapLay->setContentsMargins(6, 0, 4, 0);
    snapLay->setSpacing(4);
    auto* lblSnapX = new QLabel(tr("Snap &X:"), snapHost);
    snapLay->addWidget(lblSnapX);
    m_hSnapEdit = new QLineEdit(snapHost);
    m_hSnapEdit->setFixedSize(30, 20);
    m_hSnapEdit->setValidator(new QIntValidator(1, 999, m_hSnapEdit));
    lblSnapX->setBuddy(m_hSnapEdit);
    snapLay->addWidget(m_hSnapEdit);
    auto* lblSnapY = new QLabel(tr("Snap &Y:"), snapHost);
    snapLay->addWidget(lblSnapY);
    m_vSnapEdit = new QLineEdit(snapHost);
    m_vSnapEdit->setFixedSize(30, 20);
    m_vSnapEdit->setValidator(new QIntValidator(1, 999, m_vSnapEdit));
    lblSnapY->setBuddy(m_vSnapEdit);
    snapLay->addWidget(m_vSnapEdit);
    m_toolBar->addWidget(snapHost);

    connect(m_hSnapEdit, &QLineEdit::editingFinished, this, [this]() {
        const int v = qBound(1, m_hSnapEdit->text().toInt(), 999);
        if (m_room.hSnap != v) {
            m_room.hSnap = v;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });
    connect(m_vSnapEdit, &QLineEdit::editingFinished, this, [this]() {
        const int v = qBound(1, m_vSnapEdit->text().toInt(), 999);
        if (m_room.vSnap != v) {
            m_room.vSnap = v;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });

    m_toolBar->addSeparator();

    m_actGrid = m_toolBar->addAction(skin.toolbarIcon(25), tr("Grid"));
    m_actGrid->setCheckable(true);
    m_actGrid->setChecked(m_showGrid);
    m_actGrid->setToolTip(tr("Toggle the showing of the grid"));
    connect(m_actGrid, &QAction::toggled, this, [this](bool on) {
        m_showGrid = on;
        refreshCanvasAndMinimap();
    });

    if (!m_profile.hasPhysics) {
        m_actIsometric = m_toolBar->addAction(skin.toolbarIcon(89), tr("Isometric"));
        m_actIsometric->setCheckable(true);
        m_actIsometric->setChecked(m_room.isometric);
        m_actIsometric->setToolTip(tr("Toggle isometric grid"));
        connect(m_actIsometric, &QAction::toggled, this, [this](bool on) {
            m_room.isometric = on;
            if (m_actShowIsoGrid) m_actShowIsoGrid->setChecked(on);
            setDirty(true);
            refreshCanvasAndMinimap();
        });
    }

    // Show dropdown menu button (exact TRoomForm ShowBtn + ShowMenu)
    m_showMenu = new QMenu(this);
    auto addShowToggle = [&](const QString& label, bool initial, const std::function<void(bool)>& onToggle) {
        QAction* act = m_showMenu->addAction(label);
        act->setCheckable(true);
        act->setChecked(initial);
        connect(act, &QAction::toggled, this, onToggle);
        return act;
    };
    m_actShowObjects = addShowToggle(tr("Show Objects"), m_showObjects, [this](bool v) { m_showObjects = v; refreshCanvasAndMinimap(); });
    m_actShowTiles = addShowToggle(tr("Show Tiles"), m_showTiles, [this](bool v) { m_showTiles = v; refreshCanvasAndMinimap(); });
    m_actShowBackgrounds = addShowToggle(tr("Show Backgrounds"), m_showBackgrounds, [this](bool v) { m_showBackgrounds = v; refreshCanvasAndMinimap(); });
    m_actShowForegrounds = addShowToggle(tr("Show Foregrounds"), m_showForegrounds, [this](bool v) { m_showForegrounds = v; refreshCanvasAndMinimap(); });
    m_actShowViews = addShowToggle(tr("Show Views"), m_showViews, [this](bool v) { m_showViews = v; refreshCanvasAndMinimap(); });
    m_actShowInvisible = addShowToggle(tr("Show Invisible Objects"), m_showInvisible, [this](bool v) { m_showInvisible = v; refreshCanvasAndMinimap(); });
    m_actShowCreationTip = addShowToggle(tr("Show Creation Code ToolTip"), m_showCreationTooltip, [this](bool v) { m_showCreationTooltip = v; });
    m_actHighlightCreationCode = addShowToggle(tr("Highlight Objects with Creation Code\tC"), m_highlightCreationCode, [this](bool v) {
        m_highlightCreationCode = v;
        refreshCanvasAndMinimap();
    });
    m_actShowNoSprite = addShowToggle(tr("Show Objects with no sprites"), m_showNoSprite, [this](bool v) { m_showNoSprite = v; refreshCanvasAndMinimap(); });
    m_actShowIsoGrid = addShowToggle(tr("Show Isometric Grid"), m_room.isometric, [this](bool v) {
        m_room.isometric = v;
        if (m_actIsometric) m_actIsometric->setChecked(v);
        setDirty(true);
        refreshCanvasAndMinimap();
    });

    auto* showBtn = new QToolButton(m_toolBar);
    showBtn->setIcon(skin.toolbarIcon(40));
    showBtn->setToolTip(tr("Click to indicate which aspects of the room you want to see"));
    showBtn->setPopupMode(QToolButton::InstantPopup);
    showBtn->setMenu(m_showMenu);
    showBtn->setFixedSize(34, 21);
    m_toolBar->addWidget(showBtn);

    m_toolBar->addSeparator();

    auto* actZoomOut = m_toolBar->addAction(skin.toolbarIcon(91), tr("Zoom Out"));
    actZoomOut->setToolTip(tr("Zoom out"));
    connect(actZoomOut, &QAction::triggered, this, [this]() { setZoom(m_zoom / 1.5); });

    auto* actZoomReset = m_toolBar->addAction(skin.toolbarIcon(105), tr("No Zoom"));
    actZoomReset->setToolTip(tr("Reset the zoom"));
    connect(actZoomReset, &QAction::triggered, this, [this]() {
        m_zoom = 1.0;
        centerRoomInViewport();
    });

    auto* actZoomIn = m_toolBar->addAction(skin.toolbarIcon(92), tr("Zoom In"));
    actZoomIn->setToolTip(tr("Zoom in"));
    connect(actZoomIn, &QAction::triggered, this, [this]() { setZoom(m_zoom * 1.5); });

    if (m_profile.hasPhysics) {
        m_toolBar->addSeparator();
        auto* actOrder = m_toolBar->addAction(skin.toolbarIcon(39), tr("Instance Order"));
        actOrder->setToolTip(tr("Instance Ordering"));
        connect(actOrder, &QAction::triggered, this, &RoomEditorForm::onOpenInstanceOrder);

        auto* actHelp = m_toolBar->addAction(skin.toolbarIcon(8), tr("Control Help"));
        actHelp->setToolTip(tr("List of key bindings"));
        connect(actHelp, &QAction::triggered, this, [this]() {
            RoomControlsDialog dlg(this);
            dlg.exec();
        });
    }
}

void RoomEditorForm::setActiveTab(int index) {
    if (!m_tabStack || index < 0 || index >= m_tabStack->count()) return;
    m_tabStack->setCurrentIndex(index);
    if (m_tabBar) {
        m_tabBar->setCurrentIndex(index);
        if (isVisible()) {
            m_tabBar->setFocus();
        }
    }
    if (index == 2) {
        if (!m_selectedInstances.isEmpty() || m_primaryInstance >= 0) {
            m_selectedInstances.clear();
            m_primaryInstance = -1;
            refreshObjectTabInspector();
        }
    } else {
        m_selectedTile = -1;
    }
    refreshCanvasAndMinimap();
}

int RoomEditorForm::activeTabIndex() const {
    return m_tabStack ? m_tabStack->currentIndex() : 0;
}

void RoomEditorForm::buildLeftPanel(QWidget* host) {
    auto* lay = new QVBoxLayout(host);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    auto* vSplit = new QSplitter(Qt::Vertical, host);
    vSplit->setChildrenCollapsible(false);

    // Exact GMS TRoomForm hierarchy: ScrollBox3 contains TabPages (so vertical scrollbar
    // spans from the very top of the dynamic multiline tabs down to the minimap).
    auto* scroll = new QScrollArea(vSplit);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);

    auto* tabContainer = new QWidget();
    tabContainer->setMinimumWidth(0);
    auto* topLay = new QVBoxLayout(tabContainer);
    topLay->setContentsMargins(2, 2, 2, 2);
    topLay->setSpacing(0);

    m_tabBar = new MultiLineTabBar(tabContainer);
    m_tabBar->onCurrentChanged = [this](int idx) { setActiveTab(idx); };
    topLay->addWidget(m_tabBar, 0);

    auto* paneFrame = new QFrame(tabContainer);
    paneFrame->setFrameShape(QFrame::NoFrame);
    paneFrame->setStyleSheet(QStringLiteral(
        "QFrame#RoomTabPane { border: 1px solid %1; border-top: 1px solid %2; background: %3; }")
                                 .arg(SkinManager::instance().isDarkSkin() ? QStringLiteral("#252525") : QStringLiteral("#A0A0A0"),
                                      SkinManager::instance().isDarkSkin() ? QStringLiteral("#252525") : QStringLiteral("#A0A0A0"),
                                      SkinManager::instance().colors().windowFace.name()));
    paneFrame->setObjectName(QStringLiteral("RoomTabPane"));
    paneFrame->setMinimumWidth(0);
    auto* paneLay = new QVBoxLayout(paneFrame);
    paneLay->setContentsMargins(2, 2, 2, 2);
    paneLay->setSpacing(0);

    m_tabStack = new QStackedWidget(paneFrame);
    m_tabStack->setObjectName(QStringLiteral("RoomTabStack"));
    m_tabStack->setMinimumWidth(0);
    paneLay->addWidget(m_tabStack, 1);
    topLay->addWidget(paneFrame, 1);

    auto addMultiRowTab = [&](const char* bindingName, const QString& label, QWidget* page) {
        m_tabStack->addWidget(page);
        const int idx = m_tabBar->addTab(label);
        KeyBindingsRuntime::instance().bindTabAnchor(
            QStringLiteral("RoomForm"),
            QLatin1String(bindingName),
            m_tabBar,
            label,
            [this, idx](const QString& formatted) {
                if (m_tabBar) m_tabBar->setTabLabel(idx, formatted);
            },
            [this, idx]() {
                return m_tabBar && m_tabBar->currentIndex() == idx;
            },
            [this, idx]() {
                setActiveTab(idx);
            });
    };

    auto* tabObjects = new QWidget();
    tabObjects->setMinimumSize(0, 434);
    buildObjectsTab(tabObjects);
    addMultiRowTab("TabObjects", tr("&objects"), tabObjects);

    auto* tabSettings = new QWidget();
    tabSettings->setMinimumSize(0, 260);
    buildSettingsTab(tabSettings);
    addMultiRowTab("TabSettings", tr("&settings"), tabSettings);

    auto* tabTiles = new QWidget();
    tabTiles->setMinimumSize(0, 430);
    buildTilesTab(tabTiles);
    addMultiRowTab("TabTiles", tr("&tiles"), tabTiles);

    auto* tabBgs = new QWidget();
    tabBgs->setMinimumSize(0, 386);
    buildBackgroundsTab(tabBgs);
    addMultiRowTab("TabBackgrounds", tr("&backgrounds"), tabBgs);

    auto* tabViews = new QWidget();
    tabViews->setMinimumSize(0, 422);
    buildViewsTab(tabViews);
    addMultiRowTab("TabViews", tr("&views"), tabViews);

    if (m_profile.hasPhysics) {
        auto* tabPhys = new QWidget();
        tabPhys->setMinimumSize(0, 160);
        buildPhysicsTab(tabPhys);
        addMultiRowTab("TabPhysics", tr("p&hysics"), tabPhys);
    }

    scroll->setWidget(tabContainer);
    setActiveTab(0);

    vSplit->addWidget(scroll);

    // Bottom minimap panel (Panel2, 250x189)
    m_minimap = new MinimapWidget(this, vSplit);
    vSplit->addWidget(m_minimap);
    vSplit->setSizes({405, 130});
    vSplit->setStretchFactor(0, 1);
    vSplit->setStretchFactor(1, 0);

    lay->addWidget(vSplit);
}

void RoomEditorForm::buildObjectsTab(QWidget* page) {
    auto& skin = SkinManager::instance();

    // Object sprite preview box (ScrollBox1: 2, 7, 218x126)
    auto* previewFrame = new QFrame(page);
    previewFrame->setGeometry(4, 6, 218, 126);
    previewFrame->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    auto* pvLay = new QVBoxLayout(previewFrame);
    pvLay->setContentsMargins(1, 1, 1, 1);
    m_objPreview = new ObjectPreviewWidget(previewFrame);
    m_objPreview->setClickHandler([this]() { onChooseActiveObject(); });
    pvLay->addWidget(m_objPreview);

    int panel3Top = 140;
    if (m_profile.hasRoomInstanceTransforms) {
        panel3Top = 225;
        auto* lPosX = new QLabel(tr("Position  X"), page);
        lPosX->setGeometry(0, 145, 52, 13);
        m_objXEdit = new QLineEdit(QStringLiteral("0"), page);
        m_objXEdit->setGeometry(53, 143, 36, 19);
        m_objXEdit->setValidator(new QIntValidator(-999999, 999999, m_objXEdit));

        auto* lPosY = new QLabel(tr("Y"), page);
        lPosY->setGeometry(94, 145, 9, 13);
        m_objYEdit = new QLineEdit(QStringLiteral("0"), page);
        m_objYEdit->setGeometry(103, 143, 36, 19);
        m_objYEdit->setValidator(new QIntValidator(-999999, 999999, m_objYEdit));

        auto* lRot = new QLabel(tr("Rotation"), page);
        lRot->setGeometry(144, 146, 42, 13);
        m_objRotEdit = new QLineEdit(QStringLiteral("0"), page);
        m_objRotEdit->setGeometry(188, 144, 36, 19);
        m_objRotEdit->setValidator(new QDoubleValidator(-36000.0, 36000.0, 3, m_objRotEdit));

        auto* lScaleX = new QLabel(tr("Scale  X"), page);
        lScaleX->setGeometry(10, 173, 42, 13);
        m_objScaleXEdit = new QLineEdit(QStringLiteral("1"), page);
        m_objScaleXEdit->setGeometry(53, 171, 36, 19);
        m_objScaleXEdit->setValidator(new QDoubleValidator(-9999.0, 9999.0, 3, m_objScaleXEdit));

        auto* lScaleY = new QLabel(tr("Y"), page);
        lScaleY->setGeometry(94, 173, 9, 13);
        m_objScaleYEdit = new QLineEdit(QStringLiteral("1"), page);
        m_objScaleYEdit->setGeometry(103, 171, 36, 19);
        m_objScaleYEdit->setValidator(new QDoubleValidator(-9999.0, 9999.0, 3, m_objScaleYEdit));

        auto* lAlpha = new QLabel(tr("Alpha"), page);
        lAlpha->setGeometry(153, 173, 32, 13);
        m_objAlphaEdit = new QLineEdit(QStringLiteral("255"), page);
        m_objAlphaEdit->setGeometry(188, 171, 36, 19);
        m_objAlphaEdit->setValidator(new QIntValidator(0, 255, m_objAlphaEdit));

        m_objFlipXBtn = new QPushButton(tr("Flip X"), page);
        m_objFlipXBtn->setGeometry(0, 196, 74, 23);
        m_objFlipYBtn = new QPushButton(tr("Flip Y"), page);
        m_objFlipYBtn->setGeometry(78, 196, 74, 23);

        auto* lCol = new QLabel(tr("Colour"), page);
        lCol->setGeometry(154, 200, 33, 13);
        m_objColourBtn = new QPushButton(page);
        m_objColourBtn->setGeometry(188, 198, 36, 19);
        styleColorButton(m_objColourBtn, Qt::white);

        auto applyPrimaryEdits = [this]() {
            if (m_updatingUi || m_primaryInstance < 0 || m_primaryInstance >= m_room.instances.size()) return;
            auto& inst = m_room.instances[m_primaryInstance];
            if (inst.locked) return;
            pushUndoSnapshot();
            inst.x = m_objXEdit->text().toInt();
            inst.y = m_objYEdit->text().toInt();
            inst.scaleX = m_objScaleXEdit->text().toDouble();
            inst.scaleY = m_objScaleYEdit->text().toDouble();
            inst.rotation = m_objRotEdit->text().toDouble();
            const int alpha = qBound(0, m_objAlphaEdit->text().toInt(), 255);
            inst.colour = makeGmsInstanceColor(gmsInstanceColor(inst.colour), alpha);
            setDirty(true);
            refreshCanvasAndMinimap();
        };
        connect(m_objXEdit, &QLineEdit::editingFinished, this, applyPrimaryEdits);
        connect(m_objYEdit, &QLineEdit::editingFinished, this, applyPrimaryEdits);
        connect(m_objScaleXEdit, &QLineEdit::editingFinished, this, applyPrimaryEdits);
        connect(m_objScaleYEdit, &QLineEdit::editingFinished, this, applyPrimaryEdits);
        connect(m_objRotEdit, &QLineEdit::editingFinished, this, applyPrimaryEdits);
        connect(m_objAlphaEdit, &QLineEdit::editingFinished, this, applyPrimaryEdits);

        connect(m_objFlipXBtn, &QPushButton::clicked, this, [this]() {
            if (m_primaryInstance < 0 || m_primaryInstance >= m_room.instances.size()) return;
            auto& inst = m_room.instances[m_primaryInstance];
            if (inst.locked) return;
            pushUndoSnapshot();
            inst.scaleX = -inst.scaleX;
            setDirty(true);
            refreshObjectTabInspector();
            refreshCanvasAndMinimap();
        });
        connect(m_objFlipYBtn, &QPushButton::clicked, this, [this]() {
            if (m_primaryInstance < 0 || m_primaryInstance >= m_room.instances.size()) return;
            auto& inst = m_room.instances[m_primaryInstance];
            if (inst.locked) return;
            pushUndoSnapshot();
            inst.scaleY = -inst.scaleY;
            setDirty(true);
            refreshObjectTabInspector();
            refreshCanvasAndMinimap();
        });
        connect(m_objColourBtn, &QPushButton::clicked, this, [this]() {
            if (m_primaryInstance < 0 || m_primaryInstance >= m_room.instances.size()) return;
            auto& inst = m_room.instances[m_primaryInstance];
            if (inst.locked) return;
            const QColor cur = gmsInstanceColor(inst.colour);
            const QColor picked = QColorDialog::getColor(cur, this, tr("Instance Colour"));
            if (picked.isValid()) {
                pushUndoSnapshot();
                inst.colour = makeGmsInstanceColor(picked, gmsInstanceAlpha(inst.colour));
                setDirty(true);
                refreshObjectTabInspector();
                refreshCanvasAndMinimap();
            }
        });
    }

    // Panel3 (Object picker + controls help)
    auto* p3 = new QWidget(page);
    p3->setGeometry(0, panel3Top, 226, 210);

    auto* lblAdd = new QLabel(tr("Object to add with left mouse:"), p3);
    lblAdd->setGeometry(7, 3, 180, 13);

    m_objNamePanel = makeSunkenValuePanel(tr("<select and move>"), p3);
    m_objNamePanel->setGeometry(7, 23, 131, 21);

    auto* objMenuBtn = new QToolButton(p3);
    objMenuBtn->setGeometry(144, 23, 25, 21);
    objMenuBtn->setToolTip(tr("Click to select object"));
    const QIcon objGlyph = skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabObjects_TPanel_Panel3_TSpeedButton_ObjectMenu_Glyph_Data.png"));
    objMenuBtn->setIcon(objGlyph.isNull() ? skin.resourcePickerIcon() : objGlyph);
    objMenuBtn->setIconSize(QSize(16, 16));
    connect(objMenuBtn, &QToolButton::clicked, this, &RoomEditorForm::onChooseActiveObject);

    m_deleteUnderlyingObjCheck = new QCheckBox(tr("Delete underlying"), p3);
    m_deleteUnderlyingObjCheck->setGeometry(7, 50, 130, 17);
    m_deleteUnderlyingObjCheck->setChecked(m_room.makerSettings.deleteUnderlyingObjects);

    auto* helpLbl = new QLabel(
        tr("Left mouse button = move/add\n"
           "   + <Alt> = no snap\n"
           "   + <Shift>+<Ctrl> = add multiple\n"
           "   + <Shift> = Select multiple\n"
           "   + <Ctrl> = add\n"
           "   + <Space> = scroll room\n"
           "Right mouse button = menu\n"
           "   + <Shift> = delete all\n"
           "   + <Ctrl> = delete\n"
           "Middle mouse button = scroll"),
        p3);
    helpLbl->setGeometry(7, 73, 214, 132);
    helpLbl->setAlignment(Qt::AlignTop | Qt::AlignLeft);
}

void RoomEditorForm::buildSettingsTab(QWidget* page) {
    auto& skin = SkinManager::instance();

    auto* lName = new QLabel(tr("&Name:"), page);
    lName->setGeometry(8, 8, 36, 17);
    m_nameEdit = new QLineEdit(page);
    m_nameEdit->setGeometry(47, 7, 105, 19);
    lName->setBuddy(m_nameEdit);

    int yOff = 0;
    if (!m_profile.hasPhysics) {
        // GM 8.x shows Caption for the room at y=32 / y=48
        auto* lCap = new QLabel(tr("&Caption for the room:"), page);
        lCap->setGeometry(8, 32, 130, 16);
        m_captionEdit = new QLineEdit(page);
        m_captionEdit->setGeometry(16, 48, 137, 21);
        lCap->setBuddy(m_captionEdit);
        connect(m_captionEdit, &QLineEdit::textEdited, this, [this](const QString& t) {
            m_room.caption = t;
            setDirty(true);
        });
        yOff = 34;
    }

    auto* lW = new QLabel(tr("&Width:"), page);
    lW->setGeometry(7, 46 + yOff, 36, 17);
    m_widthEdit = new QLineEdit(page);
    m_widthEdit->setGeometry(47, 44 + yOff, 105, 19);
    m_widthEdit->setValidator(new QIntValidator(1, 999999, m_widthEdit));
    lW->setBuddy(m_widthEdit);

    auto* lH = new QLabel(tr("&Height:"), page);
    lH->setGeometry(8, 69 + yOff, 36, 17);
    m_heightEdit = new QLineEdit(page);
    m_heightEdit->setGeometry(47, 68 + yOff, 105, 19);
    m_heightEdit->setValidator(new QIntValidator(1, 999999, m_heightEdit));
    lH->setBuddy(m_heightEdit);

    auto* lSpd = new QLabel(tr("S&peed:"), page);
    lSpd->setGeometry(8, 108 + yOff, 36, 17);
    m_speedEdit = new QLineEdit(page);
    m_speedEdit->setGeometry(47, 106 + yOff, 65, 19);
    m_speedEdit->setValidator(new QIntValidator(1, 9999, m_speedEdit));
    lSpd->setBuddy(m_speedEdit);

    m_persistentCheck = new QCheckBox(tr("P&ersistent"), page);
    m_persistentCheck->setGeometry(7, 131 + yOff, 120, 17);

    int btnTop = 174 + yOff;
    if (m_profile.hasPhysics) {
        m_clearDisplayBufferCheck = new QCheckBox(tr("Clear Display Buffer with Window Colour"), page);
        m_clearDisplayBufferCheck->setGeometry(7, 151, 218, 17);
        connect(m_clearDisplayBufferCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (!m_updatingUi) {
                m_room.clearDisplayBuffer = on;
                setDirty(true);
            }
        });
    } else {
        btnTop = 196;
    }

    auto* codeBtn = new QPushButton(tr("C&reation code"), page);
    codeBtn->setGeometry(m_profile.hasPhysics ? 47 : 24, btnTop, m_profile.hasPhysics ? 105 : 113, 25);
    const QIcon codeGlyph = skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabSettings_TPanel_Panel8_TBitBtn_CodeBtn_Glyph_Data.png"));
    if (!codeGlyph.isNull()) codeBtn->setIcon(codeGlyph);
    connect(codeBtn, &QPushButton::clicked, this, [this]() { onEditRoomCreationCode(); });

    if (m_profile.hasPhysics) {
        auto* orderBtn = new QPushButton(tr("Instance Order"), page);
        orderBtn->setGeometry(47, 214, 105, 25);
        connect(orderBtn, &QPushButton::clicked, this, &RoomEditorForm::onOpenInstanceOrder);
    }

    connect(m_nameEdit, &QLineEdit::textEdited, this, [this](const QString& t) {
        m_room.name = t;
        setWindowTitle(tr("Room Properties: %1").arg(t));
        setDirty(true);
    });
    connect(m_widthEdit, &QLineEdit::editingFinished, this, [this]() {
        const int v = qMax(1, m_widthEdit->text().toInt());
        if (m_room.width != v) {
            m_room.width = v;
            setDirty(true);
            syncCanvasScrollBars();
            refreshCanvasAndMinimap();
        }
    });
    connect(m_heightEdit, &QLineEdit::editingFinished, this, [this]() {
        const int v = qMax(1, m_heightEdit->text().toInt());
        if (m_room.height != v) {
            m_room.height = v;
            setDirty(true);
            syncCanvasScrollBars();
            refreshCanvasAndMinimap();
        }
    });
    connect(m_speedEdit, &QLineEdit::editingFinished, this, [this]() {
        const int v = qMax(1, m_speedEdit->text().toInt());
        if (m_room.speed != v) {
            m_room.speed = v;
            setDirty(true);
        }
    });
    connect(m_persistentCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updatingUi) {
            m_room.persistent = on;
            setDirty(true);
        }
    });
}

void RoomEditorForm::buildTilesTab(QWidget* page) {
    auto& skin = SkinManager::instance();
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_tileSelectorScroll = new QScrollArea(page);
    m_tileSelectorScroll->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_tileSelector = new TileSelectorCanvas(m_tileSelectorScroll);
    m_tileSelector->onSelectionChanged = [this](const QRect& r) {
        m_selectedTileRect = r;
    };
    m_tileSelectorScroll->setWidget(m_tileSelector);
    lay->addWidget(m_tileSelectorScroll, 1);

    // Panel9 (exact 225x230 bottom control panel)
    auto* p9 = new QWidget(page);
    p9->setFixedHeight(232);

    m_tilesetNamePanel = makeSunkenValuePanel(tr("<select and move>"), p9);
    m_tilesetNamePanel->setGeometry(11, 6, 113, 21);

    auto* tsBtn = new QToolButton(p9);
    tsBtn->setGeometry(130, 8, 25, 21);
    const QIcon tsGlyph = skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabTiles_TPanel_Panel7_TPanel_Panel9_TSpeedButton_TileSetMenu_Glyph_Data.png"));
    tsBtn->setIcon(tsGlyph.isNull() ? skin.resourcePickerIcon() : tsGlyph);
    tsBtn->setIconSize(QSize(16, 16));
    connect(tsBtn, &QToolButton::clicked, this, &RoomEditorForm::onChooseActiveTileset);

    auto* ltx = new QLabel(tr("X"), p9);
    ltx->setGeometry(171, 8, 10, 13);
    m_tileXEdit = new QLineEdit(QStringLiteral("0"), p9);
    m_tileXEdit->setGeometry(182, 6, 36, 19);
    m_tileXEdit->setValidator(new QIntValidator(-999999, 999999, m_tileXEdit));

    auto* lty = new QLabel(tr("Y"), p9);
    lty->setGeometry(171, 33, 10, 13);
    m_tileYEdit = new QLineEdit(QStringLiteral("0"), p9);
    m_tileYEdit->setGeometry(182, 31, 36, 19);
    m_tileYEdit->setValidator(new QIntValidator(-999999, 999999, m_tileYEdit));

    auto applyTilePos = [this]() {
        if (m_selectedTile >= 0 && m_selectedTile < m_room.tiles.size() &&
            !m_room.tiles[m_selectedTile].locked &&
            m_room.tiles[m_selectedTile].depth == m_activeTileDepth) {
            pushUndoSnapshot();
            m_room.tiles[m_selectedTile].x = m_tileXEdit->text().toInt();
            m_room.tiles[m_selectedTile].y = m_tileYEdit->text().toInt();
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    };
    connect(m_tileXEdit, &QLineEdit::editingFinished, this, applyTilePos);
    connect(m_tileYEdit, &QLineEdit::editingFinished, this, applyTilePos);

    m_deleteUnderlyingTileCheck = new QCheckBox(tr("Delete &underlying"), p9);
    m_deleteUnderlyingTileCheck->setGeometry(11, 33, 130, 17);
    m_deleteUnderlyingTileCheck->setChecked(m_room.makerSettings.deleteUnderlyingTiles);

    auto* l23 = new QLabel(tr("In tile selection:"), p9);
    l23->setGeometry(11, 55, 140, 13);
    auto* l24 = new QLabel(tr("Left Mouse Button  = select tile"), p9);
    l24->setGeometry(11, 71, 180, 13);
    auto* l25 = new QLabel(tr("+ <Ctrl> = resize selection"), p9);
    l25->setGeometry(65, 90, 150, 13);
    auto* l26 = new QLabel(tr("+ <Alt>  =  no snap resize"), p9);
    l26->setGeometry(65, 106, 150, 13);

    auto* lLayer = new QLabel(tr("Current Tile Layer:"), p9);
    lLayer->setGeometry(11, 124, 120, 13);
    m_layerCombo = new QComboBox(p9);
    m_layerCombo->setGeometry(11, 143, 130, 21);

    m_hideOtherLayersCheck = new QCheckBox(tr("Hide other\nlayers"), p9);
    m_hideOtherLayersCheck->setGeometry(146, 135, 78, 34);

    auto* addLayerBtn = new QPushButton(tr("Add"), p9);
    addLayerBtn->setGeometry(11, 171, 65, 25);
    addLayerBtn->setIcon(skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabTiles_TPanel_Panel7_TPanel_Panel9_TBitBtn_AddLayerBtn_Glyph_Data.png")));

    auto* delLayerBtn = new QPushButton(tr("Delete"), p9);
    delLayerBtn->setGeometry(83, 171, 65, 25);
    delLayerBtn->setIcon(skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabTiles_TPanel_Panel7_TPanel_Panel9_TBitBtn_DeleteLayerBtn_Glyph_Data.png")));

    auto* chgLayerBtn = new QPushButton(tr("Change"), p9);
    chgLayerBtn->setGeometry(48, 202, 65, 25);
    chgLayerBtn->setIcon(skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabTiles_TPanel_Panel7_TPanel_Panel9_TBitBtn_ChangeLayerBtn_Glyph_Data.png")));

    connect(m_layerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (!m_updatingUi && idx >= 0 && idx < m_tileLayers.size()) {
            m_activeTileDepth = m_tileLayers[idx];
            m_selectedTile = -1;
            refreshCanvasAndMinimap();
        }
    });
    connect(m_hideOtherLayersCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_hideOtherTileLayers = on;
        refreshCanvasAndMinimap();
    });
    connect(addLayerBtn, &QPushButton::clicked, this, [this]() {
        int newDepth = m_activeTileDepth - 10;
        if (ProvideValuesDialog::askOne(this, tr("Add Tile Layer"), tr("Depth of new tile layer:"),
                                        newDepth, -10000000, 10000000, &newDepth)) {
            if (!m_tileLayers.contains(newDepth)) m_tileLayers.append(newDepth);
            m_activeTileDepth = newDepth;
            m_selectedTile = -1;
            refreshTileLayersCombo();
            refreshCanvasAndMinimap();
        }
    });
    connect(delLayerBtn, &QPushButton::clicked, this, [this]() {
        if (VclMessageBox::question(this, tr("Delete Tile Layer"),
                                  tr("Delete all tiles on layer %1?").arg(m_activeTileDepth)) != QMessageBox::Yes) {
            return;
        }
        pushUndoSnapshot();
        for (int i = m_room.tiles.size() - 1; i >= 0; --i) {
            if (m_room.tiles[i].depth == m_activeTileDepth) m_room.tiles.removeAt(i);
        }
        m_tileLayers.removeAll(m_activeTileDepth);
        if (m_tileLayers.isEmpty()) m_tileLayers.append(1000000);
        m_activeTileDepth = m_tileLayers.first();
        m_selectedTile = -1;
        setDirty(true);
        refreshTileLayersCombo();
        refreshCanvasAndMinimap();
    });
    connect(chgLayerBtn, &QPushButton::clicked, this, [this]() {
        int newDepth = m_activeTileDepth;
        if (ProvideValuesDialog::askOne(this, tr("Change Tile Layer Depth"), tr("New depth for this layer:"),
                                        newDepth, -10000000, 10000000, &newDepth)) {
            if (newDepth == m_activeTileDepth) return;
            pushUndoSnapshot();
            for (auto& t : m_room.tiles) {
                if (t.depth == m_activeTileDepth) t.depth = newDepth;
            }
            m_tileLayers.removeAll(m_activeTileDepth);
            if (!m_tileLayers.contains(newDepth)) m_tileLayers.append(newDepth);
            m_activeTileDepth = newDepth;
            setDirty(true);
            refreshTileLayersCombo();
            refreshCanvasAndMinimap();
        }
    });

    lay->addWidget(p9, 0);
}

void RoomEditorForm::buildBackgroundsTab(QWidget* page) {
    auto& skin = SkinManager::instance();

    m_drawBgColorCheck = new QCheckBox(tr("&Draw background color"), page);
    m_drawBgColorCheck->setGeometry(8, 8, 160, 17);

    auto* lCol = new QLabel(tr("Color:"), page);
    lCol->setGeometry(48, 32, 32, 17);
    m_bgColorBtn = new QPushButton(page);
    m_bgColorBtn->setGeometry(80, 32, 73, 17);

    m_bgList = new QListWidget(page);
    m_bgList->setGeometry(8, 57, 145, 113);
    for (int i = 0; i < 8; ++i) {
        m_bgList->addItem(tr("Background %1").arg(i));
    }

    m_bgVisibleCheck = new QCheckBox(tr("V&isible when room starts"), page);
    m_bgVisibleCheck->setGeometry(8, 176, 160, 17);
    m_bgForegroundCheck = new QCheckBox(tr("&Foreground image"), page);
    m_bgForegroundCheck->setGeometry(8, 200, 140, 17);

    m_bgNamePanel = makeSunkenValuePanel(tr("<no image>"), page);
    m_bgNamePanel->setGeometry(5, 220, 121, 21);
    auto* bgBtn = new QToolButton(page);
    bgBtn->setGeometry(130, 220, 25, 21);
    const QIcon bgGlyph = skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabBackgrounds_TPanel_Panel5_TSpeedButton_BackgroundMenu_Glyph_Data.png"));
    bgBtn->setIcon(bgGlyph.isNull() ? skin.resourcePickerIcon() : bgGlyph);
    bgBtn->setIconSize(QSize(16, 16));
    connect(bgBtn, &QToolButton::clicked, this, &RoomEditorForm::onChooseBackgroundResource);

    m_bgTileHCheck = new QCheckBox(tr("Tile &Hor."), page);
    m_bgTileHCheck->setGeometry(8, 248, 72, 17);
    auto* lx = new QLabel(tr("&X:"), page);
    lx->setGeometry(88, 248, 18, 17);
    m_bgXEdit = new QLineEdit(QStringLiteral("0"), page);
    m_bgXEdit->setGeometry(112, 246, 41, 19);
    m_bgXEdit->setValidator(new QIntValidator(-999999, 999999, m_bgXEdit));
    lx->setBuddy(m_bgXEdit);

    m_bgTileVCheck = new QCheckBox(tr("Tile &Vert."), page);
    m_bgTileVCheck->setGeometry(8, 272, 72, 17);
    auto* ly = new QLabel(tr("&Y:"), page);
    ly->setGeometry(88, 272, 18, 17);
    m_bgYEdit = new QLineEdit(QStringLiteral("0"), page);
    m_bgYEdit->setGeometry(112, 270, 41, 19);
    m_bgYEdit->setValidator(new QIntValidator(-999999, 999999, m_bgYEdit));
    ly->setBuddy(m_bgYEdit);

    m_bgStretchCheck = new QCheckBox(tr("Stretch"), page);
    m_bgStretchCheck->setGeometry(8, 296, 80, 17);

    auto* lhs = new QLabel(tr("Hor. S&peed:"), page);
    lhs->setGeometry(40, 328, 68, 17);
    m_bgHSpeedEdit = new QLineEdit(QStringLiteral("0"), page);
    m_bgHSpeedEdit->setGeometry(112, 326, 41, 19);
    m_bgHSpeedEdit->setValidator(new QIntValidator(-999, 999, m_bgHSpeedEdit));
    lhs->setBuddy(m_bgHSpeedEdit);

    auto* lvs = new QLabel(tr("Vert. Sp&eed:"), page);
    lvs->setGeometry(40, 352, 68, 17);
    m_bgVSpeedEdit = new QLineEdit(QStringLiteral("0"), page);
    m_bgVSpeedEdit->setGeometry(112, 353, 41, 19);
    m_bgVSpeedEdit->setValidator(new QIntValidator(-999, 999, m_bgVSpeedEdit));
    lvs->setBuddy(m_bgVSpeedEdit);

    connect(m_drawBgColorCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updatingUi) {
            m_room.showBgColor = on;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });
    connect(m_bgColorBtn, &QPushButton::clicked, this, [this]() {
        const QColor picked = QColorDialog::getColor(bgrToQColor(m_room.bgColor), this, tr("Background Color"));
        if (picked.isValid()) {
            m_room.bgColor = qColorToBgr(picked);
            styleColorButton(m_bgColorBtn, picked);
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });
    connect(m_bgList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < 8) {
            m_selectedBgIndex = row;
            refreshBackgroundsTab();
        }
    });

    auto syncBgLayer = [this]() {
        if (m_updatingUi) return;
        auto& bg = m_room.backgrounds[m_selectedBgIndex];
        bg.visible = m_bgVisibleCheck->isChecked();
        bg.foreground = m_bgForegroundCheck->isChecked();
        bg.tileH = m_bgTileHCheck->isChecked();
        bg.tileV = m_bgTileVCheck->isChecked();
        bg.stretch = m_bgStretchCheck->isChecked();
        bg.x = m_bgXEdit->text().toInt();
        bg.y = m_bgYEdit->text().toInt();
        bg.hSpeed = m_bgHSpeedEdit->text().toInt();
        bg.vSpeed = m_bgVSpeedEdit->text().toInt();
        if (QListWidgetItem* it = m_bgList->item(m_selectedBgIndex)) {
            it->setFont(SkinManager::uiFont(bg.visible));
        }
        setDirty(true);
        refreshCanvasAndMinimap();
    };
    connect(m_bgVisibleCheck, &QCheckBox::toggled, this, syncBgLayer);
    connect(m_bgForegroundCheck, &QCheckBox::toggled, this, syncBgLayer);
    connect(m_bgTileHCheck, &QCheckBox::toggled, this, syncBgLayer);
    connect(m_bgTileVCheck, &QCheckBox::toggled, this, syncBgLayer);
    connect(m_bgStretchCheck, &QCheckBox::toggled, this, syncBgLayer);
    connect(m_bgXEdit, &QLineEdit::editingFinished, this, syncBgLayer);
    connect(m_bgYEdit, &QLineEdit::editingFinished, this, syncBgLayer);
    connect(m_bgHSpeedEdit, &QLineEdit::editingFinished, this, syncBgLayer);
    connect(m_bgVSpeedEdit, &QLineEdit::editingFinished, this, syncBgLayer);
}

void RoomEditorForm::buildViewsTab(QWidget* page) {
    auto& skin = SkinManager::instance();

    m_enableViewsCheck = new QCheckBox(tr("Enable the use of Views"), page);
    m_enableViewsCheck->setGeometry(7, 8, 170, 17);
    m_clearViewBgCheck = new QCheckBox(tr("Clear Background with Window Colour"), page);
    m_clearViewBgCheck->setGeometry(7, 30, 212, 17);

    m_viewList = new QListWidget(page);
    m_viewList->setGeometry(7, 53, 154, 88);
    for (int i = 0; i < 8; ++i) {
        m_viewList->addItem(tr("View %1").arg(i));
    }

    m_viewVisibleCheck = new QCheckBox(tr("Visible when room starts"), page);
    m_viewVisibleCheck->setGeometry(6, 148, 160, 17);

    auto makeMiniEdit = [](int x, int y, int minV, int maxV, QWidget* p) {
        auto* e = new QLineEdit(p);
        e->setGeometry(x, y, 36, 20);
        e->setValidator(new QIntValidator(minV, maxV, e));
        return e;
    };

    auto* viewGrp = new QGroupBox(tr("View in room "), page);
    viewGrp->setGeometry(7, 172, 153, 65);
    (new QLabel(tr("X:"), viewGrp))->setGeometry(8, 16, 17, 17);
    (new QLabel(tr("Y:"), viewGrp))->setGeometry(8, 40, 17, 17);
    (new QLabel(tr("W:"), viewGrp))->setGeometry(80, 16, 17, 17);
    (new QLabel(tr("H:"), viewGrp))->setGeometry(80, 40, 17, 17);
    m_viewXEdit = makeMiniEdit(28, 14, -999999, 999999, viewGrp);
    m_viewYEdit = makeMiniEdit(28, 38, -999999, 999999, viewGrp);
    m_viewWEdit = makeMiniEdit(102, 14, 1, 999999, viewGrp);
    m_viewHEdit = makeMiniEdit(102, 38, 1, 999999, viewGrp);

    auto* portGrp = new QGroupBox(tr(" Port on screen "), page);
    portGrp->setGeometry(7, 244, 153, 65);
    (new QLabel(tr("X:"), portGrp))->setGeometry(8, 16, 17, 17);
    (new QLabel(tr("Y:"), portGrp))->setGeometry(8, 40, 17, 17);
    (new QLabel(tr("W:"), portGrp))->setGeometry(80, 16, 17, 17);
    (new QLabel(tr("H:"), portGrp))->setGeometry(80, 40, 17, 17);
    m_portXEdit = makeMiniEdit(28, 14, -999999, 999999, portGrp);
    m_portYEdit = makeMiniEdit(28, 38, -999999, 999999, portGrp);
    m_portWEdit = makeMiniEdit(102, 14, 1, 999999, portGrp);
    m_portHEdit = makeMiniEdit(102, 38, 1, 999999, portGrp);

    auto* followGrp = new QGroupBox(tr(" Object following "), page);
    followGrp->setGeometry(7, 316, 153, 97);
    m_viewFollowObjPanel = makeSunkenValuePanel(tr("<no object>"), followGrp);
    m_viewFollowObjPanel->setGeometry(8, 19, 110, 21);
    auto* followBtn = new QToolButton(followGrp);
    followBtn->setGeometry(121, 19, 25, 21);
    const QIcon fGlyph = skin.dfmGlyph(
        QStringLiteral("TRoomForm_RoomForm_TPanel_Panel1_TScrollBox_ScrollBox3_TPageControl_TabPages_"
                       "TTabSheet_TabViews_TPanel_Panel6_TGroupBox_ObjectGroup_TSpeedButton_ViewObjectMenu_Glyph_Data.png"));
    followBtn->setIcon(fGlyph.isNull() ? skin.resourcePickerIcon() : fGlyph);
    followBtn->setIconSize(QSize(16, 16));
    connect(followBtn, &QToolButton::clicked, this, &RoomEditorForm::onChooseViewFollowObject);

    (new QLabel(tr("Hbor:"), followGrp))->setGeometry(8, 48, 30, 17);
    (new QLabel(tr("Vbor:"), followGrp))->setGeometry(8, 72, 30, 17);
    (new QLabel(tr("Hsp:"), followGrp))->setGeometry(80, 48, 28, 17);
    (new QLabel(tr("Vsp:"), followGrp))->setGeometry(80, 72, 28, 17);
    m_viewHBorderEdit = makeMiniEdit(40, 46, 0, 32000, followGrp);
    m_viewVBorderEdit = makeMiniEdit(40, 71, 0, 32000, followGrp);
    m_viewHSpeedEdit = makeMiniEdit(110, 46, -1, 32000, followGrp);
    m_viewVSpeedEdit = makeMiniEdit(110, 70, -1, 32000, followGrp);

    connect(m_enableViewsCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updatingUi) {
            m_room.enableViews = on;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });
    connect(m_clearViewBgCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_updatingUi) {
            m_room.clearViewBackground = on;
            setDirty(true);
        }
    });
    connect(m_viewList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < 8) {
            m_selectedViewIndex = row;
            refreshViewsTab();
        }
    });

    auto syncView = [this]() {
        if (m_updatingUi) return;
        auto& v = m_room.views[m_selectedViewIndex];
        v.visible = m_viewVisibleCheck->isChecked();
        v.xView = m_viewXEdit->text().toInt();
        v.yView = m_viewYEdit->text().toInt();
        v.wView = qMax(1, m_viewWEdit->text().toInt());
        v.hView = qMax(1, m_viewHEdit->text().toInt());
        v.xPort = m_portXEdit->text().toInt();
        v.yPort = m_portYEdit->text().toInt();
        v.wPort = qMax(1, m_portWEdit->text().toInt());
        v.hPort = qMax(1, m_portHEdit->text().toInt());
        v.hBorder = m_viewHBorderEdit->text().toInt();
        v.vBorder = m_viewVBorderEdit->text().toInt();
        v.hSpeed = m_viewHSpeedEdit->text().toInt();
        v.vSpeed = m_viewVSpeedEdit->text().toInt();
        if (QListWidgetItem* it = m_viewList->item(m_selectedViewIndex)) {
            it->setFont(SkinManager::uiFont(v.visible));
        }
        setDirty(true);
        refreshCanvasAndMinimap();
    };
    connect(m_viewVisibleCheck, &QCheckBox::toggled, this, syncView);
    for (QLineEdit* e : {m_viewXEdit, m_viewYEdit, m_viewWEdit, m_viewHEdit,
                         m_portXEdit, m_portYEdit, m_portWEdit, m_portHEdit,
                         m_viewHBorderEdit, m_viewVBorderEdit, m_viewHSpeedEdit, m_viewVSpeedEdit}) {
        connect(e, &QLineEdit::editingFinished, this, syncView);
    }
}

void RoomEditorForm::buildPhysicsTab(QWidget* page) {
    m_physWorldCheck = new QCheckBox(tr("Room is Physics World"), page);
    m_physWorldCheck->setGeometry(12, 7, 160, 17);

    auto* grp = new QGroupBox(tr("Physics World Properties:"), page);
    grp->setGeometry(12, 30, 197, 81);
    m_physPropsGroup = grp;

    (new QLabel(tr("Gravity:"), grp))->setGeometry(10, 23, 42, 13);
    (new QLabel(tr("X:"), grp))->setGeometry(66, 23, 14, 13);
    m_physGravXEdit = new QLineEdit(grp);
    m_physGravXEdit->setGeometry(82, 21, 29, 19);
    m_physGravXEdit->setValidator(new QDoubleValidator(-9999.0, 9999.0, 4, m_physGravXEdit));

    (new QLabel(tr("Y:"), grp))->setGeometry(117, 23, 14, 13);
    m_physGravYEdit = new QLineEdit(grp);
    m_physGravYEdit->setGeometry(135, 21, 29, 19);
    m_physGravYEdit->setValidator(new QDoubleValidator(-9999.0, 9999.0, 4, m_physGravYEdit));

    (new QLabel(tr("Pixels To Meters:"), grp))->setGeometry(10, 50, 88, 13);
    m_physPixToMEdit = new QLineEdit(grp);
    m_physPixToMEdit->setGeometry(100, 48, 87, 19);
    m_physPixToMEdit->setValidator(new QDoubleValidator(0.0001, 1000.0, 5, m_physPixToMEdit));

    connect(m_physWorldCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_physPropsGroup->setEnabled(on);
        if (!m_updatingUi) {
            m_room.physicsWorld = on;
            setDirty(true);
        }
    });
    auto syncPhys = [this]() {
        if (m_updatingUi) return;
        m_room.physicsGravityX = m_physGravXEdit->text().toDouble();
        m_room.physicsGravityY = m_physGravYEdit->text().toDouble();
        m_room.physicsPixToMeters = m_physPixToMEdit->text().toDouble();
        setDirty(true);
    };
    connect(m_physGravXEdit, &QLineEdit::editingFinished, this, syncPhys);
    connect(m_physGravYEdit, &QLineEdit::editingFinished, this, syncPhys);
    connect(m_physPixToMEdit, &QLineEdit::editingFinished, this, syncPhys);
}

void RoomEditorForm::buildRightPanel(QWidget* host) {
    auto* lay = new QVBoxLayout(host);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    auto* canvasContainer = new QFrame(host);
    canvasContainer->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    auto* grid = new QGridLayout(canvasContainer);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(0);

    m_canvas = new RoomCanvas(this, canvasContainer);
    m_hScroll = new QScrollBar(Qt::Horizontal, canvasContainer);
    m_vScroll = new QScrollBar(Qt::Vertical, canvasContainer);
    m_hScroll->setVisible(false);
    m_vScroll->setVisible(false);

    grid->addWidget(m_canvas, 0, 0);
    grid->addWidget(m_vScroll, 0, 1);
    grid->addWidget(m_hScroll, 1, 0);

    connect(m_hScroll, &QScrollBar::valueChanged, this, [this](int val) {
        if (m_syncingScrollBars) return;
        m_pan.setX(-val);
        m_panInitialized = true;
        refreshCanvasAndMinimap();
    });
    connect(m_vScroll, &QScrollBar::valueChanged, this, [this](int val) {
        if (m_syncingScrollBars) return;
        m_pan.setY(-val);
        m_panInitialized = true;
        refreshCanvasAndMinimap();
    });

    lay->addWidget(canvasContainer, 1);

    // Exact 5-panel TStatusBar from TRoomForm.json.
    // Every panel uses Ignored horizontal policy & 0 minimum width so status text
    // NEVER expands the window or blocks dragging the left sidebar splitter!
    m_statusBar = new QStatusBar(host);
    m_statusBar->setFixedHeight(20);
    m_statusBar->setMinimumWidth(0);
    m_statusBar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_statusBar->setSizeGripEnabled(false);

    auto makeStat = [&](const QString& txt, int prefW) {
        auto* l = new QLabel(txt, m_statusBar);
        l->setMinimumWidth(0);
        if (prefW > 0) {
            l->setMaximumWidth(prefW);
        }
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        l->setContentsMargins(4, 0, 4, 0);
        return l;
    };
    m_statX = makeStat(tr("x: 0"), 64);
    m_statY = makeStat(tr("y: 0"), 64);
    m_statObj = makeStat(QString(), 160);
    m_statId = makeStat(QString(), 210);
    m_statStatus = makeStat(tr("Press C to highlight objects with creation code"), 0);

    m_statusBar->addWidget(m_statX, 1);
    m_statusBar->addWidget(m_statY, 1);
    m_statusBar->addWidget(m_statObj, 2);
    m_statusBar->addWidget(m_statId, 2);
    m_statusBar->addWidget(m_statStatus, 6);
    lay->addWidget(m_statusBar, 0);
}

void RoomEditorForm::loadUiFromModel() {
    m_updatingUi = true;
    m_hSnapEdit->setText(QString::number(qMax(1, m_room.hSnap)));
    m_vSnapEdit->setText(QString::number(qMax(1, m_room.vSnap)));
    m_nameEdit->setText(m_room.name);
    if (m_captionEdit) m_captionEdit->setText(m_room.caption);
    m_widthEdit->setText(QString::number(m_room.width));
    m_heightEdit->setText(QString::number(m_room.height));
    m_speedEdit->setText(QString::number(m_room.speed));
    m_persistentCheck->setChecked(m_room.persistent);
    if (m_clearDisplayBufferCheck) m_clearDisplayBufferCheck->setChecked(m_room.clearDisplayBuffer);

    // Collect existing tile layers
    m_tileLayers.clear();
    for (const auto& t : m_room.tiles) {
        if (!m_tileLayers.contains(t.depth)) m_tileLayers.append(t.depth);
    }
    if (m_tileLayers.isEmpty()) m_tileLayers.append(1000000);
    m_activeTileDepth = m_tileLayers.first();
    refreshTileLayersCombo();

    // Auto-select first tileset background if room has tiles
    if (!m_room.tiles.isEmpty() && m_project) {
        m_activeTileset = m_room.tiles.first().bgName;
        m_tilesetNamePanel->setText(m_activeTileset);
        m_tileSelector->setBackground(m_project->backgrounds.findByName(m_activeTileset));
        m_selectedTileRect = m_tileSelector->selectedRect();
    }

    // Backgrounds tab
    m_drawBgColorCheck->setChecked(m_room.showBgColor);
    styleColorButton(m_bgColorBtn, bgrToQColor(m_room.bgColor));
    for (int i = 0; i < 8; ++i) {
        if (QListWidgetItem* it = m_bgList->item(i)) {
            it->setFont(SkinManager::uiFont(m_room.backgrounds[i].visible));
        }
    }
    m_bgList->setCurrentRow(0);
    refreshBackgroundsTab();

    // Views tab
    m_enableViewsCheck->setChecked(m_room.enableViews);
    m_clearViewBgCheck->setChecked(m_room.clearViewBackground);
    for (int i = 0; i < 8; ++i) {
        if (QListWidgetItem* it = m_viewList->item(i)) {
            it->setFont(SkinManager::uiFont(m_room.views[i].visible));
        }
    }
    m_viewList->setCurrentRow(0);
    refreshViewsTab();

    // Physics tab
    refreshPhysicsTab();

    // Default active object to first project object if available (matching GMS 1.4)
    if (m_activeObjName.isEmpty() && m_project) {
        const QStringList objs = m_project->objects.activeNames();
        if (!objs.isEmpty()) {
            m_activeObjName = objs.first();
            m_objNamePanel->setText(m_activeObjName);
        }
    }
    refreshObjectTabInspector();

    m_updatingUi = false;
    refreshCanvasAndMinimap();
}

void RoomEditorForm::refreshObjectTabInspector() {
    m_updatingUi = true;
    // Update sprite preview from active object or selected instance
    QString previewObj = m_activeObjName;
    if (previewObj.isEmpty() && m_primaryInstance >= 0 && m_primaryInstance < m_room.instances.size()) {
        previewObj = m_room.instances[m_primaryInstance].objName;
    }
    if (const SpriteResource* sp = resolveObjectSprite(m_project, previewObj); sp && !sp->frames.isEmpty()) {
        m_objPreview->setPixmap(QPixmap::fromImage(sp->frames.first()));
    } else {
        m_objPreview->setPixmap(QPixmap());
    }

    if (m_objXEdit) {
        const bool hasSel = (m_primaryInstance >= 0 && m_primaryInstance < m_room.instances.size());
        m_objXEdit->setEnabled(hasSel);
        m_objYEdit->setEnabled(hasSel);
        m_objScaleXEdit->setEnabled(hasSel);
        m_objScaleYEdit->setEnabled(hasSel);
        m_objRotEdit->setEnabled(hasSel);
        m_objAlphaEdit->setEnabled(hasSel);
        m_objFlipXBtn->setEnabled(hasSel);
        m_objFlipYBtn->setEnabled(hasSel);
        m_objColourBtn->setEnabled(hasSel);
        if (hasSel) {
            const auto& inst = m_room.instances[m_primaryInstance];
            m_objXEdit->setText(QString::number(inst.x));
            m_objYEdit->setText(QString::number(inst.y));
            m_objScaleXEdit->setText(QString::number(inst.scaleX, 'g', 4));
            m_objScaleYEdit->setText(QString::number(inst.scaleY, 'g', 4));
            m_objRotEdit->setText(QString::number(inst.rotation, 'g', 4));
            m_objAlphaEdit->setText(QString::number(gmsInstanceAlpha(inst.colour)));
            styleColorButton(m_objColourBtn, gmsInstanceColor(inst.colour));
        } else {
            m_objXEdit->setText(QStringLiteral("0"));
            m_objYEdit->setText(QStringLiteral("0"));
            m_objScaleXEdit->setText(QStringLiteral("1"));
            m_objScaleYEdit->setText(QStringLiteral("1"));
            m_objRotEdit->setText(QStringLiteral("0"));
            m_objAlphaEdit->setText(QStringLiteral("255"));
            styleColorButton(m_objColourBtn, Qt::white);
        }
    }
    m_updatingUi = false;
}

void RoomEditorForm::refreshTileLayersCombo() {
    m_updatingUi = true;
    std::sort(m_tileLayers.begin(), m_tileLayers.end());
    m_layerCombo->clear();
    int selIdx = 0;
    for (int i = 0; i < m_tileLayers.size(); ++i) {
        m_layerCombo->addItem(tr("Layer %1").arg(m_tileLayers[i]));
        if (m_tileLayers[i] == m_activeTileDepth) selIdx = i;
    }
    m_layerCombo->setCurrentIndex(selIdx);
    m_updatingUi = false;
}

void RoomEditorForm::refreshBackgroundsTab() {
    m_updatingUi = true;
    const auto& bg = m_room.backgrounds[m_selectedBgIndex];
    m_bgVisibleCheck->setChecked(bg.visible);
    m_bgForegroundCheck->setChecked(bg.foreground);
    m_bgNamePanel->setText(bg.bgName.isEmpty() ? tr("<no image>") : bg.bgName);
    m_bgTileHCheck->setChecked(bg.tileH);
    m_bgTileVCheck->setChecked(bg.tileV);
    m_bgStretchCheck->setChecked(bg.stretch);
    m_bgXEdit->setText(QString::number(bg.x));
    m_bgYEdit->setText(QString::number(bg.y));
    m_bgHSpeedEdit->setText(QString::number(bg.hSpeed));
    m_bgVSpeedEdit->setText(QString::number(bg.vSpeed));
    m_updatingUi = false;
}

void RoomEditorForm::refreshViewsTab() {
    m_updatingUi = true;
    const auto& v = m_room.views[m_selectedViewIndex];
    m_viewVisibleCheck->setChecked(v.visible);
    m_viewXEdit->setText(QString::number(v.xView));
    m_viewYEdit->setText(QString::number(v.yView));
    m_viewWEdit->setText(QString::number(v.wView));
    m_viewHEdit->setText(QString::number(v.hView));
    m_portXEdit->setText(QString::number(v.xPort));
    m_portYEdit->setText(QString::number(v.yPort));
    m_portWEdit->setText(QString::number(v.wPort));
    m_portHEdit->setText(QString::number(v.hPort));
    m_viewFollowObjPanel->setText(v.followObjName.isEmpty() ? tr("<no object>") : v.followObjName);
    m_viewHBorderEdit->setText(QString::number(v.hBorder));
    m_viewVBorderEdit->setText(QString::number(v.vBorder));
    m_viewHSpeedEdit->setText(QString::number(v.hSpeed));
    m_viewVSpeedEdit->setText(QString::number(v.vSpeed));
    m_updatingUi = false;
}

void RoomEditorForm::refreshPhysicsTab() {
    if (!m_physWorldCheck) return;
    m_updatingUi = true;
    m_physWorldCheck->setChecked(m_room.physicsWorld);
    m_physPropsGroup->setEnabled(m_room.physicsWorld);
    m_physGravXEdit->setText(QString::number(m_room.physicsGravityX, 'g', 5));
    m_physGravYEdit->setText(QString::number(m_room.physicsGravityY, 'g', 5));
    m_physPixToMEdit->setText(QString::number(m_room.physicsPixToMeters, 'g', 5));
    m_updatingUi = false;
}

void RoomEditorForm::refreshCanvasAndMinimap() {
    if (m_canvas) m_canvas->update();
    if (m_minimap) m_minimap->update();
}

void RoomEditorForm::updateStatusBar(int roomX, int roomY, const QString& hoverDesc, const QString& idDesc) {
    m_statX->setText(QStringLiteral("x: %1").arg(roomX));
    m_statY->setText(QStringLiteral("y: %1").arg(roomY));
    m_statObj->setText(hoverDesc);
    m_statId->setText(idDesc);
    if (hoverDesc.isEmpty()) {
        if (qRound(m_zoom * 100.0) == 100) {
            m_statStatus->setText(tr("Press C to highlight objects with creation code"));
        } else {
            m_statStatus->setText(tr("Zoom: %1%  |  Press C to highlight objects with creation code")
                                      .arg(qRound(m_zoom * 100.0)));
        }
    } else {
        m_statStatus->setText(tr("Zoom: %1%").arg(qRound(m_zoom * 100.0)));
    }
}

void RoomEditorForm::pushUndoSnapshot() {
    m_undoStack.append({m_room.instances, m_room.tiles});
    if (m_undoStack.size() > 64) m_undoStack.removeFirst();
    m_actUndo->setEnabled(true);
}

void RoomEditorForm::performUndo() {
    if (m_undoStack.isEmpty()) return;
    const UndoState st = m_undoStack.takeLast();
    m_room.instances = st.instances;
    m_room.tiles = st.tiles;
    m_selectedInstances.clear();
    m_primaryInstance = -1;
    m_selectedTile = -1;
    for (const auto& t : m_room.tiles) {
        if (!m_tileLayers.contains(t.depth)) m_tileLayers.append(t.depth);
    }
    refreshTileLayersCombo();
    m_actUndo->setEnabled(!m_undoStack.isEmpty());
    setDirty(true);
    refreshObjectTabInspector();
    refreshCanvasAndMinimap();
}

QSize RoomEditorForm::canvasViewportSize() const {
    return m_canvas ? m_canvas->size() : QSize();
}

void RoomEditorForm::centerRoomInViewport() {
    if (!m_canvas || m_canvas->width() <= 1 || m_canvas->height() <= 1) return;
    const double rw = qMax(1, m_room.width) * m_zoom;
    const double rh = qMax(1, m_room.height) * m_zoom;
    m_pan = QPointF(std::floor((m_canvas->width() - rw) * 0.5),
                    std::floor((m_canvas->height() - rh) * 0.5));
    m_panInitialized = true;
    syncCanvasScrollBars();
    refreshCanvasAndMinimap();
}

void RoomEditorForm::syncCanvasScrollBars() {
    if (!m_canvas || !m_hScroll || !m_vScroll) return;
    const int vpW = m_canvas->width();
    const int vpH = m_canvas->height();
    const int roomW = int(std::ceil(qMax(1, m_room.width) * m_zoom));
    const int roomH = int(std::ceil(qMax(1, m_room.height) * m_zoom));

    const bool needH = (roomW + 32 > vpW) || (m_pan.x() < -8.0) || (m_pan.x() + roomW > vpW + 8.0);
    const bool needV = (roomH + 32 > vpH) || (m_pan.y() < -8.0) || (m_pan.y() + roomH > vpH + 8.0);

    m_syncingScrollBars = true;
    m_hScroll->setVisible(needH);
    m_vScroll->setVisible(needV);
    if (needH) {
        const int minX = qMin(-64, int(std::floor(-m_pan.x())) - 64);
        const int maxX = qMax(roomW - vpW + 64, int(std::ceil(-m_pan.x())) + 64);
        m_hScroll->setRange(minX, qMax(minX, maxX));
        m_hScroll->setPageStep(qMax(16, vpW));
        m_hScroll->setValue(qRound(-m_pan.x()));
    }
    if (needV) {
        const int minY = qMin(-64, int(std::floor(-m_pan.y())) - 64);
        const int maxY = qMax(roomH - vpH + 64, int(std::ceil(-m_pan.y())) + 64);
        m_vScroll->setRange(minY, qMax(minY, maxY));
        m_vScroll->setPageStep(qMax(16, vpH));
        m_vScroll->setValue(qRound(-m_pan.y()));
    }
    m_syncingScrollBars = false;
}

void RoomEditorForm::setZoomAround(double z, const QPointF& viewportAnchor, const QPointF& roomAnchor) {
    m_zoom = qBound(0.125, z, 8.0);
    m_pan = viewportAnchor - roomAnchor * m_zoom;
    m_panInitialized = true;
    syncCanvasScrollBars();
    refreshCanvasAndMinimap();
    m_statStatus->setText(tr("Zoom: %1%").arg(qRound(m_zoom * 100.0)));
}

void RoomEditorForm::setZoom(double z) {
    if (m_canvas && m_canvas->width() > 1 && m_canvas->height() > 1) {
        const QPointF center(m_canvas->width() * 0.5, m_canvas->height() * 0.5);
        const QPointF roomCenter = (center - m_pan) / m_zoom;
        setZoomAround(z, center, roomCenter);
    } else {
        m_zoom = qBound(0.125, z, 8.0);
        refreshCanvasAndMinimap();
    }
}

quint32 RoomEditorForm::allocateInstanceId() {
    return m_nextInstId++;
}

quint32 RoomEditorForm::allocateTileId() {
    return m_nextTileId++;
}

QString RoomEditorForm::generateInstanceName() const {
    const quint32 r = QRandomGenerator::global()->generate();
    return QStringLiteral("inst_%1").arg(r, 8, 16, QLatin1Char('0')).toUpper();
}

QString RoomEditorForm::generateTileName() const {
    const quint32 r = QRandomGenerator::global()->generate();
    return QStringLiteral("tile_%1").arg(r, 8, 16, QLatin1Char('0')).toUpper();
}

void RoomEditorForm::onChooseActiveObject() {
    QMenu* menu = buildResourcePickerMenu(
        m_project, ResourceCategory::Objects, tr("<select and move>"),
        [this](const QString& picked) {
            m_activeObjName = picked;
            m_objNamePanel->setText(picked.isEmpty() ? tr("<select and move>") : picked);
            refreshObjectTabInspector();
        },
        this);
    menu->exec(QCursor::pos());
    menu->deleteLater();
}

void RoomEditorForm::onChooseActiveTileset() {
    QMenu* menu = buildResourcePickerMenu(
        m_project, ResourceCategory::Backgrounds, tr("<select and move>"),
        [this](const QString& picked) {
            m_activeTileset = picked;
            m_tilesetNamePanel->setText(picked.isEmpty() ? tr("<select and move>") : picked);
            const BackgroundResource* bg = (m_project && !picked.isEmpty()) ? m_project->backgrounds.findByName(picked) : nullptr;
            m_tileSelector->setBackground(bg);
            m_selectedTileRect = m_tileSelector->selectedRect();
        },
        this);
    menu->exec(QCursor::pos());
    menu->deleteLater();
}

void RoomEditorForm::onChooseBackgroundResource() {
    QMenu* menu = buildResourcePickerMenu(
        m_project, ResourceCategory::Backgrounds, tr("<no image>"),
        [this](const QString& picked) {
            auto& bg = m_room.backgrounds[m_selectedBgIndex];
            bg.bgName = picked;
            if (!picked.isEmpty()) bg.visible = true;
            setDirty(true);
            refreshBackgroundsTab();
            if (QListWidgetItem* it = m_bgList->item(m_selectedBgIndex)) {
                it->setFont(SkinManager::uiFont(bg.visible));
            }
            refreshCanvasAndMinimap();
        },
        this);
    menu->exec(QCursor::pos());
    menu->deleteLater();
}

void RoomEditorForm::onChooseViewFollowObject() {
    QMenu* menu = buildResourcePickerMenu(
        m_project, ResourceCategory::Objects, tr("<no object>"),
        [this](const QString& picked) {
            m_room.views[m_selectedViewIndex].followObjName = picked;
            setDirty(true);
            refreshViewsTab();
        },
        this);
    menu->exec(QCursor::pos());
    menu->deleteLater();
}

void RoomEditorForm::onEditRoomCreationCode(int jumpLine1Based, int jumpColumn1Based) {
    if (!m_trackedName) m_trackedName = std::make_shared<QString>(m_originalName);
    const QString rmDisplay = m_nameEdit->text().trimmed().isEmpty() ? m_room.name : m_nameEdit->text().trimmed();
    QPointer<RoomEditorForm> self(this);
    std::shared_ptr<QString> trackedName = m_trackedName;

    CodeEditorLaunchRequest req;
    req.resourceKey = QStringLiteral("code:room:%1:creation").arg(*trackedName);
    req.title = tr("Creation Code for Room: %1").arg(rmDisplay);
    req.initialCode = m_room.creationCode;
    req.initialWhoName = QStringLiteral("self");
    req.showAppliesTo = false;
    req.ownerCategory = ResourceCategory::Rooms;
    req.ownerTrackedName = trackedName;
    req.parentEditor = this;
    req.onParentCommit = [self](const QString& code, const QString&) {
        if (self) {
            self->m_room.creationCode = code;
            self->setDirty(true);
        }
    };
    req.onLiveOverlay = [self, trackedName](Project& snapshot, const QString& code, const QString&) {
        const QString targetName = self ? self->resolvedLiveName(snapshot) : *trackedName;
        if (auto* rm = snapshot.rooms.findByName(targetName)) {
            rm->creationCode = code;
        }
    };
    req.jumpLine1Based = jumpLine1Based;
    req.jumpColumn1Based = jumpColumn1Based;
    emit openCodeEditorRequested(req);
}

void RoomEditorForm::openRoomCreationCodeAt(int line1Based, int column1Based) {
    onEditRoomCreationCode(line1Based, column1Based);
}

void RoomEditorForm::onOpenInstanceOrder() {
    InstanceOrderDialog dlg(m_room.instances, m_project, m_settings, this);
    if (dlg.exec() == QDialog::Accepted) {
        pushUndoSnapshot();
        m_room.instances = dlg.resultInstances();
        m_selectedInstances.clear();
        m_primaryInstance = -1;
        setDirty(true);
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
        if (!dlg.requestedOpenObject().isEmpty()) {
            emit openResourceRequested(ResourceCategory::Objects, dlg.requestedOpenObject());
        }
    }
}

void RoomEditorForm::onClearRoom() {
    const bool onTiles = (activeTabIndex() == 2);
    const QString msg = onTiles ? tr("Clear all unlocked tiles on the current layer?")
                                : tr("Clear all unlocked object instances from the room?");
    if (VclMessageBox::question(this, tr("Clear"), msg) != QMessageBox::Yes) return;
    pushUndoSnapshot();
    if (onTiles) {
        for (int i = m_room.tiles.size() - 1; i >= 0; --i) {
            if (!m_room.tiles[i].locked && m_room.tiles[i].depth == m_activeTileDepth) {
                m_room.tiles.removeAt(i);
            }
        }
        m_selectedTile = -1;
    } else {
        for (int i = m_room.instances.size() - 1; i >= 0; --i) {
            if (!m_room.instances[i].locked) m_room.instances.removeAt(i);
        }
        m_selectedInstances.clear();
        m_primaryInstance = -1;
    }
    setDirty(true);
    refreshObjectTabInspector();
    refreshCanvasAndMinimap();
}

void RoomEditorForm::onShiftRoom() {
    int dx = 0;
    int dy = 0;
    if (!ProvideValuesDialog::askTwo(this, tr("Shift"),
                                     {tr("Horizontal shift:"), 0, -99999, 99999},
                                     {tr("Vertical shift:"), 0, -99999, 99999},
                                     &dx, &dy)) {
        return;
    }
    if (dx == 0 && dy == 0) return;
    pushUndoSnapshot();
    const bool onTiles = (activeTabIndex() == 2);
    if (onTiles) {
        for (auto& t : m_room.tiles) {
            if (!t.locked && t.depth == m_activeTileDepth) {
                t.x += dx;
                t.y += dy;
            }
        }
    } else {
        for (auto& inst : m_room.instances) {
            if (!inst.locked) {
                inst.x += dx;
                inst.y += dy;
            }
        }
    }
    setDirty(true);
    refreshObjectTabInspector();
    refreshCanvasAndMinimap();
}

void RoomEditorForm::onLockAll(bool lock) {
    pushUndoSnapshot();
    if (activeTabIndex() == 2) {
        for (auto& t : m_room.tiles) {
            if (t.depth == m_activeTileDepth) t.locked = lock;
        }
    } else {
        for (auto& inst : m_room.instances) inst.locked = lock;
    }
    setDirty(true);
    refreshCanvasAndMinimap();
}

void RoomEditorForm::onSortInstances(bool byX) {
    pushUndoSnapshot();
    if (activeTabIndex() == 2) {
        QVector<int> layerIndices;
        QVector<RoomTile> layerTiles;
        for (int i = 0; i < m_room.tiles.size(); ++i) {
            if (m_room.tiles[i].depth == m_activeTileDepth) {
                layerIndices.append(i);
                layerTiles.append(m_room.tiles[i]);
            }
        }
        std::stable_sort(layerTiles.begin(), layerTiles.end(),
                         [byX](const RoomTile& a, const RoomTile& b) {
                             return byX ? (a.x < b.x) : (a.y < b.y);
                         });
        for (int i = 0; i < layerIndices.size(); ++i) {
            m_room.tiles[layerIndices[i]] = layerTiles[i];
        }
        m_selectedTile = -1;
    } else {
        std::stable_sort(m_room.instances.begin(), m_room.instances.end(),
                         [byX](const RoomInstance& a, const RoomInstance& b) {
                             return byX ? (a.x < b.x) : (a.y < b.y);
                         });
        m_selectedInstances.clear();
        m_primaryInstance = -1;
    }
    setDirty(true);
    refreshCanvasAndMinimap();
}

void RoomEditorForm::showInstanceContextMenu(const QPoint& globalPos, const QPoint& roomPos, int hitIdx) {
    QMenu menu(this);
    const bool hasHit = (hitIdx >= 0 && hitIdx < m_room.instances.size());
    if (hasHit) {
        if (!m_selectedInstances.contains(hitIdx)) {
            m_selectedInstances.clear();
            m_selectedInstances.insert(hitIdx);
        }
        m_primaryInstance = hitIdx;
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    }

    QAction* actDel = menu.addAction(tr("Delete"));
    actDel->setEnabled(hasHit && !m_room.instances[hitIdx].locked);
    connect(actDel, &QAction::triggered, this, &RoomEditorForm::deleteSelectedEntities);

    QAction* actDelAll = menu.addAction(tr("Delete All Objects Under Cursor"));
    actDelAll->setEnabled(hasHit);
    connect(actDelAll, &QAction::triggered, this, [this, roomPos]() {
        pushUndoSnapshot();
        for (int i = m_room.instances.size() - 1; i >= 0; --i) {
            if (!m_room.instances[i].locked && hitTestInstance(m_project, m_room.instances[i], roomPos)) {
                m_room.instances.removeAt(i);
            }
        }
        m_selectedInstances.clear();
        m_primaryInstance = -1;
        setDirty(true);
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    });

    menu.addSeparator();

    QAction* actEditObj = menu.addAction(tr("Edit Object"));
    actEditObj->setEnabled(hasHit);
    connect(actEditObj, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx >= 0 && hitIdx < m_room.instances.size()) {
            emit openResourceRequested(ResourceCategory::Objects, m_room.instances[hitIdx].objName);
        }
    });

    QAction* actCode = menu.addAction(tr("Creation Code..."));
    actCode->setEnabled(hasHit);
    connect(actCode, &QAction::triggered, this, [this, hitIdx]() { editInstanceCreationCode(hitIdx); });

    QAction* actProps = menu.addAction(tr("Instance Properties"));
    actProps->setEnabled(hasHit && m_profile.hasRoomInstanceTransforms);
    connect(actProps, &QAction::triggered, this, [this, hitIdx]() { editInstanceProperties(hitIdx); });

    menu.addSeparator();

    QAction* actPos = menu.addAction(tr("Change Position..."));
    actPos->setEnabled(hasHit && !m_room.instances[hitIdx].locked);
    connect(actPos, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx < 0 || hitIdx >= m_room.instances.size()) return;
        int nx = m_room.instances[hitIdx].x;
        int ny = m_room.instances[hitIdx].y;
        if (ProvideValuesDialog::askTwo(this, tr("Change Position"),
                                        {tr("X:"), nx, -999999, 999999},
                                        {tr("Y:"), ny, -999999, 999999},
                                        &nx, &ny)) {
            pushUndoSnapshot();
            m_room.instances[hitIdx].x = nx;
            m_room.instances[hitIdx].y = ny;
            setDirty(true);
            refreshObjectTabInspector();
            refreshCanvasAndMinimap();
        }
    });

    QAction* actSnap = menu.addAction(tr("Snap to Grid"));
    actSnap->setEnabled(hasHit && !m_room.instances[hitIdx].locked);
    connect(actSnap, &QAction::triggered, this, [this]() {
        pushUndoSnapshot();
        const int hs = qMax(1, m_room.hSnap);
        const int vs = qMax(1, m_room.vSnap);
        for (int idx : m_selectedInstances) {
            if (idx >= 0 && idx < m_room.instances.size() && !m_room.instances[idx].locked) {
                m_room.instances[idx].x = qRound(double(m_room.instances[idx].x) / hs) * hs;
                m_room.instances[idx].y = qRound(double(m_room.instances[idx].y) / vs) * vs;
            }
        }
        setDirty(true);
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    });

    menu.addSeparator();

    QAction* actCopy = menu.addAction(tr("Copy Selection"));
    actCopy->setEnabled(!m_selectedInstances.isEmpty());
    connect(actCopy, &QAction::triggered, this, &RoomEditorForm::copySelectedInstances);

    QAction* actPaste = menu.addAction(tr("Paste Selection"));
    actPaste->setEnabled(!m_clipboardInstances.isEmpty());
    connect(actPaste, &QAction::triggered, this, [this, roomPos]() { pasteClipboardInstances(roomPos); });

    menu.addSeparator();

    QAction* actBack = menu.addAction(tr("Send to Back"));
    actBack->setEnabled(hasHit);
    connect(actBack, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx <= 0 || hitIdx >= m_room.instances.size()) return;
        pushUndoSnapshot();
        RoomInstance inst = m_room.instances.takeAt(hitIdx);
        m_room.instances.prepend(inst);
        m_selectedInstances = {0};
        m_primaryInstance = 0;
        setDirty(true);
        refreshCanvasAndMinimap();
    });

    QAction* actFront = menu.addAction(tr("Bring to Front"));
    actFront->setEnabled(hasHit);
    connect(actFront, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx < 0 || hitIdx >= m_room.instances.size() - 1) return;
        pushUndoSnapshot();
        RoomInstance inst = m_room.instances.takeAt(hitIdx);
        m_room.instances.append(inst);
        const int last = m_room.instances.size() - 1;
        m_selectedInstances = {last};
        m_primaryInstance = last;
        setDirty(true);
        refreshCanvasAndMinimap();
    });

    menu.addSeparator();

    QAction* actLock = menu.addAction(tr("Locked"));
    actLock->setCheckable(true);
    actLock->setEnabled(hasHit);
    if (hasHit) actLock->setChecked(m_room.instances[hitIdx].locked);
    connect(actLock, &QAction::toggled, this, [this, hitIdx](bool lk) {
        if (hitIdx >= 0 && hitIdx < m_room.instances.size()) {
            m_room.instances[hitIdx].locked = lk;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });

    menu.addSeparator();

    QAction* actRename = menu.addAction(tr("Rename Object Instance"));
    actRename->setEnabled(hasHit);
    connect(actRename, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx < 0 || hitIdx >= m_room.instances.size()) return;
        VclTextPromptDialog dlg(tr("Rename Object Instance"), tr("New Instance Name:"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            m_room.instances[hitIdx].name = dlg.text().trimmed();
            setDirty(true);
        }
    });

    QAction* actCopyName = menu.addAction(tr("Copy Instance Name"));
    actCopyName->setEnabled(hasHit);
    connect(actCopyName, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx >= 0 && hitIdx < m_room.instances.size()) {
            const auto& inst = m_room.instances[hitIdx];
            QApplication::clipboard()->setText(inst.name.isEmpty() ? QString::number(inst.id) : inst.name);
        }
    });

    auto& kb = KeyBindingsRuntime::instance();
    const QString formId = QStringLiteral("RoomForm");
    kb.applyPopupAction(formId, QStringLiteral("ObjectDelete1"), actDel, QStringLiteral("D"), QKeySequence(Qt::ALT | Qt::Key_D));
    kb.applyPopupAction(formId, QStringLiteral("ObjectDeleteAll1"), actDelAll, QStringLiteral("A"));
    kb.applyPopupAction(formId, QStringLiteral("EditObject1"), actEditObj, QStringLiteral("E"));
    kb.applyPopupAction(formId, QStringLiteral("ObjectCreationCode1"), actCode, QStringLiteral("C"));
    kb.applyPopupAction(formId, QStringLiteral("InstanceProperties1"), actProps, QStringLiteral("I"));
    kb.applyPopupAction(formId, QStringLiteral("ChangePosition1"), actPos, QStringLiteral("P"));
    kb.applyPopupAction(formId, QStringLiteral("SnaptoGrid1"), actSnap, QStringLiteral("S"));
    kb.applyPopupAction(formId, QStringLiteral("CopySelection1"), actCopy, QStringLiteral("O"));
    kb.applyPopupAction(formId, QStringLiteral("PasteSelection1"), actPaste, QStringLiteral("T"));
    kb.applyPopupAction(formId, QStringLiteral("ObjectSendtoBack1"), actBack, QStringLiteral("B"));
    kb.applyPopupAction(formId, QStringLiteral("ObjectBringtoFront1"), actFront, QStringLiteral("F"));
    kb.applyPopupAction(formId, QStringLiteral("ObjectLock1"), actLock, QStringLiteral("L"));
    kb.applyPopupAction(formId, QStringLiteral("ObjectName1"), actRename, QStringLiteral("R"));
    kb.applyPopupAction(formId, QStringLiteral("CopyInstanceName1"), actCopyName, QStringLiteral("y"));
    KeyBindingsRuntime::ensureMenuAutoMnemonics(&menu);

    menu.exec(globalPos);
}

void RoomEditorForm::showTileContextMenu(const QPoint& globalPos, const QPoint& roomPos, int hitIdx) {
    QMenu menu(this);
    const bool hasHit = (hitIdx >= 0 && hitIdx < m_room.tiles.size());
    if (hasHit) {
        m_selectedTile = hitIdx;
        refreshCanvasAndMinimap();
    }

    QAction* actDel = menu.addAction(tr("Delete"));
    actDel->setEnabled(hasHit && !m_room.tiles[hitIdx].locked);
    connect(actDel, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx >= 0 && hitIdx < m_room.tiles.size() && !m_room.tiles[hitIdx].locked) {
            pushUndoSnapshot();
            m_room.tiles.removeAt(hitIdx);
            m_selectedTile = -1;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });

    QAction* actDelAll = menu.addAction(tr("Delete All Tiles Under Cursor"));
    actDelAll->setEnabled(hasHit);
    connect(actDelAll, &QAction::triggered, this, [this, roomPos]() {
        pushUndoSnapshot();
        for (int i = m_room.tiles.size() - 1; i >= 0; --i) {
            const auto& t = m_room.tiles[i];
            if (!t.locked && t.depth == m_activeTileDepth &&
                tileWorldRect(t).contains(roomPos)) {
                m_room.tiles.removeAt(i);
            }
        }
        m_selectedTile = -1;
        setDirty(true);
        refreshCanvasAndMinimap();
    });

    menu.addSeparator();

    QAction* actProps = menu.addAction(tr("Tile Properties"));
    actProps->setEnabled(hasHit && m_profile.hasRoomInstanceTransforms);
    connect(actProps, &QAction::triggered, this, [this, hitIdx]() { editTileProperties(hitIdx); });

    QAction* actPos = menu.addAction(tr("Change Position..."));
    actPos->setEnabled(hasHit && !m_room.tiles[hitIdx].locked);
    connect(actPos, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx < 0 || hitIdx >= m_room.tiles.size()) return;
        int nx = m_room.tiles[hitIdx].x;
        int ny = m_room.tiles[hitIdx].y;
        if (ProvideValuesDialog::askTwo(this, tr("Change Tile Position"),
                                        {tr("X:"), nx, -999999, 999999},
                                        {tr("Y:"), ny, -999999, 999999},
                                        &nx, &ny)) {
            pushUndoSnapshot();
            m_room.tiles[hitIdx].x = nx;
            m_room.tiles[hitIdx].y = ny;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });

    QAction* actSnap = menu.addAction(tr("Snap to Grid"));
    actSnap->setEnabled(hasHit && !m_room.tiles[hitIdx].locked);
    connect(actSnap, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx < 0 || hitIdx >= m_room.tiles.size()) return;
        pushUndoSnapshot();
        const int hs = qMax(1, m_room.hSnap);
        const int vs = qMax(1, m_room.vSnap);
        m_room.tiles[hitIdx].x = qRound(double(m_room.tiles[hitIdx].x) / hs) * hs;
        m_room.tiles[hitIdx].y = qRound(double(m_room.tiles[hitIdx].y) / vs) * vs;
        setDirty(true);
        refreshCanvasAndMinimap();
    });

    menu.addSeparator();

    QAction* actLock = menu.addAction(tr("Locked"));
    actLock->setCheckable(true);
    actLock->setEnabled(hasHit);
    if (hasHit) actLock->setChecked(m_room.tiles[hitIdx].locked);
    connect(actLock, &QAction::toggled, this, [this, hitIdx](bool lk) {
        if (hitIdx >= 0 && hitIdx < m_room.tiles.size()) {
            m_room.tiles[hitIdx].locked = lk;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
    });

    QAction* actRename = menu.addAction(tr("Rename Tile Instance"));
    actRename->setEnabled(hasHit);
    connect(actRename, &QAction::triggered, this, [this, hitIdx]() {
        if (hitIdx < 0 || hitIdx >= m_room.tiles.size()) return;
        VclTextPromptDialog dlg(tr("Rename Tile Instance"), tr("New Tile Name:"), this);
        if (dlg.exec() == QDialog::Accepted && !dlg.text().trimmed().isEmpty()) {
            m_room.tiles[hitIdx].name = dlg.text().trimmed();
            setDirty(true);
        }
    });

    auto& kb = KeyBindingsRuntime::instance();
    const QString formId = QStringLiteral("RoomForm");
    kb.applyPopupAction(formId, QStringLiteral("TileDelete1"), actDel, QStringLiteral("D"));
    kb.applyPopupAction(formId, QStringLiteral("TileDeleteAll1"), actDelAll, QStringLiteral("A"));
    kb.applyPopupAction(formId, QStringLiteral("TileProperties1"), actProps, QStringLiteral("T"));
    kb.applyPopupAction(formId, QStringLiteral("TileChangePosition2"), actPos, QStringLiteral("C"));
    kb.applyPopupAction(formId, QStringLiteral("TileSnapToGrid1"), actSnap, QStringLiteral("S"));
    kb.applyPopupAction(formId, QStringLiteral("TileLocked1"), actLock, QStringLiteral("L"));
    kb.applyPopupAction(formId, QStringLiteral("RenameTileInstance1"), actRename, QStringLiteral("R"));
    KeyBindingsRuntime::ensureMenuAutoMnemonics(&menu);

    menu.exec(globalPos);
}

void RoomEditorForm::editInstanceCreationCode(int instIdx, int jumpLine1Based, int jumpColumn1Based) {
    if (instIdx < 0 || instIdx >= m_room.instances.size()) return;
    if (!m_trackedName) m_trackedName = std::make_shared<QString>(m_originalName);
    const auto& inst = m_room.instances[instIdx];
    const quint32 instId = inst.id;
    const QString idStr = inst.name.isEmpty() ? QString::number(inst.id) : inst.name;
    QPointer<RoomEditorForm> self(this);
    std::shared_ptr<QString> trackedName = m_trackedName;

    CodeEditorLaunchRequest req;
    req.resourceKey = QStringLiteral("code:room:%1:inst:%2").arg(*trackedName).arg(instId);
    req.title = tr("Creation Code: %1 (%2)").arg(inst.objName, idStr);
    req.initialCode = inst.creationCode;
    req.initialWhoName = QStringLiteral("self");
    req.showAppliesTo = false;
    req.ownerCategory = ResourceCategory::Rooms;
    req.ownerTrackedName = trackedName;
    req.parentEditor = this;
    req.onParentCommit = [self, instId](const QString& code, const QString&) {
        if (!self) return;
        for (auto& cur : self->m_room.instances) {
            if (cur.id == instId) {
                self->pushUndoSnapshot();
                cur.creationCode = code;
                self->setDirty(true);
                self->refreshCanvasAndMinimap();
                break;
            }
        }
    };
    req.onLiveOverlay = [self, trackedName, instId](Project& snapshot, const QString& code, const QString&) {
        const QString targetName = self ? self->resolvedLiveName(snapshot) : *trackedName;
        if (auto* rm = snapshot.rooms.findByName(targetName)) {
            for (auto& cur : rm->instances) {
                if (cur.id == instId) {
                    cur.creationCode = code;
                    break;
                }
            }
        }
    };
    req.jumpLine1Based = jumpLine1Based;
    req.jumpColumn1Based = jumpColumn1Based;
    emit openCodeEditorRequested(req);
}

void RoomEditorForm::openInstanceCreationCodeAt(quint32 instanceId, int line1Based, int column1Based) {
    for (int i = 0; i < m_room.instances.size(); ++i) {
        if (m_room.instances[i].id == instanceId) {
            editInstanceCreationCode(i, line1Based, column1Based);
            return;
        }
    }
}

void RoomEditorForm::editInstanceProperties(int instIdx) {
    if (instIdx < 0 || instIdx >= m_room.instances.size()) return;
    auto& inst = m_room.instances[instIdx];
    InstancePropertiesDialog dlg(tr("Instance Properties: %1").arg(inst.objName),
                                 inst.scaleX, inst.scaleY, inst.rotation, inst.colour, true, this);
    if (dlg.exec() == QDialog::Accepted) {
        pushUndoSnapshot();
        inst.scaleX = dlg.scaleX();
        inst.scaleY = dlg.scaleY();
        inst.rotation = dlg.rotation();
        inst.colour = dlg.colourArgb();
        setDirty(true);
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    }
}

void RoomEditorForm::editTileProperties(int tileIdx) {
    if (tileIdx < 0 || tileIdx >= m_room.tiles.size()) return;
    auto& tile = m_room.tiles[tileIdx];
    InstancePropertiesDialog dlg(tr("Tile Properties: %1").arg(tile.bgName),
                                 tile.scaleX, tile.scaleY, 0.0, tile.colour, false, this);
    if (dlg.exec() == QDialog::Accepted) {
        pushUndoSnapshot();
        tile.scaleX = dlg.scaleX();
        tile.scaleY = dlg.scaleY();
        tile.colour = dlg.colourArgb();
        setDirty(true);
        refreshCanvasAndMinimap();
    }
}

void RoomEditorForm::copySelectedInstances() {
    m_clipboardInstances.clear();
    QList<int> sorted = m_selectedInstances.values();
    std::sort(sorted.begin(), sorted.end());
    for (int idx : sorted) {
        if (idx >= 0 && idx < m_room.instances.size()) {
            m_clipboardInstances.append(m_room.instances[idx]);
        }
    }
}

void RoomEditorForm::pasteClipboardInstances(const QPoint& nearRoomPos) {
    if (m_clipboardInstances.isEmpty()) return;
    pushUndoSnapshot();
    const int baseX = m_clipboardInstances.first().x;
    const int baseY = m_clipboardInstances.first().y;
    QVector<RoomInstance> copies;
    copies.reserve(m_clipboardInstances.size());
    QVector<QPoint> dropPoints;
    dropPoints.reserve(m_clipboardInstances.size());
    for (RoomInstance copy : m_clipboardInstances) {
        copy.x = nearRoomPos.x() + (copy.x - baseX);
        copy.y = nearRoomPos.y() + (copy.y - baseY);
        copy.id = allocateInstanceId();
        copy.name = generateInstanceName();
        copy.locked = false;
        dropPoints.append(QPoint(copy.x, copy.y));
        copies.append(std::move(copy));
    }
    if (m_deleteUnderlyingObjCheck && m_deleteUnderlyingObjCheck->isChecked()) {
        for (int i = m_room.instances.size() - 1; i >= 0; --i) {
            const auto& existing = m_room.instances[i];
            if (existing.locked) continue;
            for (const QPoint& pt : dropPoints) {
                if (instanceUnderliesPoint(m_project, existing, pt)) {
                    m_room.instances.removeAt(i);
                    break;
                }
            }
        }
    }
    m_selectedInstances.clear();
    for (RoomInstance& copy : copies) {
        m_room.instances.append(std::move(copy));
        m_primaryInstance = m_room.instances.size() - 1;
        m_selectedInstances.insert(m_primaryInstance);
    }
    setDirty(true);
    refreshObjectTabInspector();
    refreshCanvasAndMinimap();
}

void RoomEditorForm::deleteSelectedEntities() {
    if (activeTabIndex() == 2) {
        if (m_selectedTile >= 0 && m_selectedTile < m_room.tiles.size() &&
            !m_room.tiles[m_selectedTile].locked &&
            m_room.tiles[m_selectedTile].depth == m_activeTileDepth) {
            pushUndoSnapshot();
            m_room.tiles.removeAt(m_selectedTile);
            m_selectedTile = -1;
            setDirty(true);
            refreshCanvasAndMinimap();
        }
        return;
    }
    if (m_selectedInstances.isEmpty()) return;
    QList<int> sorted = m_selectedInstances.values();
    std::sort(sorted.begin(), sorted.end(), std::greater<int>());
    bool removedAny = false;
    for (int idx : sorted) {
        if (idx >= 0 && idx < m_room.instances.size() && !m_room.instances[idx].locked) {
            if (!removedAny) pushUndoSnapshot();
            m_room.instances.removeAt(idx);
            removedAny = true;
        }
    }
    if (removedAny) {
        m_selectedInstances.clear();
        m_primaryInstance = -1;
        setDirty(true);
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    }
}

bool RoomEditorForm::validateAndCommit() {
    const QString trimmed = m_nameEdit->text().trimmed();
    if (trimmed.isEmpty()) {
        VclMessageBox::warning(this, tr("Room Properties"), tr("Room name cannot be empty."));
        setActiveTab(1);
        m_nameEdit->setFocus();
        return false;
    }
    if (m_project && trimmed != m_originalName && m_project->resourceNameExists(trimmed)) {
        VclMessageBox::warning(this, tr("Room Properties"),
                             tr("A resource named '%1' already exists.").arg(trimmed));
        setActiveTab(1);
        m_nameEdit->setFocus();
        return false;
    }

    m_room.name = trimmed;
    m_room.width = qMax(1, m_widthEdit->text().toInt());
    m_room.height = qMax(1, m_heightEdit->text().toInt());
    m_room.speed = qMax(1, m_speedEdit->text().toInt());
    m_room.hSnap = qMax(1, m_hSnapEdit->text().toInt());
    m_room.vSnap = qMax(1, m_vSnapEdit->text().toInt());

    // Save makerSettings
    m_room.makerSettings.isSet = true;
    m_room.makerSettings.editorWidth = width();
    m_room.makerSettings.editorHeight = height();
    m_room.makerSettings.showGrid = m_showGrid;
    m_room.makerSettings.showObjects = m_showObjects;
    m_room.makerSettings.showTiles = m_showTiles;
    m_room.makerSettings.showBackgrounds = m_showBackgrounds;
    m_room.makerSettings.showForegrounds = m_showForegrounds;
    m_room.makerSettings.showViews = m_showViews;
    m_room.makerSettings.deleteUnderlyingObjects = m_deleteUnderlyingObjCheck->isChecked();
    m_room.makerSettings.deleteUnderlyingTiles = m_deleteUnderlyingTileCheck->isChecked();
    m_room.makerSettings.currentTab = activeTabIndex();
    m_room.makerSettings.scrollX = qRound(-m_pan.x());
    m_room.makerSettings.scrollY = qRound(-m_pan.y());

    const QString prevName = m_originalName;
    emit roomCommitted(prevName, m_room);
    m_originalName = m_room.name;
    if (m_trackedName) *m_trackedName = m_room.name;
    return true;
}

QString RoomEditorForm::resolvedLiveName(const Project& snapshot) const {
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && snapshot.rooms.findByName(cand)) {
        return cand;
    }
    return m_originalName;
}

void RoomEditorForm::applyLiveEditsTo(Project& snapshot) const {
    QString targetName = m_originalName;
    const QString cand = m_nameEdit->text().trimmed();
    if (!cand.isEmpty() && cand != m_originalName && !snapshot.resourceNameExists(cand)) {
        if (snapshot.renameResource(ResourceCategory::Rooms, m_originalName, cand)) {
            targetName = cand;
        }
    }
    if (auto* dst = snapshot.rooms.findByName(targetName)) {
        RoomResource live = m_room;
        live.name = targetName;
        live.width = qMax(1, m_widthEdit->text().toInt());
        live.height = qMax(1, m_heightEdit->text().toInt());
        live.speed = qMax(1, m_speedEdit->text().toInt());
        live.hSnap = qMax(1, m_hSnapEdit->text().toInt());
        live.vSnap = qMax(1, m_vSnapEdit->text().toInt());
        *dst = std::move(live);
    }
}

void RoomEditorForm::onProjectResourceRenamed(ResourceCategory cat,
                                              const QString& oldName,
                                              const QString& newName) {
    if (cat == ResourceCategory::Rooms && oldName == m_originalName) {
        const bool nameMatchesOrig = (m_nameEdit->text().trimmed() == m_originalName);
        m_originalName = newName;
        m_room.name = newName;
        if (m_trackedName) *m_trackedName = newName;
        if (nameMatchesOrig) {
            m_updatingUi = true;
            m_nameEdit->setText(newName);
            m_updatingUi = false;
        }
        setWindowTitle(tr("Room Properties: %1").arg(newName));
        setResourceKey(QStringLiteral("res:%1:%2").arg(static_cast<int>(ResourceCategory::Rooms)).arg(newName));
        return;
    }

    if (cat == ResourceCategory::Objects) {
        for (auto& inst : m_room.instances) {
            if (inst.objName == oldName) inst.objName = newName;
        }
        for (auto& v : m_room.views) {
            if (v.followObjName == oldName) v.followObjName = newName;
        }
        for (auto& inst : m_clipboardInstances) {
            if (inst.objName == oldName) inst.objName = newName;
        }
        for (auto& u : m_undoStack) {
            for (auto& inst : u.instances) {
                if (inst.objName == oldName) inst.objName = newName;
            }
        }
        if (m_activeObjName == oldName) {
            m_activeObjName = newName;
            if (m_objNamePanel) m_objNamePanel->setText(newName);
        }
        refreshObjectTabInspector();
        refreshViewsTab();
        refreshCanvasAndMinimap();
        return;
    }

    if (cat == ResourceCategory::Backgrounds) {
        for (auto& bg : m_room.backgrounds) {
            if (bg.bgName == oldName) bg.bgName = newName;
        }
        for (auto& t : m_room.tiles) {
            if (t.bgName == oldName) t.bgName = newName;
        }
        for (auto& u : m_undoStack) {
            for (auto& t : u.tiles) {
                if (t.bgName == oldName) t.bgName = newName;
            }
        }
        if (m_activeTileset == oldName) {
            m_activeTileset = newName;
            if (m_tilesetNamePanel) m_tilesetNamePanel->setText(newName);
            if (m_tileSelector) {
                m_tileSelector->setBackground(m_project ? m_project->backgrounds.findByName(newName) : nullptr);
            }
        }
        refreshBackgroundsTab();
        refreshCanvasAndMinimap();
        return;
    }

    if (cat == ResourceCategory::Sprites) {
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    }
}

bool RoomEditorForm::onProjectResourceDeleted(ResourceCategory cat, const QString& name) {
    if (cat == ResourceCategory::Rooms && name == m_originalName) {
        return true;
    }

    if (cat == ResourceCategory::Objects) {
        // Remove instances of the deleted object while preserving selection indices for surviving instances
        QVector<RoomInstance> kept;
        kept.reserve(m_room.instances.size());
        QSet<int> newSel;
        int newPrimary = -1;
        for (int i = 0; i < m_room.instances.size(); ++i) {
            if (m_room.instances[i].objName == name) {
                continue;
            }
            const int newIdx = kept.size();
            kept.append(m_room.instances[i]);
            if (m_selectedInstances.contains(i)) {
                newSel.insert(newIdx);
            }
            if (i == m_primaryInstance) {
                newPrimary = newIdx;
            }
        }
        if (newPrimary < 0 && !newSel.isEmpty()) {
            newPrimary = *newSel.constBegin();
        }
        m_room.instances = std::move(kept);
        m_selectedInstances = std::move(newSel);
        m_primaryInstance = newPrimary;

        for (auto& v : m_room.views) {
            if (v.followObjName == name) v.followObjName.clear();
        }
        m_clipboardInstances.erase(
            std::remove_if(m_clipboardInstances.begin(), m_clipboardInstances.end(),
                           [&](const RoomInstance& inst) { return inst.objName == name; }),
            m_clipboardInstances.end());
        for (auto& u : m_undoStack) {
            u.instances.erase(
                std::remove_if(u.instances.begin(), u.instances.end(),
                               [&](const RoomInstance& inst) { return inst.objName == name; }),
                u.instances.end());
        }
        if (m_activeObjName == name) {
            m_activeObjName.clear();
            if (m_project) {
                const QStringList remaining = m_project->objects.activeNames();
                if (!remaining.isEmpty()) {
                    m_activeObjName = remaining.first();
                }
            }
            if (m_objNamePanel) {
                m_objNamePanel->setText(m_activeObjName.isEmpty() ? tr("<select and move>") : m_activeObjName);
            }
        }
        refreshObjectTabInspector();
        refreshViewsTab();
        refreshCanvasAndMinimap();
        return false;
    }

    if (cat == ResourceCategory::Backgrounds) {
        for (auto& bg : m_room.backgrounds) {
            if (bg.bgName == name) bg.bgName.clear();
        }
        QVector<RoomTile> keptTiles;
        keptTiles.reserve(m_room.tiles.size());
        int newSelTile = -1;
        for (int i = 0; i < m_room.tiles.size(); ++i) {
            if (m_room.tiles[i].bgName == name) {
                continue;
            }
            const int newIdx = keptTiles.size();
            keptTiles.append(m_room.tiles[i]);
            if (i == m_selectedTile) {
                newSelTile = newIdx;
            }
        }
        m_room.tiles = std::move(keptTiles);
        m_selectedTile = newSelTile;

        for (auto& u : m_undoStack) {
            u.tiles.erase(
                std::remove_if(u.tiles.begin(), u.tiles.end(),
                               [&](const RoomTile& t) { return t.bgName == name; }),
                u.tiles.end());
        }
        if (m_activeTileset == name) {
            m_activeTileset.clear();
            if (m_tilesetNamePanel) m_tilesetNamePanel->setText(tr("<select and move>"));
            if (m_tileSelector) m_tileSelector->setBackground(nullptr);
        }
        refreshBackgroundsTab();
        refreshCanvasAndMinimap();
        return false;
    }

    if (cat == ResourceCategory::Sprites) {
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    }
    return false;
}

void RoomEditorForm::onProjectResourceUpdated(ResourceCategory cat, const QString& name) {
    if (cat == ResourceCategory::Backgrounds && name == m_activeTileset && m_tileSelector && m_project) {
        m_tileSelector->setBackground(m_project->backgrounds.findByName(m_activeTileset));
    }
    if (cat == ResourceCategory::Objects || cat == ResourceCategory::Sprites || cat == ResourceCategory::Backgrounds) {
        refreshObjectTabInspector();
        refreshCanvasAndMinimap();
    }
}

} // namespace gmide
