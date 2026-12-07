#include "MonerodBackend.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <utility>

namespace {
constexpr int kPollMs = 2000;
constexpr int kStartTimeoutMs = 30000;
constexpr int kStopTimeoutMs = 30000;  // a syncing node takes seconds to wind down
constexpr int kLogLines = 80;
constexpr int kIntentCallMs = 10000;
// How long a delivery waits for the node's first status before it is answered as things stand.
constexpr int kStatusWaitMs = 3 * kPollMs;
// An answer sent as the app unloads, which waits for it: kept short.
constexpr int kUnloadCallMs = 2000;
const QString kConfigureIntent = QStringLiteral("monero.node.configure");
const QStringList kNetworks = {QStringLiteral("mainnet"), QStringLiteral("stagenet"), QStringLiteral("testnet")};

bool isStopped(const QString& s) {
    return s == QLatin1String("stopped") || s == QLatin1String("failed") || s == QLatin1String("unavailable");
}

QString toJson(const QVariantMap& m) {
    return QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(m)).toJson(QJsonDocument::Compact));
}
QString describe(const QString& e) { return e.isEmpty() ? QStringLiteral("unknown error") : e; }
QString describe(const logos::CallError& e) { return describe(QString::fromStdString(e.message)); }

// monerod lines are "date time\tthread\tlevel\tcategory\tfile:line\tmessage"; keep time, level, message.
QString compactLog(const QString& raw) {
    QStringList out;
    for (const QString& line : raw.split(u'\n')) {
        const QStringList f = line.split(u'\t');
        if (f.size() < 6 || f[0].size() < 12) { out << line; continue; }
        out << f[0].mid(11) + QStringLiteral("  ") + f[2].trimmed().leftJustified(5)
                 + QStringLiteral("  ") + f.mid(5).join(u' ').trimmed();
    }
    return out.join(u'\n');
}
}

MonerodBackend::MonerodBackend(QObject* parent) : MonerodBackendSimpleSource(parent) {
    setNetwork(QStringLiteral("stagenet"));
    m_statusWait.setSingleShot(true);
    m_statusWait.setInterval(kStatusWaitMs);
    connect(&m_statusWait, &QTimer::timeout, this, [this] { configureWaiting(true); });
}

void MonerodBackend::onContextReady() {
    m_logos = new LogosModules(modules().api);
    m_poll = new QTimer(this);
    m_poll->setInterval(kPollMs);
    connect(m_poll, &QTimer::timeout, this, [this] { poll(); });
    m_poll->start();
    poll();  // reads the settings too
}

void MonerodBackend::poll() {
    if (!m_logos || m_unloading) return;
    // A settings read can fail while the backend comes up or after a switch, and the form waits
    // for one: ask again on each poll until this network's settings arrive.
    if (configJson().isEmpty()) loadConfig();
    m_logos->monerod_module.statusAsyncResult([this](logos::AsyncResult<QVariantMap> r) {
        if (!r.ok()) { setState(QStringLiteral("unavailable")); return; }
        setState(r.value.value("state").toString());
        setStatusJson(toJson(r.value));
        const QString running = r.value.value("network").toString();
        if (!running.isEmpty() && r.value.value("state").toString() != QLatin1String("stopped")
            && running != network()) {
            setNetwork(running);  // show the node that is actually running
            setConfigJson({});
            ++m_configGen;
            loadConfig();
        }
        m_statusKnown = true;
        configureWaiting();
    });
    m_logos->monerod_module.logTailAsyncResult(kLogLines, [this](logos::AsyncResult<QString> r) {
        if (r.ok()) setLogText(compactLog(r.value));
    });
}

// One read at a time. A reply from before a switch of network or a save is dropped, so the form
// shows, and Save writes, this network's settings as they are now; settings still missing then
// are read again at once.
void MonerodBackend::loadConfig() {
    if (!m_logos || m_unloading || m_configReading) return;
    m_configReading = true;
    const quint64 gen = m_configGen;
    m_logos->monerod_module.getConfigAsyncResult(network(), [this, gen](logos::AsyncResult<QVariantMap> r) {
        m_configReading = false;
        if (gen != m_configGen) {
            if (configJson().isEmpty()) loadConfig();
            return;
        }
        if (r.ok()) setConfigJson(toJson(r.value));
    });
}

void MonerodBackend::selectNetwork(QString n) {
    if (n == network()) return;
    setNetwork(n);
    setConfigJson({});  // the form waits for this network's settings rather than show the last one's
    ++m_configGen;
    setLastError({});
    loadConfig();
}

void MonerodBackend::saveConfig(QString configJson) {
    if (!m_logos || m_unloading) return;
    const QString n = network();
    const QVariantMap cfg = QJsonDocument::fromJson(configJson.toUtf8()).object().toVariantMap();
    m_logos->monerod_module.configureAsyncResult(n, cfg, [this, n](logos::AsyncResult<LogosResult> r) {
        const QString error = !r.ok() ? describe(r.error)
                            : !r.value.success ? describe(r.value.error.toString()) : QString();
        // A reply for another network neither shows its error under this one nor clears this one's.
        if (n != network()) {
            if (!error.isEmpty())
                qWarning().noquote() << "monerod_ui: saving" << n << "settings failed:" << error;
            return;
        }
        setLastError(error);
        if (!error.isEmpty()) return;
        ++m_configGen;  // a read sent before this reply would bring back the settings it replaced
        setConfigJson(toJson(r.value.value.toMap()));
    });
}

void MonerodBackend::start() {
    if (!m_logos || m_unloading || busy()) return;
    setBusy(true);
    setLastError({});
    m_logos->monerod_module.startAsyncResult(network(), [this](logos::AsyncResult<LogosResult> r) {
        setBusy(false);
        if (!r.ok()) setLastError(describe(r.error));
        else if (!r.value.success) setLastError(describe(r.value.error.toString()));
        poll();
    }, Timeout(kStartTimeoutMs));
}

void MonerodBackend::stop() {
    if (!m_logos || m_unloading || busy()) return;
    setBusy(true);
    m_logos->monerod_module.stopAsyncResult([this](logos::AsyncResult<LogosResult> r) {
        setBusy(false);
        if (!r.ok()) setLastError(describe(r.error));
        poll();
    }, Timeout(kStopTimeoutMs));
}

// A changed Tor port takes a restart: monerod reads --tx-proxy once, at start.
void MonerodBackend::restart() {
    if (!m_logos || m_unloading || busy()) return;
    setBusy(true);
    setLastError({});
    m_logos->monerod_module.stopAsyncResult([this](logos::AsyncResult<LogosResult> r) {
        setBusy(false);
        if (!r.ok()) { setLastError(describe(r.error)); poll(); return; }
        if (m_unloading) {
            qWarning().noquote() << "monerod_ui: unloading, so the node isn't started again after its stop";
            return;
        }
        start();
    }, Timeout(kStopTimeoutMs));
}

void MonerodBackend::refresh() { poll(); }

// A hand-off: Basecamp has raised the app, so take it and answer once this returns.
QString MonerodBackend::deliver(const QString& dispatch, const QString& intent,
                                const QString& paramsJson, const QString&) {
    if (intent != kConfigureIntent || !isContextReady()) return QStringLiteral("{\"ok\":false}");
    // The unload is done and the host may tear the backend down: an answer could be lost.
    if (m_unloadDone) {
        qWarning().noquote() << "monerod_ui: unloaded, so" << kConfigureIntent << dispatch << "is refused";
        return QStringLiteral("{\"ok\":false}");
    }
    const QString network = QJsonDocument::fromJson(paramsJson.toUtf8()).object()
                                .value(QStringLiteral("network")).toString();
    ++m_answering;  // until intents_module has replied to its answer
    QMetaObject::invokeMethod(this, [this, dispatch, network] {
        if (m_unloading) { answer(dispatch, false, QStringLiteral("failed"), kUnloadCallMs); return; }
        m_waiting.append({dispatch, network});
        configureWaiting();
    }, Qt::QueuedConnection);
    return QStringLiteral("{\"ok\":true}");
}

// Whether the node is stopped is known from the first status that answers; a failed one says
// only that the module didn't. Deliveries wait for it, at most kStatusWaitMs, and are then answered
// as things stand, an unknown state counting as stopped.
void MonerodBackend::configureWaiting(bool waited) {
    if (m_waiting.isEmpty()) return;
    if (!m_statusKnown && !waited) {
        if (!m_statusWait.isActive()) m_statusWait.start();
        return;
    }
    m_statusWait.stop();
    const QList<Waiting> waiting = std::exchange(m_waiting, {});
    for (const Waiting& w : waiting) configure(w.dispatch, w.network);
}

// The network asked for is shown if the node is stopped, as the network picker is, or if no
// status has answered yet: the first that does shows a running node's own network again.
void MonerodBackend::configure(const QString& dispatch, const QString& network) {
    const bool known = network.isEmpty() || kNetworks.contains(network);
    const bool mayShow = state().isEmpty() || isStopped(state());
    if (known && !network.isEmpty() && mayShow) selectNetwork(network);
    answer(dispatch, known, known ? QString() : QStringLiteral("bad_request"), kIntentCallMs);
}

// Being brought here is the whole request, so the answer is sent once: one that fails is logged,
// and a refusal (intents_module no longer holds the delivery) is final.
void MonerodBackend::answer(const QString& dispatch, bool ok, const QString& error, int timeoutMs) {
    modules().bind_intents(QStringLiteral("intents_module"))
        .respondAsyncResult(dispatch, ok, QStringLiteral("{}"), error,
                            [this, dispatch](logos::AsyncResult<QString> r) {
            if (!r.ok())
                qWarning().noquote() << "monerod_ui: answering" << kConfigureIntent << dispatch
                                     << "failed:" << describe(r.error);
            else if (!QJsonDocument::fromJson(r.value.toUtf8()).object().value(QStringLiteral("ok")).toBool())
                qWarning().noquote() << "monerod_ui: intents_module refused the answer to"
                                     << kConfigureIntent << dispatch << r.value;
            answered();
        }, Timeout(timeoutMs));
}

// Its answer's call has ended. An unload waiting for the answers is done after the last.
void MonerodBackend::answered() {
    if (--m_answering > 0 || !m_unloadWaits) return;
    m_unloadWaits = false;
    m_unloadDone = true;
    unloadFinished();
}

// The deliveries still waiting are answered failed: the app went before it could act on them.
// The unload is done once intents_module has replied to every answer, these and any already sent
// or still to come; each call has a Timeout, so it ends. After that a delivery is refused.
LogosShutdown MonerodBackend::aboutToUnload() {
    m_unloading = true;
    m_statusWait.stop();
    if (m_poll) m_poll->stop();
    const QList<Waiting> waiting = std::exchange(m_waiting, {});
    for (const Waiting& w : waiting) answer(w.dispatch, false, QStringLiteral("failed"), kUnloadCallMs);
    m_unloadWaits = m_answering > 0;
    m_unloadDone = !m_unloadWaits;
    return m_unloadWaits ? LogosShutdown::Asynchronous : LogosShutdown::Synchronous;
}
