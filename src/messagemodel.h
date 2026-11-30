#pragma once

#include <QAbstractListModel>
#include <QDateTime>

// The folder's messages, newest first, as the list shows them.
class MessageModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    struct Summary {
        qint64 uid = 0;
        qint64 sequence = 0;
        QString name;  // who it's from, or in Sent who it went to
        QString email;
        QString subject;
        QDateTime date;
        bool unread = false;
        bool starred = false;
        bool attachment = false;
    };

    enum Role { UidRole = Qt::UserRole + 1, NameRole, EmailRole, SubjectRole, DateRole, UnreadRole, StarredRole, AttachmentRole };

    explicit MessageModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : m_items.size(); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_items.size(); }
    const QList<Summary> &items() const { return m_items; }
    void setItems(const QList<Summary> &items);
    void append(const QList<Summary> &items);
    void clear() { setItems({}); }
    Q_INVOKABLE int indexOfUid(qint64 uid) const;
    Q_INVOKABLE qint64 uidAt(int row) const { return row >= 0 && row < m_items.size() ? m_items[row].uid : 0; }
    const Summary *find(qint64 uid) const;
    void setFlags(qint64 uid, bool unread, bool starred);
    void remove(qint64 uid);

signals:
    void countChanged();

private:
    QList<Summary> m_items;
};
