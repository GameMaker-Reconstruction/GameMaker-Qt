#pragma once

#include "core/ProjectModel.h"

#include <QString>
#include <QVector>

namespace gmide::compiler {

// Transpiles an Object event or Timeline moment's DnD action list into a single
// GML script matching GMS 1.4 GMEvent::CompressEvent / GMAction::Compile 1:1.
class DnDTranspiler {
public:
    static QString transpileActions(const QVector<ActionData>& actions);
};

} // namespace gmide::compiler
