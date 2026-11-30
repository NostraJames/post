#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "imap.h"
#include "messagemodel.h"
#include "mime.h"
#include "smtp.h"

class Backend;
class FilePicker;
class Keyring;
class Theme;

// One message shown in a window of its own. It stays the same message when
// the main window moves to another folder.
class MessageView : public QObject {
    Q_OBJECT
    Q_PROPERTY(qint64 uid READ uid CONSTANT)
    Q_PROPERTY(QString folder READ folder CONSTANT)
    // Everything the reader shows: subject, fromName, fromEmail, to, cc,
    // date, body, attachments, hasHtml, starred, unread, loading.
    Q_PROPERTY(QVariantMap data READ data NOTIFY changed)

public:
    MessageView(Backend *backend, const QString &folder, qint64 uid);
    ~MessageView() override;
    qint64 uid() const { return m_uid; }
    QString folder() const { return m_folder; }
    QVariantMap data() const;

    // The window is closing: forget the message.
    Q_INVOKABLE void release() { deleteLater(); }

signals:
    void changed();
    // It was archived or trashed, so its window has nothing left to show.
    void gone();

private:
    Backend *m_backend;
    QString m_folder;
    qint64 m_uid;
};

// A message being written, with the files going along with it. Each
// composer, in the main window or its own, has one.
class Draft : public QObject {
    Q_OBJECT
    // new, reply, replyAll or forward
    Q_PROPERTY(QString kind READ kind CONSTANT)
    // The fields to start from: to, cc, subject, body, inReplyTo, references.
    Q_PROPERTY(QVariantMap fields READ fields CONSTANT)
    Q_PROPERTY(QVariantList attachments READ attachments NOTIFY attachmentsChanged)
    Q_PROPERTY(bool sending READ sending NOTIFY sendingChanged)

public:
    Draft(Backend *backend, const QString &kind, const QVariantMap &fields, const QList<Mime::Attachment> &files);
    QString kind() const { return m_kind; }
    QVariantMap fields() const { return m_fields; }
    QVariantList attachments() const;
    bool sending() const { return m_sending; }
    const QList<Mime::Attachment> &files() const { return m_files; }

    Q_INVOKABLE void attachFiles();
    Q_INVOKABLE void removeAttachment(int index);
    // Returns false, with a notice, when an address doesn't look like one.
    Q_INVOKABLE bool send(const QVariantMap &fields);
    // The composer is closing: forget the draft.
    Q_INVOKABLE void discard() { deleteLater(); }

    void addFiles(const QList<Mime::Attachment> &files);
    void setSending(bool sending);

signals:
    void attachmentsChanged();
    void sendingChanged();
    void sent();

private:
    Backend *m_backend;
    QString m_kind;
    QVariantMap m_fields;
    QList<Mime::Attachment> m_files;
    bool m_sending = false;
};

// One Gmail account: signing in, its folders, the messages in the open one,
// the messages being read, and sending. The windows only lay this out.
class Backend : public QObject {
    Q_OBJECT
    // "setup" until there is an account, then "connecting", then "ready".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString account READ account NOTIFY stateChanged)
    Q_PROPERTY(QString setupError READ setupError NOTIFY setupErrorChanged)
    // What's wrong with the connection, in the window's language; empty when nothing is.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QVariantList folders READ folders NOTIFY foldersChanged)
    Q_PROPERTY(QString currentFolder READ currentFolder NOTIFY currentFolderChanged)
    Q_PROPERTY(QString currentRole READ currentRole NOTIFY currentFolderChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery NOTIFY currentFolderChanged)
    Q_PROPERTY(MessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool canLoadMore READ canLoadMore NOTIFY loadingChanged)
    Q_PROPERTY(qint64 openUid READ openUid NOTIFY readerChanged)
    Q_PROPERTY(QVariantMap reader READ reader NOTIFY readerChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY canUndoChanged)
    // How the windows look: "standard", or "terminal" like Omarchy's terminal.
    Q_PROPERTY(QString look READ look WRITE setLook NOTIFY settingsChanged)
    // Whether writing a message opens a window of its own.
    Q_PROPERTY(bool composeInWindow READ composeInWindow WRITE setComposeInWindow NOTIFY settingsChanged)
    // The desktop's monospace font, which `omarchy font set` changes.
    Q_PROPERTY(QString monoFont READ monoFont CONSTANT)
    // The look's font: the desktop's monospace one, or its sans-serif one.
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY settingsChanged)

public:
    struct Servers {
        QString imapHost = QStringLiteral("imap.gmail.com");
        quint16 imapPort = 993;
        SmtpSender::Server smtp{QStringLiteral("smtp.gmail.com"), 465, true};
        bool tls = true;
    };

    // Tests pass their own settings folder, keyring, file picker and servers.
    explicit Backend(Keyring *keyring, FilePicker *picker, Theme *theme = nullptr, const QString &configDirectory = {},
                     QObject *parent = nullptr);
    ~Backend() override;
    void setServers(const Servers &servers) { m_servers = servers; }
    // Reads the saved account and connects; the window calls nothing first.
    void start();
    // Made-up mail and no network, for screenshots and for looking at the
    // window offscreen (post --demo).
    void loadDemo();

    QString state() const { return m_state; }
    QString account() const { return m_account; }
    QString setupError() const { return m_setupError; }
    QString error() const;
    QVariantList folders() const;
    QString currentFolder() const { return m_folder; }
    QString currentRole() const { return roleOf(m_folder); }
    QString searchQuery() const { return m_query; }
    MessageModel *messages() { return &m_messages; }
    bool loading() const { return m_loading; }
    bool canLoadMore() const;
    qint64 openUid() const { return m_openUid; }
    QVariantMap reader() const;
    bool canUndo() const { return !m_undo.folder.isEmpty(); }
    QString look() const { return m_look; }
    void setLook(const QString &look);
    bool composeInWindow() const { return m_composeInWindow; }
    void setComposeInWindow(bool inWindow);
    QString monoFont() const;
    QString fontFamily() const;

    Q_INVOKABLE void signIn(const QString &email, const QString &password, const QString &name);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void openFolder(const QString &folder);
    Q_INVOKABLE void search(const QString &query);
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void openMessage(qint64 uid);
    Q_INVOKABLE void closeMessage();
    // A message of the open folder, for a window of its own.
    Q_INVOKABLE MessageView *view(qint64 uid);

    // These act on a message in the open folder, or with folder given, in
    // that one (a window of its own keeps the folder it came from).
    Q_INVOKABLE void toggleStar(qint64 uid, const QString &folder = {});
    Q_INVOKABLE void toggleRead(qint64 uid, const QString &folder = {});
    Q_INVOKABLE void archive(qint64 uid, const QString &folder = {});
    Q_INVOKABLE void trash(qint64 uid, const QString &folder = {});
    Q_INVOKABLE void undo();
    Q_INVOKABLE void saveAttachment(int index, qint64 uid = 0, const QString &folder = {});
    Q_INVOKABLE void openAttachment(int index, qint64 uid = 0, const QString &folder = {});
    Q_INVOKABLE void openInBrowser(qint64 uid = 0, const QString &folder = {});

    // A new message, a reply, a reply to all, or a forward of a message (the
    // open one when uid is 0). Forwarding carries its attachments along. The
    // composer calls discard() on it when it closes.
    Q_INVOKABLE Draft *newDraft(const QString &kind, qint64 uid = 0, const QString &folder = {});
    // `post mailto:…`: a new message with these fields.
    Q_INVOKABLE Draft *draftWith(const QVariantMap &fields);

    // Called when the language changes, so messages kept as kinds re-render.
    void retranslate();
    // Testing hook for new-mail notifications.
    void setNotify(std::function<void(const QString &, const QString &)> notify) { m_notify = std::move(notify); }

    // For MessageView and Draft.
    QVariantMap messageData(const QString &folder, qint64 uid) const;
    void release(const QString &folder, qint64 uid);
    void pickFiles(Draft *draft);
    bool sendDraft(Draft *draft, const QVariantMap &fields);

signals:
    void stateChanged();
    void setupErrorChanged();
    void errorChanged();
    void foldersChanged();
    void currentFolderChanged();
    void loadingChanged();
    void readerChanged();
    void canUndoChanged();
    void settingsChanged();
    // A message's content or flags changed; with the folder empty, every
    // message's look did (the theme changed).
    void messageUpdated(const QString &folder, qint64 uid);
    void messageGone(const QString &folder, qint64 uid);
    // A short message for the window to show for a moment.
    void notice(const QString &text);

private:
    enum class Error { None, Offline, SignIn, Keyring, Server };
    struct Folder {
        QString id;    // the name on the server
        QString name;  // decoded, for labels
        QString role;  // inbox, starred, sent, drafts, all, spam, trash, or empty for a label
    };
    struct Undo {
        QString folder; // where the message went
        qint64 uid = 0; // its uid there
        QString from;   // where it came back to
    };
    struct Flags {
        bool unread = false;
        bool starred = false;
    };

    static QString key(const QString &folder, qint64 uid) { return folder + '\n' + QString::number(uid); }
    QString roleOf(const QString &folder) const;
    void setState(const QString &state);
    void setError(Error error, const QString &detail = {});
    void setLoading(bool loading);
    void connectImap();
    void authenticate();
    void listFolders();
    void selectFolder(bool keepMessages);
    void fetchSequences(qint64 first, qint64 last, bool append);
    void fetchUids(const QList<qint64> &uids, bool append);
    QList<MessageModel::Summary> summaries(const Imap::Reply &reply) const;
    void applySummaries(QList<MessageModel::Summary> list, bool append);
    void refresh();
    void updateUnread();
    // Runs a command in a folder, selecting it first, and the open folder
    // again after, when it isn't the open one.
    void runIn(const QString &folder, const Imap::Command &command, Imap::Client::Callback done = {});
    void ensureLoaded(const QString &folder, qint64 uid);
    void markRead(const QString &folder, qint64 uid);
    void setFlags(const QString &folder, qint64 uid, Flags flags);
    void moveMessage(const QString &folder, qint64 uid, const QString &role, const QString &done);
    QString folderForRole(const QString &role) const;
    QString renderBody(const QString &text) const;
    void restyle();
    const Mime::Message *cached(const QString &folder, qint64 uid) const;
    QString attachmentPath(const QString &name, qint64 uid) const;
    void notifyNewMail(const QList<MessageModel::Summary> &list);
    void saveSettings();

    Keyring *m_keyring;
    FilePicker *m_picker;
    Theme *m_theme;
    QString m_configPath;
    QString m_settingsPath;
    Servers m_servers;
    Imap::Client m_imap;

    QString m_state = QStringLiteral("setup");
    QString m_account, m_name, m_password;
    QString m_setupError;
    Error m_error = Error::None;
    QString m_errorDetail;
    bool m_signingIn = false;
    QTimer m_reconnect;
    QString m_look = QStringLiteral("standard");
    bool m_composeInWindow = true;

    QList<Folder> m_folders;
    QString m_folder = QStringLiteral("INBOX");
    QString m_query;
    qint64 m_exists = 0;
    qint64 m_oldestSequence = 0;
    QList<qint64> m_searchUids;
    qsizetype m_searchShown = 0;
    MessageModel m_messages;
    bool m_loading = false;
    int m_generation = 0;
    QTimer m_refreshDebounce;
    int m_unreadInbox = 0;
    qint64 m_highestInboxUid = 0;

    qint64 m_openUid = 0;
    // Messages read lately, by folder and uid, with their text as shown.
    QHash<QString, Mime::Message> m_cache;
    mutable QHash<QString, QString> m_rendered;
    QHash<QString, Flags> m_flags;
    QSet<QString> m_fetching;
    // How many windows show each message, so the cache keeps it.
    QHash<QString, int> m_pinned;

    QPointer<Draft> m_pickingFor;
    int m_pendingSave = -1;
    QString m_pendingSaveFolder;
    qint64 m_pendingSaveUid = 0;
    Undo m_undo;
    std::function<void(const QString &, const QString &)> m_notify;
};
