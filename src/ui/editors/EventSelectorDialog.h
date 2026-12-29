#pragma once

#include "core/ProjectModel.h"

#include <QDialog>

namespace gmide {

class VclTitleBar;
class VclWindowBorderController;

// 1:1 recreation of GMS 1.4 / GM 8.1 TEventForm ("Choose the Event to Add", 249x263).
class EventSelectorDialog : public QDialog {
    Q_OBJECT
public:
    EventSelectorDialog(const Project* project, QWidget* parent = nullptr);

    ObjectEvent selectedEvent() const { return m_result; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void finishWith(int type, int numb, const QString& objName = QString(), const QString& trigName = QString());
    void popupAlarmMenu(QWidget* anchor);
    void popupStepMenu(QWidget* anchor);
    void popupCollisionMenu(QWidget* anchor);
    void popupKeyMenu(QWidget* anchor, int eventType);
    void popupMouseMenu(QWidget* anchor);
    void popupOtherMenu(QWidget* anchor);
    void popupDrawMenu(QWidget* anchor);
    void popupAsyncMenu(QWidget* anchor);
    void popupTriggerMenu(QWidget* anchor);

    const Project* m_project = nullptr;
    ObjectEvent m_result;

    VclTitleBar* m_titleBar = nullptr;
    VclWindowBorderController* m_borderCtrl = nullptr;
};

} // namespace gmide
