#include "imap.h"

#include <QSslSocket>
#include <QStringDecoder>

namespace Imap {

namespace {

bool isAtomEnd(char c) {
    return c == ' ' || c == '(' || c == ')' || c == '\r' || c == '\n';
}

QVariantList parseList(const QByteArray &s, qsizetype &i, bool nested) {
    QVariantList list;
    while (i < s.size()) {
        const char c = s[i];
        if (c == ' ' || c == '\r' || c == '\n') {
            ++i;
        } else if (c == '(') {
            ++i;
            list << QVariant(parseList(s, i, true));
        } else if (c == ')') {
            ++i;
            if (nested)
                return list;
        } else if (c == '"') {
            QByteArray text;
            for (++i; i < s.size() && s[i] != '"'; ++i) {
                if (s[i] == '\\' && i + 1 < s.size())
                    ++i;
                text += s[i];
            }
            ++i;
            list << QVariant(text);
        } else if (c == '{') {
            // {12}\r\n and then twelve bytes, taken as they are. {12+} is the
            // non-synchronizing form a server never sends but costs nothing.
            const qsizetype close = s.indexOf('}', i);
            bool ok = false;
            const qsizetype size = close > i ? s.mid(i + 1, close - i - 1).replace("+", "").toLongLong(&ok) : -1;
            if (!ok || size < 0 || close + 3 > s.size()) {
                i = s.size();
                break;
            }
            i = close + 3; // past "}\r\n"
            list << QVariant(s.mid(i, size));
            i += size;
        } else {
            // An atom, where a section in brackets may hold spaces and
            // parentheses: BODY[HEADER.FIELDS (FROM SUBJECT)]<0>.
            const qsizetype start = i;
            int depth = 0;
            while (i < s.size() && (depth > 0 || !isAtomEnd(s[i]))) {
                if (s[i] == '[')
                    ++depth;
                else if (s[i] == ']' && depth > 0)
                    --depth;
                ++i;
            }
            const QByteArray atom = s.mid(start, i - start);
            list << (atom == "NIL" ? QVariant() : QVariant(atom));
        }
    }
    return list;
}

} // namespace

QVariantList parse(const QByteArray &response) {
    qsizetype i = 0;
    return parseList(response, i, false);
}

qsizetype responseLength(const QByteArray &buffer) {
    qsizetype from = 0;
    while (true) {
        const qsizetype end = buffer.indexOf("\r\n", from);
        if (end < 0)
            return 0;
        // A line ending in {N} carries N more bytes before the response goes on.
        if (end > 0 && buffer[end - 1] == '}') {
            const qsizetype open = buffer.lastIndexOf('{', end);
            bool ok = false;
            const qsizetype size = open >= from ? buffer.mid(open + 1, end - open - 2).replace("+", "").toLongLong(&ok)
                                                : -1;
            if (ok && size >= 0) {
                from = end + 2 + size;
                if (from > buffer.size())
                    return 0;
                continue;
            }
        }
        return end + 2;
    }
}

Command &Command::atom(const QByteArray &atom) {
    m_chunks.last() += ' ' + atom;
    return *this;
}

Command &Command::string(const QString &text) {
    const QByteArray bytes = text.toUtf8();
    bool quotable = bytes.size() < 1000;
    for (const char c : bytes)
        if (c < 0x20 || c > 0x7e)
            quotable = false;
    if (quotable) {
        QByteArray quoted = bytes;
        quoted.replace('\\', "\\\\").replace('"', "\\\"");
        m_chunks.last() += " \"" + quoted + '"';
    } else {
        m_chunks.last() += " {" + QByteArray::number(bytes.size()) + '}';
        m_chunks << bytes;
    }
    return *this;
}

QString decodeMailboxName(const QByteArray &name) {
    QString result;
    for (qsizetype i = 0; i < name.size(); ++i) {
        if (name[i] != '&') {
            result += QLatin1Char(name[i]);
            continue;
        }
        const qsizetype end = name.indexOf('-', i);
        if (end < 0) {
            result += QString::fromLatin1(name.mid(i));
            break;
        }
        if (end == i + 1) {
            result += '&';
        } else {
            QByteArray encoded = name.mid(i + 1, end - i - 1);
            encoded.replace(',', '/');
            const QByteArray utf16 = QByteArray::fromBase64(encoded);
            QStringDecoder decoder(QStringDecoder::Utf16BE);
            result += decoder.decode(utf16);
        }
        i = end;
    }
    return result;
}

QVariant fetchItem(const QVariantList &items, const QByteArray &name) {
    const bool prefix = name.endsWith('[');
    for (qsizetype i = 0; i + 1 < items.size(); i += 2) {
        const QByteArray key = items[i].toByteArray().toUpper();
        if (prefix ? key.startsWith(name) : key == name)
            return items[i + 1];
    }
    return {};
}

Client::Client(QObject *parent) : QObject(parent) {
    // Servers end an IDLE after about half an hour; renewing it a while
    // before that keeps the connection alive without asking for anything.
    m_idleRenew.setInterval(20 * 60 * 1000);
    m_idleRenew.setSingleShot(true);
    connect(&m_idleRenew, &QTimer::timeout, this, [this] {
        if (m_idling)
            stopIdle();
    });
}

Client::~Client() {
    if (m_socket)
        m_socket->disconnect(this);
}

void Client::connectToHost(const QString &host, quint16 port, bool tls) {
    disconnectFromHost();
    auto *socket = new QSslSocket(this);
    m_socket = socket;
    connect(socket, &QTcpSocket::readyRead, this, &Client::onReadyRead);
    connect(socket, &QTcpSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError) {
        if (socket == m_socket)
            fail(socket->errorString());
    });
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
        if (socket == m_socket)
            fail(tr("The server closed the connection."));
    });
    if (tls)
        socket->connectToHostEncrypted(host, port);
    else
        socket->connectToHost(host, port);
}

void Client::disconnectFromHost() {
    if (!m_socket)
        return;
    QTcpSocket *socket = m_socket;
    m_socket = nullptr;
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
    m_buffer.clear();
    m_greeted = false;
    m_queue.clear();
    m_running = false;
    m_idleTag.clear();
    m_idling = false;
    m_doneSent = false;
    m_idleRenew.stop();
}

bool Client::isConnected() const {
    return m_socket && m_greeted;
}

void Client::fail(const QString &error) {
    disconnectFromHost();
    emit connectionLost(error);
}

void Client::write(const QByteArray &bytes) {
    if (m_socket)
        m_socket->write(bytes);
}

void Client::run(const Command &command, Callback done) {
    Pending pending;
    pending.tag = "p" + QByteArray::number(++m_tagCounter);
    pending.chunks = command.chunks();
    pending.done = std::move(done);
    m_queue.enqueue(pending);
    if (m_idling)
        stopIdle();
    else
        next();
}

void Client::setIdleEnabled(bool enabled) {
    m_idleEnabled = enabled;
    if (enabled)
        next();
    else if (m_idling)
        stopIdle();
}

void Client::next() {
    if (!m_socket || !m_greeted || m_running || !m_idleTag.isEmpty())
        return;
    if (m_queue.isEmpty()) {
        if (m_idleEnabled)
            startIdle();
        return;
    }
    m_running = true;
    Pending &head = m_queue.head();
    head.sent = 1;
    write(head.tag + ' ' + head.chunks.first() + "\r\n");
}

void Client::startIdle() {
    m_idleTag = "i" + QByteArray::number(++m_tagCounter);
    m_idling = false;
    m_doneSent = false;
    write(m_idleTag + " IDLE\r\n");
}

void Client::stopIdle() {
    if (m_idleTag.isEmpty() || m_doneSent)
        return;
    // DONE may only follow the server's "+"; until then, it's sent the moment
    // that arrives.
    if (m_idling) {
        m_doneSent = true;
        m_idleRenew.stop();
        write("DONE\r\n");
    }
}

void Client::onReadyRead() {
    if (!m_socket)
        return;
    m_buffer += m_socket->readAll();
    while (m_socket) {
        const qsizetype length = responseLength(m_buffer);
        if (length == 0)
            break;
        const QByteArray response = m_buffer.left(length);
        m_buffer.remove(0, length);
        handle(response);
    }
}

void Client::handle(const QByteArray &response) {
    const QVariantList tokens = parse(response);
    if (tokens.isEmpty())
        return;
    const QByteArray tag = tokens.first().toByteArray();

    if (!m_greeted) {
        const QByteArray status = tokens.value(1).toByteArray().toUpper();
        if (tag == "*" && (status == "OK" || status == "PREAUTH")) {
            m_greeted = true;
            emit connected();
            next();
        } else {
            fail(tr("The server refused the connection."));
        }
        return;
    }

    if (tag == "+") {
        if (!m_idleTag.isEmpty() && !m_idling) {
            m_idling = true;
            m_idleRenew.start();
            if (!m_queue.isEmpty())
                stopIdle();
        } else if (m_running && !m_queue.isEmpty()) {
            Pending &head = m_queue.head();
            if (head.sent < head.chunks.size())
                write(head.chunks[head.sent++] + "\r\n");
        }
        return;
    }

    if (tag == "*") {
        const QByteArray kind = tokens.value(2).toByteArray().toUpper();
        if (m_running && !m_queue.isEmpty()) {
            m_queue.head().reply.untagged << tokens;
            // New mail or a message gone while another command runs is news
            // too, except the count a SELECT answers with.
            if ((kind == "EXISTS" || kind == "EXPUNGE") && !m_queue.head().chunks.first().startsWith("SELECT"))
                emit mailboxChanged();
        } else if (kind == "EXISTS" || kind == "EXPUNGE" || kind == "FETCH") {
            emit mailboxChanged();
        }
        return;
    }

    // A tagged completion. The text after the status is for people, so it's
    // kept as it came, without the bracketed response code.
    QByteArray text = response.trimmed();
    for (int skip = 0; skip < 2; ++skip) {
        const qsizetype space = text.indexOf(' ');
        text = space < 0 ? QByteArray() : text.mid(space + 1);
    }
    QByteArray code;
    if (text.startsWith('[')) {
        const qsizetype close = text.indexOf(']');
        code = close < 0 ? QByteArray() : text.mid(1, close - 1);
        text = close < 0 ? QByteArray() : text.mid(close + 1).trimmed();
    }

    if (tag == m_idleTag) {
        m_idleTag.clear();
        m_idling = false;
        m_doneSent = false;
        next();
        return;
    }
    if (!m_running || m_queue.isEmpty() || m_queue.head().tag != tag)
        return;
    Pending done = m_queue.dequeue();
    m_running = false;
    done.reply.status = tokens.value(1).toByteArray().toUpper();
    done.reply.ok = done.reply.status == "OK";
    done.reply.code = code;
    done.reply.text = QString::fromUtf8(text);
    if (done.done)
        done.done(done.reply);
    next();
}

} // namespace Imap
