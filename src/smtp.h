#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>

class QSslSocket;

// Sends one message over SMTP (RFC 5321) with a password (AUTH PLAIN), and
// deletes itself afterwards. Gmail files what it sends under Sent Mail.
class SmtpSender : public QObject {
    Q_OBJECT

public:
    struct Server {
        QString host;
        quint16 port = 465;
        bool tls = true;
    };

    explicit SmtpSender(QObject *parent = nullptr);

    void send(const Server &server, const QString &user, const QString &password, const QString &from,
              const QStringList &recipients, const QByteArray &message);

signals:
    // error is empty when the server took the message.
    void finished(const QString &error);

private:
    enum class Step { Greeting, Ehlo, Auth, MailFrom, RcptTo, Data, Body, Quit };

    void onReadyRead();
    void reply(int code, const QString &text);
    void finish(const QString &error);
    void command(const QByteArray &line);

    QSslSocket *m_socket = nullptr;
    QByteArray m_buffer;
    QString m_lastText;
    Step m_step = Step::Greeting;
    QByteArray m_auth;
    QByteArray m_from;
    QStringList m_recipients;
    int m_recipient = 0;
    QByteArray m_message;
    QTimer m_timeout;
    bool m_done = false;
};
