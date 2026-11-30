#pragma once

#include <QObject>
#include <QString>
#include <functional>

// Where the app password lives: the desktop's secret service (GNOME Keyring
// on Omarchy), never a file. Tests inject an in-memory one.
class Keyring : public QObject {
    Q_OBJECT

public:
    explicit Keyring(QObject *parent = nullptr) : QObject(parent) {}

    // found is false when nothing is stored; error says why the keyring
    // couldn't be asked at all.
    using LookupDone = std::function<void(bool found, const QString &password, const QString &error)>;
    using Done = std::function<void(const QString &error)>;

    virtual void lookup(const QString &account, LookupDone done) = 0;
    virtual void store(const QString &account, const QString &password, Done done) = 0;
    virtual void clear(const QString &account, Done done) = 0;
};

// secret-tool from libsecret, run without blocking the window.
class SecretToolKeyring : public Keyring {
    Q_OBJECT

public:
    explicit SecretToolKeyring(QObject *parent = nullptr, const QString &program = {});

    void lookup(const QString &account, LookupDone done) override;
    void store(const QString &account, const QString &password, Done done) override;
    void clear(const QString &account, Done done) override;

private:
    QString m_program;
};
