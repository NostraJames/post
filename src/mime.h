#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

// Reading and writing Internet messages (RFC 5322 and MIME), only as much as
// mail from and to Gmail needs.
namespace Mime {

struct Address {
    QString name;
    QString email;
    // "Ada Lovelace" or, without a name, the address.
    QString label() const { return name.isEmpty() ? email : name; }
    // Ada Lovelace <ada@example.com>, as a person would type it.
    QString full() const { return name.isEmpty() ? email : name + " <" + email + ">"; }
};

struct Attachment {
    QString name;
    QByteArray type; // image/png
    QByteArray data;
};

struct Message {
    QString subject;
    QList<Address> from, to, cc, replyTo;
    QDateTime date;
    QByteArray messageId, references;
    QString text; // the plain text part, or the HTML one as text
    QString html; // the HTML part as sent, when there is one
    QList<Attachment> attachments;
};

// Header names are lowercase; folded lines are joined.
QHash<QByteArray, QByteArray> parseHeaders(const QByteArray &block);
// A header's text with RFC 2047 encoded words decoded.
QString decodeHeader(const QByteArray &raw);
QList<Address> parseAddresses(const QString &text);
QDateTime parseDate(const QByteArray &raw);
Message parse(const QByteArray &raw);
QString htmlToText(const QString &html);

struct Outgoing {
    Address from;
    QList<Address> to, cc, bcc;
    QString subject;
    QString body;
    QByteArray inReplyTo, references;
    QList<Attachment> attachments;
};

// The message as it goes to the server, lines ending in CRLF.
QByteArray build(const Outgoing &message, const QDateTime &date, const QByteArray &messageId);
QByteArray encodeHeader(const QString &text);
QByteArray quotedPrintable(const QByteArray &bytes);

} // namespace Mime
