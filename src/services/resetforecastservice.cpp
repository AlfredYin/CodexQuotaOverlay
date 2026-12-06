#include "resetforecastservice.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <algorithm>

namespace {
QDateTime utcTimestamp(const QJsonValue &value)
{
    const auto time = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    return time.timeSpec() == Qt::LocalTime ? QDateTime{} : time.toUTC();
}

std::optional<ResetForecast> parseForecast(const QJsonObject &oracle)
{
    const auto start = utcTimestamp(oracle.value("windowStartUtc"));
    const auto end = utcTimestamp(oracle.value("windowEndUtc"));
    if (!start.isValid() || !end.isValid() || end <= start)
        return std::nullopt;

    const int chance = oracle.value("chance24h").toInt(-1);
    return ResetForecast{start, end, chance >= 0 && chance <= 100 ? std::optional<int>(chance) : std::nullopt};
}

QUrl originalPostUrl(const QString &value)
{
    const QUrl url(value, QUrl::StrictMode);
    if (url.isValid() && url.scheme() == QStringLiteral("https") && url.userInfo().isEmpty()
        && (url.host() == QStringLiteral("x.com") || url.host() == QStringLiteral("twitter.com")))
        return url;
    return {};
}

std::optional<QList<ResetRadarPost>> parseRadar(const QJsonValue &value)
{
    if (!value.isArray())
        return std::nullopt;

    QList<ResetRadarPost> posts;
    const auto items = value.toArray();
    for (const auto &item : items) {
        const auto post = item.toObject();
        const auto postedAt = utcTimestamp(post.value("postedAt"));
        const auto text = post.value("tweetText").toString().trimmed();
        if (postedAt.isValid() && !text.isEmpty())
            posts.append({postedAt, text, originalPostUrl(post.value("tweetUrl").toString())});
    }
    std::stable_sort(posts.begin(), posts.end(), [](const auto &left, const auto &right) {
        return left.postedAt > right.postedAt;
    });
    return posts.mid(0, 20);
}
}

ResetForecastService::ResetForecastService()
    : ResetForecastService(QUrl(QStringLiteral("https://tibosay.com/api/codex/v1/status")))
{
}

ResetForecastService::ResetForecastService(const QUrl &endpoint) : m_endpoint(endpoint)
{
}

void ResetForecastService::refresh()
{
    if (m_reply)
        return;

    QNetworkRequest request(m_endpoint);
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);

    auto *reply = m_reply = m_network.get(request);
    QTimer::singleShot(8000, reply, [reply] {
        if (reply->isRunning())
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        ResetStatus status;
        if (reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            const auto data = QJsonDocument::fromJson(reply->readAll()).object().value("data").toObject();
            status.forecast = parseForecast(data.value("oracle").toObject());
            status.radar = parseRadar(data.value("radar"));
        }
        m_reply = nullptr;
        reply->deleteLater();
        emit statusRead(status);
    });
}
