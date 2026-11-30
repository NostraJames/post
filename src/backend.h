#pragma once

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include "imap.h"
#include "messagemodel.h"
#include "mime.h"
#include "smtp.h"

class FilePicker;
class Keyring;
class Theme;

// One Gmail account: signing in, its folders, the messages in the open one,
// the message being read, and sending. The window only lays this out.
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
    Q_PROPERTY(QVariantList draftAttachments READ draftAttachments NOTIFY draftAttachmentsChanged)
    Q_PROPERTY(bool sending READ sending NOTIFY sendingChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY canUndoChanged)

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
    QString currentRole() const;
    QString searchQuery() const { return m_query; }
    MessageModel *messages() { return &m_messages; }
    bool loading() const { return m_loading; }
    bool canLoadMore() const;
    qint64 openUid() const { return m_openUid; }
    QVariantMap reader() const;
    QVariantList draftAttachments() const;
    bool sending() const { return m_sending; }
    bool canUndo() const { return !m_undo.folder.isEmpty(); }

    Q_INVOKABLE void signIn(const QString &email, const QString &password, const QString &name);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void openFolder(const QString &folder);
    Q_INVOKABLE void search(const QString &query);
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void openMessage(qint64 uid);
    Q_INVOKABLE void closeMessage();
    Q_INVOKABLE void toggleStar(qint64 uid);
    Q_INVOKABLE void toggleRead(qint64 uid);
    Q_INVOKABLE void archive(qint64 uid);
    Q_INVOKABLE void trash(qint64 uid);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void saveAttachment(int index);
    Q_INVOKABLE void openAttachment(int index);
    Q_INVOKABLE void openInBrowser();

    // A new message, a reply, a reply to all, or a forward of the open one,
    // as the composer's fields: to, cc, subject, body, inReplyTo, references.
    // Forwarding carries the open message's attachments along.
    Q_INVOKABLE QVariantMap draft(const QString &kind);
    Q_INVOKABLE void attachFiles();
    Q_INVOKABLE void removeDraftAttachment(int index);
    Q_INVOKABLE void clearDraft();
    // Returns false, with a notice, when an address doesn't look like one.
    Q_INVOKABLE bool send(const QVariantMap &fields);

    // Called when the language changes, so messages kept as kinds re-render.
    void retranslate();
    // Testing hook: whether the window is in front, for new-mail notifications.
    void setNotify(std::function<void(const QString &, const QString &)> notify) { m_notify = std::move(notify); }

signals:
    void stateChanged();
    void setupErrorChanged();
    void errorChanged();
    void foldersChanged();
    void currentFolderChanged();
    void loadingChanged();
    void readerChanged();
    void draftAttachmentsChanged();
    void sendingChanged();
    void canUndoChanged();
    // A short message for the window to show for a moment.
    void notice(const QString &text);
    void sent();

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
    void moveMessage(qint64 uid, const QString &role, const QString &done);
    QString folderForRole(const QString &role) const;
    void store(qint64 uid, const QByteArray &change);
    void renderReader();
    QString attachmentPath(const QString &name) const;
    void notifyNewMail(const QList<MessageModel::Summary> &list);
    void saveSettings();

    Keyring *m_keyring;
    FilePicker *m_picker;
    Theme *m_theme;
    QString m_configPath;
    Servers m_servers;
    Imap::Client m_imap;

    QString m_state = QStringLiteral("setup");
    QString m_account, m_name, m_password;
    QString m_setupError;
    Error m_error = Error::None;
    QString m_errorDetail;
    bool m_signingIn = false;
    QTimer m_reconnect;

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
    bool m_readerLoading = false;
    Mime::Message m_open;
    QString m_openBody;
    QHash<qint64, Mime::Message> m_cache;

    QList<Mime::Attachment> m_draftAttachments;
    bool m_sending = false;
    int m_pendingSave = -1;
    Undo m_undo;
    std::function<void(const QString &, const QString &)> m_notify;
};
