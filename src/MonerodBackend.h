#pragma once

#include "logos_api.h"
#include "logos_sdk.h"
#include "logos_module_context.h"
#include "rep_MonerodBackend_source.h"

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

private:
    void poll();
    void loadConfig();
    void configure(const QString& dispatch, const QString& network);

    LogosModules* m_logos = nullptr;
    QTimer* m_poll = nullptr;
};
