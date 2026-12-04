#pragma once

#include <QJsonObject>
#include <QList>
#include <optional>

struct QuotaWindow {
    int minutes;
    double remaining;
    std::optional<qint64> resetAt;
};

struct QuotaPool {
    QString id;
    QString label;
    QList<QuotaWindow> windows;
    QString credits;
};

QList<QuotaPool> parseQuota(const QJsonObject &result);
std::optional<qint64> availableResets(const QJsonObject &result);
QString quotaColor(double remaining);
QString resetDescription(std::optional<qint64> resetAt, qint64 now);
