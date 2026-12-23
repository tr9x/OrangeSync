// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "pages.hpp"

#include "i18n.hpp"
#include "controller.hpp"
#include "widgets.hpp"

#include <QCheckBox>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QTextEdit>
#include <QVBoxLayout>

namespace {

constexpr int kMaxEntries = 5000;

QString levelName(LogLevel l)
{
    switch (l) {
    case LogLevel::Info: return T("Info");
    case LogLevel::Success: return T("Success");
    case LogLevel::Skipped: return T("Skipped");
    case LogLevel::Warning: return T("Warning");
    case LogLevel::Error: return T("Error");
    }
    return {};
}

QString levelColor(LogLevel l)
{
    switch (l) {
    case LogLevel::Success: return QStringLiteral("#43A047");
    case LogLevel::Skipped: return QStringLiteral("#9E9E9E");
    case LogLevel::Warning: return QStringLiteral("#FB8C00");
    case LogLevel::Error: return QStringLiteral("#E53935");
    case LogLevel::Info: break;
    }
    return QString();
}

} // namespace

LogPage::LogPage(SyncController* mgr, QWidget* parent)
    : QWidget(parent)
{
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.5);
    m_title->setFont(tf);

    auto* filters = new QHBoxLayout;
    for (int i = 0; i < 5; ++i) {
        m_levels[i] = new QCheckBox;
        m_levels[i]->setChecked(true);
        filters->addWidget(m_levels[i]);
        connect(m_levels[i], &QCheckBox::toggled, this, &LogPage::render);
    }
    m_search = new QLineEdit;
    m_search->setClearButtonEnabled(true);
    filters->addSpacing(12);
    filters->addWidget(m_search, 1);
    connect(m_search, &QLineEdit::textChanged, this, &LogPage::render);

    m_view = new QTextEdit;
    m_view->setReadOnly(true);
    m_view->setLineWrapMode(QTextEdit::WidgetWidth);
    m_view->document()->setDefaultFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    m_copy = new CopyButton(QStringLiteral("Copy log"), [this] { return visibleText(); });
    m_export = new QPushButton(QIcon::fromTheme(QStringLiteral("document-save-as")), QString());
    m_clear = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-clear-history")), QString());

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_copy);
    buttons->addWidget(m_export);
    buttons->addStretch(1);
    buttons->addWidget(m_clear);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 12);
    root->setSpacing(10);
    root->addWidget(m_title);
    root->addLayout(filters);
    root->addWidget(m_view, 1);
    root->addLayout(buttons);

    connect(m_export, &QPushButton::clicked, this, &LogPage::exportLog);
    connect(m_clear, &QPushButton::clicked, this, [this] {
        m_entries.clear();
        render();
    });
    connect(mgr, &SyncController::logMessage, this, &LogPage::append);
    connect(&I18n::instance(), &I18n::languageChanged, this, &LogPage::retranslateUi);

    retranslateUi();
}

void LogPage::retranslateUi()
{
    m_title->setText(T("Event log"));
    const LogLevel levels[5] = {LogLevel::Success, LogLevel::Info, LogLevel::Skipped, LogLevel::Warning, LogLevel::Error};
    for (int i = 0; i < 5; ++i) {
        m_levels[i]->setText(levelName(levels[i]));
        m_levels[i]->setProperty("level", static_cast<int>(levels[i]));
        m_levels[i]->setToolTip(T("Show or hide this kind of entry"));
    }
    m_search->setPlaceholderText(T("Search in the log..."));
    m_copy->retranslateUi();
    m_copy->setToolTip(T("Copy the visible log lines to the clipboard"));
    m_export->setText(T("Export..."));
    m_export->setToolTip(T("Save the visible log lines to a text file"));
    m_clear->setText(T("Clear"));
    m_clear->setToolTip(T("Remove all entries from the log"));
    render();
}

void LogPage::append(const QDateTime& time, LogLevel level, const QString& profile, const QString& text)
{
    m_entries.append(LogEntry{time, level, profile, text});
    if (m_entries.size() > kMaxEntries)
        m_entries.remove(0, m_entries.size() - kMaxEntries);
    if (!passes(m_entries.last()))
        return;
    QScrollBar* sb = m_view->verticalScrollBar();
    const bool atEnd = sb->value() >= sb->maximum() - 4;
    m_view->append(formatLine(m_entries.last()));
    if (atEnd)
        sb->setValue(sb->maximum());
}

bool LogPage::passes(const LogEntry& e) const
{
    for (int i = 0; i < 5; ++i)
        if (m_levels[i]->property("level").toInt() == static_cast<int>(e.level) && !m_levels[i]->isChecked())
            return false;
    const QString q = m_search->text().trimmed();
    if (q.isEmpty())
        return true;
    return e.text.contains(q, Qt::CaseInsensitive) || e.profile.contains(q, Qt::CaseInsensitive);
}

QString LogPage::formatLine(const LogEntry& e) const
{
    const QString color = levelColor(e.level);
    QString line = QStringLiteral("<span style=\"color:%1;\">[%2] ").arg(
        QStringLiteral("#8E8E8E"), e.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    line += QStringLiteral("</span>");
    const QString label = QStringLiteral("%1").arg(levelName(e.level).toHtmlEscaped());
    if (color.isEmpty())
        line += QStringLiteral("<b>%1</b> ").arg(label);
    else
        line += QStringLiteral("<b style=\"color:%1;\">%2</b> ").arg(color, label);
    if (!e.profile.isEmpty())
        line += QStringLiteral("<i>%1</i>: ").arg(e.profile.toHtmlEscaped());
    if (color.isEmpty())
        line += e.text.toHtmlEscaped();
    else
        line += QStringLiteral("<span style=\"color:%1;\">%2</span>").arg(color, e.text.toHtmlEscaped());
    return line;
}

void LogPage::render()
{
    QStringList lines;
    for (const LogEntry& e : std::as_const(m_entries))
        if (passes(e))
            lines << formatLine(e);
    m_view->setHtml(lines.join(QStringLiteral("<br>")));
    QScrollBar* sb = m_view->verticalScrollBar();
    sb->setValue(sb->maximum());
}

QString LogPage::visibleText() const
{
    QStringList lines;
    for (const LogEntry& e : m_entries) {
        if (!passes(e))
            continue;
        QString line = QStringLiteral("[%1] %2 ").arg(e.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")), levelName(e.level));
        if (!e.profile.isEmpty())
            line += e.profile + QStringLiteral(": ");
        lines << line + e.text;
    }
    return lines.join(QLatin1Char('\n'));
}

void LogPage::exportLog()
{
    const QString suggested = QStringLiteral("orangesync-%1.log").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    const QString path = QFileDialog::getSaveFileName(this, T("Export log"), suggested, T("Log files (*.log *.txt)"));
    if (path.isEmpty())
        return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, T("Export log"), T("Cannot write the file: %1").arg(f.errorString()));
        return;
    }
    f.write(visibleText().toUtf8());
    f.write("\n");
}
