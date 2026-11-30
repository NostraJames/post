#include "mime.h"

#include <QRegularExpression>
#include <QStringDecoder>
#include <QTextDocument>
#include <QUrl>

namespace Mime {

namespace {

QString decodeCharset(const QByteArray &bytes, QByteArray charset) {
    charset = charset.trimmed().toLower();
    if (charset.isEmpty() || charset == "us-ascii" || charset == "utf-8" || charset == "utf8")
        charset = "utf-8";
    // Mail labelled Latin-1 is nearly always Windows-1252, a superset.
    if (charset == "iso-8859-1" || charset == "latin1")
        charset = "windows-1252";
    QStringDecoder decoder(charset.constData());
    if (decoder.isValid()) {
        const QString text = decoder.decode(bytes);
        if (!decoder.hasError())
            return text;
    }
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8.decode(bytes);
    return utf8.hasError() ? QString::fromLatin1(bytes) : text;
}

QByteArray decodeQuotedPrintable(const QByteArray &in, bool header) {
    QByteArray out;
    out.reserve(in.size());
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (header && c == '_') {
            out += ' ';
        } else if (c == '=') {
            if (i + 2 < in.size() + 0 && in[i + 1] == '\r' && in[i + 2] == '\n') {
                i += 2; // a soft line break
            } else if (i + 1 < in.size() && in[i + 1] == '\n') {
                i += 1;
            } else if (i + 2 < in.size()) {
                bool ok = false;
                const int value = in.mid(i + 1, 2).toInt(&ok, 16);
                if (ok) {
                    out += char(value);
                    i += 2;
                } else {
                    out += c;
                }
            } else {
                out += c;
            }
        } else {
            out += c;
        }
    }
    return out;
}

QByteArray decodeTransfer(const QByteArray &body, const QByteArray &encoding) {
    const QByteArray e = encoding.trimmed().toLower();
    if (e == "base64")
        return QByteArray::fromBase64(body);
    if (e == "quoted-printable")
        return decodeQuotedPrintable(body, false);
    return body;
}

// A Content-Type or Content-Disposition value: its main value, lowercased,
// and its parameters, RFC 2231's encoded and continued ones joined.
struct Field {
    QByteArray value;
    QHash<QByteArray, QString> params;
};

Field parseField(const QByteArray &raw) {
    Field field;
    QList<QByteArray> parts;
    QByteArray current;
    bool quoted = false;
    for (const char c : raw) {
        if (c == '"')
            quoted = !quoted;
        if (c == ';' && !quoted) {
            parts << current;
            current.clear();
        } else {
            current += c;
        }
    }
    parts << current;
    field.value = parts.takeFirst().trimmed().toLower();

    QMap<QByteArray, QMap<int, QPair<QByteArray, bool>>> continued;
    for (const QByteArray &part : parts) {
        const qsizetype eq = part.indexOf('=');
        if (eq < 0)
            continue;
        QByteArray key = part.left(eq).trimmed().toLower();
        QByteArray value = part.mid(eq + 1).trimmed();
        if (value.startsWith('"') && value.endsWith('"') && value.size() >= 2)
            value = value.mid(1, value.size() - 2).replace("\\\"", "\"").replace("\\\\", "\\");
        bool encoded = key.endsWith('*');
        if (encoded)
            key.chop(1);
        int index = 0;
        if (const qsizetype star = key.indexOf('*'); star > 0) {
            index = key.mid(star + 1).toInt();
            key = key.left(star);
        }
        continued[key][index] = {value, encoded};
    }
    for (auto it = continued.begin(); it != continued.end(); ++it) {
        QByteArray charset;
        QByteArray bytes;
        bool first = true;
        bool anyEncoded = false;
        for (const auto &[value, encoded] : it.value()) {
            QByteArray piece = value;
            if (encoded) {
                anyEncoded = true;
                if (first) {
                    // charset'language'percent-encoded
                    const QList<QByteArray> sections = piece.split('\'');
                    if (sections.size() >= 3) {
                        charset = sections[0];
                        piece = sections.mid(2).join('\'');
                    }
                }
                piece = QByteArray::fromPercentEncoding(piece);
            }
            bytes += piece;
            first = false;
        }
        field.params.insert(it.key(), anyEncoded ? decodeCharset(bytes, charset) : decodeHeader(bytes));
    }
    return field;
}

// format=flowed (RFC 3676): a line ending in a space goes on in the next, so
// the text wraps to the reader's window rather than the sender's.
QString unflow(const QString &text, bool deleteSpace) {
    QString out;
    bool joining = false;
    for (QString line : QString(text).replace("\r\n", "\n").split('\n')) {
        qsizetype depth = 0;
        while (depth < line.size() && line[depth] == '>')
            ++depth;
        QString content = line.mid(depth);
        if (content.startsWith(' '))
            content.remove(0, 1); // space-stuffing
        const bool soft = content.endsWith(' ') && content != "-- ";
        if (soft && deleteSpace)
            content.chop(1);
        if (!joining)
            out += (depth ? QString(depth, '>') + ' ' : QString());
        out += content;
        joining = soft;
        if (!soft)
            out += '\n';
    }
    return out;
}

void walk(const QByteArray &part, Message &message, bool inRelated);

void walkBody(const QHash<QByteArray, QByteArray> &headers, const QByteArray &body, Message &message,
              bool inRelated) {
    const Field type = parseField(headers.value("content-type", "text/plain"));
    const Field disposition = parseField(headers.value("content-disposition"));
    const QByteArray mediaType = type.value.isEmpty() ? QByteArray("text/plain") : type.value;

    if (mediaType.startsWith("multipart/")) {
        const QByteArray boundary = type.params.value("boundary").toUtf8();
        if (boundary.isEmpty())
            return;
        const QByteArray delimiter = "--" + boundary;
        qsizetype start = body.indexOf(delimiter);
        while (start >= 0) {
            qsizetype lineEnd = body.indexOf('\n', start);
            if (lineEnd < 0 || body.mid(start + delimiter.size(), 2) == "--")
                break;
            qsizetype next = body.indexOf("\n" + delimiter, lineEnd);
            const QByteArray chunk = body.mid(lineEnd + 1, next < 0 ? -1 : next - lineEnd - 1);
            walk(chunk.endsWith('\r') ? chunk.chopped(1) : chunk, message,
                 inRelated || mediaType == "multipart/related");
            if (next < 0)
                break;
            start = next + 1;
        }
        return;
    }

    QString name = disposition.params.value("filename");
    if (name.isEmpty())
        name = type.params.value("name");
    const bool attachment = disposition.value == "attachment";
    const QByteArray data = decodeTransfer(body, headers.value("content-transfer-encoding"));

    if (!attachment && mediaType == "text/plain" && message.text.isEmpty() && name.isEmpty()) {
        message.text = decodeCharset(data, type.params.value("charset").toLatin1());
        if (type.params.value("format").compare("flowed", Qt::CaseInsensitive) == 0)
            message.text = unflow(message.text, type.params.value("delsp").compare("yes", Qt::CaseInsensitive) == 0);
        return;
    }
    if (!attachment && mediaType == "text/html" && message.html.isEmpty() && name.isEmpty()) {
        message.html = decodeCharset(data, type.params.value("charset").toLatin1());
        return;
    }
    // An image an HTML part shows in place isn't something the reader saves.
    if (!attachment && inRelated && headers.contains("content-id"))
        return;
    if (mediaType == "message/rfc822" && name.isEmpty()) {
        const QString subject = decodeHeader(parseHeaders(data.left(data.indexOf("\r\n\r\n"))).value("subject"));
        name = (subject.isEmpty() ? QStringLiteral("message") : subject) + ".eml";
    }
    if (name.isEmpty() && !attachment && mediaType.startsWith("text/"))
        return;
    if (name.isEmpty())
        name = QStringLiteral("attachment");
    message.attachments << Attachment{name, mediaType, data};
}

void walk(const QByteArray &part, Message &message, bool inRelated) {
    qsizetype split = part.indexOf("\r\n\r\n");
    qsizetype bodyStart = split + 4;
    if (split < 0) {
        split = part.indexOf("\n\n");
        bodyStart = split + 2;
    }
    if (split < 0) {
        walkBody({}, part, message, inRelated);
        return;
    }
    walkBody(parseHeaders(part.left(split)), part.mid(bodyStart), message, inRelated);
}

} // namespace

QHash<QByteArray, QByteArray> parseHeaders(const QByteArray &block) {
    QHash<QByteArray, QByteArray> headers;
    QByteArray name, value;
    auto flush = [&] {
        if (!name.isEmpty() && !headers.contains(name))
            headers.insert(name, value.trimmed());
        name.clear();
        value.clear();
    };
    for (QByteArray line : block.split('\n')) {
        if (line.endsWith('\r'))
            line.chop(1);
        if (line.isEmpty())
            continue;
        if ((line[0] == ' ' || line[0] == '\t') && !name.isEmpty()) {
            value += ' ' + line.trimmed();
            continue;
        }
        flush();
        const qsizetype colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        name = line.left(colon).trimmed().toLower();
        value = line.mid(colon + 1);
    }
    flush();
    return headers;
}

QString decodeHeader(const QByteArray &raw) {
    static const QRegularExpression word(R"re(=\?([^?]+)\?([bBqQ])\?([^?]*)\?=)re");
    // Raw 8-bit headers are usually UTF-8.
    const QString text = decodeCharset(raw, "utf-8");
    QString result;
    qsizetype last = 0;
    bool previousWasWord = false;
    for (auto it = word.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        const QString between = text.mid(last, match.capturedStart() - last);
        // Whitespace between two encoded words is not part of the text.
        if (!(previousWasWord && between.trimmed().isEmpty()))
            result += between;
        QByteArray charset = match.captured(1).toLatin1();
        if (const qsizetype star = charset.indexOf('*'); star >= 0)
            charset = charset.left(star); // RFC 2231 language suffix
        const QByteArray payload = match.captured(3).toLatin1();
        const QByteArray bytes = match.captured(2).toUpper() == "B" ? QByteArray::fromBase64(payload)
                                                                    : decodeQuotedPrintable(payload, true);
        result += decodeCharset(bytes, charset);
        last = match.capturedEnd();
        previousWasWord = true;
    }
    result += text.mid(last);
    return result.simplified();
}

QList<Address> parseAddresses(const QString &text) {
    QList<Address> addresses;
    QStringList parts;
    QString current;
    bool quoted = false;
    int angle = 0;
    for (const QChar c : text) {
        if (c == '"')
            quoted = !quoted;
        else if (!quoted && c == '<')
            ++angle;
        else if (!quoted && c == '>')
            angle = std::max(0, angle - 1);
        if ((c == ',' || c == ';') && !quoted && angle == 0) {
            parts << current;
            current.clear();
        } else {
            current += c;
        }
    }
    parts << current;

    static const QRegularExpression comment(R"(\([^)]*\))");
    for (QString part : parts) {
        part = part.trimmed();
        // A group's name ("Friends: a@b, c@d;") goes; its members stay.
        if (const qsizetype colon = part.indexOf(':'); colon >= 0 && !part.left(colon).contains('@')
                                                       && !part.left(colon).contains('"') && !part.contains('<'))
            part = part.mid(colon + 1).trimmed();
        if (part.isEmpty())
            continue;
        Address address;
        const qsizetype open = part.lastIndexOf('<');
        const qsizetype close = part.lastIndexOf('>');
        if (open >= 0 && close > open) {
            address.email = part.mid(open + 1, close - open - 1).trimmed();
            address.name = part.left(open).trimmed();
        } else {
            QString bare = part;
            const auto match = comment.match(bare);
            if (match.hasMatch()) {
                address.name = match.captured().mid(1, match.capturedLength() - 2).trimmed();
                bare.remove(match.capturedStart(), match.capturedLength());
            }
            address.email = bare.trimmed();
        }
        if (address.name.startsWith('"') && address.name.endsWith('"') && address.name.size() >= 2)
            address.name = address.name.mid(1, address.name.size() - 2).replace("\\\"", "\"");
        address.name = address.name.trimmed();
        if (address.name == address.email)
            address.name.clear();
        if (!address.email.isEmpty())
            addresses << address;
    }
    return addresses;
}

QDateTime parseDate(const QByteArray &raw) {
    QString text = QString::fromLatin1(raw).simplified();
    // A trailing zone comment, "(UTC)", and an obsolete zone name Qt doesn't read.
    static const QRegularExpression comment(R"(\s*\([^)]*\)\s*$)");
    text.remove(comment);
    static const QRegularExpression names(R"(\s(UT|GMT|Z)$)");
    text.replace(names, " +0000");
    QDateTime date = QDateTime::fromString(text, Qt::RFC2822Date);
    if (!date.isValid()) {
        // Without the weekday, which some senders get wrong.
        static const QRegularExpression weekday(R"(^[A-Za-z]{3},\s*)");
        text.remove(weekday);
        date = QDateTime::fromString(text, Qt::RFC2822Date);
    }
    return date;
}

Message parse(const QByteArray &raw) {
    Message message;
    qsizetype split = raw.indexOf("\r\n\r\n");
    if (split < 0)
        split = raw.indexOf("\n\n");
    const QHash<QByteArray, QByteArray> headers = parseHeaders(split < 0 ? raw : raw.left(split));
    message.subject = decodeHeader(headers.value("subject"));
    message.from = parseAddresses(decodeHeader(headers.value("from")));
    message.to = parseAddresses(decodeHeader(headers.value("to")));
    message.cc = parseAddresses(decodeHeader(headers.value("cc")));
    message.replyTo = parseAddresses(decodeHeader(headers.value("reply-to")));
    message.date = parseDate(headers.value("date"));
    message.messageId = headers.value("message-id").trimmed();
    message.references = headers.value("references").simplified();
    walk(raw, message, false);
    if (message.text.trimmed().isEmpty() && !message.html.isEmpty())
        message.text = htmlToText(message.html);
    message.text.replace("\r\n", "\n");
    return message;
}

QString htmlToText(const QString &html) {
    // QTextDocument never fetches anything from the network, so a tracking
    // pixel in the HTML stays unloaded.
    QTextDocument document;
    document.setHtml(html);
    QString text = document.toPlainText();
    text.remove(QChar::ObjectReplacementCharacter);
    text.replace(QChar::Nbsp, ' ');
    static const QRegularExpression trailing(R"([ \t]+\n)");
    text.replace(trailing, "\n");
    static const QRegularExpression blank(R"(\n{3,})");
    text.replace(blank, "\n\n");
    return text.trimmed();
}

QByteArray encodeHeader(const QString &text) {
    bool ascii = true;
    for (const QChar c : text)
        if (c.unicode() > 0x7e || (c.unicode() < 0x20 && c != '\t'))
            ascii = false;
    if (ascii)
        return text.toLatin1();
    // Encoded words of at most 75 characters, never splitting a character.
    QList<QByteArray> words;
    QByteArray current;
    for (qsizetype i = 0; i < text.size(); ++i) {
        qsizetype length = text[i].isHighSurrogate() && i + 1 < text.size() ? 2 : 1;
        const QByteArray bytes = text.mid(i, length).toUtf8();
        i += length - 1;
        if (current.size() + bytes.size() > 39) {
            words << current;
            current.clear();
        }
        current += bytes;
    }
    if (!current.isEmpty())
        words << current;
    QByteArrayList encoded;
    for (const QByteArray &word : words)
        encoded << "=?UTF-8?B?" + word.toBase64() + "?=";
    return encoded.join("\r\n ");
}

namespace {

QByteArray addressHeader(const QList<Address> &addresses) {
    QByteArrayList parts;
    for (const Address &address : addresses) {
        if (address.name.isEmpty()) {
            parts << address.email.toUtf8();
            continue;
        }
        QByteArray name = encodeHeader(address.name);
        static const QRegularExpression special(R"([()<>\[\]:;@\\,."])");
        if (!name.startsWith("=?") && QString::fromLatin1(name).contains(special))
            name = '"' + name.replace('\\', "\\\\").replace('"', "\\\"") + '"';
        parts << name + " <" + address.email.toUtf8() + '>';
    }
    return parts.join(",\r\n ");
}

QByteArray base64Lines(const QByteArray &data) {
    const QByteArray encoded = data.toBase64();
    QByteArray out;
    for (qsizetype i = 0; i < encoded.size(); i += 76)
        out += encoded.mid(i, 76) + "\r\n";
    return out;
}

QByteArray fileNameParameter(const QString &name, const QByteArray &key) {
    bool ascii = true;
    for (const QChar c : name)
        if (c.unicode() > 0x7e || c.unicode() < 0x20 || c == '"' || c == '\\')
            ascii = false;
    if (ascii)
        return key + "=\"" + name.toLatin1() + '"';
    return key + "*=UTF-8''" + QUrl::toPercentEncoding(name);
}

} // namespace

QByteArray quotedPrintable(const QByteArray &bytes) {
    QByteArray out;
    const QList<QByteArray> lines = QByteArray(bytes).replace("\r\n", "\n").split('\n');
    for (qsizetype l = 0; l < lines.size(); ++l) {
        const QByteArray &line = lines[l];
        QByteArray encodedLine;
        int column = 0;
        for (qsizetype i = 0; i < line.size(); ++i) {
            const unsigned char c = line[i];
            const bool last = i == line.size() - 1;
            QByteArray piece;
            if ((c >= 33 && c <= 126 && c != '=') || ((c == ' ' || c == '\t') && !last))
                piece = QByteArray(1, char(c));
            else
                piece = '=' + QByteArray::number(c, 16).toUpper().rightJustified(2, '0');
            if (column + piece.size() > 75) {
                encodedLine += "=\r\n";
                column = 0;
            }
            encodedLine += piece;
            column += piece.size();
        }
        out += encodedLine;
        if (l < lines.size() - 1)
            out += "\r\n";
    }
    return out;
}

QByteArray build(const Outgoing &message, const QDateTime &date, const QByteArray &messageId) {
    QByteArray head;
    head += "From: " + addressHeader({message.from}) + "\r\n";
    if (!message.to.isEmpty())
        head += "To: " + addressHeader(message.to) + "\r\n";
    if (!message.cc.isEmpty())
        head += "Cc: " + addressHeader(message.cc) + "\r\n";
    head += "Subject: " + encodeHeader(message.subject) + "\r\n";
    head += "Date: " + date.toString(Qt::RFC2822Date).toLatin1() + "\r\n";
    head += "Message-ID: " + messageId + "\r\n";
    if (!message.inReplyTo.isEmpty())
        head += "In-Reply-To: " + message.inReplyTo + "\r\n";
    if (!message.references.isEmpty())
        head += "References: " + message.references + "\r\n";
    head += "MIME-Version: 1.0\r\n";

    const QByteArray textPart = "Content-Type: text/plain; charset=UTF-8\r\n"
                                "Content-Transfer-Encoding: quoted-printable\r\n\r\n"
                                + quotedPrintable(message.body.toUtf8()) + "\r\n";
    if (message.attachments.isEmpty())
        return head + textPart;

    const QByteArray boundary = "=_post_" + messageId.toHex().left(24);
    QByteArray out = head + "Content-Type: multipart/mixed; boundary=\"" + boundary + "\"\r\n\r\n";
    out += "--" + boundary + "\r\n" + textPart;
    for (const Attachment &attachment : message.attachments) {
        out += "--" + boundary + "\r\n";
        out += "Content-Type: " + (attachment.type.isEmpty() ? QByteArray("application/octet-stream") : attachment.type)
               + "; " + fileNameParameter(attachment.name, "name") + "\r\n";
        out += "Content-Disposition: attachment; " + fileNameParameter(attachment.name, "filename") + "\r\n";
        out += "Content-Transfer-Encoding: base64\r\n\r\n";
        out += base64Lines(attachment.data);
    }
    out += "--" + boundary + "--\r\n";
    return out;
}

} // namespace Mime
