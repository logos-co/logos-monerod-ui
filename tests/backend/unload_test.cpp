// Once the app unloads, the backend starts nothing new: no poll, no settings read, no node
// operation from a slot, and not the start a restart goes on to when its stop answers late.

#include "MonerodBackend.h"
#include "logos_sdk.h"

#include <QtTest>

#include <memory>

namespace {
QStringList g_warnings;
void capture(QtMsgType type, const QMessageLogContext&, const QString& message) {
    if (type == QtWarningMsg) g_warnings << message;
}
} // namespace

class UnloadTest : public QObject {
    Q_OBJECT

    std::unique_ptr<LogosAPI> m_api;
    std::unique_ptr<LogosModules> m_modules;
    std::unique_ptr<MonerodBackend> m_backend;

    void startBackend() {
        m_api = std::make_unique<LogosAPI>();
        m_modules = std::make_unique<LogosModules>(m_api.get());
        m_backend = std::make_unique<MonerodBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});
        QTRY_COMPARE(m_backend->state(), QStringLiteral("stopped"));
    }

private slots:
    void init() {
        g_warnings.clear();
        qInstallMessageHandler(capture);
    }

    void cleanup() {
        m_backend.reset();
        m_modules.reset();
        m_api.reset();
        qInstallMessageHandler(nullptr);
    }

    // The node has stopped when the reply comes, but the app is going: it isn't started again,
    // and that is logged.
    void aRestartOutstandingAtUnloadStartsNothing() {
        startBackend();
        m_backend->restart();
        QCOMPARE(m_api->operations, QStringList{QStringLiteral("stop")});
        m_backend->_logosCoreAboutToUnload_();
        const int polls = m_api->statusCalls;
        m_api->answerOperation(true);
        QTest::qWait(100);
        QCOMPARE(m_api->operations, QStringList{QStringLiteral("stop")});
        QCOMPARE(m_api->statusCalls, polls);
        QVERIFY(!m_backend->busy());
        QVERIFY2(g_warnings.join(u'\n').contains(QStringLiteral("isn't started")), qPrintable(g_warnings.join(u'\n')));
    }

    // A start or a stop answered after the unload doesn't poll.
    void aStartOrStopOutstandingAtUnloadPollsNothing() {
        startBackend();
        m_backend->start();
        m_backend->_logosCoreAboutToUnload_();
        int polls = m_api->statusCalls;
        m_api->answerOperation(true);
        QTest::qWait(100);
        QCOMPARE(m_api->statusCalls, polls);
        QVERIFY(!m_backend->busy());

        m_backend.reset();
        startBackend();
        m_backend->stop();
        m_backend->_logosCoreAboutToUnload_();
        polls = m_api->statusCalls;
        m_api->answerOperation(true);
        QTest::qWait(100);
        QCOMPARE(m_api->statusCalls, polls);
    }

    // After the unload the slots and the poll timer call nothing.
    void nothingStartsAfterTheUnload() {
        startBackend();
        m_backend->_logosCoreAboutToUnload_();
        const int polls = m_api->statusCalls, reads = m_api->configReads;
        m_backend->start();
        m_backend->stop();
        m_backend->restart();
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/elsewhere"})"));
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        m_backend->refresh();
        QTest::qWait(2500);
        QVERIFY(m_api->operations.isEmpty());
        QVERIFY(m_api->configured.isEmpty());
        QCOMPARE(m_api->statusCalls, polls);
        QCOMPARE(m_api->configReads, reads);
    }
};

QTEST_GUILESS_MAIN(UnloadTest)
#include "unload_test.moc"
