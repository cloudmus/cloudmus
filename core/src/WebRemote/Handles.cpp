#include "Handles.h"

#include "Key.h"

namespace WebRemote {

namespace {

QString itemKey(const Handles::Item& item)
{
    const QString* id = &item.id;
    if (item.kind == Handles::Item::Kind::Track)
        id = &item.track.id;
    else if (item.kind == Handles::Item::Kind::Album)
        id = &item.album.id;

    // The source length separates arbitrary source IDs from arbitrary item IDs.
    return QString::number(static_cast<int>(item.kind)) + QLatin1Char(':') + QString::number(item.sourceId.size())
        + QLatin1Char(':') + item.sourceId + *id;
}

} // namespace

Handles::Handles(int capacity)
    : items_(qMax(0, capacity))
{
}

Handles::StoredItem::~StoredItem() { byKey.remove(key); }

QString Handles::add(const Item& item)
{
    const QString key = itemKey(item);
    const auto existing = byKey_.constFind(key);
    if (existing != byKey_.cend()) {
        items_.object(*existing)->item = item;
        return *existing;
    }

    QString handle;
    do {
        handle = newKey();
    } while (items_.contains(handle));

    if (items_.insert(handle, new StoredItem { item, key, byKey_ }))
        byKey_.insert(key, handle);
    return handle;
}

std::optional<Handles::Item> Handles::find(const QString& handle, Item::Kind kind)
{
    const auto* stored = items_.object(handle);
    if (!stored || stored->item.kind != kind)
        return std::nullopt;
    return stored->item;
}

} // namespace WebRemote
