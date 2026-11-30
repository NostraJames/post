#pragma once

#include <QAbstractSocket>
#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QTimer>
#include <QVariant>
#include <functional>

class QSslSocket;
class QTcpSocket;

namespace Imap {

// One response from the server, as a list of values: an atom or a string is a
// QByteArray, NIL is an invalid QVariant, and a parenthesized list is a
// QVariantList. An atom like BODY[HEADER.FIELDS (FROM)] stays one atom.
QVariantList parse(const QByteArray &response);

// How many bytes from the start of buffer make one whole response, literals
// included, or 0 when it hasn't all arrived yet.
qsizetype responseLength(const QByteArray &buffer);

// A command whose arguments are atoms, quoted strings, or (when a string
// can't be quoted) literals the server is asked to accept one at a time.
class Command {
public:
    explicit Command(const QByteArray &verb) { m_chunks << verb; }
    Command &atom(const QByteArray &atom);
    Command &string(const QString &text);
    // The command's pieces: each ends where the server must say "+" first.
    const QList<QByteArray> &chunks() const { return m_chunks; }

private:
    QList<QByteArray> m_chunks;
};

// Folder names travel in IMAP's modified UTF-7.
QString decodeMailboxName(const QByteArray &name);

// One value from a FETCH response's list, by its name, or for a name ending
// in [ the first whose name starts so.
QVariant fetchItem(const QVariantList &items, const QByteArray &name);

struct Reply {
    bool ok = false;
    QByteArray status; // OK, NO, BAD, or empty when the connection dropped
    QByteArray code; // the bracketed response code: COPYUID 1 2 3
    QString text;
    QList<QVariantList> untagged;
};

// A connection to one IMAP server, running one command at a time and idling
// (RFC 2177) in between, so the server tells it about new mail rather than
// being asked over and over.
class Client : public QObject {
    Q_OBJECT

public:
    explicit Client(QObject *parent = nullptr);
    ~Client() override;

    // Tests talk to a local server in the clear.
    void connectToHost(const QString &host, quint16 port, bool tls);
    void disconnectFromHost();
    bool isConnected() const;

    using Callback = std::function<void(const Reply &)>;
    void run(const Command &command, Callback done = {});
    void run(const QByteArray &command, Callback done = {}) { run(Command(command), std::move(done)); }

    // Idle whenever nothing else is queued. The selected folder is the one
    // the server reports changes to.
    void setIdleEnabled(bool enabled);

signals:
    void connected();
    // The server greeted, or nothing could be reached; error is empty on a
    // clean close.
    void connectionLost(const QString &error);
    // While idling, the selected folder changed: new mail, a message gone,
    // flags changed elsewhere.
    void mailboxChanged();

private:
    struct Pending {
        QByteArray tag;
        QList<QByteArray> chunks;
        int sent = 0;
        Callback done;
        Reply reply;
    };

    void onReadyRead();
    void handle(const QByteArray &response);
    void next();
    void startIdle();
    void stopIdle();
    void fail(const QString &error);
    void write(const QByteArray &bytes);

    QTcpSocket *m_socket = nullptr;
    QByteArray m_buffer;
    bool m_greeted = false;
    int m_tagCounter = 0;
    QQueue<Pending> m_queue;
    bool m_running = false;
    bool m_idleEnabled = false;
    // An IDLE in flight: its tag, whether the server confirmed it with "+",
    // and whether DONE was sent.
    QByteArray m_idleTag;
    bool m_idling = false;
    bool m_doneSent = false;
    QTimer m_idleRenew;
};

} // namespace Imap
