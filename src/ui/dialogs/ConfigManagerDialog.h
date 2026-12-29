#pragma once

#include "core/ProjectModel.h"
#include "skin/VclWindowFrame.h"

#include <QString>
#include <QVector>

class QListWidget;

namespace gmide {

// ============================================================================
// Exact 1:1 TMaker_ConfigCreate (361x202 client) - Create Configuration
// ============================================================================
class ConfigCreateDialog : public VclDialog {
    Q_OBJECT
public:
    explicit ConfigCreateDialog(const QStringList& existingConfigs, QWidget* parent = nullptr);

    QString configName() const { return m_name; }
    QString sourceConfigName() const { return m_source; }

private:
    QString m_name;
    QString m_source;
};

// ============================================================================
// Exact 1:1 TMaker_ConfigManager (302x355 client) - Manage Configurations
// ============================================================================
class ConfigManagerDialog : public VclDialog {
    Q_OBJECT
public:
    ConfigManagerDialog(const QVector<GmsConfig>& configs,
                        const QString& activeConfigName,
                        QWidget* parent = nullptr);

    const QVector<GmsConfig>& resultConfigs() const { return m_configs; }
    QString resultActiveConfigName() const { return m_activeName; }

private:
    void rebuildList(int selectRow = -1);

    QVector<GmsConfig> m_configs;
    QString m_activeName;
    QListWidget* m_list = nullptr;
};

} // namespace gmide
