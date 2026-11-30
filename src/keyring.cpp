#include "keyring.h"

#include <QProcess>
#include <QStandardPaths>

namespace {

QString missing() {
    return QObject::tr("secret-tool isn't installed, so Post can't keep your password in the keyring. Install libsecret.");
}

} // namespace

SecretToolKeyring::SecretToolKeyring(QObject *parent, const QString &program)
    : Keyring(parent), m_program(program.isEmpty() ? QStandardPaths::findExecutable("secret-tool") : program) {}

void SecretToolKeyring::lookup(const QString &account, LookupDone done) {
    if (m_program.isEmpty())
        return done(false, {}, missing());
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [process, done](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        const QString password = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        if (status != QProcess::NormalExit)
            return done(false, {}, QObject::tr("The keyring didn't answer."));
        // secret-tool exits 1 with nothing on stderr when no secret matches.
        if (code != 0 && !error.isEmpty())
            return done(false, {}, error);
        done(code == 0 && !password.isEmpty(), password, {});
    });
    process->start(m_program, {"lookup", "service", "post", "account", account});
}

void SecretToolKeyring::store(const QString &account, const QString &password, Done done) {
    if (m_program.isEmpty())
        return done(missing());
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [process, done](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        if (status != QProcess::NormalExit || code != 0)
            return done(error.isEmpty() ? QObject::tr("The keyring didn't save the password.") : error);
        done({});
    });
    // The password goes in on standard input, so it never shows up in ps.
    process->start(m_program, {"store", "--label=Post: " + account, "service", "post", "account", account});
    process->write(password.toUtf8());
    process->closeWriteChannel();
}

void SecretToolKeyring::clear(const QString &account, Done done) {
    if (m_program.isEmpty())
        return done(missing());
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [process, done](int, QProcess::ExitStatus) {
        process->deleteLater();
        done({});
    });
    process->start(m_program, {"clear", "service", "post", "account", account});
}
