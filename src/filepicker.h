#pragma once

#include <QObject>
#include <QUrl>

// The open and save dialogs, behind an interface so tests can answer them.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~FilePicker() = default;

    virtual void openScene(const QString &folder) = 0;
    virtual void save(const QString &suggestedPath, const QString &title) = 0;

signals:
    void openSelected(const QUrl &url);
    void saveSelected(const QUrl &url);
    // The dialog was dismissed without a choice.
    void cancelled();
    void failed(const QString &message);
};
