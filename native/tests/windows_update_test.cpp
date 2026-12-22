#include "desktop/runtime.h"
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

// The helper is launched just as it would be by the installed tray. No
// downloads, network access, registry changes or updates during this test.
class WindowsUpdateTest : public QObject {
    Q_OBJECT
  private slots:
    void helper_data() {
        QTest::addColumn<QString>("method");
        QTest::addColumn<bool>("fail");
        QTest::newRow("native") << QString("native") << false;
        QTest::newRow("git-bash") << QString("gitbash") << false;
        QTest::newRow("native-error") << QString("native") << true;
        QTest::newRow("git-bash-error") << QString("gitbash") << true;
    }

    void helper() {
        QFETCH(QString, method);
        QFETCH(bool, fail);
        if (qEnvironmentVariable("RUNNER_ENVIRONMENT") != "github-hosted")
            QSKIP("The Windows runner exercises both installed launch methods under normal policy.");
        QTemporaryDir tmp(QDir::tempPath() + "/Kol Test & Updates XXXXXX");
        QVERIFY(tmp.isValid());
        QFile script(tmp.filePath("install.ps1"));
        QVERIFY(script.open(QFile::WriteOnly));
        script.write(R"PS(param([Parameter(Mandatory)][int]$AutoUpdatePid)
$ErrorActionPreference = 'Stop'
$proc = Get-CimInstance Win32_Process -Filter "ProcessId=$PID"
$parent = Get-CimInstance Win32_Process -Filter "ProcessId=$($proc.ParentProcessId)"
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'result'), "$AutoUpdatePid $($parent.Name)")
)PS");
        script.write(fail ? "exit 17\n" : "exit 0\n");
        script.close();
        bool completed = false;
        QString error;
        QObject lifetime;
        kol::launchUpdateCheck(method, script.fileName(), &lifetime, [&](QString message) {
            completed = true;
            error = message;
        });
        QTRY_VERIFY_WITH_TIMEOUT(completed, 15000);
        QFile result(tmp.filePath("result"));
        QVERIFY2(result.open(QFile::ReadOnly), qPrintable(error));
        const auto output = result.readAll().trimmed().split(' ');
        QCOMPARE(output.size(), 2);
        QCOMPARE(output.first().toLongLong(), QCoreApplication::applicationPid());
        qInfo() << method << "PowerShell parent" << output.last();
        if (method == "gitbash")
            QVERIFY(output.last() == "bash.exe" || output.last() == "git-bash.exe");
        else
            QCOMPARE(output.last(), QByteArray("windows_update_test.exe"));
        QCOMPARE(!error.isEmpty(), fail);
    }
};

QTEST_GUILESS_MAIN(WindowsUpdateTest)
#include "windows_update_test.moc"
