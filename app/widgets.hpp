// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "profile.hpp"

#include <QColor>
#include <QFrame>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QUuid>
#include <QWidget>

#include <functional>

class QCheckBox;
class QPropertyAnimation;
class QVariantAnimation;

QString statusText(ProfileStatus s);
QColor statusColor(ProfileStatus s);
QColor mixColors(const QColor& a, const QColor& b, qreal t);

// Label that elides its text in the middle instead of forcing the window wider.
class ElidedLabel : public QLabel
{
    Q_OBJECT
public:
    explicit ElidedLabel(QWidget* parent = nullptr);
    void setSecondary(bool secondary);
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    bool m_secondary = false;
};

// Rounded pill with animated colour changes (Online / Syncing / Error ...).
class StatusBadge : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(QColor badgeColor READ badgeColor WRITE setBadgeColor)
public:
    explicit StatusBadge(QWidget* parent = nullptr);
    void setStatus(const QString& text, const QColor& color);
    QColor badgeColor() const { return m_color; }
    void setBadgeColor(const QColor& c);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_text;
    QColor m_color{QColor(0x78, 0x90, 0x9C)};
    QPropertyAnimation* m_anim = nullptr;
};

// Animated status icon: rotating arc while syncing, tick / pause / cross otherwise.
class SpinnerWidget : public QWidget
{
    Q_OBJECT
public:
    enum class Mode { Idle, Active, Paused, Error, Offline };
    explicit SpinnerWidget(QWidget* parent = nullptr);
    void setMode(Mode mode);
    QSize sizeHint() const override { return {52, 52}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Mode m_mode = Mode::Idle;
    qreal m_angle = 0.0;
    QVariantAnimation* m_anim = nullptr;
};

// Progress bar that glides to new values instead of jumping.
class SmoothProgressBar : public QProgressBar
{
    Q_OBJECT
public:
    explicit SmoothProgressBar(QWidget* parent = nullptr);
    void setFraction(double fraction);
    void setBusy(bool busy);
    void resetBar();

private:
    QPropertyAnimation* m_anim = nullptr;
};

// Stacked widget with a soft fade when switching pages.
class FadeStackedWidget : public QStackedWidget
{
    Q_OBJECT
public:
    using QStackedWidget::QStackedWidget;
    void fadeTo(int index);
};

// Copies a payload to the clipboard and briefly shows "Copied!".
class CopyButton : public QPushButton
{
    Q_OBJECT
public:
    explicit CopyButton(const QString& idleKey, std::function<QString()> payload, QWidget* parent = nullptr);
    void retranslateUi();

private:
    void onClicked();
    QString m_idleKey;
    std::function<QString()> m_payload;
    bool m_copied = false;
};

// Rounded profile card with hover animation, status accent and quick actions.
class ProfileCard : public QFrame
{
    Q_OBJECT
    Q_PROPERTY(qreal hover READ hover WRITE setHover)
public:
    explicit ProfileCard(const QUuid& id, QWidget* parent = nullptr);
    QUuid profileId() const { return m_id; }
    void refresh(const SyncProfile& p, ProfileStatus status, const QString& detail, const QString& mountText);
    qreal hover() const { return m_hover; }
    void setHover(qreal h);

signals:
    void syncRequested(const QUuid& id);
    void previewRequested(const QUuid& id);
    void editRequested(const QUuid& id);
    void enabledToggled(const QUuid& id, bool enabled);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    QUuid m_id;
    qreal m_hover = 0.0;
    QColor m_accent;
    QVariantAnimation* m_hoverAnim = nullptr;
    QLabel* m_name = nullptr;
    StatusBadge* m_badge = nullptr;
    ElidedLabel* m_paths = nullptr;
    ElidedLabel* m_info = nullptr;
    ElidedLabel* m_last = nullptr;
    QCheckBox* m_enabled = nullptr;
    QPushButton* m_preview = nullptr;
    QPushButton* m_sync = nullptr;
};
