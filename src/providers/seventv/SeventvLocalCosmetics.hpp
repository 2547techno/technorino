#pragma once

#include <QJsonArray>
#include <QtGlobal>

#include <functional>

namespace chatterino {

/// Loads the bundled 7TV cosmetics catalog and reapplies local display choices.
void initializeSeventvLocalCosmetics();
void startSeventvCosmeticRefresh();
void refreshSeventvCosmetics(std::function<void(bool)> onFinished = {});
QJsonArray getSeventvLocalPaintCatalog();
QJsonArray getSeventvLocalBadgeCatalog();
quint64 getSeventvLocalCatalogRevision();

}  // namespace chatterino
