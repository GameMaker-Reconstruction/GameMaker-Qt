#pragma once

#include "core/ProjectDialect.h"
#include "skin/VclWindowFrame.h"

#include <QElapsedTimer>

class QLabel;
class QProgressBar;

namespace gmide {

// 1:1 recreation of GMS 1.4's TProgressForm (ClientWidth=299, ClientHeight=46):
// raised inner panel with clBtnHighlight/clBtnShadow 1px bevel, current resource
// path label (8, 2, 283, 14), and VCLSkin-styled progress bar (8, 17, 281, 17).
class ProgressDialog : public VclDialog {
    Q_OBJECT
public:
    explicit ProgressDialog(const QString& title, QWidget* parent = nullptr);

    // Updates progress (0..100) and resource path text, throttling UI repaints
    // to ~60 FPS so loading/saving stays fast while animating smoothly.
    void setProgress(int percent, const QString& label, bool forceRepaint = false);

    // Unlocks the close guard and closes the dialog cleanly.
    void finishAndClose();

    // Formats authentic GMS/GM8 title: "<Name> - GMX Loading" / "<Name> - GMX Saving" / etc.
    static QString formatTitle(const QString& projectPath, ProjectDialect dialect, bool saving);

protected:
    void closeEvent(QCloseEvent* event) override;
    void reject() override;

private:
    void centerOnHostOrScreen(QWidget* host);

    QLabel* m_label = nullptr;
    QProgressBar* m_bar = nullptr;
    QElapsedTimer m_paintTimer;
    bool m_allowClose = false;
};

} // namespace gmide
