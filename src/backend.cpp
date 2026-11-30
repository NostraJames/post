#include "backend.h"

#include <QDesktopServices>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QMimeDatabase>
#include <QNetworkInformation>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <memory>

#include "filepicker.h"
#include "keyring.h"
#include "theme.h"

namespace {

constexpr qint64 page = 50;
// Gmail refuses messages over 25 MB, and base64 makes attachments a third larger.
constexpr qint64 attachmentLimit = 18 * 1024 * 1024;

const QStringList roleOrder{"inbox", "starred", "sent", "drafts", "all", "spam", "trash"};

QDateTime parseInternalDate(const QByteArray &raw) {
    // 17-Jul-1996 02:44:25 -0700
    const QString text = QString::fromLatin1(raw).trimmed();
    const qsizetype space = text.lastIndexOf(' ');
    QDateTime date = QDateTime::fromString(text.left(space), "d-MMM-yyyy hh:mm:ss");
    const QString zone = text.mid(space + 1);
    if (!date.isValid() || zone.size() != 5)
        return date;
    const int sign = zone[0] == '-' ? -1 : 1;
    const int offset = sign * (zone.mid(1, 2).toInt() * 3600 + zone.mid(3, 2).toInt() * 60);
    date.setTimeZone(QTimeZone::fromSecondsAheadOfUtc(offset));
    return date;
}

// The foreground faded toward the background, for text that matters less.
QColor faded(const QColor &foreground, const QColor &background, double amount) {
    return QColor::fromRgbF(foreground.redF() * (1 - amount) + background.redF() * amount,
                            foreground.greenF() * (1 - amount) + background.greenF() * amount,
                            foreground.blueF() * (1 - amount) + background.blueF() * amount);
}

QString addressList(const QList<Mime::Address> &addresses) {
    QStringList parts;
    for (const auto &address : addresses)
        parts << address.full();
    return parts.join(", ");
}

QString safeFileName(QString name) {
    name.replace('/', '_').replace(QChar('\0'), '_');
    if (name.isEmpty() || name == "." || name == "..")
        name = QStringLiteral("attachment");
    return name;
}

QString prefixed(const QString &subject, const QString &prefix) {
    const QString trimmed = subject.trimmed();
    return trimmed.startsWith(prefix, Qt::CaseInsensitive) ? trimmed : prefix + ' ' + trimmed;
}

} // namespace

Backend::Backend(Keyring *keyring, FilePicker *picker, Theme *theme, const QString &configDirectory, QObject *parent)
    : QObject(parent), m_keyring(keyring), m_picker(picker), m_theme(theme),
      m_configPath((configDirectory.isEmpty()
                        ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/post"
                        : configDirectory)
                   + "/account.ini") {
    connect(&m_imap, &Imap::Client::connected, this, &Backend::authenticate);
    connect(&m_imap, &Imap::Client::connectionLost, this, [this](const QString &error) {
        if (m_signingIn) {
            m_signingIn = false;
            m_setupError = tr("Couldn't reach Gmail: %1").arg(error);
            emit setupErrorChanged();
            setState("setup");
            return;
        }
        if (m_state == "setup")
            return;
        setError(Error::Offline, error);
        setLoading(false);
        m_reconnect.start();
    });

    // New mail, or a change made somewhere else, arrives while idling; a
    // burst of them is one refresh.
    m_refreshDebounce.setSingleShot(true);
    m_refreshDebounce.setInterval(300);
    connect(&m_imap, &Imap::Client::mailboxChanged, &m_refreshDebounce, qOverload<>(&QTimer::start));
    connect(&m_refreshDebounce, &QTimer::timeout, this, &Backend::refresh);

    // A dropped connection is tried again, less often each time, and at once
    // when the network comes back.
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(2000);
    connect(&m_reconnect, &QTimer::timeout, this, [this] {
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 60000));
        connectImap();
    });
    if (QNetworkInformation::loadDefaultBackend() && QNetworkInformation::instance()) {
        connect(QNetworkInformation::instance(), &QNetworkInformation::reachabilityChanged, this,
                [this](QNetworkInformation::Reachability reachability) {
                    if (reachability == QNetworkInformation::Reachability::Online && m_error == Error::Offline
                        && m_reconnect.isActive()) {
                        m_reconnect.stop();
                        m_reconnect.setInterval(2000);
                        connectImap();
                    }
                });
    }

    if (m_theme)
        connect(m_theme, &Theme::changed, this, &Backend::renderReader);

    if (m_picker) {
        connect(m_picker, &FilePicker::openSelected, this, [this](const QList<QUrl> &urls) {
            qint64 total = 0;
            for (const auto &a : std::as_const(m_draftAttachments))
                total += a.data.size();
            QMimeDatabase types;
            for (const QUrl &url : urls) {
                QFile file(url.toLocalFile());
                if (!file.open(QIODevice::ReadOnly)) {
                    emit notice(tr("Couldn't read %1").arg(QFileInfo(file).fileName()));
                    continue;
                }
                if (total + file.size() > attachmentLimit) {
                    emit notice(tr("%1 is too big: Gmail takes up to 25 MB in all.").arg(QFileInfo(file).fileName()));
                    continue;
                }
                total += file.size();
                m_draftAttachments << Mime::Attachment{QFileInfo(file).fileName(),
                                                       types.mimeTypeForFile(file.fileName()).name().toLatin1(),
                                                       file.readAll()};
            }
            emit draftAttachmentsChanged();
        });
        connect(m_picker, &FilePicker::saveSelected, this, [this](const QUrl &url) {
            const int index = std::exchange(m_pendingSave, -1);
            if (index < 0 || index >= m_open.attachments.size())
                return;
            QSaveFile file(url.toLocalFile());
            file.setDirectWriteFallback(false);
            if (!file.open(QIODevice::WriteOnly) || file.write(m_open.attachments[index].data) < 0 || !file.commit()) {
                emit notice(tr("Couldn't save %1: %2").arg(QFileInfo(url.toLocalFile()).fileName(), file.errorString()));
                return;
            }
            emit notice(tr("Saved %1").arg(QFileInfo(url.toLocalFile()).fileName()));
        });
        connect(m_picker, &FilePicker::failed, this, &Backend::notice);
    }

    m_notify = [](const QString &title, const QString &body) {
        QProcess::startDetached("notify-send", {"--app-name=Post", "--icon=post", title, body});
    };
}

Backend::~Backend() {
    m_imap.disconnect(this);
}

void Backend::start() {
    QSettings settings(m_configPath, QSettings::IniFormat);
    m_account = settings.value("account").toString();
    m_name = settings.value("name").toString();
    if (m_account.isEmpty()) {
        setState("setup");
        return;
    }
    setState("connecting");
    m_keyring->lookup(m_account, [this](bool found, const QString &password, const QString &error) {
        if (!found) {
            m_setupError = error.isEmpty() ? tr("Enter your app password to sign in again.") : error;
            emit setupErrorChanged();
            setState("setup");
            return;
        }
        m_password = password;
        connectImap();
    });
}

void Backend::saveSettings() {
    QDir().mkpath(QFileInfo(m_configPath).absolutePath());
    QSettings settings(m_configPath, QSettings::IniFormat);
    settings.setValue("account", m_account);
    settings.setValue("name", m_name);
}

void Backend::setState(const QString &state) {
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void Backend::setError(Error error, const QString &detail) {
    if (m_error == error && m_errorDetail == detail)
        return;
    m_error = error;
    m_errorDetail = detail;
    emit errorChanged();
}

void Backend::setLoading(bool loading) {
    if (m_loading == loading)
        return;
    m_loading = loading;
    emit loadingChanged();
}

QString Backend::error() const {
    switch (m_error) {
    case Error::None: return {};
    case Error::Offline: return tr("Can't reach Gmail. Trying again…");
    case Error::SignIn: return tr("Gmail stopped accepting the app password.");
    case Error::Keyring: return tr("The keyring didn't save the password: %1").arg(m_errorDetail);
    case Error::Server: return tr("Gmail said: %1").arg(m_errorDetail);
    }
    return {};
}

void Backend::retranslate() {
    emit errorChanged();
    emit foldersChanged();
}

void Backend::signIn(const QString &email, const QString &password, const QString &name) {
    const QString address = email.trimmed();
    // Google shows app passwords in groups of four; the spaces aren't part of it.
    QString secret = password;
    secret.remove(' ');
    if (!address.contains('@') || address.contains(' ')) {
        m_setupError = tr("That doesn't look like an email address.");
        emit setupErrorChanged();
        return;
    }
    if (secret.isEmpty()) {
        m_setupError = tr("Enter the app password Google gave you.");
        emit setupErrorChanged();
        return;
    }
    m_setupError.clear();
    emit setupErrorChanged();
    m_account = address;
    m_password = secret;
    m_name = name.trimmed();
    m_signingIn = true;
    setState("connecting");
    connectImap();
}

void Backend::signOut() {
    const QString account = m_account;
    m_imap.setIdleEnabled(false);
    m_imap.disconnectFromHost();
    m_reconnect.stop();
    m_keyring->clear(account, [](const QString &) {});
    QFile::remove(m_configPath);
    m_account.clear();
    m_password.clear();
    m_name.clear();
    m_folders.clear();
    m_messages.clear();
    m_cache.clear();
    m_folder = QStringLiteral("INBOX");
    m_query.clear();
    closeMessage();
    setError(Error::None);
    emit foldersChanged();
    emit currentFolderChanged();
    setState("setup");
}

void Backend::reconnect() {
    if (m_account.isEmpty() || m_password.isEmpty())
        return;
    m_reconnect.stop();
    m_reconnect.setInterval(2000);
    connectImap();
}

void Backend::connectImap() {
    m_imap.setIdleEnabled(false);
    m_imap.connectToHost(m_servers.imapHost, m_servers.imapPort, m_servers.tls);
}

void Backend::authenticate() {
    // SASL PLAIN with the initial response on the same line (RFC 4959).
    const QByteArray plain = ('\0' + m_account.toUtf8() + '\0' + m_password.toUtf8()).toBase64();
    m_imap.run("AUTHENTICATE PLAIN " + plain, [this](const Imap::Reply &reply) {
        if (!reply.ok) {
            m_imap.disconnectFromHost();
            m_setupError = m_signingIn ? tr("Gmail didn't accept that address and app password.")
                                       : tr("Gmail stopped accepting the app password. Enter a new one.");
            m_signingIn = false;
            emit setupErrorChanged();
            setState("setup");
            return;
        }
        m_reconnect.setInterval(2000);
        setError(Error::None);
        if (std::exchange(m_signingIn, false)) {
            saveSettings();
            m_keyring->store(m_account, m_password, [this](const QString &error) {
                if (!error.isEmpty())
                    setError(Error::Keyring, error);
            });
        }
        listFolders();
    });
}

void Backend::listFolders() {
    m_imap.run("LIST \"\" \"*\"", [this](const Imap::Reply &reply) {
        if (!reply.ok) {
            setError(Error::Server, reply.text);
            return;
        }
        QList<Folder> folders;
        for (const QVariantList &tokens : reply.untagged) {
            if (tokens.value(1).toByteArray().toUpper() != "LIST")
                continue;
            QStringList attributes;
            for (const QVariant &a : tokens.value(2).toList())
                attributes << QString::fromLatin1(a.toByteArray()).toLower();
            const QByteArray id = tokens.value(4).toByteArray();
            if (attributes.contains("\\noselect") || attributes.contains("\\nonexistent")
                || attributes.contains("\\important"))
                continue;
            Folder folder{QString::fromLatin1(id), Imap::decodeMailboxName(id), {}};
            if (id.toUpper() == "INBOX")
                folder.role = "inbox";
            else if (attributes.contains("\\flagged"))
                folder.role = "starred";
            else if (attributes.contains("\\sent"))
                folder.role = "sent";
            else if (attributes.contains("\\drafts"))
                folder.role = "drafts";
            else if (attributes.contains("\\all"))
                folder.role = "all";
            else if (attributes.contains("\\junk"))
                folder.role = "spam";
            else if (attributes.contains("\\trash"))
                folder.role = "trash";
            folders << folder;
        }
        std::sort(folders.begin(), folders.end(), [](const Folder &a, const Folder &b) {
            const qsizetype ra = a.role.isEmpty() ? roleOrder.size() : roleOrder.indexOf(a.role);
            const qsizetype rb = b.role.isEmpty() ? roleOrder.size() : roleOrder.indexOf(b.role);
            return ra != rb ? ra < rb : a.name.localeAwareCompare(b.name) < 0;
        });
        m_folders = folders;
        emit foldersChanged();
        if (!folderForRole("inbox").isEmpty() && std::none_of(m_folders.begin(), m_folders.end(), [this](const Folder &f) {
                return f.id == m_folder;
            }))
            m_folder = folderForRole("inbox");
        setState("ready");
        selectFolder(!m_messages.items().isEmpty());
        m_imap.setIdleEnabled(true);
    });
}

QVariantList Backend::folders() const {
    QVariantList list;
    for (const Folder &folder : m_folders) {
        QString name = folder.name;
        if (folder.role == "inbox") name = tr("Inbox");
        else if (folder.role == "starred") name = tr("Starred");
        else if (folder.role == "sent") name = tr("Sent");
        else if (folder.role == "drafts") name = tr("Drafts");
        else if (folder.role == "all") name = tr("All Mail");
        else if (folder.role == "spam") name = tr("Spam");
        else if (folder.role == "trash") name = tr("Trash");
        list << QVariantMap{{"id", folder.id},
                            {"name", name},
                            {"role", folder.role},
                            {"unread", folder.role == "inbox" ? m_unreadInbox : 0}};
    }
    return list;
}

QString Backend::folderForRole(const QString &role) const {
    for (const Folder &folder : m_folders)
        if (folder.role == role)
            return folder.id;
    return {};
}

QString Backend::currentRole() const {
    for (const Folder &folder : m_folders)
        if (folder.id == m_folder)
            return folder.role;
    return {};
}

void Backend::openFolder(const QString &folder) {
    if (folder == m_folder && m_query.isEmpty())
        return;
    m_folder = folder;
    m_query.clear();
    m_messages.clear();
    m_cache.clear();
    closeMessage();
    m_undo = {};
    emit canUndoChanged();
    emit currentFolderChanged();
    if (m_state == "ready")
        selectFolder(false);
}

void Backend::search(const QString &query) {
    const QString trimmed = query.trimmed();
    if (trimmed == m_query)
        return;
    m_query = trimmed;
    m_messages.clear();
    closeMessage();
    emit currentFolderChanged();
    if (m_state == "ready")
        selectFolder(false);
}

void Backend::selectFolder(bool keepMessages) {
    const int generation = keepMessages ? m_generation : ++m_generation;
    setLoading(true);
    m_imap.run(Imap::Command("SELECT").string(m_folder), [this, generation, keepMessages](const Imap::Reply &reply) {
        if (generation != m_generation)
            return;
        if (!reply.ok) {
            setLoading(false);
            setError(Error::Server, reply.text);
            return;
        }
        m_exists = 0;
        for (const QVariantList &tokens : reply.untagged)
            if (tokens.value(2).toByteArray().toUpper() == "EXISTS")
                m_exists = tokens.value(1).toLongLong();

        if (!m_query.isEmpty()) {
            // Gmail's own search syntax: from:, has:attachment, older_than:.
            m_imap.run(Imap::Command("UID SEARCH CHARSET UTF-8 X-GM-RAW").string(m_query),
                       [this, generation, keepMessages](const Imap::Reply &reply) {
                           if (generation != m_generation)
                               return;
                           m_searchUids.clear();
                           for (const QVariantList &tokens : reply.untagged)
                               if (tokens.value(1).toByteArray().toUpper() == "SEARCH")
                                   for (qsizetype i = 2; i < tokens.size(); ++i)
                                       m_searchUids << tokens[i].toLongLong();
                           std::sort(m_searchUids.begin(), m_searchUids.end());
                           const qsizetype want = keepMessages ? std::max<qsizetype>(m_messages.count(), page) : page;
                           m_searchShown = std::min<qsizetype>(want, m_searchUids.size());
                           if (m_searchShown == 0) {
                               applySummaries({}, false);
                               return;
                           }
                           fetchUids(m_searchUids.mid(m_searchUids.size() - m_searchShown), false);
                       });
            return;
        }

        if (m_exists == 0) {
            m_oldestSequence = 0;
            applySummaries({}, false);
            return;
        }
        const qint64 want = keepMessages ? std::max<qint64>(m_messages.count(), page) : page;
        fetchSequences(std::max<qint64>(1, m_exists - want + 1), m_exists, false);
    });
}

void Backend::fetchSequences(qint64 first, qint64 last, bool append) {
    const int generation = m_generation;
    setLoading(true);
    m_imap.run("FETCH " + QByteArray::number(first) + ':' + QByteArray::number(last)
                   + " (UID FLAGS INTERNALDATE BODY.PEEK[HEADER.FIELDS (FROM TO SUBJECT CONTENT-TYPE)])",
               [this, generation, first, append](const Imap::Reply &reply) {
                   if (generation != m_generation)
                       return;
                   m_oldestSequence = first;
                   applySummaries(summaries(reply), append);
               });
}

void Backend::fetchUids(const QList<qint64> &uids, bool append) {
    const int generation = m_generation;
    QByteArrayList set;
    for (const qint64 uid : uids)
        set << QByteArray::number(uid);
    setLoading(true);
    m_imap.run("UID FETCH " + set.join(',')
                   + " (UID FLAGS INTERNALDATE BODY.PEEK[HEADER.FIELDS (FROM TO SUBJECT CONTENT-TYPE)])",
               [this, generation, append](const Imap::Reply &reply) {
                   if (generation != m_generation)
                       return;
                   applySummaries(summaries(reply), append);
               });
}

QList<MessageModel::Summary> Backend::summaries(const Imap::Reply &reply) const {
    const bool sentFolder = currentRole() == "sent" || currentRole() == "drafts";
    QList<MessageModel::Summary> list;
    for (const QVariantList &tokens : reply.untagged) {
        if (tokens.value(2).toByteArray().toUpper() != "FETCH")
            continue;
        const QVariantList items = tokens.value(3).toList();
        MessageModel::Summary s;
        s.sequence = tokens.value(1).toLongLong();
        s.uid = Imap::fetchItem(items, "UID").toLongLong();
        if (s.uid == 0)
            continue;
        QStringList flags;
        for (const QVariant &flag : Imap::fetchItem(items, "FLAGS").toList())
            flags << QString::fromLatin1(flag.toByteArray()).toLower();
        s.unread = !flags.contains("\\seen");
        s.starred = flags.contains("\\flagged");
        s.date = parseInternalDate(Imap::fetchItem(items, "INTERNALDATE").toByteArray());
        const auto headers = Mime::parseHeaders(Imap::fetchItem(items, "BODY[").toByteArray());
        const auto people = Mime::parseAddresses(Mime::decodeHeader(headers.value(sentFolder ? "to" : "from")));
        s.name = people.isEmpty() ? QString() : people.first().label();
        s.email = people.isEmpty() ? QString() : people.first().email;
        s.subject = Mime::decodeHeader(headers.value("subject"));
        const QByteArray type = headers.value("content-type").toLower();
        s.attachment = type.startsWith("multipart/mixed");
        list << s;
    }
    return list;
}

void Backend::applySummaries(QList<MessageModel::Summary> list, bool append) {
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.uid > b.uid; });
    if (append)
        m_messages.append(list);
    else
        m_messages.setItems(list);
    setLoading(false);
    if (currentRole() == "inbox" && m_query.isEmpty())
        notifyNewMail(list);
    // The message being read may have been read, starred or moved elsewhere.
    if (m_openUid && !append) {
        if (const auto *summary = m_messages.find(m_openUid); summary)
            emit readerChanged();
    }
    updateUnread();
}

void Backend::notifyNewMail(const QList<MessageModel::Summary> &list) {
    qint64 highest = m_highestInboxUid;
    const bool inFront = QGuiApplication::applicationState() == Qt::ApplicationActive;
    for (const auto &s : list) {
        // Only mail that arrives while Post is open and in the background.
        if (m_highestInboxUid > 0 && s.uid > m_highestInboxUid && s.unread && !inFront && m_notify)
            m_notify(s.name.isEmpty() ? s.email : s.name, s.subject.isEmpty() ? tr("(no subject)") : s.subject);
        highest = std::max(highest, s.uid);
    }
    m_highestInboxUid = highest;
}

void Backend::updateUnread() {
    const QString inbox = folderForRole("inbox");
    if (inbox.isEmpty())
        return;
    m_imap.run(Imap::Command("STATUS").string(inbox).atom("(UNSEEN)"), [this](const Imap::Reply &reply) {
        for (const QVariantList &tokens : reply.untagged) {
            if (tokens.value(1).toByteArray().toUpper() != "STATUS")
                continue;
            const int unread = Imap::fetchItem(tokens.value(3).toList(), "UNSEEN").toInt();
            if (unread != m_unreadInbox) {
                m_unreadInbox = unread;
                emit foldersChanged();
            }
        }
    });
}

bool Backend::canLoadMore() const {
    if (m_loading)
        return false;
    return m_query.isEmpty() ? m_oldestSequence > 1 : m_searchShown < m_searchUids.size();
}

void Backend::loadMore() {
    if (!canLoadMore())
        return;
    if (m_query.isEmpty()) {
        const qint64 last = m_oldestSequence - 1;
        fetchSequences(std::max<qint64>(1, last - page + 1), last, true);
        return;
    }
    const qsizetype end = m_searchUids.size() - m_searchShown;
    const qsizetype start = std::max<qsizetype>(0, end - page);
    m_searchShown += end - start;
    fetchUids(m_searchUids.mid(start, end - start), true);
}

void Backend::refresh() {
    if (m_state != "ready" || !m_imap.isConnected())
        return;
    selectFolder(true);
}

void Backend::openMessage(qint64 uid) {
    if (uid == m_openUid && (m_readerLoading || !m_openBody.isEmpty()))
        return;
    m_openUid = uid;
    if (const auto cached = m_cache.constFind(uid); cached != m_cache.constEnd()) {
        m_open = *cached;
        m_readerLoading = false;
        renderReader();
    } else {
        m_open = {};
        m_openBody.clear();
        m_readerLoading = true;
        emit readerChanged();
        const int generation = m_generation;
        m_imap.run("UID FETCH " + QByteArray::number(uid) + " (UID BODY.PEEK[])",
                   [this, uid, generation](const Imap::Reply &reply) {
                       if (generation != m_generation)
                           return;
                       for (const QVariantList &tokens : reply.untagged) {
                           if (tokens.value(2).toByteArray().toUpper() != "FETCH")
                               continue;
                           const QVariantList items = tokens.value(3).toList();
                           if (Imap::fetchItem(items, "UID").toLongLong() != uid)
                               continue;
                           // Twenty or so recent messages open again instantly.
                           if (m_cache.size() > 20)
                               m_cache.clear();
                           m_cache.insert(uid, Mime::parse(Imap::fetchItem(items, "BODY[").toByteArray()));
                       }
                       if (uid != m_openUid)
                           return;
                       m_readerLoading = false;
                       m_open = m_cache.value(uid);
                       if (!reply.ok)
                           emit notice(tr("Couldn't open the message: %1").arg(reply.text));
                       renderReader();
                   });
    }
    if (const auto *summary = m_messages.find(uid); summary && summary->unread) {
        m_messages.setFlags(uid, false, summary->starred);
        store(uid, "+FLAGS.SILENT (\\Seen)");
        if (m_unreadInbox > 0 && currentRole() == "inbox") {
            --m_unreadInbox;
            emit foldersChanged();
        }
    }
}

void Backend::closeMessage() {
    if (m_openUid == 0 && m_openBody.isEmpty())
        return;
    m_openUid = 0;
    m_open = {};
    m_openBody.clear();
    m_readerLoading = false;
    emit readerChanged();
}

void Backend::renderReader() {
    if (!m_openUid) {
        m_openBody.clear();
        return;
    }
    const QColor foreground = m_theme ? m_theme->foreground() : QColor("#e6e6e9");
    const QColor background = m_theme ? m_theme->background() : QColor("#0e0e10");
    const QColor accent = m_theme ? m_theme->accent() : QColor("#FFD60A");
    const QString quote = faded(foreground, background, .45).name();

    // Plain text as rich text: links that open in the browser, quoted lines
    // faded, and the sender's line breaks and spacing kept.
    // An ordinary literal: a lone quote in a raw string derails the tools
    // that read the sources for translatable text.
    static const QRegularExpression link("(https?://|mailto:|www\\.)[^\\s<>\"]+");
    QStringList lines;
    for (const QString &line : m_open.text.split('\n')) {
        QString html;
        qsizetype last = 0;
        for (auto it = link.globalMatch(line); it.hasNext();) {
            const auto match = it.next();
            QString url = match.captured();
            while (!url.isEmpty() && QStringLiteral(".,;:!?)]'").contains(url.back()))
                url.chop(1);
            html += line.mid(last, match.capturedStart() - last).toHtmlEscaped();
            const QString href = url.startsWith("www.") ? "https://" + url : url;
            html += QStringLiteral("<a href=\"%1\" style=\"color:%2\">%3</a>")
                        .arg(href.toHtmlEscaped(), accent.name(), url.toHtmlEscaped());
            last = match.capturedStart() + url.size();
        }
        html += line.mid(last).toHtmlEscaped();
        if (line.trimmed().startsWith('>'))
            html = QStringLiteral("<span style=\"color:%1\">%2</span>").arg(quote, html);
        lines << html;
    }
    m_openBody = "<div style=\"white-space:pre-wrap\">" + lines.join("<br>") + "</div>";
    emit readerChanged();
}

QVariantMap Backend::reader() const {
    QVariantMap map;
    map["open"] = m_openUid != 0;
    map["loading"] = m_readerLoading;
    if (!m_openUid)
        return map;
    const auto *summary = m_messages.find(m_openUid);
    map["starred"] = summary && summary->starred;
    map["unread"] = summary && summary->unread;
    map["subject"] = m_open.subject.isEmpty() && summary ? summary->subject : m_open.subject;
    const Mime::Address from = m_open.from.value(0);
    map["fromName"] = from.name.isEmpty() && summary ? summary->name : from.label();
    map["fromEmail"] = from.email;
    map["to"] = addressList(m_open.to);
    map["cc"] = addressList(m_open.cc);
    map["date"] = m_open.date.isValid() ? m_open.date : (summary ? summary->date : QDateTime());
    map["body"] = m_openBody;
    map["hasHtml"] = !m_open.html.isEmpty();
    QVariantList attachments;
    for (const auto &a : m_open.attachments)
        attachments << QVariantMap{{"name", a.name}, {"size", a.data.size()}, {"type", QString::fromLatin1(a.type)}};
    map["attachments"] = attachments;
    return map;
}

void Backend::store(qint64 uid, const QByteArray &change) {
    m_imap.run("UID STORE " + QByteArray::number(uid) + ' ' + change, [this](const Imap::Reply &reply) {
        if (!reply.ok && !reply.status.isEmpty())
            emit notice(tr("Gmail didn't take the change: %1").arg(reply.text));
    });
}

void Backend::toggleStar(qint64 uid) {
    const auto *summary = m_messages.find(uid);
    if (!summary)
        return;
    const bool starred = !summary->starred;
    m_messages.setFlags(uid, summary->unread, starred);
    store(uid, starred ? "+FLAGS.SILENT (\\Flagged)" : "-FLAGS.SILENT (\\Flagged)");
    if (uid == m_openUid)
        emit readerChanged();
}

void Backend::toggleRead(qint64 uid) {
    const auto *summary = m_messages.find(uid);
    if (!summary)
        return;
    const bool unread = !summary->unread;
    m_messages.setFlags(uid, unread, summary->starred);
    store(uid, unread ? "-FLAGS.SILENT (\\Seen)" : "+FLAGS.SILENT (\\Seen)");
    if (currentRole() == "inbox") {
        m_unreadInbox = std::max(0, m_unreadInbox + (unread ? 1 : -1));
        emit foldersChanged();
    }
    if (uid == m_openUid)
        emit readerChanged();
}

void Backend::archive(qint64 uid) {
    const QString role = currentRole();
    if (role != "inbox" && !role.isEmpty())
        return;
    moveMessage(uid, "all", tr("Archived"));
}

void Backend::trash(qint64 uid) {
    if (currentRole() == "trash")
        return;
    moveMessage(uid, "trash", tr("Moved to Trash"));
}

void Backend::moveMessage(qint64 uid, const QString &role, const QString &done) {
    const QString destination = folderForRole(role);
    const int row = m_messages.indexOfUid(uid);
    if (destination.isEmpty() || row < 0)
        return;
    const QString source = m_folder;
    const bool wasOpen = uid == m_openUid;
    if (m_messages.find(uid)->unread && currentRole() == "inbox" && m_unreadInbox > 0) {
        --m_unreadInbox;
        emit foldersChanged();
    }
    m_messages.remove(uid);
    // The next message down opens in its place, as in a stack of letters.
    if (wasOpen) {
        const qint64 next = m_messages.uidAt(std::min(row, m_messages.count() - 1));
        if (next)
            openMessage(next);
        else
            closeMessage();
    }
    if (m_exists > 0)
        --m_exists;
    if (m_oldestSequence > 1)
        --m_oldestSequence;
    m_imap.run(Imap::Command("UID MOVE " + QByteArray::number(uid)).string(destination),
               [this, destination, source, done](const Imap::Reply &reply) {
                   if (!reply.ok) {
                       if (!reply.status.isEmpty())
                           emit notice(tr("Couldn't move the message: %1").arg(reply.text));
                       refresh();
                       return;
                   }
                   // COPYUID <validity> <old uids> <new uids> (RFC 4315) says
                   // where it went, so it can come back.
                   // A server sends it with the tagged reply or, for MOVE
                   // (RFC 6851), in an untagged OK before it.
                   m_undo = {};
                   QList<QByteArray> codes{reply.code};
                   for (const QVariantList &tokens : reply.untagged)
                       if (const QByteArray code = tokens.value(2).toByteArray();
                           tokens.value(1).toByteArray().toUpper() == "OK" && code.startsWith('[') && code.endsWith(']'))
                           codes << code.mid(1, code.size() - 2);
                   for (const QByteArray &raw : codes) {
                       const QVariantList code = Imap::parse(raw);
                       if (code.value(0).toByteArray().toUpper() == "COPYUID" && code.size() >= 4)
                           m_undo = {destination, code.value(3).toLongLong(), source};
                   }
                   emit canUndoChanged();
                   emit notice(done);
               });
}

void Backend::undo() {
    if (m_undo.folder.isEmpty())
        return;
    const Undo undo = std::exchange(m_undo, {});
    emit canUndoChanged();
    m_imap.run(Imap::Command("SELECT").string(undo.folder));
    m_imap.run(Imap::Command("UID MOVE " + QByteArray::number(undo.uid)).string(undo.from),
               [this](const Imap::Reply &reply) {
                   if (!reply.ok && !reply.status.isEmpty())
                       emit notice(tr("Couldn't move the message back: %1").arg(reply.text));
               });
    selectFolder(true);
}

QString Backend::attachmentPath(const QString &name) const {
    QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    const QString folder = runtime + "/post/" + QString::number(m_openUid);
    QDir().mkpath(folder);
    QFile::setPermissions(runtime + "/post", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return folder + '/' + safeFileName(name);
}

void Backend::saveAttachment(int index) {
    if (index < 0 || index >= m_open.attachments.size() || !m_picker)
        return;
    m_pendingSave = index;
    m_picker->saveFile(safeFileName(m_open.attachments[index].name));
}

void Backend::openAttachment(int index) {
    if (index < 0 || index >= m_open.attachments.size())
        return;
    const QString path = attachmentPath(m_open.attachments[index].name);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(m_open.attachments[index].data) < 0 || !file.commit()) {
        emit notice(tr("Couldn't open %1: %2").arg(m_open.attachments[index].name, file.errorString()));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void Backend::openInBrowser() {
    if (!m_openUid || m_open.html.isEmpty())
        return;
    const QString path = attachmentPath("message.html");
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    const QByteArray html = "<!doctype html><meta charset=\"utf-8\"><title>" + m_open.subject.toHtmlEscaped().toUtf8()
                            + "</title>\n" + m_open.html.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(html) < 0 || !file.commit()) {
        emit notice(tr("Couldn't open the message in the browser: %1").arg(file.errorString()));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

QVariantMap Backend::draft(const QString &kind) {
    QVariantMap fields{{"to", QString()}, {"cc", QString()}, {"subject", QString()}, {"body", QString()},
                       {"inReplyTo", QString()}, {"references", QString()}};
    m_draftAttachments.clear();
    if (kind == "new" || !m_openUid || m_readerLoading) {
        emit draftAttachmentsChanged();
        return fields;
    }

    const Mime::Address from = m_open.from.value(0);
    const QString when = QLocale().toString(m_open.date.toLocalTime(), QLocale::ShortFormat);
    if (kind == "forward") {
        fields["subject"] = prefixed(m_open.subject, "Fwd:");
        QString body = "\n\n---------- " + tr("Forwarded message") + " ----------\n";
        body += tr("From: %1").arg(from.full()) + '\n';
        body += tr("Date: %1").arg(when) + '\n';
        body += tr("Subject: %1").arg(m_open.subject) + '\n';
        body += tr("To: %1").arg(addressList(m_open.to)) + "\n\n";
        fields["body"] = body + m_open.text;
        m_draftAttachments = m_open.attachments;
        emit draftAttachmentsChanged();
        return fields;
    }

    // A reply to a message one sent oneself goes to its recipients again.
    const bool mine = from.email.compare(m_account, Qt::CaseInsensitive) == 0;
    QList<Mime::Address> to = mine ? m_open.to : (m_open.replyTo.isEmpty() ? m_open.from : m_open.replyTo);
    QList<Mime::Address> cc;
    if (kind == "replyAll") {
        for (const auto &address : m_open.to + m_open.cc) {
            const bool self = address.email.compare(m_account, Qt::CaseInsensitive) == 0;
            const bool already = std::any_of(to.begin(), to.end(), [&](const Mime::Address &a) {
                return a.email.compare(address.email, Qt::CaseInsensitive) == 0;
            });
            const bool twice = std::any_of(cc.begin(), cc.end(), [&](const Mime::Address &a) {
                return a.email.compare(address.email, Qt::CaseInsensitive) == 0;
            });
            if (!self && !already && !twice)
                cc << address;
        }
    }
    fields["to"] = addressList(to);
    fields["cc"] = addressList(cc);
    fields["subject"] = prefixed(m_open.subject, "Re:");
    fields["inReplyTo"] = QString::fromLatin1(m_open.messageId);
    fields["references"] = QString::fromLatin1((m_open.references + ' ' + m_open.messageId).trimmed());
    QStringList quoted;
    for (const QString &line : m_open.text.trimmed().split('\n'))
        quoted << (line.startsWith('>') ? ">" + line : "> " + line);
    fields["body"] = "\n\n" + tr("On %1, %2 wrote:").arg(when, from.label()) + '\n' + quoted.join('\n');
    emit draftAttachmentsChanged();
    return fields;
}

QVariantList Backend::draftAttachments() const {
    QVariantList list;
    for (const auto &a : m_draftAttachments)
        list << QVariantMap{{"name", a.name}, {"size", a.data.size()}};
    return list;
}

void Backend::attachFiles() {
    if (m_picker)
        m_picker->openFiles();
}

void Backend::removeDraftAttachment(int index) {
    if (index < 0 || index >= m_draftAttachments.size())
        return;
    m_draftAttachments.removeAt(index);
    emit draftAttachmentsChanged();
}

void Backend::clearDraft() {
    if (m_draftAttachments.isEmpty())
        return;
    m_draftAttachments.clear();
    emit draftAttachmentsChanged();
}

bool Backend::send(const QVariantMap &fields) {
    if (m_sending)
        return false;
    Mime::Outgoing message;
    message.from = {m_name, m_account};
    message.to = Mime::parseAddresses(fields.value("to").toString());
    message.cc = Mime::parseAddresses(fields.value("cc").toString());
    message.bcc = Mime::parseAddresses(fields.value("bcc").toString());
    QStringList recipients;
    for (const auto &address : message.to + message.cc + message.bcc) {
        static const QRegularExpression valid(R"(^[^@\s<>]+@[^@\s<>]+\.[^@\s<>]+$)");
        if (!valid.match(address.email).hasMatch()) {
            emit notice(tr("“%1” isn't an email address.").arg(address.email));
            return false;
        }
        recipients << address.email;
    }
    if (recipients.isEmpty()) {
        emit notice(tr("Add someone to send it to."));
        return false;
    }
    message.subject = fields.value("subject").toString();
    message.body = fields.value("body").toString();
    message.inReplyTo = fields.value("inReplyTo").toString().toLatin1();
    message.references = fields.value("references").toString().toLatin1();
    message.attachments = m_draftAttachments;

    const QString domain = m_account.section('@', 1);
    const QByteArray id = '<' + QUuid::createUuid().toByteArray(QUuid::WithoutBraces) + '@' + domain.toUtf8() + '>';
    const QByteArray data = Mime::build(message, QDateTime::currentDateTime(), id);

    m_sending = true;
    emit sendingChanged();
    // Closing the window doesn't cut a send off halfway: the app stays
    // running, windowless, until the server has the message.
    auto keepRunning = std::make_shared<QEventLoopLocker>();
    auto *sender = new SmtpSender(this);
    connect(sender, &SmtpSender::finished, this, [this, keepRunning](const QString &error) {
        m_sending = false;
        emit sendingChanged();
        if (!error.isEmpty()) {
            emit notice(tr("Couldn't send: %1").arg(error));
            return;
        }
        m_draftAttachments.clear();
        emit draftAttachmentsChanged();
        emit notice(tr("Sent"));
        emit sent();
        if (currentRole() == "sent")
            m_refreshDebounce.start();
    });
    sender->send(m_servers.smtp, m_account, m_password, m_account, recipients, data);
    return true;
}

void Backend::loadDemo() {
    m_account = QStringLiteral("you@example.com");
    m_folders = {{"INBOX", "INBOX", "inbox"},          {"[Gmail]/Starred", "Starred", "starred"},
                 {"[Gmail]/Sent Mail", "Sent", "sent"}, {"[Gmail]/Drafts", "Drafts", "drafts"},
                 {"[Gmail]/All Mail", "All", "all"},    {"[Gmail]/Spam", "Spam", "spam"},
                 {"[Gmail]/Trash", "Trash", "trash"},   {"Receipts", "Receipts", ""},
                 {"Travel", "Travel", ""}};
    m_unreadInbox = 3;
    const QDateTime now = QDateTime::currentDateTime();
    const QList<std::tuple<QString, QString, QString, int, bool, bool, bool>> rows{
        {"Mira Castell", "mira@example.com", "Cabin for the long weekend?", 0, true, false, false},
        {"Theo Lindqvist", "theo@example.com", "Draft of the talk, comments welcome", 0, true, true, true},
        {"Bakery Nord", "hello@example.com", "Your order is ready for pickup", 1, true, false, false},
        {"Ines Duarte", "ines@example.com", "Re: Photos from the trip", 1, false, false, true},
        {"Ravi Menon", "ravi@example.com", "Board game night on Friday", 3, false, true, false},
        {"Library", "library@example.com", "Two books are due next week", 6, false, false, false},
        {"Oskar Brandt", "oskar@example.com", "Bike repair quote", 12, false, false, true},
        {"Ana Pereira", "ana@example.com", "Re: Recipe swap", 40, false, false, false},
        {"Joon Park", "joon@example.com", "Notes from the climbing gym meeting", 90, false, false, false},
        {"Lea Fontaine", "lea@example.com", "Housewarming!", 400, false, true, false},
    };
    QList<MessageModel::Summary> list;
    qint64 uid = 900;
    for (const auto &[name, email, subject, days, unread, starred, attachment] : rows) {
        MessageModel::Summary s;
        s.uid = uid--;
        s.name = name;
        s.email = email;
        s.subject = subject;
        s.date = now.addDays(-days).addSecs(-3600 * (uid % 7));
        s.unread = unread;
        s.starred = starred;
        s.attachment = attachment;
        list << s;
    }
    m_messages.setItems(list);
    m_open.subject = QStringLiteral("Draft of the talk, comments welcome");
    m_open.from = {{"Theo Lindqvist", "theo@example.com"}};
    m_open.to = {{"", "you@example.com"}};
    m_open.cc = {{"Mira Castell", "mira@example.com"}};
    m_open.date = now.addSecs(-5400);
    m_open.text = QStringLiteral(
        "Hi,\n\nHere's the draft of the talk for next month. The slides are attached, and the "
        "outline lives at https://example.com/talk-outline if that's easier to read.\n\n"
        "Three things I'm unsure about:\n\n"
        "  1. Is the intro too long?\n"
        "  2. Should the demo come before or after the history part?\n"
        "  3. Twenty-five minutes, or can we stretch to thirty?\n\n"
        "Thanks for looking!\nTheo\n\n"
        "> On Monday, you wrote:\n> Send it over whenever it's ready, happy to read it.");
    m_open.attachments = {{"talk-draft.pdf", "application/pdf", QByteArray(184320, 'x')},
                          {"timing.ods", "application/vnd.oasis.opendocument.spreadsheet", QByteArray(9216, 'x')}};
    m_cache.insert(899, m_open);
    m_openUid = 899;
    m_messages.setFlags(899, false, true);
    renderReader();
    emit foldersChanged();
    emit currentFolderChanged();
    setState("ready");
}
