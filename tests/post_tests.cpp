#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QFont>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
#include "imap.h"
#include "keyring.h"
#include "mime.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

// An IMAP server in the clear that answers what Post asks, from a list of
// messages it keeps, and records every command.
class FakeImap : public QObject {
    Q_OBJECT

public:
    struct Mail {
        qint64 uid;
        QByteArray raw;
        bool seen = false;
        bool flagged = false;
    };

    QString user = "ada@example.com";
    QString password = "abcdefghijklmnop";
    QList<Mail> inbox;
    QStringList commands;
    QTcpSocket *client = nullptr;
    QByteArray idleTag;

    FakeImap() {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            client = server.nextPendingConnection();
            client->write("* OK fake ready\r\n");
            connect(client, &QTcpSocket::readyRead, this, [this, socket = client] { read(socket); });
        });
    }
    quint16 port() const { return server.serverPort(); }

    // New mail while Post idles.
    void deliver(const Mail &mail) {
        inbox << mail;
        if (client && !idleTag.isEmpty())
            client->write("* " + QByteArray::number(inbox.size()) + " EXISTS\r\n");
    }

    static QByteArray message(const QByteArray &from, const QByteArray &subject, const QByteArray &body) {
        return "From: " + from + "\r\nTo: ada@example.com\r\nSubject: " + subject
               + "\r\nDate: Mon, 30 Nov 2026 09:15:00 +0100\r\nMessage-ID: <" + subject.toHex().left(12)
               + "@example.com>\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n" + body + "\r\n";
    }

private:
    QByteArray fetchLine(int sequence, const Mail &mail, bool whole) {
        const QByteArray flags = QByteArray(mail.seen ? "\\Seen" : "") + (mail.flagged ? " \\Flagged" : "");
        QByteArray part = whole ? mail.raw : mail.raw.left(mail.raw.indexOf("\r\n\r\n") + 4);
        return "* " + QByteArray::number(sequence) + " FETCH (UID " + QByteArray::number(mail.uid) + " FLAGS ("
               + flags.trimmed() + ") INTERNALDATE \"30-Nov-2026 09:15:00 +0100\" "
               + (whole ? "BODY[]" : "BODY[HEADER.FIELDS (FROM TO SUBJECT CONTENT-TYPE)]") + " {"
               + QByteArray::number(part.size()) + "}\r\n" + part + ")\r\n";
    }

    void read(QTcpSocket *socket) {
        while (socket->canReadLine()) {
            const QByteArray line = socket->readLine().trimmed();
            if (line == "DONE") {
                socket->write(std::exchange(idleTag, {}) + " OK idle done\r\n");
                continue;
            }
            commands << QString::fromLatin1(line);
            const QByteArray tag = line.left(line.indexOf(' '));
            const QByteArray command = line.mid(tag.size() + 1);
            const QByteArray ok = tag + " OK done\r\n";
            if (command.startsWith("AUTHENTICATE PLAIN ")) {
                const QByteArray expected = ('\0' + user.toUtf8() + '\0' + password.toUtf8());
                socket->write(QByteArray::fromBase64(command.mid(19)) == expected
                                  ? ok
                                  : tag + " NO [AUTHENTICATIONFAILED] Invalid credentials (Failure)\r\n");
            } else if (command.startsWith("LIST")) {
                socket->write("* LIST (\\HasNoChildren) \"/\" \"INBOX\"\r\n"
                              "* LIST (\\HasChildren \\Noselect) \"/\" \"[Gmail]\"\r\n"
                              "* LIST (\\All \\HasNoChildren) \"/\" \"[Gmail]/All Mail\"\r\n"
                              "* LIST (\\HasNoChildren \\Trash) \"/\" \"[Gmail]/Trash\"\r\n"
                              "* LIST (\\HasNoChildren \\Sent) \"/\" \"[Gmail]/Sent Mail\"\r\n"
                              "* LIST (\\Flagged \\HasNoChildren) \"/\" \"[Gmail]/Starred\"\r\n"
                              "* LIST (\\HasNoChildren) \"/\" \"R&AOk-sum&AOk-s\"\r\n" + ok);
            } else if (command.startsWith("SELECT")) {
                socket->write("* FLAGS (\\Seen \\Flagged)\r\n* " + QByteArray::number(inbox.size()) + " EXISTS\r\n"
                              + tag + " OK [READ-WRITE] selected\r\n");
            } else if (command.startsWith("FETCH ")) {
                const QList<QByteArray> range = command.split(' ').value(1).split(':');
                for (int s = range.value(0).toInt(); s <= range.value(1).toInt() && s <= inbox.size(); ++s)
                    socket->write(fetchLine(s, inbox[s - 1], false));
                socket->write(ok);
            } else if (command.startsWith("UID FETCH ")) {
                const qint64 uid = command.split(' ').value(2).toLongLong();
                for (int s = 0; s < inbox.size(); ++s)
                    if (inbox[s].uid == uid)
                        socket->write(fetchLine(s + 1, inbox[s], true));
                socket->write(ok);
            } else if (command.startsWith("UID STORE ")) {
                const qint64 uid = command.split(' ').value(2).toLongLong();
                for (Mail &mail : inbox) {
                    if (mail.uid != uid)
                        continue;
                    const bool add = command.contains(" +FLAGS");
                    if (command.contains("\\Seen"))
                        mail.seen = add;
                    if (command.contains("\\Flagged"))
                        mail.flagged = add;
                }
                socket->write(ok);
            } else if (command.startsWith("UID MOVE ")) {
                const qint64 uid = command.split(' ').value(2).toLongLong();
                for (int s = 0; s < inbox.size(); ++s) {
                    if (inbox[s].uid != uid)
                        continue;
                    inbox.removeAt(s);
                    socket->write("* OK [COPYUID 7 " + QByteArray::number(uid) + " 4242] moved\r\n* "
                                  + QByteArray::number(s + 1) + " EXPUNGE\r\n");
                    break;
                }
                socket->write(ok);
            } else if (command.startsWith("STATUS")) {
                int unseen = 0;
                for (const Mail &mail : std::as_const(inbox))
                    unseen += mail.seen ? 0 : 1;
                socket->write("* STATUS \"INBOX\" (UNSEEN " + QByteArray::number(unseen) + ")\r\n" + ok);
            } else if (command == "IDLE") {
                idleTag = tag;
                socket->write("+ idling\r\n");
            } else {
                socket->write(ok);
            }
        }
    }

    QTcpServer server;
};

// An SMTP server in the clear that takes one message.
class FakeSmtp : public QObject {
    Q_OBJECT

public:
    QStringList commands;
    QByteArray data;
    bool done = false;

    FakeSmtp() {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = server.nextPendingConnection();
            socket->write("220 fake ESMTP\r\n");
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                while (socket->canReadLine()) {
                    const QByteArray line = socket->readLine();
                    if (inData) {
                        if (line == ".\r\n") {
                            inData = false;
                            socket->write("250 2.0.0 queued\r\n");
                        } else {
                            data += line;
                        }
                        continue;
                    }
                    const QByteArray command = line.trimmed();
                    commands << QString::fromLatin1(command);
                    if (command.startsWith("EHLO"))
                        socket->write("250-fake\r\n250-AUTH PLAIN\r\n250 8BITMIME\r\n");
                    else if (command.startsWith("AUTH"))
                        socket->write("235 2.7.0 Accepted\r\n");
                    else if (command == "DATA") {
                        inData = true;
                        socket->write("354 go ahead\r\n");
                    } else if (command == "QUIT") {
                        done = true;
                        socket->write("221 bye\r\n");
                    } else {
                        socket->write("250 OK\r\n");
                    }
                }
            });
        });
    }
    quint16 port() const { return server.serverPort(); }

private:
    QTcpServer server;
    bool inData = false;
};

class MemoryKeyring : public Keyring {
    Q_OBJECT

public:
    QHash<QString, QString> secrets;
    void lookup(const QString &account, LookupDone done) override {
        done(secrets.contains(account), secrets.value(account), {});
    }
    void store(const QString &account, const QString &password, Done done) override {
        secrets.insert(account, password);
        done({});
    }
    void clear(const QString &account, Done done) override {
        secrets.remove(account);
        done({});
    }
};

class FakePicker : public FilePicker {
    Q_OBJECT

public:
    int opens = 0;
    QString suggested;
    void openFiles() override { ++opens; }
    void saveFile(const QString &name) override { suggested = name; }
};

class PostTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void imapParsesResponses() {
        const QByteArray response = "* 3 FETCH (UID 17 FLAGS (\\Seen \\Flagged) BODY[HEADER.FIELDS (FROM SUBJECT)] {9}\r\n"
                                    "From: a\r\n X-GM-LABELS NIL \"quo\\\"ted\")\r\n";
        QCOMPARE(Imap::responseLength(response), response.size());
        QCOMPARE(Imap::responseLength(response.left(60)), 0);
        const QVariantList tokens = Imap::parse(response);
        QCOMPARE(tokens.value(2).toByteArray(), QByteArray("FETCH"));
        const QVariantList items = tokens.value(3).toList();
        QCOMPARE(Imap::fetchItem(items, "UID").toLongLong(), 17);
        QCOMPARE(Imap::fetchItem(items, "FLAGS").toList().size(), 2);
        QCOMPARE(Imap::fetchItem(items, "BODY[").toByteArray(), QByteArray("From: a\r\n"));
        QVERIFY(!Imap::fetchItem(items, "X-GM-LABELS").isValid());
        QCOMPARE(items.last().toByteArray(), QByteArray("quo\"ted"));
    }

    void imapQuotesOrSendsLiterals() {
        Imap::Command plain("SELECT");
        plain.string("[Gmail]/Sent \"Mail\"");
        QCOMPARE(plain.chunks(), QList<QByteArray>{"SELECT \"[Gmail]/Sent \\\"Mail\\\"\""});
        Imap::Command search("UID SEARCH CHARSET UTF-8 X-GM-RAW");
        search.string("from:søren");
        QCOMPARE(search.chunks().size(), 2);
        QVERIFY(search.chunks().first().endsWith("{11}"));
        QCOMPARE(search.chunks().last(), QString("from:søren").toUtf8());
        QCOMPARE(Imap::decodeMailboxName("R&AOk-sum&AOk-s &- more"), QString("Résumés & more"));
    }

    void mimeReadsAMultipartMessage() {
        const QByteArray raw =
            "From: =?UTF-8?Q?S=C3=B8ren_Kierkegaard?= <soren@example.com>\r\n"
            "To: \"Ada, Countess\" <ada@example.com>, bob@example.com\r\n"
            "Subject: =?UTF-8?B?SGVqIHDDpQ==?= =?UTF-8?B?IGRpZw==?=\r\n"
            "Date: Mon, 30 Nov 2026 09:15:00 +0100 (CET)\r\n"
            "Message-ID: <one@example.com>\r\n"
            "Content-Type: multipart/mixed; boundary=\"outer\"\r\n\r\n"
            "preamble\r\n--outer\r\n"
            "Content-Type: multipart/alternative; boundary=inner\r\n\r\n"
            "--inner\r\nContent-Type: text/plain; charset=iso-8859-1\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n"
            "Gr=F8d med fl=\r\node\r\n--inner\r\nContent-Type: text/html\r\n\r\n<p>Grød</p>\r\n--inner--\r\n"
            "--outer\r\nContent-Type: application/pdf\r\n"
            "Content-Disposition: attachment; filename*=UTF-8''r%C3%A9sum%C3%A9.pdf\r\n"
            "Content-Transfer-Encoding: base64\r\n\r\nJVBERi0x\r\n--outer--\r\n";
        const Mime::Message message = Mime::parse(raw);
        QCOMPARE(message.subject, QString("Hej på dig"));
        QCOMPARE(message.from.value(0).name, QString("Søren Kierkegaard"));
        QCOMPARE(message.to.size(), 2);
        QCOMPARE(message.to[0].name, QString("Ada, Countess"));
        QCOMPARE(message.to[1].email, QString("bob@example.com"));
        QCOMPARE(message.date.toUTC().time().hour(), 8);
        QCOMPARE(message.text.trimmed(), QString("Grød med flode"));
        QVERIFY(message.html.contains("Grød"));
        QCOMPARE(message.attachments.size(), 1);
        QCOMPARE(message.attachments[0].name, QString("résumé.pdf"));
        QCOMPARE(message.attachments[0].data, QByteArray("%PDF-1"));
    }

    void mimeReflowsFlowedText() {
        const Mime::Message message = Mime::parse("Content-Type: text/plain; format=flowed\r\n\r\n"
                                                  "One long \r\nsentence.\r\n\r\n> quoted \r\n> more\r\n-- \r\nSig\r\n");
        QCOMPARE(message.text, QString("One long sentence.\n\n> quoted more\n-- \nSig\n\n"));
    }

    void mimeTurnsHtmlIntoText() {
        const Mime::Message message = Mime::parse("Content-Type: text/html; charset=utf-8\r\n\r\n"
                                                  "<html><style>p{color:red}</style><p>Hello&nbsp;there</p>"
                                                  "<img src=\"https://tracker.example/p.gif\"><p>Bye</p></html>");
        QCOMPARE(message.text, QString("Hello there\nBye"));
    }

    void mimeBuildsWhatItReads() {
        Mime::Outgoing out;
        out.from = {"Ada Lovelace", "ada@example.com"};
        out.to = {{"Søren", "soren@example.com"}};
        out.cc = {{"", "bob@example.com"}};
        out.subject = "Smørrebrød på fredag?";
        out.body = ".dot first\nA very long line " + QString(120, 'x') + " with an ending = sign\n\nBye";
        out.inReplyTo = "<one@example.com>";
        out.attachments = {{"menu ü.txt", "text/plain", "rye\nbutter\n"}};
        const QByteArray built = Mime::build(out, QDateTime(QDate(2026, 11, 30), QTime(9, 0)), "<two@example.com>");
        for (const QByteArray &line : built.split('\n'))
            QVERIFY2(line.size() <= 78, line.constData());
        const Mime::Message back = Mime::parse(built);
        QCOMPARE(back.subject, out.subject);
        QCOMPARE(back.from.value(0).name, QString("Ada Lovelace"));
        QCOMPARE(back.to.value(0).name, QString("Søren"));
        QCOMPARE(back.cc.value(0).email, QString("bob@example.com"));
        QCOMPARE(back.text.trimmed(), out.body);
        QCOMPARE(back.attachments.size(), 1);
        QCOMPARE(back.attachments[0].name, QString("menu ü.txt"));
        QCOMPARE(back.attachments[0].data, QByteArray("rye\nbutter\n"));
    }

    void backendReadsTheInbox() {
        FakeImap imap;
        imap.inbox = {{101, FakeImap::message("Mira <mira@example.com>", "Cabin?", "Shall we go?"), false, false},
                      {102, FakeImap::message("theo@example.com", "Talk draft", "See https://example.com/a."), true, true}};
        QTemporaryDir config;
        MemoryKeyring keyring;
        keyring.secrets.insert(imap.user, imap.password);
        QVERIFY(write(config.filePath("account.ini"), "[General]\naccount=ada@example.com\n"));
        Backend backend(&keyring, nullptr, nullptr, config.path());
        backend.setServers({"127.0.0.1", imap.port(), {"127.0.0.1", 1, false}, false});
        backend.start();

        QTRY_COMPARE(backend.state(), QString("ready"));
        QTRY_COMPARE(backend.messages()->count(), 2);
        // Newest first, and Gmail's folders before the labels, by role.
        QCOMPARE(backend.messages()->items()[0].subject, QString("Talk draft"));
        QCOMPARE(backend.messages()->items()[1].name, QString("Mira"));
        QVERIFY(backend.messages()->items()[1].unread);
        QStringList roles;
        for (const QVariant &folder : backend.folders())
            roles << folder.toMap().value("role").toString();
        QCOMPARE(roles, (QStringList{"inbox", "starred", "sent", "all", "trash", ""}));
        QCOMPARE(backend.folders().last().toMap().value("name").toString(), QString("Résumés"));
        QTRY_COMPARE(backend.folders().first().toMap().value("unread").toInt(), 1);

        // Opening it shows the text and marks it read.
        backend.openMessage(101);
        QTRY_VERIFY(backend.reader().value("body").toString().contains("Shall we go?"));
        QTRY_VERIFY(imap.inbox[0].seen);
        QVERIFY(!backend.messages()->items()[1].unread);

        backend.toggleStar(101);
        QTRY_VERIFY(imap.inbox[0].flagged);

        // Archiving moves it to All Mail, opens the next one, and can be undone.
        backend.archive(101);
        QCOMPARE(backend.messages()->count(), 1);
        QTRY_VERIFY(backend.canUndo());
        QVERIFY(imap.commands.contains(QRegularExpression(".* UID MOVE 101 \"\\[Gmail\\]/All Mail\"")));
        QCOMPARE(backend.openUid(), 102);
        QTRY_VERIFY(backend.reader().value("body").toString().contains("href=\"https://example.com/a\""));
        backend.undo();
        QTRY_VERIFY(imap.commands.contains(QRegularExpression(".* UID MOVE 4242 \"INBOX\"")));

        // New mail arrives while idling, without being asked for.
        QTRY_VERIFY(!imap.idleTag.isEmpty());
        QString notified;
        backend.setNotify([&](const QString &title, const QString &) { notified = title; });
        imap.deliver({103, FakeImap::message("Ines <ines@example.com>", "Photos", "Here they are")});
        QTRY_COMPARE(backend.messages()->items().value(0).subject, QString("Photos"));
    }

    void backendExplainsAWrongPassword() {
        FakeImap imap;
        QTemporaryDir config;
        MemoryKeyring keyring;
        Backend backend(&keyring, nullptr, nullptr, config.path());
        backend.setServers({"127.0.0.1", imap.port(), {"127.0.0.1", 1, false}, false});
        backend.start();
        QCOMPARE(backend.state(), QString("setup"));

        backend.signIn("not an address", "x", "");
        QVERIFY(!backend.setupError().isEmpty());
        QCOMPARE(backend.state(), QString("setup"));

        backend.signIn(imap.user, "wrong", "");
        QTRY_COMPARE(backend.state(), QString("setup"));
        QTRY_VERIFY(backend.setupError().contains("app password"));
        QVERIFY(keyring.secrets.isEmpty());

        // Google shows app passwords in groups of four.
        backend.signIn(imap.user, "abcd efgh ijkl mnop", "Ada");
        QTRY_COMPARE(backend.state(), QString("ready"));
        QCOMPARE(keyring.secrets.value(imap.user), imap.password);
        QVERIFY(QFile::exists(config.filePath("account.ini")));
    }

    void backendSendsReplies() {
        FakeImap imap;
        imap.inbox = {{7, FakeImap::message("Mira <mira@example.com>", "Cabin?", "Shall we go?\n.hidden dot")}};
        FakeSmtp smtp;
        QTemporaryDir config;
        MemoryKeyring keyring;
        keyring.secrets.insert(imap.user, imap.password);
        QVERIFY(write(config.filePath("account.ini"), "[General]\naccount=ada@example.com\nname=Ada\n"));
        FakePicker picker;
        Backend backend(&keyring, &picker, nullptr, config.path());
        backend.setServers({"127.0.0.1", imap.port(), {"127.0.0.1", smtp.port(), false}, false});
        backend.start();
        QTRY_COMPARE(backend.messages()->count(), 1);
        backend.openMessage(7);
        QTRY_VERIFY(!backend.reader().value("loading").toBool() && backend.reader().value("subject") == "Cabin?");

        Draft *draft = backend.newDraft("reply");
        QVariantMap reply = draft->fields();
        QCOMPARE(reply.value("to").toString(), QString("Mira <mira@example.com>"));
        QCOMPARE(reply.value("subject").toString(), QString("Re: Cabin?"));
        QVERIFY(reply.value("body").toString().contains("> Shall we go?"));

        QVERIFY(!draft->send({{"to", "nobody"}}));
        QSignalSpy sent(draft, &Draft::sent);
        reply["body"] = "Yes!\n.leading dot\n" + reply.value("body").toString();
        reply["bcc"] = "secret@example.com";
        QVERIFY(draft->send(reply));
        QTRY_COMPARE(sent.count(), 1);
        QTRY_VERIFY(smtp.done);
        QVERIFY(smtp.commands.contains("MAIL FROM:<ada@example.com>"));
        QVERIFY(smtp.commands.contains("RCPT TO:<mira@example.com>"));
        QVERIFY(smtp.commands.contains("RCPT TO:<secret@example.com>"));
        QVERIFY(!smtp.data.contains("secret@example.com"));
        QVERIFY(smtp.data.contains("\r\n..leading dot"));
        QVERIFY(smtp.data.contains("In-Reply-To: <"));
        QVERIFY(smtp.data.contains("From: Ada <ada@example.com>"));

        // Each draft keeps its own files.
        Draft *first = backend.newDraft("new");
        Draft *second = backend.newDraft("new");
        second->attachFiles();
        QCOMPARE(picker.opens, 1);
        QTemporaryDir files;
        QVERIFY(write(files.filePath("notes.txt"), "hello"));
        emit picker.openSelected({QUrl::fromLocalFile(files.filePath("notes.txt"))});
        QCOMPARE(second->attachments().value(0).toMap().value("name").toString(), QString("notes.txt"));
        QVERIFY(first->attachments().isEmpty());
    }

    void backendKeepsAPoppedOutMessageInItsFolder() {
        FakeImap imap;
        imap.inbox = {{5, FakeImap::message("Mira <mira@example.com>", "Cabin?", "Shall we go?")},
                      {6, FakeImap::message("theo@example.com", "Talk", "Draft attached")}};
        QTemporaryDir config;
        MemoryKeyring keyring;
        keyring.secrets.insert(imap.user, imap.password);
        QVERIFY(write(config.filePath("account.ini"), "[General]\naccount=ada@example.com\n"));
        Backend backend(&keyring, nullptr, nullptr, config.path());
        backend.setServers({"127.0.0.1", imap.port(), {"127.0.0.1", 1, false}, false});
        backend.start();
        QTRY_COMPARE(backend.messages()->count(), 2);

        MessageView *view = backend.view(5);
        QCOMPARE(view->folder(), QString("INBOX"));
        QTRY_VERIFY(view->data().value("body").toString().contains("Shall we go?"));
        QTRY_VERIFY(imap.inbox[0].seen);

        // The main window moves on; the window's star still lands on its message.
        backend.openFolder("[Gmail]/Starred");
        QSignalSpy changed(view, &MessageView::changed);
        backend.toggleStar(5, view->folder());
        QVERIFY(view->data().value("starred").toBool());
        QVERIFY(changed.count() > 0);
        QTRY_VERIFY(imap.inbox[0].flagged);
        const qsizetype store = imap.commands.lastIndexOf(QRegularExpression(".* UID STORE 5 .*Flagged.*"));
        QVERIFY(store > 0);
        QVERIFY(imap.commands[store - 1].endsWith("SELECT \"INBOX\""));

        // Archiving it from its window says it's gone, so the window closes.
        QSignalSpy gone(view, &MessageView::gone);
        backend.archive(5, view->folder());
        QCOMPARE(gone.count(), 1);
        QTRY_VERIFY(imap.commands.contains(QRegularExpression(".* UID MOVE 5 \"\\[Gmail\\]/All Mail\"")));

        // A reply from the window quotes its own message.
        backend.openFolder("INBOX");
        MessageView *other = backend.view(6);
        QTRY_VERIFY(!other->data().value("loading").toBool());
        Draft *reply = backend.newDraft("reply", 6, "INBOX");
        QCOMPARE(reply->fields().value("to").toString(), QString("theo@example.com"));
        QVERIFY(reply->fields().value("body").toString().contains("> Draft attached"));
    }

    void backendRemembersTheLook() {
        QTemporaryDir config;
        MemoryKeyring keyring;
        {
            Backend backend(&keyring, nullptr, nullptr, config.path());
            QCOMPARE(backend.look(), QString("standard"));
            QVERIFY(backend.composeInWindow());
            QSignalSpy changed(&backend, &Backend::settingsChanged);
            backend.setLook("terminal");
            backend.setLook("nonsense");
            backend.setComposeInWindow(false);
            QCOMPARE(changed.count(), 2);
            QCOMPARE(backend.fontFamily(), backend.monoFont());
        }
        Backend again(&keyring, nullptr, nullptr, config.path());
        QCOMPARE(again.look(), QString("terminal"));
        QVERIFY(!again.composeInWindow());
    }

    void themeFollowsTheTextSize() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("shell.toml"), "[bar]\nbase-size = 30\n[font]\nbase-size = 15 # bigger\n"));
        Theme theme(dir.path());
        QCOMPARE(theme.textSize(), 15);
        QVERIFY(write(dir.filePath("shell.toml"), "[font]\nbase-size = 18\n"));
        QTRY_COMPARE(theme.textSize(), 18);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        MemoryKeyring keyring;
        FakePicker picker;
        Backend backend(&keyring, &picker, &theme, dir.path());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Without an account it asks for one, and says what's wrong.
        backend.start();
        auto *setup = item(window->contentItem(), "setup");
        QVERIFY(setup && setup->isVisible());
        auto *signIn = item(window->contentItem(), "signInButton");
        QTest::mouseClick(window, Qt::LeftButton, {}, signIn->mapToScene(QPointF(signIn->width() / 2, signIn->height() / 2)).toPoint());
        QTRY_VERIFY(item(window->contentItem(), "setupError")->isVisible());

        backend.loadDemo();
        QTRY_VERIFY(!setup->isVisible());
        auto *subject = item(window->contentItem(), "readerSubject");
        QCOMPARE(subject->property("text").toString(), QString("Draft of the talk, comments welcome"));

        // j moves down the list and opens the next message.
        QTest::keyClick(window, Qt::Key_J);
        QCOMPARE(backend.openUid(), 898);
        QTest::keyClick(window, Qt::Key_K);
        QCOMPARE(backend.openUid(), 899);

        // Writing in the main window, when Settings says so.
        backend.setComposeInWindow(false);
        QTest::keyClick(window, Qt::Key_C);
        auto *composer = item(window->contentItem(), "composer");
        QTRY_VERIFY(composer->isVisible());
        // Typing letters there never fires the shortcuts.
        for (const char key : {'j', 'k', 'q'})
            QTest::keyClick(window, key);
        QCOMPARE(backend.openUid(), 899);
        // Escape with words written asks first, and Escape again keeps them.
        QTest::keyClick(window, Qt::Key_Escape);
        auto *discard = window->findChild<QObject *>("discard");
        QTRY_VERIFY(discard->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!discard->property("visible").toBool());
        QVERIFY(composer->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(discard->property("opened").toBool());
        QMetaObject::invokeMethod(discard, "accept");
        QTRY_VERIFY(!composer->isVisible());
        QTRY_VERIFY(!discard->property("visible").toBool());

        // By default, r writes the reply in a window of its own.
        backend.setComposeInWindow(true);
        // Windows of the app, by the start of their title.
        const auto windowTitled = [](const QString &start) -> QQuickWindow * {
            for (QWindow *w : QGuiApplication::topLevelWindows())
                if (w->isVisible() && w->title().startsWith(start))
                    return qobject_cast<QQuickWindow *>(w);
            return nullptr;
        };
        QTest::keyClick(window, Qt::Key_R);
        QTRY_VERIFY(windowTitled("Re: Draft of the talk"));
        QQuickWindow *reply = windowTitled("Re: Draft of the talk");
        QVERIFY(!composer->isVisible());
        auto *replyPane = item(reply->contentItem(), "composer");
        QCOMPARE(replyPane->property("toField").value<QObject *>()->property("text").toString(),
                 QString("Theo Lindqvist <theo@example.com>"));
        // Untouched, it closes without asking.
        reply->close();
        QTRY_VERIFY(!windowTitled("Re: Draft of the talk"));

        // Enter opens the message in a window of its own, Escape closes it.
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(windowTitled("Draft of the talk"));
        QQuickWindow *popout = windowTitled("Draft of the talk");
        QVERIFY(item(popout->contentItem(), "readerBody")->property("text").toString().contains("talk-outline"));
        QVERIFY(QTest::qWaitForWindowExposed(popout));
        popout->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(popout));
        QTest::keyClick(popout, Qt::Key_Escape);
        QTRY_VERIFY(!windowTitled("Draft of the talk"));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // The terminal look: an editor's mode in the status line.
        backend.setLook("terminal");
        QTRY_VERIFY(item(window->contentItem(), "modeBadge")->isVisible());
        QCOMPARE(window->property("font").value<QFont>().family(), backend.monoFont());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(PostTests)
#include "post_tests.moc"
