#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPainterPath>
#include <QSet>

// Sets equations with Typst, as Manim's MathTypst does, and keeps their
// outlines. Typst runs in the background: changed() says when one is ready.
class Equations : public QObject {
    Q_OBJECT

public:
    static Equations &instance();

    // One outline per symbol at Manim's default size, or none yet.
    QList<QPainterPath> outlines(const QString &source);
    // What Typst has against this equation, or nothing.
    QString error(const QString &source) const { return m_errors.value(source); }
    // Waits for those under way, for a command that draws one picture.
    void finish();

    static QList<QPainterPath> readSvg(const QByteArray &svg);

signals:
    void changed();

private:
    void start(const QString &source);

    QHash<QString, QList<QPainterPath>> m_outlines;
    QHash<QString, QString> m_errors;
    QSet<QString> m_running;
};
