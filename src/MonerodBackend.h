#pragma once

#include "logos_api.h"
#include "logos_sdk.h"
#include "logos_module_context.h"
#include "rep_MonerodBackend_source.h"

#include <QList>
#include <QTimer>

class MonerodBackend : public MonerodBackendSimpleSource, public LogosModuleContext {
    Q_OBJECT
public:
    explicit MonerodBackend(QObject* parent = nullptr);

    void selectNetwork(QString network) override;
    void saveConfig(QString configJson) override;
    void start() override;
    void stop() override;
    void restart() override;
    void refresh() override;

    // intents_module's delivery of monero.node.configure; the generated glue
    // lets no one else call it.
    QString deliver(const QString& dispatch, const QString& intent,
                    const QString& paramsJson, const QString& requester);

protected:
    void onContextReady() override;
    LogosShutdown aboutToUnload() override;

private:
    void poll();
    void loadConfig();
    void configureWaiting(bool waited = false);
    void configure(const QString& dispatch, const QString& network);
    void answer(const QString& dispatch, bool ok, const QString& error, int timeoutMs);
    void answered();

    LogosModules* m_logos = nullptr;
    QTimer* m_poll = nullptr;
    // Deliveries waiting for the first status that answers, when the node's state is known.
    struct Waiting { QString dispatch, network; };
    QList<Waiting> m_waiting;
    bool m_statusKnown = false;
    QTimer m_statusWait;
    // One settings read at a time. A switch of network or a save makes a newer generation, and a
    // reply from an older one is dropped.
    bool m_configReading = false;
    quint64 m_configGen = 0;
    // Deliveries taken whose answer intents_module hasn't replied to, or whose call hasn't
    // failed, yet: the unload waits for them.
    int m_answering = 0;
    bool m_unloading = false;    // aboutToUnload() ran: nothing new starts, a delivery is answered failed
    bool m_unloadWaits = false;  // it returned Asynchronous and unloadFinished() hasn't run
    bool m_unloadDone = false;   // it returned Synchronous or unloadFinished() ran: deliveries are refused
};
