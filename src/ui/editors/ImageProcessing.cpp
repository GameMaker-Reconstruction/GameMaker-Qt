#include "ui/editors/ImageProcessing.h"
#include "core/ProjectModel.h"
#include "skin/SkinManager.h"
#include "skin/VclWindowFrame.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QDir>
#include <QFileInfo>
#include <QGroupBox>
#include <QImageReader>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QToolButton>
#include <QTransform>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace gmide {

TransparencyBgStyle& globalTransparencyBgStyle() {
    static TransparencyBgStyle s;
    return s;
}

void paintTransparencyBackground(QPainter& p, const QRect& rect, const TransparencyBgStyle& style) {
    if (!rect.isValid() || rect.isEmpty()) {
        return;
    }
    if (!style.useBlocks || style.blockSize <= 0) {
        p.fillRect(rect, style.singleColor);
        return;
    }
    const int bs = qBound(2, style.blockSize, 64);
    p.save();
    p.setClipRect(rect);
    p.fillRect(rect, style.color1);
    const int x0 = rect.left();
    const int y0 = rect.top();
    for (int y = y0; y <= rect.bottom(); y += bs) {
        const int row = (y - y0) / bs;
        for (int x = x0; x <= rect.right(); x += bs) {
            const int col = (x - x0) / bs;
            if (((row + col) & 1) != 0) {
                p.fillRect(x, y, bs, bs, style.color2);
            }
        }
    }
    p.restore();
}

QRect computeSpriteAutoBBox(const SpriteResource& sprite, int frameIndex) {
    const int w = sprite.width();
    const int h = sprite.height();
    if (w <= 0 || h <= 0 || sprite.frames.isEmpty()) {
        return QRect(0, 0, 0, 0);
    }

    int minX = w;
    int minY = h;
    int maxX = -1;
    int maxY = -1;

    const int startF = (frameIndex >= 0 && frameIndex < sprite.frames.size()) ? frameIndex : 0;
    const int endF = (frameIndex >= 0 && frameIndex < sprite.frames.size()) ? frameIndex : (sprite.frames.size() - 1);
    const int tol = qBound(0, sprite.alphaTolerance, 255);

    for (int f = startF; f <= endF; ++f) {
        const QImage img = sprite.frames[f].convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < img.height(); ++y) {
            const auto* scan = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(scan[x]) > tol) {
                    minX = qMin(minX, x);
                    minY = qMin(minY, y);
                    maxX = qMax(maxX, x);
                    maxY = qMax(maxY, y);
                }
            }
        }
    }
    if (maxX < minX || maxY < minY) {
        return QRect(0, 0, 0, 0);
    }
    return QRect(QPoint(minX, minY), QPoint(maxX, maxY));
}

QImage renderSpriteMaskPreview(const SpriteResource& sprite, int frameIndex, bool showMask) {
    if (sprite.frames.isEmpty()) {
        return {};
    }
    const int idx = qBound(0, frameIndex, sprite.frames.size() - 1);
    QImage base = sprite.frames[idx].convertToFormat(QImage::Format_ARGB32);
    if (!showMask) {
        return base;
    }

    const int w = base.width();
    const int h = base.height();
    QRect bbox;
    if (sprite.bboxMode == 1) {
        bbox = QRect(0, 0, w, h);
    } else if (sprite.bboxMode == 2) {
        bbox = QRect(QPoint(qBound(0, sprite.bboxLeft, w - 1), qBound(0, sprite.bboxTop, h - 1)),
                     QPoint(qBound(0, sprite.bboxRight, w - 1), qBound(0, sprite.bboxBottom, h - 1))).normalized();
    } else {
        bbox = computeSpriteAutoBBox(sprite, sprite.separateMasks ? idx : -1);
    }

    if (!bbox.isValid() || bbox.isEmpty()) {
        return base;
    }

    const int tol = qBound(0, sprite.alphaTolerance, 255);
    const double cx = (bbox.left() + bbox.right()) * 0.5;
    const double cy = (bbox.top() + bbox.bottom()) * 0.5;
    const double rx = qMax(0.5, bbox.width() * 0.5);
    const double ry = qMax(0.5, bbox.height() * 0.5);

    QImage out(w, h, QImage::Format_ARGB32);
    out.fill(Qt::transparent);

    // Build combined alpha mask when separateMasks is false and shape is precise
    QVector<uchar> combinedSolid;
    if (sprite.colKind == 0 && !sprite.separateMasks && sprite.frames.size() > 1) {
        combinedSolid.fill(0, w * h);
        for (const QImage& fr : sprite.frames) {
            const QImage f32 = fr.convertToFormat(QImage::Format_ARGB32);
            const int fh = qMin(h, f32.height());
            const int fw = qMin(w, f32.width());
            for (int y = 0; y < fh; ++y) {
                const auto* s = reinterpret_cast<const QRgb*>(f32.constScanLine(y));
                for (int x = 0; x < fw; ++x) {
                    if (qAlpha(s[x]) > tol) {
                        combinedSolid[y * w + x] = 1;
                    }
                }
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        const auto* src = reinterpret_cast<const QRgb*>(base.constScanLine(y));
        auto* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            bool inMask = false;
            if (bbox.contains(x, y)) {
                if (sprite.colKind == 0) {
                    inMask = !combinedSolid.isEmpty() ? (combinedSolid[y * w + x] != 0) : (qAlpha(src[x]) > tol);
                } else if (sprite.colKind == 1) {
                    inMask = true;
                } else if (sprite.colKind == 2) {
                    const double nx = (x - cx) / rx;
                    const double ny = (y - cy) / ry;
                    inMask = (nx * nx + ny * ny) <= 1.0;
                } else if (sprite.colKind == 3) {
                    const double nx = std::abs(x - cx) / rx;
                    const double ny = std::abs(y - cy) / ry;
                    inMask = (nx + ny) <= 1.0;
                }
            }

            if (inMask) {
                // Authentic GameMaker darkened solid mask overlay (semi-opaque dark tint)
                const int a = qAlpha(src[x]);
                const int r = (qRed(src[x]) * a / 255) / 2;
                const int g = (qGreen(src[x]) * a / 255) / 2;
                const int b = (qBlue(src[x]) * a / 255) / 2;
                const int outA = qMax(180, a);
                dst[x] = qRgba(r, g, b, outA);
            } else {
                dst[x] = src[x];
            }
        }
    }
    return out;
}

QVector<QImage> loadSpriteFramesFromFile(const QString& filePath, QString* cleanBaseNameOut) {
    const QFileInfo fi(filePath);
    const QString base = fi.completeBaseName();

    // Parse trailing "_stripN" (case-insensitive, N >= 1, exact GMS 1.4 / GM8 convention)
    static const QRegularExpression kStripRe(QStringLiteral("_strip(\\d+)$"),
                                             QRegularExpression::CaseInsensitiveOption);
    int stripCount = 0;
    QString cleanBase = base;
    const QRegularExpressionMatch m = kStripRe.match(base);
    if (m.hasMatch()) {
        bool ok = false;
        const int n = m.captured(1).toInt(&ok);
        if (ok && n >= 1) {
            stripCount = n;
            const QString prefix = base.left(m.capturedStart());
            if (!prefix.isEmpty()) {
                cleanBase = prefix;
            }
        }
    }
    if (cleanBaseNameOut) {
        *cleanBaseNameOut = cleanBase;
    }

    // 1. Multi-frame animated image (e.g. animated GIF)
    QVector<QImage> frames;
    QImageReader reader(filePath);
    if (reader.supportsAnimation() && reader.imageCount() > 1) {
        for (int i = 0; i < reader.imageCount(); ++i) {
            QImage img = reader.read();
            if (!img.isNull()) {
                frames.append(img.convertToFormat(QImage::Format_ARGB32));
            }
        }
        if (!frames.isEmpty()) {
            return frames;
        }
    }

    // 2. Standard image, with automatic horizontal slicing when stripN (N > 1) is present
    QImage raw(filePath);
    if (raw.isNull()) {
        return {};
    }
    const QImage img = raw.convertToFormat(QImage::Format_ARGB32);
    if (stripCount > 1 && img.width() >= stripCount) {
        const int frameW = img.width() / stripCount;
        const int frameH = img.height();
        frames.reserve(stripCount);
        for (int i = 0; i < stripCount; ++i) {
            frames.append(img.copy(i * frameW, 0, frameW, frameH));
        }
        return frames;
    }
    return {img};
}

QString defaultSpriteStripFileName(const QString& spriteName, int frameCount) {
    QString clean = spriteName.trimmed();
    if (clean.isEmpty()) {
        clean = QStringLiteral("sprite");
    }
    static const QRegularExpression kStripRe(QStringLiteral("_strip\\d+$"),
                                             QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = kStripRe.match(clean);
    if (m.hasMatch() && m.capturedStart() > 0) {
        clean = clean.left(m.capturedStart());
    }
    if (frameCount > 1) {
        return QStringLiteral("%1_strip%2.png").arg(clean).arg(frameCount);
    }
    return clean + QStringLiteral(".png");
}

QString normalizeSpriteStripSavePath(const QString& chosenPath, int frameCount) {
    if (chosenPath.isEmpty() || frameCount <= 1) {
        return chosenPath;
    }
    const QFileInfo fi(chosenPath);
    const QString base = fi.completeBaseName();
    static const QRegularExpression kHasStripRe(QStringLiteral("_strip\\d+$"),
                                                QRegularExpression::CaseInsensitiveOption);
    if (kHasStripRe.match(base).hasMatch()) {
        return chosenPath;
    }
    const QString ext = fi.suffix().isEmpty() ? QStringLiteral("png") : fi.suffix();
    return fi.dir().filePath(QStringLiteral("%1_strip%2.%3").arg(base).arg(frameCount).arg(ext));
}

bool saveSpriteStripPng(const QString& filePath, const QVector<QImage>& frames) {
    if (filePath.isEmpty() || frames.isEmpty()) {
        return false;
    }
    if (frames.size() == 1) {
        return frames.first().save(filePath, "PNG");
    }
    const int w = frames.first().width();
    const int h = frames.first().height();
    if (w <= 0 || h <= 0) {
        return false;
    }
    QImage strip(w * frames.size(), h, QImage::Format_ARGB32);
    strip.fill(Qt::transparent);
    QPainter p(&strip);
    for (int i = 0; i < frames.size(); ++i) {
        p.drawImage(i * w, 0, frames[i]);
    }
    p.end();
    return strip.save(filePath, "PNG");
}

namespace ImageOps {

static QImage toArgb32(const QImage& src) {
    return src.isNull() ? QImage() : src.convertToFormat(QImage::Format_ARGB32);
}

QImage shift(const QImage& srcIn, int dx, int dy, bool wrap) {
    return shift(srcIn, dx, dy, wrap, wrap);
}

QImage shift(const QImage& srcIn, int dx, int dy, bool wrapH, bool wrapV) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const int w = src.width();
    const int h = src.height();
    QImage out(w, h, QImage::Format_ARGB32);
    out.fill(Qt::transparent);

    for (int y = 0; y < h; ++y) {
        auto* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
        int sy = y - dy;
        if (wrapV) {
            sy = ((sy % h) + h) % h;
        } else if (sy < 0 || sy >= h) {
            continue;
        }
        const auto* srcLine = reinterpret_cast<const QRgb*>(src.constScanLine(sy));
        for (int x = 0; x < w; ++x) {
            int sx = x - dx;
            if (wrapH) {
                sx = ((sx % w) + w) % w;
            } else if (sx < 0 || sx >= w) {
                continue;
            }
            dst[x] = srcLine[sx];
        }
    }
    return out;
}

QImage mirrorHorizontal(const QImage& src) {
    if (src.isNull()) return {};
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    return src.flipped(Qt::Horizontal).convertToFormat(QImage::Format_ARGB32);
#else
    return src.mirrored(true, false).convertToFormat(QImage::Format_ARGB32);
#endif
}

QImage flipVertical(const QImage& src) {
    if (src.isNull()) return {};
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    return src.flipped(Qt::Vertical).convertToFormat(QImage::Format_ARGB32);
#else
    return src.mirrored(false, true).convertToFormat(QImage::Format_ARGB32);
#endif
}

QImage rotate(const QImage& srcIn, double degrees, bool resizeToFit, bool smooth) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    QTransform tf;
    tf.rotate(-degrees); // Counter-clockwise positive in GameMaker
    const Qt::TransformationMode mode = smooth ? Qt::SmoothTransformation : Qt::FastTransformation;
    QImage rotated = src.transformed(tf, mode);
    if (resizeToFit) {
        return rotated.convertToFormat(QImage::Format_ARGB32);
    }
    QImage out(src.size(), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.drawImage((src.width() - rotated.width()) / 2, (src.height() - rotated.height()) / 2, rotated);
    return out;
}

QImage scale(const QImage& srcIn, double sx, double sy, bool smooth) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const int nw = qMax(1, qRound(src.width() * sx));
    const int nh = qMax(1, qRound(src.height() * sy));
    const QImage scaled = src.scaled(nw, nh, Qt::IgnoreAspectRatio,
                                     smooth ? Qt::SmoothTransformation : Qt::FastTransformation);
    QImage out(src.size(), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.drawImage((src.width() - nw) / 2, (src.height() - nh) / 2, scaled);
    return out;
}

QImage skew(const QImage& srcIn, double hPixels, double vPixels, bool smooth) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const double shX = src.height() > 0 ? (hPixels / double(src.height())) : 0.0;
    const double shY = src.width() > 0 ? (vPixels / double(src.width())) : 0.0;
    QTransform tf;
    tf.shear(shX, shY);
    QImage skewed = src.transformed(tf, smooth ? Qt::SmoothTransformation : Qt::FastTransformation);
    QImage out(src.size(), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.drawImage((src.width() - skewed.width()) / 2, (src.height() - skewed.height()) / 2, skewed);
    return out;
}

QImage resizeCanvas(const QImage& srcIn, int newW, int newH, int anchorCorner) {
    const QImage src = toArgb32(srcIn);
    newW = qMax(1, newW);
    newH = qMax(1, newH);
    QImage out(newW, newH, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    if (src.isNull()) return out;

    int dx = 0;
    int dy = 0;
    // Corner numbering: 7=TL, 8=T, 9=TR, 4=L, 5=C, 6=R, 1=BL, 2=B, 3=BR
    const int col = (anchorCorner - 1) % 3; // 0=left, 1=center, 2=right
    const int row = 2 - ((anchorCorner - 1) / 3); // 0=top, 1=middle, 2=bottom
    if (col == 1) dx = (newW - src.width()) / 2;
    else if (col == 2) dx = newW - src.width();
    if (row == 1) dy = (newH - src.height()) / 2;
    else if (row == 2) dy = newH - src.height();

    QPainter p(&out);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.drawImage(dx, dy, src);
    return out;
}

QImage stretch(const QImage& srcIn, int newW, int newH, int qualityLevel) {
    const QImage src = toArgb32(srcIn);
    newW = qMax(1, newW);
    newH = qMax(1, newH);
    if (src.isNull()) {
        QImage blank(newW, newH, QImage::Format_ARGB32);
        blank.fill(Qt::transparent);
        return blank;
    }
    const Qt::TransformationMode mode = (qualityLevel <= 0) ? Qt::FastTransformation : Qt::SmoothTransformation;
    return src.scaled(newW, newH, Qt::IgnoreAspectRatio, mode).convertToFormat(QImage::Format_ARGB32);
}

QImage trim(const QImage& srcIn, int borderMargin) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    int minX = src.width(), minY = src.height(), maxX = -1, maxY = -1;
    for (int y = 0; y < src.height(); ++y) {
        const auto* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            if (qAlpha(s[x]) > 0) {
                minX = qMin(minX, x);
                minY = qMin(minY, y);
                maxX = qMax(maxX, x);
                maxY = qMax(maxY, y);
            }
        }
    }
    if (maxX < minX || maxY < minY) {
        return src;
    }
    const int m = qMax(0, borderMargin);
    const int nw = (maxX - minX + 1) + m * 2;
    const int nh = (maxY - minY + 1) + m * 2;
    QImage out(nw, nh, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.drawImage(m, m, src.copy(minX, minY, maxX - minX + 1, maxY - minY + 1));
    return out;
}

QImage eraseFill(const QImage& srcIn, const QColor& color, int alpha255) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    QImage out(src.size(), QImage::Format_ARGB32);
    out.fill(QColor(color.red(), color.green(), color.blue(), qBound(0, alpha255, 255)));
    return out;
}

QImage blackAndWhite(const QImage& srcIn) {
    QImage out = toArgb32(srcIn);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int g = qGray(s[x]);
            s[x] = qRgba(g, g, g, qAlpha(s[x]));
        }
    }
    return out;
}

QImage colorize(const QImage& srcIn, int hueDegrees) {
    const int h255 = qBound(0, qRound((((hueDegrees % 360) + 360) % 360) * 255.0 / 360.0), 255);
    return colorizeGms(srcIn, h255, false);
}

QImage colorizeGms(const QImage& srcIn, int hue255, bool shiftHue) {
    QImage out = toArgb32(srcIn);
    const int hDeg = qRound(qBound(0, hue255, 255) * 360.0 / 256.0);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            QColor c = QColor::fromRgba(s[x]);
            int h, sat, v;
            c.getHsv(&h, &sat, &v);
            if (shiftHue) {
                const int newH = (h < 0) ? 0 : ((h + hDeg) % 360);
                c.setHsv(newH, sat, v, a);
            } else {
                // Exact GMS Colorize: replaces hue while preserving original saturation & value
                c.setHsv(hDeg % 360, sat, v, a);
            }
            s[x] = c.rgba();
        }
    }
    return out;
}

QImage colorizePartial(const QImage& srcIn, int hueShiftDegrees, double satScale) {
    QImage out = toArgb32(srcIn);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            QColor c = QColor::fromRgba(s[x]);
            int h, sat, v;
            c.getHsv(&h, &sat, &v);
            if (h >= 0) {
                h = ((h + hueShiftDegrees) % 360 + 360) % 360;
            }
            sat = qBound(0, qRound(sat * satScale), 255);
            c.setHsv(h < 0 ? 0 : h, sat, v, a);
            s[x] = c.rgba();
        }
    }
    return out;
}

QImage colorizePartialGms(const QImage& srcIn, int newHue255, int oldHue255, int tolerance128, bool shiftHue) {
    QImage out = toArgb32(srcIn);
    const int newH = qBound(0, newHue255, 255);
    const int oldH = qBound(0, oldHue255, 255);
    const int tol = qBound(0, tolerance128, 128);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            QColor c = QColor::fromRgba(s[x]);
            int h, sat, v;
            c.getHsv(&h, &sat, &v);
            if (h < 0 || sat == 0) continue;
            const int curH255 = qRound(h * 256.0 / 360.0) & 255;
            int diff = std::abs(curH255 - oldH);
            if (diff > 128) diff = 256 - diff;
            if (diff <= tol) {
                const int targetH255 = shiftHue ? ((curH255 + (newH - oldH) + 256) & 255) : newH;
                const int targetDeg = qRound(targetH255 * 360.0 / 256.0) % 360;
                c.setHsv(targetDeg, sat, v, a);
                s[x] = c.rgba();
            }
        }
    }
    return out;
}

QImage intensity(const QImage& srcIn, int brightnessDelta, int saturationDelta) {
    QImage out = toArgb32(srcIn);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            QColor c = QColor::fromRgba(s[x]);
            int h, sat, v;
            c.getHsv(&h, &sat, &v);
            sat = qBound(0, sat + saturationDelta, 255);
            v = qBound(0, v + brightnessDelta, 255);
            c.setHsv(h < 0 ? 0 : h, sat, v, a);
            s[x] = c.rgba();
        }
    }
    return out;
}

QImage intensityGms(const QImage& srcIn, int value255, int saturation255) {
    QImage out = toArgb32(srcIn);
    const int val = qBound(0, value255, 255);
    const int satIn = qBound(0, saturation255, 255);
    auto remapChannel = [](int orig, int param) -> int {
        if (param <= 127) {
            return qBound(0, qRound(orig * (double(param) / 127.0)), 255);
        }
        const double t = double(param - 127) / 128.0;
        return qBound(0, qRound(orig + (255.0 - orig) * t), 255);
    };
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            QColor c = QColor::fromRgba(s[x]);
            int h, sat, v;
            c.getHsv(&h, &sat, &v);
            c.setHsv(h < 0 ? 0 : h, remapChannel(sat, satIn), remapChannel(v, val), a);
            s[x] = c.rgba();
        }
    }
    return out;
}

QImage invert(const QImage& srcIn) {
    QImage out = toArgb32(srcIn);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            s[x] = qRgba(255 - qRed(s[x]), 255 - qGreen(s[x]), 255 - qBlue(s[x]), qAlpha(s[x]));
        }
    }
    return out;
}

QImage makeOpaque(const QImage& srcIn) {
    QImage out = toArgb32(srcIn);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            s[x] = qRgba(qRed(s[x]), qGreen(s[x]), qBlue(s[x]), 255);
        }
    }
    return out;
}

QImage eraseColor(const QImage& srcIn, const QColor& target, int tolerance) {
    QImage out = toArgb32(srcIn);
    const int tr = target.red(), tg = target.green(), tb = target.blue();
    const int tol = qBound(0, tolerance, 255);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            if (std::abs(qRed(s[x]) - tr) <= tol &&
                std::abs(qGreen(s[x]) - tg) <= tol &&
                std::abs(qBlue(s[x]) - tb) <= tol) {
                s[x] = 0x00000000u;
            }
        }
    }
    return out;
}

QImage smoothEdges(const QImage& srcIn) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    QImage out = src;
    const int w = src.width(), h = src.height();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const QRgb c = src.pixel(x, y);
            const int a = qAlpha(c);
            if (a == 0) continue;
            int sumA = 0, cnt = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < w && ny >= 0 && ny < h) {
                        sumA += qAlpha(src.pixel(nx, ny));
                    }
                    ++cnt;
                }
            }
            const int avgA = sumA / cnt;
            if (avgA < a) {
                out.setPixel(x, y, qRgba(qRed(c), qGreen(c), qBlue(c), avgA));
            }
        }
    }
    return out;
}

QImage setOpacity(const QImage& srcIn, int alphaValue, bool relative) {
    QImage out = toArgb32(srcIn);
    const int av = qBound(0, alphaValue, 255);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            const int na = relative ? qBound(0, (a * av) / 255, 255) : av;
            s[x] = qRgba(qRed(s[x]), qGreen(s[x]), qBlue(s[x]), na);
        }
    }
    return out;
}

QImage setAlphaFromImage(const QImage& srcIn, const QImage& alphaMaskIn) {
    QImage out = toArgb32(srcIn);
    if (out.isNull() || alphaMaskIn.isNull()) return out;
    const QImage mask = alphaMaskIn.scaled(out.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        auto* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
        const auto* m = reinterpret_cast<const QRgb*>(mask.constScanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qGray(m[x]);
            dst[x] = qRgba(qRed(dst[x]), qGreen(dst[x]), qBlue(dst[x]), a);
        }
    }
    return out;
}

QImage fade(const QImage& srcIn, const QColor& targetColor, double amount01) {
    QImage out = toArgb32(srcIn);
    const double t = qBound(0.0, amount01, 1.0);
    const double inv = 1.0 - t;
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            const int r = qRound(qRed(s[x]) * inv + targetColor.red() * t);
            const int g = qRound(qGreen(s[x]) * inv + targetColor.green() * t);
            const int b = qRound(qBlue(s[x]) * inv + targetColor.blue() * t);
            s[x] = qRgba(r, g, b, a);
        }
    }
    return out;
}

QImage blur(const QImage& srcIn, int radius) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull() || radius <= 0) return src;
    const int rad = qBound(1, radius, 16);
    const int w = src.width(), h = src.height();
    QImage tmp(w, h, QImage::Format_ARGB32);
    QImage out(w, h, QImage::Format_ARGB32);

    // Separable premultiplied box blur
    for (int y = 0; y < h; ++y) {
        const auto* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        auto* d = reinterpret_cast<QRgb*>(tmp.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int sr = 0, sg = 0, sb = 0, sa = 0, cnt = 0;
            for (int k = -rad; k <= rad; ++k) {
                const int nx = qBound(0, x + k, w - 1);
                const QRgb px = s[nx];
                const int a = qAlpha(px);
                sr += qRed(px) * a;
                sg += qGreen(px) * a;
                sb += qBlue(px) * a;
                sa += a;
                ++cnt;
            }
            const int oa = sa / cnt;
            d[x] = (sa > 0) ? qRgba(sr / sa, sg / sa, sb / sa, oa) : 0;
        }
    }
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            int sr = 0, sg = 0, sb = 0, sa = 0, cnt = 0;
            for (int k = -rad; k <= rad; ++k) {
                const int ny = qBound(0, y + k, h - 1);
                const QRgb px = tmp.pixel(x, ny);
                const int a = qAlpha(px);
                sr += qRed(px) * a;
                sg += qGreen(px) * a;
                sb += qBlue(px) * a;
                sa += a;
                ++cnt;
            }
            const int oa = sa / cnt;
            out.setPixel(x, y, (sa > 0) ? qRgba(sr / sa, sg / sa, sb / sa, oa) : 0);
        }
    }
    return out;
}

QImage blurGms(const QImage& srcIn, int level0to2, bool blurColors, bool blurAlpha) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull() || (!blurColors && !blurAlpha)) return src;
    const int rad = (level0to2 <= 0) ? 1 : (level0to2 == 1 ? 2 : 4);
    const QImage b = blur(src, rad);
    QImage out = src;
    for (int y = 0; y < src.height(); ++y) {
        const auto* sp = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        const auto* bp = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        auto* dp = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const int r = blurColors ? qRed(bp[x]) : qRed(sp[x]);
            const int g = blurColors ? qGreen(bp[x]) : qGreen(sp[x]);
            const int bl = blurColors ? qBlue(bp[x]) : qBlue(sp[x]);
            const int a = blurAlpha ? qAlpha(bp[x]) : qAlpha(sp[x]);
            dp[x] = qRgba(r, g, bl, a);
        }
    }
    return out;
}

QImage sharpen(const QImage& srcIn, double strength) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const QImage blurred = blur(src, 1);
    QImage out = src;
    const double k = qBound(0.1, strength, 4.0);
    for (int y = 0; y < src.height(); ++y) {
        const auto* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        const auto* bl = reinterpret_cast<const QRgb*>(blurred.constScanLine(y));
        auto* d = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            const int r = qBound(0, qRound(qRed(s[x]) + k * (qRed(s[x]) - qRed(bl[x]))), 255);
            const int g = qBound(0, qRound(qGreen(s[x]) + k * (qGreen(s[x]) - qGreen(bl[x]))), 255);
            const int b = qBound(0, qRound(qBlue(s[x]) + k * (qBlue(s[x]) - qBlue(bl[x]))), 255);
            d[x] = qRgba(r, g, b, a);
        }
    }
    return out;
}

QImage sharpenGms(const QImage& srcIn, int level0to2, bool sharpenColors, bool sharpenAlpha) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull() || (!sharpenColors && !sharpenAlpha)) return src;
    const QImage bl = blur(src, 1);
    const double k = (level0to2 <= 0) ? 0.6 : (level0to2 == 1 ? 1.5 : 2.8);
    QImage out = src;
    for (int y = 0; y < src.height(); ++y) {
        const auto* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        const auto* b = reinterpret_cast<const QRgb*>(bl.constScanLine(y));
        auto* d = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const int r = sharpenColors ? qBound(0, qRound(qRed(s[x]) + k * (qRed(s[x]) - qRed(b[x]))), 255) : qRed(s[x]);
            const int g = sharpenColors ? qBound(0, qRound(qGreen(s[x]) + k * (qGreen(s[x]) - qGreen(b[x]))), 255) : qGreen(s[x]);
            const int bv = sharpenColors ? qBound(0, qRound(qBlue(s[x]) + k * (qBlue(s[x]) - qBlue(b[x]))), 255) : qBlue(s[x]);
            const int a = sharpenAlpha ? qBound(0, qRound(qAlpha(s[x]) + k * (qAlpha(s[x]) - qAlpha(b[x]))), 255) : qAlpha(s[x]);
            d[x] = qRgba(r, g, bv, a);
        }
    }
    return out;
}

QImage outline(const QImage& srcIn, const QColor& color, int thickness, bool inside, bool smooth) {
    return outlineGms(srcIn, color, thickness, inside, false, smooth);
}

QImage outlineGms(const QImage& srcIn, const QColor& color, int thickness, bool inside, bool removeImage, bool smooth) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const int th = qBound(1, thickness, 16);
    const int w = src.width(), h = src.height();
    QImage out(w, h, QImage::Format_ARGB32);
    if (removeImage) {
        out.fill(Qt::transparent);
    } else {
        out = src;
    }
    const QRgb colRgb = qRgba(color.red(), color.green(), color.blue(), 255);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(src.pixel(x, y));
            if (!inside && a > 0) continue;
            if (inside && a == 0) continue;
            double bestDist = 1e9;
            for (int dy = -th; dy <= th; ++dy) {
                for (int dx = -th; dx <= th; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    const bool inBounds = (nx >= 0 && nx < w && ny >= 0 && ny < h);
                    const int na = inBounds ? qAlpha(src.pixel(nx, ny)) : 0;
                    const bool hit = inside ? (na == 0) : (na > 0);
                    if (hit) {
                        const double d = std::hypot(double(dx), double(dy));
                        if (d < bestDist) bestDist = d;
                    }
                }
            }
            if (bestDist <= th + 0.01) {
                int oa = 255;
                if (smooth && bestDist > th - 1.0) {
                    oa = qBound(0, qRound(255.0 * (th + 0.5 - bestDist)), 255);
                }
                out.setPixel(x, y, qRgba(qRed(colRgb), qGreen(colRgb), qBlue(colRgb), oa));
            }
        }
    }
    return out;
}

QImage shadow(const QImage& srcIn, const QColor& color, int dx, int dy, double opacity01, bool smooth) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const int w = src.width(), h = src.height();
    QImage sh(w, h, QImage::Format_ARGB32);
    sh.fill(Qt::transparent);
    const double op = qBound(0.0, opacity01, 1.0);
    for (int y = 0; y < h; ++y) {
        const int sy = y - dy;
        if (sy < 0 || sy >= h) continue;
        const auto* s = reinterpret_cast<const QRgb*>(src.constScanLine(sy));
        auto* d = reinterpret_cast<QRgb*>(sh.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int sx = x - dx;
            if (sx < 0 || sx >= w) continue;
            const int a = qRound(qAlpha(s[sx]) * op);
            if (a > 0) d[x] = qRgba(color.red(), color.green(), color.blue(), a);
        }
    }
    if (smooth) sh = blur(sh, 1);
    QImage out(w, h, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.drawImage(0, 0, sh);
    p.drawImage(0, 0, src);
    return out;
}

QImage glow(const QImage& srcIn, const QColor& color, int radius, bool inside) {
    return glowGms(srcIn, color, 200, radius, inside);
}

QImage glowGms(const QImage& srcIn, const QColor& color, int alpha255, int thickness, bool inside) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const int rad = qBound(1, thickness, 32);
    const int op = qBound(0, alpha255, 255);
    const int w = src.width(), h = src.height();
    QImage mask(w, h, QImage::Format_ARGB32);
    mask.fill(Qt::transparent);
    for (int y = 0; y < h; ++y) {
        const auto* s = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        auto* d = reinterpret_cast<QRgb*>(mask.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(s[x]);
            const int ma = inside ? (255 - a) : a;
            if (ma > 0) d[x] = qRgba(color.red(), color.green(), color.blue(), (ma * op) / 255);
        }
    }
    QImage blurred = blur(mask, qMin(rad, 16));
    QImage out(w, h, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    if (!inside) {
        p.drawImage(0, 0, blurred);
        p.drawImage(0, 0, src);
    } else {
        p.drawImage(0, 0, src);
        p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        p.drawImage(0, 0, blurred);
    }
    return out;
}

QImage buttonize(const QImage& srcIn, int thickness, bool smooth) {
    return buttonizeGms(srcIn, Qt::white, 128, thickness, smooth);
}

QImage buttonizeGms(const QImage& srcIn, const QColor& color, int alpha255, int thickness, bool smooth) {
    QImage out = toArgb32(srcIn);
    if (out.isNull()) return {};
    const int w = out.width(), h = out.height();
    const int th = qBound(1, thickness, qMax(1, qMin(w, h) / 2));
    const double op = qBound(0, alpha255, 255) / 255.0;
    const QColor shadowCol(0, 0, 0);
    for (int y = 0; y < h; ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int a = qAlpha(s[x]);
            if (a == 0) continue;
            const int dl = x, dr = w - 1 - x, dt = y, db = h - 1 - y;
            const int md = qMin(qMin(dl, dr), qMin(dt, db));
            if (md >= th) continue;
            const double factor = (smooth ? (1.0 - double(md) / double(th)) : 1.0) * op;
            const bool isTopLeft = (dt <= db && dl <= dr) || (dt < dr && dt < db) || (dl < dr && dl < db);
            const QColor& tint = isTopLeft ? color : shadowCol;
            const int r = qBound(0, qRound(qRed(s[x]) * (1.0 - factor) + tint.red() * factor), 255);
            const int g = qBound(0, qRound(qGreen(s[x]) * (1.0 - factor) + tint.green() * factor), 255);
            const int b = qBound(0, qRound(qBlue(s[x]) * (1.0 - factor) + tint.blue() * factor), 255);
            s[x] = qRgba(r, g, b, a);
        }
    }
    return out;
}

QImage gradientFill(const QImage& srcIn, const QColor& c1, const QColor& c2, int direction, bool preserveAlpha) {
    return gradientFillGms(srcIn, c1, c2, 255, direction, true, !preserveAlpha);
}

QImage gradientFillGms(const QImage& srcIn,
                       const QColor& c1,
                       const QColor& c2,
                       int alpha255,
                       int kind0to11,
                       bool replace,
                       bool changeTransparency) {
    const QImage src = toArgb32(srcIn);
    if (src.isNull()) return {};
    const int w = src.width(), h = src.height();
    const double op = qBound(0, alpha255, 255) / 255.0;
    QImage out = src;

    auto evalT = [&](double nx, double ny) -> double {
        switch (kind0to11) {
        case 0: return nx;                                              // Left -> Right
        case 1: return ny;                                              // Top -> Bottom
        case 2: return 0.5 * (nx + ny);                                 // TL -> BR
        case 3: return 0.5 * (nx + (1.0 - ny));                         // BL -> TR
        case 4: return std::abs(nx - 0.5) * 2.0;                        // Horizontal Symmetric
        case 5: return std::abs(ny - 0.5) * 2.0;                        // Vertical Symmetric
        case 6: return qMin(1.0, std::hypot(nx - 0.5, ny - 0.5) * 2.0); // Radial Center
        case 7: return qMin(1.0, std::hypot(nx, ny));                   // Radial TL
        case 8: return qMin(1.0, std::hypot(1.0 - nx, ny));             // Radial TR
        case 9: return qMin(1.0, std::hypot(nx, 1.0 - ny));             // Radial BL
        case 10: return qMin(1.0, std::hypot(1.0 - nx, 1.0 - ny));      // Radial BR
        case 11: return qMax(std::abs(nx - 0.5), std::abs(ny - 0.5)) * 2.0; // Box / Square Radial
        default: return ny;
        }
    };

    for (int y = 0; y < h; ++y) {
        const double ny = (h > 1) ? double(y) / double(h - 1) : 0.0;
        const auto* sp = reinterpret_cast<const QRgb*>(src.constScanLine(y));
        auto* dp = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const int sa = qAlpha(sp[x]);
            if (!changeTransparency && sa == 0) {
                dp[x] = 0;
                continue;
            }
            const double nx = (w > 1) ? double(x) / double(w - 1) : 0.0;
            const double t = qBound(0.0, evalT(nx, ny), 1.0);
            const int gr = qRound(c1.red() * (1.0 - t) + c2.red() * t);
            const int gg = qRound(c1.green() * (1.0 - t) + c2.green() * t);
            const int gb = qRound(c1.blue() * (1.0 - t) + c2.blue() * t);
            const int ga = qBound(0, alpha255, 255);
            if (replace) {
                dp[x] = qRgba(gr, gg, gb, changeTransparency ? ga : sa);
            } else {
                const int r = qRound(qRed(sp[x]) * (1.0 - op) + gr * op);
                const int g = qRound(qGreen(sp[x]) * (1.0 - op) + gg * op);
                const int b = qRound(qBlue(sp[x]) * (1.0 - op) + gb * op);
                const int outA = changeTransparency ? qMax(sa, ga) : sa;
                dp[x] = qRgba(r, g, b, outA);
            }
        }
    }
    return out;
}

QImage premultiplyAlpha(const QImage& srcIn) {
    QImage out = toArgb32(srcIn);
    for (int y = 0; y < out.height(); ++y) {
        auto* s = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = qAlpha(s[x]);
            s[x] = qRgba((qRed(s[x]) * a) / 255, (qGreen(s[x]) * a) / 255, (qBlue(s[x]) * a) / 255, a);
        }
    }
    return out;
}

QVector<QImage> setLength(const QVector<QImage>& frames, int newLength) {
    if (frames.isEmpty() || newLength <= 0) return frames;
    QVector<QImage> out;
    out.reserve(newLength);
    for (int i = 0; i < newLength; ++i) {
        out.append(frames[qMin(i, frames.size() - 1)].copy());
    }
    return out;
}

QVector<QImage> stretchAnimation(const QVector<QImage>& frames, int newLength) {
    if (frames.isEmpty() || newLength <= 0) return frames;
    QVector<QImage> out;
    out.reserve(newLength);
    for (int i = 0; i < newLength; ++i) {
        const int srcIdx = qBound(0, (i * frames.size()) / newLength, frames.size() - 1);
        out.append(frames[srcIdx].copy());
    }
    return out;
}

QVector<QImage> reverseFrames(const QVector<QImage>& frames) {
    QVector<QImage> out = frames;
    std::reverse(out.begin(), out.end());
    return out;
}

QVector<QImage> addReverseFrames(const QVector<QImage>& frames) {
    QVector<QImage> out = frames;
    for (int i = frames.size() - 1; i >= 0; --i) {
        out.append(frames[i].copy());
    }
    return out;
}

QVector<QImage> translationSequence(const QImage& base, int frameCount, int dx, int dy) {
    QVector<QImage> out;
    const int n = qMax(1, frameCount);
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / double(n);
        out.append(shift(base, qRound(dx * t), qRound(dy * t), true));
    }
    return out;
}

QVector<QImage> rotationSequence(const QImage& base, int frameCount, bool clockwise, double totalDegrees) {
    QVector<QImage> out;
    const int n = qMax(1, frameCount);
    const double dir = clockwise ? -1.0 : 1.0;
    for (int i = 0; i < n; ++i) {
        const double ang = dir * (totalDegrees * double(i) / double(n));
        out.append(rotate(base, ang, false, true));
    }
    return out;
}

QVector<QImage> colorizeSequence(const QImage& base, int frameCount, int startHue, int endHue) {
    QVector<QImage> out;
    const int n = qMax(1, frameCount);
    for (int i = 0; i < n; ++i) {
        const double t = (n > 1) ? double(i) / double(n - 1) : 0.0;
        out.append(colorize(base, qRound(startHue + (endHue - startHue) * t)));
    }
    return out;
}

QVector<QImage> fadeToColorSequence(const QImage& base, int frameCount, const QColor& color) {
    QVector<QImage> out;
    const int n = qMax(1, frameCount);
    for (int i = 0; i < n; ++i) {
        const double t = (n > 1) ? double(i) / double(n - 1) : 0.0;
        out.append(fade(base, color, t));
    }
    return out;
}

QVector<QImage> disappearSequence(const QImage& base, int frameCount) {
    QVector<QImage> out;
    const int n = qMax(1, frameCount);
    for (int i = 0; i < n; ++i) {
        const double t = (n > 1) ? (1.0 - double(i) / double(n - 1)) : 1.0;
        out.append(setOpacity(base, qRound(255.0 * t), true));
    }
    return out;
}

QVector<QImage> shrinkGrowSequence(const QImage& baseIn, int frameCount, bool grow, int anchorMode) {
    const QImage base = toArgb32(baseIn);
    QVector<QImage> out;
    const int n = qMax(1, frameCount);
    for (int i = 0; i < n; ++i) {
        const double f = (n > 1) ? double(i) / double(n - 1) : 1.0;
        const double sc = grow ? qMax(0.05, f) : qMax(0.05, 1.0 - f);
        const int nw = qMax(1, qRound(base.width() * sc));
        const int nh = qMax(1, qRound(base.height() * sc));
        const QImage scaled = base.scaled(nw, nh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QImage fr(base.size(), QImage::Format_ARGB32);
        fr.fill(Qt::transparent);
        int dx = (base.width() - nw) / 2;
        int dy = (base.height() - nh) / 2;
        if (anchorMode == 1) dx = 0;                      // Left
        else if (anchorMode == 2) dx = base.width() - nw; // Right
        else if (anchorMode == 3) dy = 0;                 // Top
        else if (anchorMode == 4) dy = base.height() - nh;// Bottom
        QPainter p(&fr);
        p.drawImage(dx, dy, scaled);
        out.append(fr);
    }
    return out;
}

QVector<QImage> flattenRaiseSequence(const QImage& baseIn, int frameCount, bool raise, int edgeMode) {
    const QImage base = toArgb32(baseIn);
    QVector<QImage> out;
    const int n = qMax(1, frameCount);
    for (int i = 0; i < n; ++i) {
        const double f = (n > 1) ? double(i) / double(n - 1) : 1.0;
        const double sc = raise ? qMax(0.05, f) : qMax(0.05, 1.0 - f);
        const bool horiz = (edgeMode == 0 || edgeMode == 1);
        const int nw = horiz ? qMax(1, qRound(base.width() * sc)) : base.width();
        const int nh = horiz ? base.height() : qMax(1, qRound(base.height() * sc));
        const QImage scaled = base.scaled(nw, nh, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QImage fr(base.size(), QImage::Format_ARGB32);
        fr.fill(Qt::transparent);
        int dx = 0, dy = 0;
        if (edgeMode == 1) dx = base.width() - nw;  // Right
        if (edgeMode == 3) dy = base.height() - nh; // Bottom
        QPainter p(&fr);
        p.drawImage(dx, dy, scaled);
        out.append(fr);
    }
    return out;
}

QVector<QImage> overlaySequence(const QVector<QImage>& frames, const QImage& overlay) {
    QVector<QImage> out;
    for (const QImage& fr : frames) {
        QImage dst = toArgb32(fr);
        QPainter p(&dst);
        p.drawImage(0, 0, overlay);
        out.append(dst);
    }
    return out;
}

QVector<QImage> morphSequence(const QImage& fromIn, const QImage& toIn, int frameCount) {
    const QImage fromImg = toArgb32(fromIn);
    const QImage toImg = toArgb32(toIn).scaled(fromImg.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QVector<QImage> out;
    const int n = qMax(2, frameCount);
    const int w = fromImg.width(), h = fromImg.height();
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / double(n - 1);
        const double inv = 1.0 - t;
        QImage fr(w, h, QImage::Format_ARGB32);
        for (int y = 0; y < h; ++y) {
            const auto* s1 = reinterpret_cast<const QRgb*>(fromImg.constScanLine(y));
            const auto* s2 = reinterpret_cast<const QRgb*>(toImg.constScanLine(y));
            auto* d = reinterpret_cast<QRgb*>(fr.scanLine(y));
            for (int x = 0; x < w; ++x) {
                d[x] = qRgba(qRound(qRed(s1[x]) * inv + qRed(s2[x]) * t),
                             qRound(qGreen(s1[x]) * inv + qGreen(s2[x]) * t),
                             qRound(qBlue(s1[x]) * inv + qBlue(s2[x]) * t),
                             qRound(qAlpha(s1[x]) * inv + qAlpha(s2[x]) * t));
            }
        }
        out.append(fr);
    }
    return out;
}

} // namespace ImageOps

// ============================================================================
// Exact 1:1 TResizeDialog (265x279 client)
// ============================================================================
ResizeCanvasDialog::ResizeCanvasDialog(Mode mode,
                                       int currentWidth,
                                       int currentHeight,
                                       bool showMaintainOrigin,
                                       QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false),
      m_mode(mode),
      m_origW(qMax(1, currentWidth)),
      m_origH(qMax(1, currentHeight)),
      m_newW(qMax(1, currentWidth)),
      m_newH(qMax(1, currentHeight)) {
    setWindowTitle(mode == ResizeCanvas
                       ? tr("Resize Canvas")
                       : (showMaintainOrigin ? tr("Stretch Images") : tr("Stretch Image")));
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString flatEdit = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QStringLiteral("QLineEdit { padding: 0px 2px; }");

    auto* body = contentWidget();
    body->setFixedSize(265, 279);

    auto* sizeGrp = new QGroupBox(tr(" New Size "), body);
    sizeGrp->setGeometry(8, 8, 249, 113);

    auto* wLbl = new QLabel(tr("&Width:"), sizeGrp);
    wLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    wLbl->setGeometry(8, 24, 41, 17);
    m_wPerc = new QLineEdit(QStringLiteral("100"), sizeGrp);
    m_wPerc->setGeometry(56, 22, 49, 19);
    m_wPerc->setValidator(new QIntValidator(1, 100000, m_wPerc));
    m_wPerc->setStyleSheet(flatEdit);
    m_wPerc->selectAll();
    m_wPerc->setFocus();
    wLbl->setBuddy(m_wPerc);
    auto* wpLbl = new QLabel(QStringLiteral("%"), sizeGrp);
    wpLbl->setGeometry(112, 24, 14, 15);
    m_wPix = new QLineEdit(QString::number(m_origW), sizeGrp);
    m_wPix->setGeometry(136, 22, 49, 19);
    m_wPix->setValidator(new QIntValidator(1, 16384, m_wPix));
    m_wPix->setStyleSheet(flatEdit);
    auto* wpxLbl = new QLabel(tr("pixels"), sizeGrp);
    wpxLbl->setGeometry(192, 24, 42, 15);

    auto* hLbl = new QLabel(tr("&Height:"), sizeGrp);
    hLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    hLbl->setGeometry(8, 56, 41, 17);
    m_hPerc = new QLineEdit(QStringLiteral("100"), sizeGrp);
    m_hPerc->setGeometry(56, 52, 49, 19);
    m_hPerc->setValidator(new QIntValidator(1, 100000, m_hPerc));
    m_hPerc->setStyleSheet(flatEdit);
    hLbl->setBuddy(m_hPerc);
    auto* hpLbl = new QLabel(QStringLiteral("%"), sizeGrp);
    hpLbl->setGeometry(112, 56, 14, 15);
    m_hPix = new QLineEdit(QString::number(m_origH), sizeGrp);
    m_hPix->setGeometry(136, 52, 49, 19);
    m_hPix->setValidator(new QIntValidator(1, 16384, m_hPix));
    m_hPix->setStyleSheet(flatEdit);
    auto* hpxLbl = new QLabel(tr("pixels"), sizeGrp);
    hpxLbl->setGeometry(192, 56, 42, 15);

    m_aspectCheck = new QCheckBox(tr("Keep &aspect ratio"), sizeGrp);
    m_aspectCheck->setChecked(true);
    m_aspectCheck->setGeometry(8, 88, 114, 17);

    m_originCheck = new QCheckBox(tr("Maintain &origin"), sizeGrp);
    m_originCheck->setChecked(true);
    m_originCheck->setGeometry(128, 87, 114, 17);
    m_originCheck->setVisible(showMaintainOrigin && mode == ResizeCanvas);

    // Quality GroupBox (8, 128, 121, 113) — visible ONLY in Stretch mode (matching GMS 1.4)
    auto* qualGrp = new QGroupBox(tr(" Quality "), body);
    qualGrp->setGeometry(8, 128, 121, 113);
    const char* qNames[5] = {"&Poor", "&Normal", "&Good", "&Very Good", "&Excellent"};
    const int qTops[5] = {24, 40, 56, 72, 88};
    for (int i = 0; i < 5; ++i) {
        m_qualRad[i] = new QRadioButton(tr(qNames[i]), qualGrp);
        m_qualRad[i]->setGeometry(16, qTops[i], 90, 17);
        if (i == 1) m_qualRad[i]->setChecked(true);
        connect(m_qualRad[i], &QRadioButton::toggled, this, [this, i](bool on) {
            if (on) m_quality = i;
        });
    }
    qualGrp->setVisible(mode == StretchImage);

    // Position 9-corner GroupBox (136, 128, 121, 113) — visible ONLY in Resize Canvas mode
    auto* posGrp = new QGroupBox(tr(" Position "), body);
    posGrp->setGeometry(136, 128, 121, 113);
    auto* posBtnGroup = new QButtonGroup(this);
    posBtnGroup->setExclusive(true);

    struct CornerDef { int num; int x; int y; const char* tip; };
    const CornerDef corners[9] = {
        {7, 24, 24, "Top Left"},    {8, 48, 24, "Top"},    {9, 72, 24, "Top Right"},
        {4, 24, 48, "Left"},        {5, 48, 48, "Centre"}, {6, 72, 48, "Right"},
        {1, 24, 72, "Bottom Left"}, {2, 48, 72, "Bottom"}, {3, 72, 72, "Bottom Right"},
    };
    for (int i = 0; i < 9; ++i) {
        auto* btn = new QToolButton(posGrp);
        btn->setGeometry(corners[i].x, corners[i].y, 25, 25);
        btn->setCheckable(true);
        btn->setChecked(corners[i].num == 5);
        btn->setToolTip(tr(corners[i].tip));
        btn->setIconSize(QSize(16, 16));
        if (dark) {
            btn->setStyleSheet(QStringLiteral(
                "QToolButton { background: #3A3A3A; border: 1px solid #555555; }"
                "QToolButton:checked { background: #212121; border: 1px solid %1; }"
                "QToolButton:hover { border: 1px solid #888888; }")
                .arg(skin.colors().accent.name()));
        }
        btn->setIcon(skin.dfmGlyph(QStringLiteral(
            "TResizeDialog_ResizeDialog_TGroupBox_PositionPanel_TSpeedButton_Corner%1_Glyph_Data.png")
            .arg(corners[i].num)));
        posBtnGroup->addButton(btn, corners[i].num);
        m_cornerBtn[i] = btn;
        connect(btn, &QToolButton::toggled, this, [this, c = corners[i].num](bool on) {
            if (on) m_anchor = c;
        });
    }
    posGrp->setVisible(mode == ResizeCanvas);

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TResizeDialog_ResizeDialog_TBitBtn_BitBtn1_Glyph_Data.png")),
        tr("&OK"), body);
    okBtn->setGeometry(16, 245, 75, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TResizeDialog_ResizeDialog_TBitBtn_BitBtn2_Glyph_Data.png")),
        tr("&Cancel"), body);
    cancelBtn->setGeometry(176, 245, 75, 25);

    connect(m_wPix, &QLineEdit::textEdited, this, [this]() { syncFromPixels(true); });
    connect(m_hPix, &QLineEdit::textEdited, this, [this]() { syncFromPixels(false); });
    connect(m_wPerc, &QLineEdit::textEdited, this, [this]() { syncFromPercent(true); });
    connect(m_hPerc, &QLineEdit::textEdited, this, [this]() { syncFromPercent(false); });
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        m_newW = qMax(1, m_wPix->text().toInt());
        m_newH = qMax(1, m_hPix->text().toInt());
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    applyCurrentSkin();
    setFixedSize(sizeHint());
}

bool ResizeCanvasDialog::maintainOrigin() const {
    return m_originCheck && m_originCheck->isChecked();
}

void ResizeCanvasDialog::syncFromPixels(bool widthChanged) {
    if (m_updating) return;
    m_updating = true;
    int w = qMax(1, m_wPix->text().toInt());
    int h = qMax(1, m_hPix->text().toInt());
    if (m_aspectCheck->isChecked()) {
        if (widthChanged) {
            h = qMax(1, qRound(double(w) * m_origH / double(m_origW)));
            m_hPix->setText(QString::number(h));
        } else {
            w = qMax(1, qRound(double(h) * m_origW / double(m_origH)));
            m_wPix->setText(QString::number(w));
        }
    }
    m_wPerc->setText(QString::number(qMax(1, qRound(100.0 * w / double(m_origW)))));
    m_hPerc->setText(QString::number(qMax(1, qRound(100.0 * h / double(m_origH)))));
    m_updating = false;
}

void ResizeCanvasDialog::syncFromPercent(bool widthChanged) {
    if (m_updating) return;
    m_updating = true;
    int wp = qMax(1, m_wPerc->text().toInt());
    int hp = qMax(1, m_hPerc->text().toInt());
    if (m_aspectCheck->isChecked()) {
        if (widthChanged) {
            hp = wp;
            m_hPerc->setText(QString::number(hp));
        } else {
            wp = hp;
            m_wPerc->setText(QString::number(wp));
        }
    }
    m_wPix->setText(QString::number(qMax(1, qRound(m_origW * wp / 100.0))));
    m_hPix->setText(QString::number(qMax(1, qRound(m_origH * hp / 100.0))));
    m_updating = false;
}

// Clickable color swatch widget matching Delphi TShape color selectors
class ClickableColorSwatch : public QWidget {
public:
    explicit ClickableColorSwatch(const QColor& initial, QWidget* parent = nullptr)
        : QWidget(parent), m_color(initial) {
        setCursor(Qt::PointingHandCursor);
    }
    void setColor(const QColor& c) { m_color = c; update(); }
    QColor color() const { return m_color; }
    std::function<void(const QColor&)> onPicked;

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
                if (onPicked) onPicked(c);
            }
        }
    }

private:
    QColor m_color;
};

// ============================================================================
// Exact 1:1 TTranspForm (253x182 client from TTranspForm.json)
// ============================================================================
TransparencyBgDialog::TransparencyBgDialog(const TransparencyBgStyle& current, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false), m_style(current) {
    setWindowTitle(tr("Transparent Background Settings"));
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString editStyle = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QString();

    auto* body = contentWidget();
    body->setFixedSize(253, 182);

    auto* blockBtn = new QRadioButton(tr("Block pattern"), body);
    blockBtn->setGeometry(16, 17, 93, 17);
    auto* colorBtn = new QRadioButton(tr("Single Color"), body);
    colorBtn->setGeometry(16, 100, 89, 17);
    blockBtn->setChecked(m_style.useBlocks);
    colorBtn->setChecked(!m_style.useBlocks);

    auto* lbl1 = new QLabel(tr("Color1:"), body);
    lbl1->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lbl1->setGeometry(118, 13, 47, 21);
    auto* swatch1 = new ClickableColorSwatch(m_style.color1, body);
    swatch1->setGeometry(169, 13, 66, 21);
    swatch1->onPicked = [this](const QColor& c) { m_style.color1 = c; };

    auto* lbl2 = new QLabel(tr("Color2:"), body);
    lbl2->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lbl2->setGeometry(115, 40, 49, 21);
    auto* swatch2 = new ClickableColorSwatch(m_style.color2, body);
    swatch2->setGeometry(169, 40, 66, 21);
    swatch2->onPicked = [this](const QColor& c) { m_style.color2 = c; };

    auto* blkLbl = new QLabel(tr("Block size:"), body);
    blkLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    blkLbl->setGeometry(112, 67, 52, 19);
    auto* blkEdit = new QLineEdit(QString::number(m_style.blockSize), body);
    blkEdit->setValidator(new QIntValidator(2, 999, blkEdit));
    blkEdit->setGeometry(169, 67, 66, 19);
    blkEdit->setStyleSheet(editStyle);

    auto* colLbl = new QLabel(tr("Color:"), body);
    colLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    colLbl->setGeometry(115, 102, 49, 21);
    auto* singleSwatch = new ClickableColorSwatch(m_style.singleColor, body);
    singleSwatch->setGeometry(169, 102, 66, 21);
    singleSwatch->onPicked = [this](const QColor& c) { m_style.singleColor = c; };

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TTranspForm_TranspForm_TBitBtn_OkBtn_Glyph_Data.png")),
        tr("&OK"), body);
    okBtn->setGeometry(8, 147, 73, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TTranspForm_TranspForm_TBitBtn_CancelBtn_Glyph_Data.png")),
        tr("&Cancel"), body);
    cancelBtn->setGeometry(103, 147, 73, 25);

    auto syncEnabled = [=]() {
        const bool blk = blockBtn->isChecked();
        swatch1->setEnabled(blk);
        swatch2->setEnabled(blk);
        blkEdit->setEnabled(blk);
        singleSwatch->setEnabled(!blk);
    };
    syncEnabled();
    connect(blockBtn, &QRadioButton::toggled, this, [this, syncEnabled](bool on) {
        m_style.useBlocks = on;
        syncEnabled();
    });
    connect(okBtn, &QPushButton::clicked, this, [this, blkEdit]() {
        m_style.blockSize = qBound(2, blkEdit->text().toInt(), 999);
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    applyCurrentSkin();
    setFixedSize(sizeHint());
}

// ============================================================================
// Exact 1:1 TGridForm (344x163 client from TGridForm.json)
// ============================================================================
GridSettingsDialog::GridSettingsDialog(const GridSettings& current, QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false), m_settings(current) {
    setWindowTitle(tr("Grid Settings"));
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString editStyle = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QString();

    auto* body = contentWidget();
    body->setFixedSize(344, 163);

    auto* lblH = new QLabel(tr("Horizontal size:"), body);
    lblH->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lblH->setGeometry(8, 15, 89, 21);
    auto* hEdit = new QLineEdit(QString::number(m_settings.hSize), body);
    hEdit->setValidator(new QIntValidator(1, 1000, hEdit));
    hEdit->setGeometry(110, 15, 66, 19);
    hEdit->setStyleSheet(editStyle);

    auto* lblV = new QLabel(tr("Vertical size:"), body);
    lblV->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lblV->setGeometry(182, 15, 75, 21);
    auto* vEdit = new QLineEdit(QString::number(m_settings.vSize), body);
    vEdit->setValidator(new QIntValidator(1, 1000, vEdit));
    vEdit->setGeometry(270, 15, 66, 19);
    vEdit->setStyleSheet(editStyle);

    auto* noteLbl = new QLabel(tr("Note that the grid is only shown when the image is scaled enough."), body);
    noteLbl->setGeometry(17, 42, 318, 13);

    auto* colLbl = new QLabel(tr("Color:"), body);
    colLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    colLbl->setGeometry(35, 69, 62, 21);
    auto* colSwatch = new ClickableColorSwatch(m_settings.color, body);
    colSwatch->setGeometry(110, 69, 66, 21);
    colSwatch->onPicked = [this](const QColor& c) { m_settings.color = c; };

    auto* xorChk = new QCheckBox(tr("Use exclusive or"), body);
    xorChk->setChecked(m_settings.useXor);
    xorChk->setGeometry(190, 72, 120, 17);

    auto* snapChk = new QCheckBox(tr("Snap to the grid"), body);
    snapChk->setChecked(m_settings.snapToGrid);
    snapChk->setGeometry(110, 107, 120, 17);

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TGridForm_GridForm_TBitBtn_OkBtn_Glyph_Data.png")),
        tr("&OK"), body);
    okBtn->setGeometry(24, 130, 73, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TGridForm_GridForm_TBitBtn_CancelBtn_Glyph_Data.png")),
        tr("&Cancel"), body);
    cancelBtn->setGeometry(247, 130, 73, 25);

    connect(okBtn, &QPushButton::clicked, this, [this, hEdit, vEdit, xorChk, snapChk]() {
        m_settings.hSize = qBound(1, hEdit->text().toInt(), 1000);
        m_settings.vSize = qBound(1, vEdit->text().toInt(), 1000);
        m_settings.useXor = xorChk->isChecked();
        m_settings.snapToGrid = snapChk->isChecked();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    applyCurrentSkin();
    setFixedSize(sizeHint());
}

// ============================================================================
// Exact 1:1 TValuesDialog (233px wide, 1..3 rows from TValuesDialog.json)
// ============================================================================
ProvideValuesDialog::ProvideValuesDialog(const QString& title,
                                         const QVector<FieldSpec>& fields,
                                         QWidget* parent)
    : VclDialog(parent, VclTitleBar::CloseOnly, false), m_specs(fields) {
    setWindowTitle(title);
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    const bool dark = skin.isDarkSkin();
    const QString editStyle = dark
        ? QStringLiteral("QLineEdit { background-color: #212121; color: #FFFFFF; border: 1px solid #303030; padding: 0px 3px; }")
        : QString();

    const int count = qBound(1, fields.size(), 3);
    const int btnTop = 8 + count * 24 + 1;
    const int clientH = btnTop + 25 + 10;

    auto* body = contentWidget();
    body->setFixedSize(233, clientH);

    for (int i = 0; i < count; ++i) {
        const int y = 8 + i * 24;
        auto* lbl = new QLabel(fields[i].label, body);
        lbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        lbl->setGeometry(8, y, 122, 19);

        auto* ed = new QLineEdit(QString::number(fields[i].initialValue), body);
        ed->setValidator(new QIntValidator(fields[i].minValue, fields[i].maxValue, ed));
        ed->setGeometry(136, y, 89, 19);
        ed->setStyleSheet(editStyle);
        lbl->setBuddy(ed);
        m_edits.append(ed);
    }
    if (!m_edits.isEmpty()) {
        m_edits.first()->selectAll();
        m_edits.first()->setFocus();
    }

    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TValuesDialog_ValuesDialog_TBitBtn_BitBtn1_Glyph_Data.png")),
        tr("&OK"), body);
    okBtn->setGeometry(8, btnTop, 75, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TValuesDialog_ValuesDialog_TBitBtn_BitBtn2_Glyph_Data.png")),
        tr("&Cancel"), body);
    cancelBtn->setGeometry(150, btnTop, 75, 25);

    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    applyCurrentSkin();
    setFixedSize(sizeHint());
}

int ProvideValuesDialog::value(int index) const {
    if (index < 0 || index >= m_edits.size()) return 0;
    const int v = m_edits[index]->text().toInt();
    return qBound(m_specs[index].minValue, v, m_specs[index].maxValue);
}

bool ProvideValuesDialog::askOne(QWidget* parent,
                                 const QString& title,
                                 const QString& label,
                                 int initialValue,
                                 int minValue,
                                 int maxValue,
                                 int* outValue) {
    ProvideValuesDialog dlg(title, {{label, initialValue, minValue, maxValue}}, parent);
    if (dlg.exec() != QDialog::Accepted) return false;
    if (outValue) *outValue = dlg.value(0);
    return true;
}

bool ProvideValuesDialog::askTwo(QWidget* parent,
                                 const QString& title,
                                 const FieldSpec& f1,
                                 const FieldSpec& f2,
                                 int* out1,
                                 int* out2) {
    ProvideValuesDialog dlg(title, {f1, f2}, parent);
    if (dlg.exec() != QDialog::Accepted) return false;
    if (out1) *out1 = dlg.value(0);
    if (out2) *out2 = dlg.value(1);
    return true;
}

bool ProvideValuesDialog::askThree(QWidget* parent,
                                   const QString& title,
                                   const FieldSpec& f1,
                                   const FieldSpec& f2,
                                   const FieldSpec& f3,
                                   int* out1,
                                   int* out2,
                                   int* out3) {
    ProvideValuesDialog dlg(title, {f1, f2, f3}, parent);
    if (dlg.exec() != QDialog::Accepted) return false;
    if (out1) *out1 = dlg.value(0);
    if (out2) *out2 = dlg.value(1);
    if (out3) *out3 = dlg.value(2);
    return true;
}

// ============================================================================
// VclTextPromptDialog (skinned text prompt for Image Editor & IDE dialogs)
// ============================================================================
VclTextPromptDialog::VclTextPromptDialog(const QString& title,
                                         const QString& label,
                                         QWidget* parent,
                                         const QString& initialText,
                                         bool singleLine)
    : VclDialog(parent, VclTitleBar::CloseOnly, false) {
    setWindowTitle(title);
    setWindowIcon(SkinManager::instance().appIcon());

    auto& skin = SkinManager::instance();
    auto* body = contentWidget();
    body->setFixedSize(310, singleLine ? 98 : 170);

    auto* lbl = new QLabel(label, body);
    lbl->setGeometry(10, 8, 290, 17);

    QLineEdit* lineEd = nullptr;
    QPlainTextEdit* plainEd = nullptr;
    if (singleLine) {
        lineEd = new QLineEdit(initialText, body);
        lineEd->setGeometry(10, 28, 290, 22);
        lineEd->selectAll();
        lineEd->setFocus();
    } else {
        plainEd = new QPlainTextEdit(body);
        plainEd->setGeometry(10, 28, 290, 96);
        if (!initialText.isEmpty()) {
            plainEd->setPlainText(initialText);
            plainEd->selectAll();
        }
        plainEd->setFocus();
    }

    const int btnY = singleLine ? 62 : 134;
    auto* okBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TValuesDialog_ValuesDialog_TBitBtn_BitBtn1_Glyph_Data.png")),
        tr("&OK"), body);
    okBtn->setGeometry(10, btnY, 75, 25);
    okBtn->setDefault(true);

    auto* cancelBtn = new QPushButton(
        skin.dfmGlyph(QStringLiteral("TValuesDialog_ValuesDialog_TBitBtn_BitBtn2_Glyph_Data.png")),
        tr("&Cancel"), body);
    cancelBtn->setGeometry(225, btnY, 75, 25);

    auto doAccept = [this, lineEd, plainEd]() {
        m_text = lineEd ? lineEd->text() : plainEd->toPlainText();
        accept();
    };
    connect(okBtn, &QPushButton::clicked, this, doAccept);
    if (lineEd) {
        connect(lineEd, &QLineEdit::returnPressed, this, doAccept);
    }
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    applyCurrentSkin();
    setFixedSize(sizeHint());
}

} // namespace gmide
