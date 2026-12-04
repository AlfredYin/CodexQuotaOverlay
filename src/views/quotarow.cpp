#include "quotarow.h"
#include "ui_quotarow.h"
#include "viewmodels/quotaviewmodel.h"

#include <QLabel>

namespace {
int compactLabelWidth(const QLabel &label)
{
    return label.fontMetrics().size(Qt::TextSingleLine, label.text()).width() + 2 * label.margin();
}
}

QuotaRowWidget::QuotaRowWidget(QWidget *parent)
    : QWidget(parent), m_ui(std::make_unique<Ui::QuotaRow>())
{
    m_ui->setupUi(this);
}

QuotaRowWidget::~QuotaRowWidget() = default;

bool QuotaRowWidget::updateQuota(const QuotaRowState &state, bool compact)
{
    const bool modeChanged = m_ui->compactRow->isHidden() == compact
        || m_ui->expandedRow->isHidden() != compact;
    if (modeChanged) {
        m_ui->compactRow->setVisible(compact);
        m_ui->expandedRow->setVisible(!compact);
        m_ui->rowLayout->invalidate();
        updateGeometry();
    }

    const bool titleChanged = m_ui->metric->text() != state.title;
    const bool percentChanged = m_ui->value->text() != state.percent;
    if (titleChanged || m_ui->compactMetric->text() != state.shortTitle) {
        m_ui->metric->setText(state.title);
        m_ui->progress->setAccessibleName(state.title);
        m_ui->compactMetric->setText(state.shortTitle);
        m_ui->compactMetric->setToolTip(state.title);
        m_ui->compactProgress->setAccessibleName(state.title);
    }
    if (percentChanged) {
        m_ui->value->setText(state.percent);
        m_ui->compactValue->setText(state.percent);
    }
    if (m_ui->progress->value() != state.progress) {
        m_ui->progress->setValue(state.progress);
        m_ui->compactProgress->setValue(state.progress);
    }
    if (m_color != state.color) {
        m_ui->value->setStyleSheet(
            QStringLiteral("color:%1;font-size:11pt;font-weight:600;").arg(state.color));
        m_ui->compactValue->setStyleSheet(QStringLiteral("color:%1;font-weight:600;").arg(state.color));
        m_ui->progress->setStyleSheet(
            QStringLiteral("QProgressBar::chunk{background:%1;border-radius:3px;}").arg(state.color));
        m_ui->compactProgress->setStyleSheet(
            QStringLiteral("QProgressBar::chunk{background:%1;border-radius:2px;}").arg(state.color));
        m_color = state.color;
    }
    const bool resetChanged = updateReset(state.reset);
    return modeChanged || titleChanged || percentChanged || resetChanged;
}

bool QuotaRowWidget::updateReset(const QuotaResetDisplay &display)
{
    const bool timeChanged = m_ui->compactResetTime->text() != display.time;
    if (timeChanged) {
        const auto label = display.time == "—" ? QStringLiteral("重置时间：—")
            : QStringLiteral("%1 重置").arg(display.time);
        m_ui->compactResetTime->setText(display.time);
        m_ui->compactResetTime->setAccessibleName(label);
        m_ui->resetTime->setText(label);
    }
    if (m_ui->countdown->text() == display.countdown && !timeChanged)
        return false;

    const auto previousWidth = compactLabelWidth(*m_ui->compactCountdown);
    auto compactCountdown = display.countdown;
    compactCountdown.remove(QLatin1Char(' '));
    m_ui->compactCountdown->setText(compactCountdown);
    m_ui->countdown->setText(display.countdown);
    m_ui->compactResetTime->setToolTip(display.description);
    m_ui->compactCountdown->setToolTip(display.description);
    return timeChanged || previousWidth != compactLabelWidth(*m_ui->compactCountdown);
}

int QuotaRowWidget::contentMinimumWidth() const
{
    auto *activeRow = m_ui->compactRow->isHidden() ? m_ui->expandedRow : m_ui->compactRow;
    auto *activeLayout = activeRow->layout();
    activeLayout->invalidate();
    return activeLayout->minimumSize().width();
}

QuotaRowWidget::CompactColumnWidths QuotaRowWidget::compactColumnWidths() const
{
    return {
        compactLabelWidth(*m_ui->compactMetric),
        compactLabelWidth(*m_ui->compactValue),
        compactLabelWidth(*m_ui->compactResetTime),
        compactLabelWidth(*m_ui->compactCountdown)
    };
}

void QuotaRowWidget::setCompactColumnWidths(const CompactColumnWidths &widths)
{
    m_ui->compactMetric->setFixedWidth(widths.metric);
    m_ui->compactValue->setFixedWidth(widths.value);
    m_ui->compactResetTime->setFixedWidth(widths.resetTime);
    m_ui->compactCountdown->setFixedWidth(widths.countdown);
}
