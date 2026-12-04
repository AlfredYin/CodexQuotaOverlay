#include "services/codexappserver.h"
#include "viewmodels/quotaviewmodel.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

namespace {
int fail(const char *message)
{
    std::fputs(message, stderr);
    std::fputc('\n', stderr);
    return 1;
}

void writeMessage(QFile &output, const QJsonObject &message)
{
    output.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    output.flush();
}

int runFakeServer()
{
    QFile input;
    QFile output;
    if (!input.open(stdin, QIODevice::ReadOnly) || !output.open(stdout, QIODevice::WriteOnly))
        return fail("Cannot open fake app-server streams.");

    const bool switchAccount = qEnvironmentVariable("QUOTA_OVERLAY_TEST_SCENARIO") == "account-switch";
    int accountReads = 0;
    int quotaReads = 0;
    while (true) {
        const auto line = input.readLine();
        if (line.isEmpty())
            return 0;
        const auto request = QJsonDocument::fromJson(line).object();
        const auto method = request.value("method").toString();
        if (method == "initialized")
            continue;

        QJsonObject result;
        if (method == "account/read") {
            ++accountReads;
            if (switchAccount && accountReads == 2)
                writeMessage(output, {{"method", "account/updated"}});
            const bool newAccount = switchAccount && accountReads > 2;
            result.insert("account", QJsonObject{
                {"type", "chatgpt"},
                {"email", newAccount ? "new@example.test" : "old@example.test"},
                {"planType", newAccount ? "new_tier" : "old_tier"}
            });
        } else if (method == "account/rateLimits/read") {
            result.insert("rateLimits", QJsonObject{{"primary", QJsonObject{
                {"windowDurationMins", 300}, {"usedPercent", quotaReads++ == 0 ? 90 : 25}
            }}});
        } else if (method != "initialize") {
            return fail("Unexpected app-server request.");
        }
        writeMessage(output, {{"id", request.value("id")}, {"result", result}});
    }
}

bool waitForQuota(const QuotaViewModel &viewModel, const QString &percent)
{
    const auto ready = [&] {
        const auto &state = viewModel.state();
        return state.status == "官方查询" && !state.rows.isEmpty() && state.rows.front().percent == percent;
    };
    if (!ready()) {
        QEventLoop loop;
        QObject::connect(&viewModel, &QuotaViewModel::stateChanged, &loop, [&] {
            if (ready())
                loop.quit();
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return ready();
}

int verifyAccountSwitch(CodexAppServer &server, QuotaViewModel &viewModel)
{
    bool cleared = false;
    QObject observer;
    QObject::connect(&server, &CodexAppServer::accountChanged, &observer, [&] {
        const auto &state = viewModel.state();
        cleared = state.pools.isEmpty() && !state.details.contains("Old tier");
    });
    viewModel.refresh();
    if (!waitForQuota(viewModel, "75%"))
        return fail("Account change did not refresh the quota.");
    if (!viewModel.state().details.contains("New tier"))
        return fail("The stale account/read reply supplied the plan for the new quota.");
    if (!cleared)
        return fail("The previous account's quota or plan remained visible after the notification.");
    return 0;
}

int verifyRepeatedNotifications(CodexAppServer &server, QuotaViewModel &viewModel)
{
    QTimer notifications;
    QObject::connect(&notifications, &QTimer::timeout, &server, [&] {
        if (!server.isBusy())
            server.quotaChanged();
    });
    notifications.start(200);
    return waitForQuota(viewModel, "75%") ? 0 : fail("Repeated notifications postponed quota refresh.");
}
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.mid(1) == QStringList{"app-server", "--stdio"})
        return runFakeServer();

    const auto scenario = arguments.value(1);
    if (scenario != "account-switch" && scenario != "quota-notifications")
        return fail("Expected an account-switch or quota-notifications scenario.");

    QTemporaryDir bin(QDir::current().filePath("quota-test-XXXXXX"));
#ifdef Q_OS_WIN
    const auto fakePath = bin.filePath("codex.exe");
#else
    const auto fakePath = bin.filePath("codex");
#endif
    if (!bin.isValid() || !QFile::copy(app.applicationFilePath(), fakePath))
        return fail("Cannot create the fake codex executable.");
#ifndef Q_OS_WIN
    if (!QFile::setPermissions(fakePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
        return fail("Cannot make the fake codex executable runnable.");
#endif
    const auto directory = QFile::encodeName(QDir::toNativeSeparators(bin.path()));
    qputenv("PATH", directory + QDir::listSeparator().toLatin1() + qgetenv("PATH"));
    qputenv("QUOTA_OVERLAY_TEST_SCENARIO", scenario.toLatin1());

    CodexAppServer server;
    QuotaViewModel viewModel(server);
    viewModel.refresh();
    if (!waitForQuota(viewModel, "10%"))
        return fail("The initial fake quota could not be read.");
    if (scenario == "account-switch")
        return verifyAccountSwitch(server, viewModel);
    return verifyRepeatedNotifications(server, viewModel);
}
