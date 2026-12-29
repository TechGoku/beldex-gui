// Copyright (c) 2026, The Beldex Project
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QCoreApplication>
#include <QLocale>
#include <QObject>
#include <QQmlEngine>
#include <QRegularExpression>
#include <QSettings>
#include <QTranslator>
#include <QVariantList>

// The app's language: "system" follows the computer's, otherwise a code from `available`. Changes at once. English is the
// language of the source; its file only holds the plurals ("1 coin", "2 coins").
class Language : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString setting READ setting WRITE setSetting NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)   // what is shown: "en", "de"…
    Q_PROPERTY(QVariantList available READ available CONSTANT)

public:
    static Language *instance()
    {
        static Language *l = new Language(qApp);
        return l;
    }
    static Language *create(QQmlEngine *, QJSEngine *)
    {
        QQmlEngine::setObjectOwnership(instance(), QQmlEngine::CppOwnership);
        return instance();
    }

    QString setting() const { return m_setting; }
    QString current() const { return m_current; }
    // Each in its own language, so that it can be found whatever is shown now.
    static QVariantList available()
    {
        QVariantList out;
        const std::pair<const char *, const char *> list[] = {{"en", "English"},     {"de", "Deutsch"},        {"es", "Español"},
                                                              {"fr", "Français"},    {"pt_BR", "Português"}, {"ru", "Русский"}};
        for (const auto &[code, name] : list)
            out << QVariantMap{{QStringLiteral("value"), QString::fromLatin1(code)}, {QStringLiteral("label"), QString::fromUtf8(name)}};
        return out;
    }

    void setSetting(const QString &wanted)
    {
        const QString code = known(wanted) ? wanted : QStringLiteral("system");
        if (code == m_setting)
            return;
        m_setting = code;
        QSettings().setValue(QString::fromLatin1(kKey), code);
        load();
        emit changed();
        if (m_engine)
            m_engine->retranslate();
    }
    void setEngine(QQmlEngine *engine) { m_engine = engine; }

signals:
    void changed();

private:
    explicit Language(QObject *parent) : QObject(parent)
    {
        // BELDEX_GUI_LANGUAGE: for tests; doesn't touch the setting.
        const QString forced = qEnvironmentVariable("BELDEX_GUI_LANGUAGE"), saved = QSettings().value(QString::fromLatin1(kKey)).toString();
        m_setting = known(forced) ? forced : known(saved) ? saved : QStringLiteral("system");
        load();
    }
    static bool known(const QString &code)
    {
        for (const QVariant &v : available())
            if (v.toMap().value(QStringLiteral("value")).toString() == code)
                return true;
        return false;
    }
    static QString systemLanguage()
    {
        for (const QString &tag : QLocale::system().uiLanguages()) {   // most wanted first: "de-AT", "de", "en"
            const QString lang = tag.section(QRegularExpression(QStringLiteral("[-_]")), 0, 0);
            const QString code = lang == QLatin1String("pt") ? QStringLiteral("pt_BR") : lang;
            if (known(code))
                return code;
        }
        return QStringLiteral("en");
    }
    void load()
    {
        QCoreApplication::removeTranslator(&m_translator);
        m_current = m_setting == QLatin1String("system") ? systemLanguage() : m_setting;
        if (m_translator.load(QStringLiteral(":/i18n/beldex-gui_") + m_current + QStringLiteral(".qm")))
            QCoreApplication::installTranslator(&m_translator);
        else
            qWarning("No translation file for %s", qPrintable(m_current));
    }

    static constexpr const char *kKey = "beldex-gui/language";
    QTranslator m_translator;
    QString m_setting, m_current;
    QQmlEngine *m_engine = nullptr;
};
