#pragma once

// The logos_sdk.h logos-module-builder generates for monerod_ui_backend, faked: the calls
// MonerodBackend makes, with the generated signatures (`nix build .#generate`). monerod_module
// answers status(), getConfig() and configure(), and holds start() and stop() for the test to
// answer; intents_module records each respond and answers it, from the event loop or
// when the test releases it, with the next of the test's answers (taken, once they run out).

#include <QCoreApplication>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <functional>
#include <string>
#include <utility>

#include "logos_api.h"
#include "logos_module_context.h"

struct Timeout {
    Timeout() = default;
    explicit Timeout(int ms) : ms(ms) {}
    int ms = 0;
};

namespace logos {
struct CallError {
    std::string code;
    std::string message;
    std::string origin;
    bool ok() const { return code.empty(); }
};
template <typename T>
struct AsyncResult {
    T value{};
    CallError error;
    bool ok() const { return error.ok(); }
};
} // namespace logos

struct LogosResult {
    bool success = false;
    QVariant value;
    QVariant error;
};

// The LogosAPI the backend makes its own LogosModules from: what the fake module answers and
// records lives here, so both LogosModules see it. Its answers are posted to `events`, so those
// still pending when a test ends go with it rather than reach the next test's backend.
class LogosAPI {
public:
    QObject events;
    // start() and stop() are named in `operations`, in order, and wait for answerOperation(),
    // oldest first. statusCalls counts the status() calls.
    QStringList operations;
    QList<std::function<void(logos::AsyncResult<LogosResult>)>> heldOperations;
    void answerOperation(bool success) {
        logos::AsyncResult<LogosResult> r;
        r.value.success = success;
        if (!heldOperations.isEmpty()) heldOperations.takeFirst()(r);
    }
    int statusCalls = 0;
    // status() answers `status`, from the event loop. While holdStatus, the calls wait for
    // answerStatus(), which answers them and stops holding, or failHeldStatus(), which fails them.
    QVariantMap status{{QStringLiteral("state"), QStringLiteral("stopped")}};
    bool holdStatus = false;
    QList<std::function<void(logos::AsyncResult<QVariantMap>)>> heldStatus;
    void answerHeldStatus(const logos::AsyncResult<QVariantMap>& r) {
        const auto held = std::exchange(heldStatus, {});
        for (const auto& cb : held) cb(r);
    }
    void answerStatus(const QVariantMap& s) {
        status = s;
        holdStatus = false;
        logos::AsyncResult<QVariantMap> r;
        r.value = s;
        answerHeldStatus(r);
    }
    void failHeldStatus() {
        logos::AsyncResult<QVariantMap> r;
        r.error = {"call_failed", "auth token not recognized", "monerod_module"};
        answerHeldStatus(r);
    }
    // getConfig(network) answers {"dataDir": "/data/<network>"}, failing the first failConfigReads
    // reads; while holdConfigReads, the answers wait for answerConfigRead(), oldest first.
    int failConfigReads = 0;
    int configReads = 0;
    bool holdConfigReads = false;
    QList<std::function<void()>> heldConfigReads;
    void answerConfigRead() {
        if (!heldConfigReads.isEmpty()) heldConfigReads.takeFirst()();
    }
    // configure(network, settings) takes them and answers with them; each is kept here. The first
    // failConfigures are refused; while holdConfigures, the answers wait for answerConfigure().
    QList<QPair<QString, QVariantMap>> configured;
    int failConfigures = 0;
    bool holdConfigures = false;
    QList<std::function<void()>> heldConfigures;
    void answerConfigure() {
        if (!heldConfigures.isEmpty()) heldConfigures.takeFirst()();
    }
};

struct MonerodModule {
    LogosAPI* api = nullptr;
    template <typename Cb, typename... A> void statusAsyncResult(Cb cb, A&&...) {
        if (!api) return;
        ++api->statusCalls;
        if (api->holdStatus) { api->heldStatus.append(cb); return; }
        logos::AsyncResult<QVariantMap> r;
        r.value = api->status;
        QMetaObject::invokeMethod(&api->events, [cb, r] { cb(r); }, Qt::QueuedConnection);
    }
    template <typename... A> void logTailAsyncResult(A&&...) {}
    template <typename Cb, typename... A> void getConfigAsyncResult(const QString& network, Cb cb, A&&...) {
        if (!api) return;
        ++api->configReads;
        logos::AsyncResult<QVariantMap> r;
        if (api->failConfigReads > 0) {
            --api->failConfigReads;
            r.error = {"call_failed", "auth token not recognized", "monerod_module"};
        } else {
            r.value = {{QStringLiteral("dataDir"), QStringLiteral("/data/") + network}};
        }
        if (api->holdConfigReads) api->heldConfigReads.append([cb, r] { cb(r); });
        else QMetaObject::invokeMethod(&api->events, [cb, r] { cb(r); }, Qt::QueuedConnection);
    }
    template <typename Cb, typename... A>
    void configureAsyncResult(const QString& network, const QVariantMap& settings, Cb cb, A&&...) {
        if (!api) return;
        api->configured.append({network, settings});
        logos::AsyncResult<LogosResult> r;
        if (api->failConfigures > 0) {
            --api->failConfigures;
            r.value = {false, {}, QStringLiteral("the RPC port is in use")};
        } else {
            r.value = {true, settings, {}};
        }
        if (api->holdConfigures) api->heldConfigures.append([cb, r] { cb(r); });
        else QMetaObject::invokeMethod(&api->events, [cb, r] { cb(r); }, Qt::QueuedConnection);
    }
    template <typename Cb, typename... A> void startAsyncResult(const QString&, Cb cb, A&&...) {
        if (!api) return;
        api->operations << QStringLiteral("start");
        api->heldOperations.append(cb);
    }
    template <typename Cb, typename... A> void stopAsyncResult(Cb cb, A&&...) {
        if (!api) return;
        api->operations << QStringLiteral("stop");
        api->heldOperations.append(cb);
    }
};

struct Intents {
    // How intents_module answers a respond: it takes it, refuses it (it no longer holds the
    // delivery), or the call fails (no reply within its timeout).
    enum class Answer { Taken, Refused, CallFailed };
    struct Respond {
        QString module, dispatch;
        bool ok;
        QString dataJson, error;
    };

    QString module;
    QList<Answer>* answers = nullptr;
    QList<Respond>* responds = nullptr;
    QObject* events = nullptr;  // the answers are posted here
    const bool* hold = nullptr;                    // ...or, while it is set, kept in held
    QList<std::function<void()>>* held = nullptr;

    void respondAsync(const QString& dispatch, bool ok, const QString& dataJson, const QString& error,
                      std::function<void(QString)> callback, Timeout = Timeout()) {
        const Answer a = next(dispatch, ok, dataJson, error);
        // The generated respondAsync hands a failed call over as an empty reply.
        const QString reply = a == Answer::Taken     ? QStringLiteral("{\"ok\":true}")
                            : a == Answer::Refused   ? QStringLiteral("{\"ok\":false}")
                                                     : QString();
        QMetaObject::invokeMethod(events, [callback, reply] { callback(reply); },
                                  Qt::QueuedConnection);
    }
    void respondAsyncResult(const QString& dispatch, bool ok, const QString& dataJson, const QString& error,
                            std::function<void(logos::AsyncResult<QString>)> callback, Timeout = Timeout()) {
        const Answer a = next(dispatch, ok, dataJson, error);
        logos::AsyncResult<QString> r;
        if (a == Answer::CallFailed) r.error = {"call_failed", "timed out", module.toStdString()};
        else r.value = a == Answer::Taken ? QStringLiteral("{\"ok\":true}") : QStringLiteral("{\"ok\":false}");
        if (*hold) held->append([callback, r] { callback(r); });
        else QMetaObject::invokeMethod(events, [callback, r] { callback(r); }, Qt::QueuedConnection);
    }

private:
    Answer next(const QString& dispatch, bool ok, const QString& dataJson, const QString& error) {
        responds->append({module, dispatch, ok, dataJson, error});
        return answers->isEmpty() ? Answer::Taken : answers->takeFirst();
    }
};

struct LogosModules {
    LogosModules() = default;
    explicit LogosModules(LogosAPI* api) : api(api) { monerod_module.api = api; }

    LogosAPI* api = nullptr;
    MonerodModule monerod_module;
    QList<Intents::Answer> intentsAnswers;  // for the next responds, in order
    QList<Intents::Respond> responds;
    // While holdResponds, intents_module's replies to respondAsyncResult wait for releaseRespond(),
    // oldest first.
    bool holdResponds = false;
    QList<std::function<void()>> heldResponds;
    void releaseRespond() {
        if (!heldResponds.isEmpty()) heldResponds.takeFirst()();
    }

    QObject events;                         // the intents answers still pending when a test ends go with it

    Intents bind_intents(const QString& moduleName) {
        return Intents{moduleName, &intentsAnswers, &responds, &events, &holdResponds, &heldResponds};
    }
};
