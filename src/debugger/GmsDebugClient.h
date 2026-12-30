#pragma once

#include "debugger/GmsDebugTypes.h"

#include <QObject>
#include <QString>
#include <QThread>
#include <QVector>
#include <atomic>

namespace gmide {

class GmsDebugWorker;

// Native cross-platform GMS 1.4 TCP debugger client (Winsock2 on Windows, POSIX sockets on Linux/macOS;
// intentionally avoids Qt6::Network to keep distribution footprint minimal).
// Runs all blocking socket I/O on a dedicated worker thread and emits queued Qt signals to the UI thread.
class GmsDebugClient : public QObject {
    Q_OBJECT
public:
    explicit GmsDebugClient(QObject* parent = nullptr);
    ~GmsDebugClient() override;

    GmsDebugState state() const { return m_state.load(std::memory_order_relaxed); }

    // Connect to Runner.exe -debug on host:port and load symbol database from yydebugPath.
    // initialBreakpoints: list of (scriptName, line0Based) breakpoints to install before resuming Runner.
    void connectToTarget(const QString& host,
                         int port,
                         const QString& yydebugPath,
                         const QVector<QPair<QString, int>>& initialBreakpoints = {});
    void disconnectFromTarget();

    // Execution control
    void pauseTarget();
    void resumeTarget();
    void restartTarget();
    void stepTarget(GmsStepMode mode);

    // Breakpoints: (absoluteVmAddress = script.baseAddress + vmOffset, enabled)
    void sendBreakpoints(const QVector<QPair<uint64_t, bool>>& updates);

    // Polling & profiler toggles
    void setRealtimeUpdate(bool enabled);
    void setProfilerRecording(bool recording, bool maxSpeed);
    void clearProfilerData();

    // On-demand inspection queries
    void requestInstanceById(uint32_t instanceId);
    void requestInstanceByAddr(uint64_t instancePtr);
    void requestArray(uint64_t arrayPtr, int startRow = -1);
    void requestDs(GmsDsType dsType, int dsId, int startIndex = 0);
    void requestSelectedInstanceUnderCursor();
    void pokeDsValue(GmsDsType dsType, int dsId, int index1, int index2, const GmsRValue& value);

signals:
    void stateChanged(gmide::GmsDebugState state, const QString& statusText);
    void layoutReady(const gmide::GmsDebugLayout& layout);
    void statsUpdated(int fps, uint32_t memUsedBytes, uint64_t memFreeBytes);
    void debugOutputReceived(const QString& text);
    void stateUpdated(const gmide::GmsDebugSnapshot& snapshot);
    void instanceFetched(uint32_t instanceId, const gmide::GmsDebugInstance& instance);
    void instanceByAddrFetched(uint64_t instancePtr, const gmide::GmsDebugInstance& instance);
    void arrayFetched(const gmide::GmsDebugArrayData& data);
    void dsFetched(const gmide::GmsDebugDsData& data);
    void selectedInstanceChanged(int instanceId);
    void profilerUpdated(const gmide::GmsProfilerSnapshot& snapshot);
    void connectionError(const QString& message);

private:
    QThread m_workerThread;
    GmsDebugWorker* m_worker = nullptr;
    std::atomic<GmsDebugState> m_state{GmsDebugState::Disconnected};
    std::shared_ptr<std::atomic<bool>> m_abortConnect;
};

} // namespace gmide
