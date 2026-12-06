#pragma once

#include <QDateTime>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>

#include <optional>

class QNetworkReply;

struct ResetForecast
{
    QDateTime windowStartUtc;
    QDateTime windowEndUtc;
    std::optional<int> chance24h;
};

struct ResetRadarPost
{
    QDateTime postedAt;
    QString text;
    QUrl url;
};

struct ResetStatus
{
    std::optional<ResetForecast> forecast;
    std::optional<QList<ResetRadarPost>> radar;
};

class ResetForecastService final : public QObject
{
    Q_OBJECT

public:
    ResetForecastService();
    explicit ResetForecastService(const QUrl &endpoint);

    void refresh();

signals:
    void statusRead(const ResetStatus &status);

private:
    QUrl m_endpoint;
    QNetworkAccessManager m_network;
    QNetworkReply *m_reply = nullptr;
};
