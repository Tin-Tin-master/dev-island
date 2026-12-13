#pragma once
#include "AppItem.h"
#include <QAbstractListModel>
#include <QtQml/qqmlregistration.h>

class AppModel : public QAbstractListModel {
    Q_OBJECT
    QML_ANONYMOUS
public:
    enum Roles { EntryId = Qt::UserRole + 1, Label, Kind, Target };
    explicit AppModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    const QList<AppItem> &items() const { return m_items; }
    void replace(QList<AppItem> items);
private:
    QList<AppItem> m_items;
};
