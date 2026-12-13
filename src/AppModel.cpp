#include "AppModel.h"

int AppModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : m_items.size(); }
QVariant AppModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size()) return {};
    const auto &item = m_items.at(index.row());
    switch (role) {
    case EntryId: return item.id;
    case Label: return item.label;
    case Kind: return item.kind;
    case Target: return item.target;
    default: return {};
    }
}
QHash<int, QByteArray> AppModel::roleNames() const
{
    return {{EntryId, "entryId"}, {Label, "label"}, {Kind, "kind"}, {Target, "target"}};
}
void AppModel::replace(QList<AppItem> items)
{
    beginResetModel();
    m_items = std::move(items);
    endResetModel();
}
