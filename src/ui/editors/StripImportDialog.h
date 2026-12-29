#pragma once

#include "skin/VclWindowFrame.h"

#include <QImage>
#include <QVector>

class QLineEdit;

namespace gmide {

// ============================================================================
// Exact 1:1 Loading a Strip Image Dialog (TStripForm, 597x366 client)
// ============================================================================
class StripImportDialog : public VclDialog {
    Q_OBJECT
public:
    explicit StripImportDialog(const QImage& stripImage, QWidget* parent = nullptr);

    QVector<QImage> extractedFrames() const;

private:
    class StripPreviewCanvas;

    void updatePreview();

    QImage m_source;
    QLineEdit* m_numEdit = nullptr;
    QLineEdit* m_rowEdit = nullptr;
    QLineEdit* m_wEdit = nullptr;
    QLineEdit* m_hEdit = nullptr;
    QLineEdit* m_hCellEdit = nullptr;
    QLineEdit* m_vCellEdit = nullptr;
    QLineEdit* m_xOffEdit = nullptr;
    QLineEdit* m_yOffEdit = nullptr;
    QLineEdit* m_xSepEdit = nullptr;
    QLineEdit* m_ySepEdit = nullptr;
    StripPreviewCanvas* m_preview = nullptr;
};

} // namespace gmide
