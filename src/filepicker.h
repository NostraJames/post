#pragma once

#include <QList>
#include <QObject>
#include <QUrl>

// Open and save dialogs, behind an interface so the tests can inject a fake.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~FilePicker() = default;

    // Files to attach to a message: any kind, several at once.
    virtual void openFiles() = 0;
    // Where to save an attachment, starting from its own name.
    virtual void saveFile(const QString &suggestedName) = 0;

signals:
    void openSelected(const QList<QUrl> &urls);
    void saveSelected(const QUrl &url);
    void failed(const QString &message);
};
