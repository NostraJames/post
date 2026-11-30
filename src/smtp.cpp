#include "smtp.h"

#include <QSslSocket>

SmtpSender::SmtpSender(QObject *parent) : QObject(parent) {
    // A server that stops answering fails the send rather than leaving it
    // spinning forever.
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(60 * 1000);
    connect(&m_timeout, &QTimer::timeout, this, [this] { finish(tr("The mail server stopped answering.")); });
}

void SmtpSender::send(const Server &server, const QString &user, const QString &password, const QString &from,
                      const QStringList &recipients, const QByteArray &message) {
    m_auth = ('\0' + user.toUtf8() + '\0' + password.toUtf8()).toBase64();
    m_from = from.toUtf8();
    m_recipients = recipients;
    // Lines that start with a dot get another (RFC 5321 4.5.2), and the
    // message ends with a line holding only a dot.
    QByteArray body = message;
    if (!body.endsWith("\r\n"))
        body += "\r\n";
    if (body.startsWith('.'))
        body.prepend('.');
    body.replace("\r\n.", "\r\n..");
    m_message = body + ".\r\n";

    m_socket = new QSslSocket(this);
    connect(m_socket, &QSslSocket::readyRead, this, &SmtpSender::onReadyRead);
    connect(m_socket, &QSslSocket::errorOccurred, this, [this] {
        if (m_step != Step::Quit)
            finish(m_socket->errorString());
    });
    m_timeout.start();
    if (server.tls)
        m_socket->connectToHostEncrypted(server.host, server.port);
    else
        m_socket->connectToHost(server.host, server.port);
}

void SmtpSender::command(const QByteArray &line) {
    m_timeout.start();
    m_socket->write(line + "\r\n");
}

void SmtpSender::onReadyRead() {
    m_buffer += m_socket->readAll();
    qsizetype end;
    while ((end = m_buffer.indexOf("\r\n")) >= 0) {
        const QByteArray line = m_buffer.left(end);
        m_buffer.remove(0, end + 2);
        if (line.size() < 3)
            continue;
        m_lastText += QString::fromUtf8(line.mid(4)) + ' ';
        // 250-SIZE ... continues; 250 OK ends the reply.
        if (line.size() > 3 && line[3] == '-')
            continue;
        const QString text = m_lastText.trimmed();
        m_lastText.clear();
        reply(line.left(3).toInt(), text);
        if (m_done)
            return;
    }
}

void SmtpSender::reply(int code, const QString &text) {
    const auto refuse = [&] { finish(tr("The mail server refused the message: %1").arg(text)); };
    switch (m_step) {
    case Step::Greeting:
        if (code != 220)
            return refuse();
        m_step = Step::Ehlo;
        command("EHLO post.localhost");
        break;
    case Step::Ehlo:
        if (code != 250)
            return refuse();
        m_step = Step::Auth;
        command("AUTH PLAIN " + m_auth);
        break;
    case Step::Auth:
        if (code != 235)
            return finish(tr("Gmail didn't accept the app password: %1").arg(text));
        m_step = Step::MailFrom;
        command("MAIL FROM:<" + m_from + ">");
        break;
    case Step::MailFrom:
        if (code != 250)
            return refuse();
        m_step = Step::RcptTo;
        command("RCPT TO:<" + m_recipients.value(m_recipient).toUtf8() + ">");
        break;
    case Step::RcptTo:
        if (code != 250 && code != 251)
            return finish(tr("The mail server refused %1: %2").arg(m_recipients.value(m_recipient), text));
        if (++m_recipient < m_recipients.size()) {
            command("RCPT TO:<" + m_recipients.value(m_recipient).toUtf8() + ">");
            break;
        }
        m_step = Step::Data;
        command("DATA");
        break;
    case Step::Data:
        if (code != 354)
            return refuse();
        m_step = Step::Body;
        m_timeout.start();
        m_socket->write(m_message);
        break;
    case Step::Body:
        if (code != 250)
            return refuse();
        m_step = Step::Quit;
        command("QUIT");
        finish({});
        break;
    case Step::Quit:
        break;
    }
}

void SmtpSender::finish(const QString &error) {
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    if (m_socket) {
        m_socket->disconnect(this);
        if (!error.isEmpty()) {
            m_socket->abort();
        } else {
            // The QUIT still goes out: the socket outlives the sender until
            // it has closed.
            m_socket->setParent(nullptr);
            connect(m_socket, &QSslSocket::disconnected, m_socket, &QObject::deleteLater);
            connect(m_socket, &QSslSocket::errorOccurred, m_socket, &QObject::deleteLater);
            m_socket->disconnectFromHost();
            if (m_socket->state() == QAbstractSocket::UnconnectedState)
                m_socket->deleteLater();
        }
    }
    emit finished(error);
    deleteLater();
}
