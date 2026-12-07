// The settings the backend shows are the shown network's. A read can fail while the backend comes
// up (the module may not know its token yet) or after a switch, so it is asked again on each poll
// until it succeeds; a reply for another network, a read's or a save's, is dropped. The form
// shows what was read, and Save writes it into the network shown. One read is out at a time, and
// a reply from before a switch of network or a save is dropped: the form reloads whenever the
// settings change, and would lose what the person typed.

#include "MonerodBackend.h"
#include "logos_sdk.h"

#include <QtTest>

#include <memory>

namespace {
QString settingsOf(const char* network) {
    return QStringLiteral(R"({"dataDir":"/data/%1"})").arg(QLatin1String(network));
}
} // namespace

class SettingsTest : public QObject {
    Q_OBJECT

    std::unique_ptr<LogosAPI> m_api;
    std::unique_ptr<LogosModules> m_modules;
    std::unique_ptr<MonerodBackend> m_backend;

    void startBackend() {
        m_backend = std::make_unique<MonerodBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});
    }

private slots:
    void init() {
        m_api = std::make_unique<LogosAPI>();
        m_modules = std::make_unique<LogosModules>(m_api.get());
    }

    void cleanup() {
        m_backend.reset();
        m_modules.reset();
        m_api.reset();
    }

    void aFailedReadIsAskedAgainUntilTheSettingsArrive() {
        m_api->failConfigReads = 1;
        startBackend();

        QTRY_VERIFY_WITH_TIMEOUT(!m_backend->configJson().isEmpty(), 10000);
        QCOMPARE(m_backend->configJson(), settingsOf("stagenet"));
        const int reads = m_api->configReads;
        QVERIFY(reads >= 2);
        // Once they have arrived, the polls don't ask again.
        QTest::qWait(2500);
        QCOMPARE(m_api->configReads, reads);
    }

    // After a switch the form waits for the new network's settings rather than keep the last
    // one's, which Save would write into this network, and a failed read is asked again.
    void aFailedReadAfterASwitchIsAskedAgain() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("stagenet"));
        m_api->failConfigReads = 1;
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        QCOMPARE(m_backend->configJson(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(m_backend->configJson(), settingsOf("mainnet"), 10000);
    }

    void aReadForThePreviousNetworkIsDropped() {
        m_api->holdConfigReads = true;
        startBackend();                                          // reads stagenet's
        m_backend->selectNetwork(QStringLiteral("mainnet"));     // reads mainnet's
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), QString());
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("mainnet"));
    }

    // A node found running on another network shows that network, and waits for its settings.
    void aRunningNodesNetworkWaitsForItsOwnSettings() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("stagenet"));
        m_api->holdConfigReads = true;
        m_api->status = {{QStringLiteral("state"), QStringLiteral("running")},
                         {QStringLiteral("network"), QStringLiteral("testnet")}};
        QTRY_COMPARE_WITH_TIMEOUT(m_backend->network(), QStringLiteral("testnet"), 5000);
        QCOMPARE(m_backend->configJson(), QString());
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("testnet"));
    }

    // Save writes into the network it was pressed for, and its reply doesn't show under another.
    void aSaveForThePreviousNetworkDoesntShowUnderTheNext() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("stagenet"));
        m_api->holdConfigReads = true;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/elsewhere"})"));
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        QTRY_COMPARE(m_api->configured.size(), 1);
        QCOMPARE(m_api->configured.first().first, QStringLiteral("stagenet"));
        QTest::qWait(100);
        QCOMPARE(m_backend->configJson(), QString());
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("mainnet"));
    }

    // A failed save shows its error...
    void aFailedSaveShowsItsError() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("stagenet"));
        m_api->failConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/elsewhere"})"));
        QTRY_COMPARE(m_backend->lastError(), QStringLiteral("the RPC port is in use"));
        QCOMPARE(m_backend->configJson(), settingsOf("stagenet"));
    }

    // ...but not under the next network, if it fails once the person has switched...
    void aFailedSaveForThePreviousNetworkDoesntShowUnderTheNext() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("stagenet"));
        m_api->holdConfigures = true;
        m_api->failConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/elsewhere"})"));
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        m_api->answerConfigure();
        QCOMPARE(m_backend->lastError(), QString());
        QTRY_COMPARE(m_backend->configJson(), settingsOf("mainnet"));
    }

    // ...and one that succeeds then doesn't clear the next network's error.
    void aSaveForThePreviousNetworkKeepsTheNextsError() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("stagenet"));
        m_api->holdConfigures = true;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/elsewhere"})"));
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        m_backend->start();
        m_api->answerOperation(false);
        const QString error = m_backend->lastError();
        QVERIFY(!error.isEmpty());
        m_api->answerConfigure();
        QCOMPARE(m_backend->lastError(), error);
    }

    // A slow read: the polls don't send another while it is out.
    void aSlowReadIsNotOverlapped() {
        m_api->holdConfigReads = true;
        startBackend();
        QCOMPARE(m_api->configReads, 1);
        QTest::qWait(4500);  // two polls
        QCOMPARE(m_api->configReads, 1);
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("stagenet"));
    }

    // A read sent before a save and answered after it would bring back the settings the save
    // replaced: it is dropped.
    void aReadAnsweredAfterASaveIsDropped() {
        m_api->holdConfigReads = true;
        startBackend();
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/saved"})"));
        QTRY_COMPARE(m_backend->configJson(), QStringLiteral(R"({"dataDir":"/saved"})"));
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), QStringLiteral(R"({"dataDir":"/saved"})"));
        QTest::qWait(2500);
        QCOMPARE(m_api->configReads, 1);
    }

    // A switch while a read is out, even back to the network it was for: its reply is dropped, and
    // the network shown is read once it is in, not alongside it.
    void aSwitchDuringAReadDropsItsReply() {
        m_api->holdConfigReads = true;
        startBackend();                                          // reads stagenet's
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        m_backend->selectNetwork(QStringLiteral("stagenet"));
        QCOMPARE(m_api->configReads, 1);
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), QString());
        QCOMPARE(m_api->configReads, 2);
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("stagenet"));

        m_backend->selectNetwork(QStringLiteral("mainnet"));     // and to another network
        QCOMPARE(m_api->configReads, 3);
        m_backend->selectNetwork(QStringLiteral("testnet"));
        QCOMPARE(m_api->configReads, 3);
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), QString());
        m_api->answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("testnet"));
    }
};

QTEST_GUILESS_MAIN(SettingsTest)
#include "settings_test.moc"
