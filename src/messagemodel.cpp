#include "messagemodel.h"

QVariant MessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Summary &s = m_items[index.row()];
    switch (role) {
    case UidRole: return s.uid;
    case NameRole: return s.name;
    case EmailRole: return s.email;
    case SubjectRole: return s.subject;
    case DateRole: return s.date;
    case UnreadRole: return s.unread;
    case StarredRole: return s.starred;
    case AttachmentRole: return s.attachment;
    }
    return {};
}

QHash<int, QByteArray> MessageModel::roleNames() const {
    return {{UidRole, "uid"},         {NameRole, "name"},       {EmailRole, "email"},
            {SubjectRole, "subject"}, {DateRole, "date"},       {UnreadRole, "unread"},
            {StarredRole, "starred"}, {AttachmentRole, "attachment"}};
}

void MessageModel::setItems(const QList<Summary> &items) {
    // The same messages in the same order only change in place, so the list
    // keeps its scroll position and selection when the folder refreshes.
    bool sameRows = items.size() == m_items.size();
    for (qsizetype i = 0; sameRows && i < items.size(); ++i)
        sameRows = items[i].uid == m_items[i].uid;
    if (sameRows) {
        m_items = items;
        if (!m_items.isEmpty())
            emit dataChanged(index(0), index(m_items.size() - 1));
        return;
    }
    beginResetModel();
    m_items = items;
    endResetModel();
    emit countChanged();
}

void MessageModel::append(const QList<Summary> &items) {
    if (items.isEmpty())
        return;
    beginInsertRows({}, m_items.size(), m_items.size() + items.size() - 1);
    m_items += items;
    endInsertRows();
    emit countChanged();
}

int MessageModel::indexOfUid(qint64 uid) const {
    for (qsizetype i = 0; i < m_items.size(); ++i)
        if (m_items[i].uid == uid)
            return int(i);
    return -1;
}

const MessageModel::Summary *MessageModel::find(qint64 uid) const {
    const int row = indexOfUid(uid);
    return row < 0 ? nullptr : &m_items[row];
}

void MessageModel::setFlags(qint64 uid, bool unread, bool starred) {
    const int row = indexOfUid(uid);
    if (row < 0)
        return;
    m_items[row].unread = unread;
    m_items[row].starred = starred;
    emit dataChanged(index(row), index(row), {UnreadRole, StarredRole});
}

void MessageModel::remove(qint64 uid) {
    const int row = indexOfUid(uid);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    endRemoveRows();
    emit countChanged();
}
