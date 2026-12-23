// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "widgets.hpp"

#include "i18n.hpp"
#include "util.hpp"

#include <QCheckBox>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <cmath>

QString statusText(ProfileStatus s)
{
    switch (s) {
    case ProfileStatus::Disabled: return T("Disabled");
    case ProfileStatus::Ready: return T("Ready");
    case ProfileStatus::Online: return T("Online");
    case ProfileStatus::Offline: return T("Offline");
    case ProfileStatus::Queued: return T("Queued");
    case ProfileStatus::Scanning: return T("Scanning");
    case ProfileStatus::Syncing: return T("Syncing");
    case ProfileStatus::Paused: return T("Paused");
    case ProfileStatus::Error: return T("Error");
    }
    return {};
}

QColor statusColor(ProfileStatus s)
{
    switch (s) {
    case ProfileStatus::Disabled: return QColor(0x9E, 0x9E, 0x9E);
    case ProfileStatus::Ready: return QColor(0x78, 0x90, 0x9C);
    case ProfileStatus::Online: return QColor(0x43, 0xA0, 0x47);
    case ProfileStatus::Offline: return QColor(0xFB, 0x8C, 0x00);
    case ProfileStatus::Queued: return QColor(0x5C, 0x6B, 0xC0);
    case ProfileStatus::Scanning: return QColor(0x1E, 0x88, 0xE5);
    case ProfileStatus::Syncing: return QColor(0x1E, 0x88, 0xE5);
    case ProfileStatus::Paused: return QColor(0xFF, 0xA0, 0x00);
    case ProfileStatus::Error: return QColor(0xE5, 0x39, 0x35);
    }
    return QColor(0x78, 0x90, 0x9C);
}

QColor mixColors(const QColor& a, const QColor& b, qreal t)
{
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t, a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

// ------------------------------------------------------------------ ElidedLabel

ElidedLabel::ElidedLabel(QWidget* parent)
    : QLabel(parent)
{
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
}

void ElidedLabel::setSecondary(bool secondary)
{
    m_secondary = secondary;
    update();
}

QSize ElidedLabel::minimumSizeHint() const
{
    return {16, QLabel::minimumSizeHint().height()};
}

void ElidedLabel::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setPen(palette().color(m_secondary ? QPalette::PlaceholderText : QPalette::WindowText));
    const QString elided = fontMetrics().elidedText(text(), Qt::ElideMiddle, width());
    p.drawText(rect(), static_cast<int>(alignment() | Qt::AlignVCenter), elided);
}

// ------------------------------------------------------------------ StatusBadge

StatusBadge::StatusBadge(QWidget* parent)
    : QWidget(parent)
{
    m_anim = new QPropertyAnimation(this, "badgeColor", this);
    m_anim->setDuration(260);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void StatusBadge::setStatus(const QString& text, const QColor& color)
{
    if (m_text != text) {
        m_text = text;
        updateGeometry();
    }
    if (m_color != color) {
        m_anim->stop();
        m_anim->setStartValue(m_color);
        m_anim->setEndValue(color);
        m_anim->start();
    }
    update();
}

void StatusBadge::setBadgeColor(const QColor& c)
{
    m_color = c;
    update();
}

QSize StatusBadge::sizeHint() const
{
    const QFontMetrics fm(font());
    return {fm.horizontalAdvance(m_text) + 24, fm.height() + 8};
}

void StatusBadge::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(m_color);
    p.drawRoundedRect(QRectF(rect()), height() / 2.0, height() / 2.0);
    p.setPen(Qt::white);
    p.drawText(rect(), Qt::AlignCenter, m_text);
}

// ------------------------------------------------------------------ SpinnerWidget

SpinnerWidget::SpinnerWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(44, 44);
    m_anim = new QVariantAnimation(this);
    m_anim->setStartValue(0.0);
    m_anim->setEndValue(360.0);
    m_anim->setDuration(1100);
    m_anim->setLoopCount(-1);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_angle = v.toReal();
        update();
    });
}

void SpinnerWidget::setMode(Mode mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    if (mode == Mode::Active) {
        if (m_anim->state() != QAbstractAnimation::Running)
            m_anim->start();
    } else {
        m_anim->stop();
    }
    update();
}

void SpinnerWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal s = qMin(width(), height());
    const QRectF r((width() - s) / 2.0 + 5, (height() - s) / 2.0 + 5, s - 10, s - 10);
    const auto ringPen = [](const QColor& c) { return QPen(c, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); };
    const auto at = [&r](qreal x, qreal y) { return QPointF(r.left() + r.width() * x, r.top() + r.height() * y); };

    switch (m_mode) {
    case Mode::Active:
        p.setPen(ringPen(palette().color(QPalette::Mid)));
        p.drawEllipse(r);
        p.setPen(ringPen(palette().color(QPalette::Highlight)));
        p.drawArc(r, static_cast<int>(-m_angle * 16), 110 * 16);
        break;
    case Mode::Idle: {
        const QColor c = statusColor(ProfileStatus::Online);
        p.setPen(ringPen(c));
        p.drawEllipse(r);
        const QPointF pts[] = {at(0.28, 0.52), at(0.44, 0.68), at(0.74, 0.34)};
        p.drawPolyline(pts, 3);
        break;
    }
    case Mode::Paused: {
        const QColor c = statusColor(ProfileStatus::Paused);
        p.setPen(ringPen(c));
        p.drawEllipse(r);
        p.drawLine(at(0.38, 0.3), at(0.38, 0.7));
        p.drawLine(at(0.62, 0.3), at(0.62, 0.7));
        break;
    }
    case Mode::Error: {
        const QColor c = statusColor(ProfileStatus::Error);
        p.setPen(ringPen(c));
        p.drawEllipse(r);
        p.drawLine(at(0.5, 0.28), at(0.5, 0.56));
        p.drawPoint(at(0.5, 0.72));
        break;
    }
    case Mode::Offline: {
        const QColor c = statusColor(ProfileStatus::Offline);
        p.setPen(ringPen(c));
        p.drawEllipse(r);
        p.drawLine(at(0.28, 0.72), at(0.72, 0.28));
        break;
    }
    }
}

// ------------------------------------------------------------------ SmoothProgressBar

SmoothProgressBar::SmoothProgressBar(QWidget* parent)
    : QProgressBar(parent)
{
    setRange(0, 1000);
    setValue(0);
    setTextVisible(true);
    setFormat(QStringLiteral("%p%"));
    m_anim = new QPropertyAnimation(this, "value", this);
    m_anim->setDuration(350);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
}

void SmoothProgressBar::setFraction(double fraction)
{
    if (maximum() == 0)
        setRange(0, 1000);
    const int target = static_cast<int>(qBound(0.0, fraction, 1.0) * 1000.0);
    m_anim->stop();
    m_anim->setStartValue(value());
    m_anim->setEndValue(target);
    m_anim->start();
}

void SmoothProgressBar::setBusy(bool busy)
{
    m_anim->stop();
    if (busy)
        setRange(0, 0);
    else {
        setRange(0, 1000);
        setValue(0);
    }
}

void SmoothProgressBar::resetBar()
{
    m_anim->stop();
    setRange(0, 1000);
    setValue(0);
}

// ------------------------------------------------------------------ FadeStackedWidget

void FadeStackedWidget::fadeTo(int index)
{
    if (index == currentIndex() || index < 0 || index >= count())
        return;
    QWidget* next = widget(index);
    setCurrentIndex(index);
    auto* effect = new QGraphicsOpacityEffect(next);
    next->setGraphicsEffect(effect);
    auto* anim = new QPropertyAnimation(effect, "opacity", next);
    anim->setDuration(220);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(anim, &QPropertyAnimation::finished, next, [next] { next->setGraphicsEffect(nullptr); });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

// ------------------------------------------------------------------ CopyButton

CopyButton::CopyButton(const QString& idleKey, std::function<QString()> payload, QWidget* parent)
    : QPushButton(parent)
    , m_idleKey(idleKey)
    , m_payload(std::move(payload))
{
    setIcon(QIcon::fromTheme(QStringLiteral("edit-copy")));
    connect(this, &QPushButton::clicked, this, &CopyButton::onClicked);
    retranslateUi();
}

void CopyButton::retranslateUi()
{
    setText(m_copied ? T("Copied!") : T(m_idleKey));
}

void CopyButton::onClicked()
{
    QGuiApplication::clipboard()->setText(m_payload());
    m_copied = true;
    retranslateUi();
    QTimer::singleShot(1500, this, [this] {
        m_copied = false;
        retranslateUi();
    });
}

// ------------------------------------------------------------------ ProfileCard

ProfileCard::ProfileCard(const QUuid& id, QWidget* parent)
    : QFrame(parent)
    , m_id(id)
    , m_accent(statusColor(ProfileStatus::Ready))
{
    setAttribute(Qt::WA_Hover);
    setFrameShape(QFrame::NoFrame);
    setMinimumHeight(140);

    m_hoverAnim = new QVariantAnimation(this);
    m_hoverAnim->setDuration(160);
    connect(m_hoverAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { setHover(v.toReal()); });

    m_name = new QLabel(this);
    QFont nf = m_name->font();
    nf.setBold(true);
    nf.setPointSizeF(nf.pointSizeF() * 1.25);
    m_name->setFont(nf);
    m_badge = new StatusBadge(this);
    m_paths = new ElidedLabel(this);
    m_paths->setSecondary(true);
    m_info = new ElidedLabel(this);
    m_last = new ElidedLabel(this);
    m_last->setSecondary(true);

    m_enabled = new QCheckBox(this);
    m_preview = new QPushButton(QIcon::fromTheme(QStringLiteral("view-list-details")), QString(), this);
    m_sync = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), QString(), this);

    auto* top = new QHBoxLayout;
    top->addWidget(m_name, 1);
    top->addWidget(m_badge);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_enabled);
    bottom->addStretch(1);
    bottom->addWidget(m_preview);
    bottom->addWidget(m_sync);

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(20, 14, 16, 12);
    lay->setSpacing(4);
    lay->addLayout(top);
    lay->addWidget(m_paths);
    lay->addWidget(m_info);
    lay->addWidget(m_last);
    lay->addSpacing(4);
    lay->addLayout(bottom);

    connect(m_sync, &QPushButton::clicked, this, [this] { emit syncRequested(m_id); });
    connect(m_preview, &QPushButton::clicked, this, [this] { emit previewRequested(m_id); });
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) { emit enabledToggled(m_id, on); });
}

void ProfileCard::refresh(const SyncProfile& p, ProfileStatus status, const QString& detail, const QString& mountText)
{
    m_name->setText(p.name);
    m_badge->setStatus(statusText(status), statusColor(status));
    m_badge->setToolTip(detail.isEmpty() ? statusText(status) : detail);
    m_accent = statusColor(status);

    const QString arrow = p.mode == SyncMode::TwoWay ? QStringLiteral("  \u21C4  ") : QStringLiteral("  \u2192  ");
    m_paths->setText(p.localPath + arrow + p.remoteDisplay());
    QString tip = p.localPath + arrow + p.resolvedRemotePath();
    if (!mountText.isEmpty())
        tip += QStringLiteral("\n") + mountText;
    m_paths->setToolTip(tip);

    m_info->setText(modeLabel(p.mode) + QStringLiteral(" \u2022 ") + scheduleSummary(p));
    m_last->setText(p.lastSync.isValid()
                        ? T("Last sync: %1 \u2022 %2 files \u2022 %3").arg(humanDate(p.lastSync)).arg(p.lastFiles).arg(humanSize(p.lastBytes))
                        : T("Never synchronized"));

    m_enabled->blockSignals(true);
    m_enabled->setChecked(p.enabled);
    m_enabled->blockSignals(false);
    m_enabled->setText(T("Enabled"));
    m_enabled->setToolTip(T("Disabled profiles are skipped by automation and \"Sync all\""));
    m_preview->setText(T("Preview"));
    m_preview->setToolTip(T("Show what would be changed without touching any file (dry run)"));
    m_sync->setText(T("Sync now"));
    m_sync->setToolTip(T("Synchronize this profile now"));
    m_sync->setEnabled(p.enabled);
    update();
}

void ProfileCard::setHover(qreal h)
{
    m_hover = h;
    update();
}

void ProfileCard::enterEvent(QEnterEvent* event)
{
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hover);
    m_hoverAnim->setEndValue(1.0);
    m_hoverAnim->start();
    QFrame::enterEvent(event);
}

void ProfileCard::leaveEvent(QEvent* event)
{
    m_hoverAnim->stop();
    m_hoverAnim->setStartValue(m_hover);
    m_hoverAnim->setEndValue(0.0);
    m_hoverAnim->start();
    QFrame::leaveEvent(event);
}

void ProfileCard::mouseDoubleClickEvent(QMouseEvent* event)
{
    emit editRequested(m_id);
    QFrame::mouseDoubleClickEvent(event);
}

void ProfileCard::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    const QColor border = mixColors(palette().color(QPalette::Mid), palette().color(QPalette::Highlight), m_hover);
    p.setPen(QPen(border, 1.0 + m_hover));
    p.setBrush(mixColors(palette().color(QPalette::Base), palette().color(QPalette::AlternateBase), m_hover));
    p.drawRoundedRect(r, 12, 12);
    p.setPen(Qt::NoPen);
    p.setBrush(m_accent);
    p.drawRoundedRect(QRectF(r.left() + 6, r.top() + 12, 4, r.height() - 24), 2, 2);
}
