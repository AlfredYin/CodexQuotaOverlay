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

struct QuotaResetDisplay {
    QString time;
    QString countdown;
    QString description;
};

QList<QuotaPool> parseQuota(const QJsonObject &result);
std::optional<qint64> availableResets(const QJsonObject &result);
QString quotaColor(double remaining);
QuotaResetDisplay quotaResetDisplay(std::optional<qint64> resetAt, qint64 now);
QString resetDescription(std::optional<qint64> resetAt, qint64 now);
