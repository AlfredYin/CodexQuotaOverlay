#include "services/codexappserver.h"
#include "services/resetforecastservice.h"
#include "viewmodels/quotaviewmodel.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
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

    const auto scenario = qEnvironmentVariable("QUOTA_OVERLAY_TEST_SCENARIO");
    const bool switchAccount = scenario == "account-switch";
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
            if (scenario == "refresh-diagnostics" && accountReads == 2) {
                writeMessage(output, {{"id", request.value("id")}, {"error", QJsonObject{
                    {"code", -32042}, {"message", "private fixture message"}
                }}});
                continue;
            }
            if (scenario == "refresh-diagnostics" && accountReads == 3)
                return 42;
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

template<typename Predicate>
bool waitForState(const QuotaViewModel &viewModel, Predicate ready)
{
    if (!ready(viewModel.state())) {
        QEventLoop loop;
        QObject::connect(&viewModel, &QuotaViewModel::stateChanged, &loop, [&] {
            if (ready(viewModel.state()))
                loop.quit();
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return ready(viewModel.state());
}

bool waitForQuota(const QuotaViewModel &viewModel, const QString &percent)
{
    return waitForState(viewModel, [&](const QuotaViewState &state) {
        return state.status == "官方查询" && !state.rows.isEmpty() && state.rows.front().percent == percent;
    });
}

int verifyResetForecast()
{
    QTcpServer listener;
    if (!listener.listen(QHostAddress::LocalHost))
        return fail("Cannot listen for the forecast request.");
    int requests = 0;
    bool anonymousGet = false;
    QObject::connect(&listener, &QTcpServer::newConnection, &listener, [&] {
        auto *socket = listener.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, request = QByteArray{}]() mutable {
            request += socket->readAll();
            if (!request.contains("\r\n\r\n"))
                return;

            const auto now = QDateTime::currentDateTimeUtc();
            const auto oracle = QJsonObject{
                {"windowStartUtc", now.addSecs(-3600).toString(Qt::ISODateWithMs)},
                {"windowEndUtc", now.addSecs(2).toString(Qt::ISODateWithMs)},
                {"chance24h", 44}
            };
            QJsonArray radar;
            for (int i = 24; i >= 0; --i) {
                radar.append(QJsonObject{
                    {"postedAt", now.addSecs(-60 * i).toString(Qt::ISODateWithMs)},
                    {"tweetText", QStringLiteral("Post %1").arg(i)},
                    {"tweetUrl", i == 1 ? QStringLiteral("javascript:alert(1)")
                                        : QStringLiteral("https://x.com/thsottiaux/status/%1").arg(i)}
                });
            }
            radar.append(QJsonObject{{"tweetText", "Post without a timestamp"}});
            const auto body = QJsonDocument(QJsonObject{{"data", QJsonObject{{"oracle", oracle}, {"radar", radar}}}})
                .toJson(QJsonDocument::Compact);
            if (++requests == 1) {
                anonymousGet = request.startsWith("GET /api/codex/v1/status HTTP/")
                    && !request.toLower().contains("\r\nauthorization:")
                    && !request.toLower().contains("\r\ncookie:");
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n" + body);
            } else {
                socket->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            }
            socket->disconnectFromHost();
        });
    });

    CodexAppServer server;
    ResetForecastService forecast(QUrl(QStringLiteral("http://127.0.0.1:%1/api/codex/v1/status")
                                            .arg(listener.serverPort())));
    QuotaViewModel viewModel(server, forecast);
    viewModel.refresh();
    if (!waitForQuota(viewModel, "10%") || requests != 0)
        return fail("Loading account quota opened the public forecast endpoint.");

    const auto lastRefresh = viewModel.state().lastRefresh;
    QStringList updates;
    bool receivedLatestPosts = false;
    QEventLoop loop;
    QObject::connect(&viewModel, &QuotaViewModel::resetRadarChanged, &loop, [&] {
        const auto &posts = viewModel.state().resetRadar;
        if (posts && posts->size() == 20) {
            receivedLatestPosts = posts->front().text == QStringLiteral("Post 0")
                && posts->front().url.host() == QStringLiteral("x.com")
                && posts->at(1).url.isEmpty()
                && posts->back().text == QStringLiteral("Post 19");
        }
    });
    QObject::connect(&viewModel, &QuotaViewModel::resetForecastChanged, &loop, [&] {
        updates.append(viewModel.state().resetForecast);
        if (updates.last() == QStringLiteral("预测暂不可用"))
            loop.quit();
    });
    QTimer::singleShot(6000, &loop, &QEventLoop::quit);
    viewModel.setResetForecastVisible(true);
    loop.exec();
    if (!anonymousGet || requests != 2 || updates.size() != 3
        || !updates[0].contains(QStringLiteral("未来 24 小时 44%"))
        || updates[1] != QStringLiteral("预测已过期") || updates[2] != QStringLiteral("预测暂不可用"))
        return fail("Expected a public forecast, an expiry refresh, and a handled HTTP failure.");
    if (!receivedLatestPosts || viewModel.state().resetRadar || viewModel.state().resetRadarLoading)
        return fail("Expected the latest 20 posts, safe original links, and a handled radar failure.");
    if (viewModel.state().lastRefresh != lastRefresh || viewModel.state().rows.isEmpty()
        || viewModel.state().rows.front().percent != "10%")
        return fail("Public forecast refresh changed the account quota or last-refresh time.");
    return 0;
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

int verifyRefreshDiagnostics(QuotaViewModel &viewModel)
{
    viewModel.refresh();
    const bool busy = !viewModel.state().refreshEnabled && viewModel.state().lastRefresh.startsWith("刷新中");
    if (!waitForState(viewModel, [](const QuotaViewState &state) {
        return state.status.startsWith("Codex 查询失败");
    }))
        return fail("The fake RPC error did not reach the view model.");

    const auto &state = viewModel.state();
    const bool recovered = state.refreshEnabled && state.lastRefresh.startsWith("最近刷新：")
        && !state.rows.isEmpty() && state.rows.front().percent == "10%";
    viewModel.refresh();
    if (!waitForState(viewModel, [](const QuotaViewState &state) {
        return state.status.startsWith("Codex 已断开");
    }))
        return fail("The fake process exit did not reach the view model.");

    const auto directory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QFile log(QDir(directory).filePath("app-server.log"));
    QByteArray entries;
    if (log.open(QIODevice::ReadOnly))
        entries = log.readAll();
    if (!busy || !recovered)
        return fail("The refresh action did not show and clear the busy state.");
    if (!entries.contains("stage=account/read event=rpc_error code=-32042")
        || !entries.contains("stage=account/read event=process_exit exit_code=42 exit_status=normal")
        || entries.contains("private fixture message"))
        return fail("Failure diagnostics must preserve metadata without response text.");
    return 0;
}
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.mid(1) == QStringList{"app-server", "--stdio"})
        return runFakeServer();

    const auto scenario = arguments.value(1);
    if (scenario != "account-switch" && scenario != "quota-notifications" && scenario != "refresh-diagnostics"
        && scenario != "reset-forecast")
        return fail("Unknown refresh test scenario.");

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
    if (scenario == "refresh-diagnostics") {
        app.setApplicationName(QFileInfo(bin.path()).fileName());
        qputenv("XDG_DATA_HOME", QFile::encodeName(bin.filePath("data")));
    }

    if (scenario == "reset-forecast")
        return verifyResetForecast();

    CodexAppServer server;
    ResetForecastService forecast;
    QuotaViewModel viewModel(server, forecast);
    viewModel.refresh();
    if (!waitForQuota(viewModel, "10%"))
        return fail("The initial fake quota could not be read.");
    if (scenario == "account-switch")
        return verifyAccountSwitch(server, viewModel);
    if (scenario == "refresh-diagnostics") {
        const auto result = verifyRefreshDiagnostics(viewModel);
        const auto logDirectory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (!logDirectory.isEmpty()) {
            QFile::remove(QDir(logDirectory).filePath("app-server.log"));
            QDir().rmdir(logDirectory);
        }
        return result;
    }
    return verifyRepeatedNotifications(server, viewModel);
}
