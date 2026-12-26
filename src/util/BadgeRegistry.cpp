// SPDX-FileCopyrightText: 2022 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/BadgeRegistry.hpp"

#include "messages/Emote.hpp"
#include "providers/seventv/eventapi/Dispatch.hpp"
#include "util/Variant.hpp"

#include <QJsonArray>
#include <QUrl>
#include <QUrlQuery>

namespace {

void clearIfEquals(auto &map, auto &&key, const auto &expectedID)
{
    const auto it = map.find(std::forward<decltype(key)>(key));
    if (it != map.end() && it->second->id.string == expectedID)
    {
        map.erase(it);
    }
}

}  // namespace

namespace chatterino {

std::optional<EmotePtr> BadgeRegistry::getBadge(const UserId &id) const
{
    std::shared_lock lock(this->mutex_);

    auto it = this->badgeMap_.find(id.string);
    if (it != this->badgeMap_.end())
    {
        return it->second;
    }
    return std::nullopt;
}

std::optional<EmotePtr> BadgeRegistry::getBadge(const UserId &id,
                                                const QString &userName) const
{
    std::shared_lock lock(this->mutex_);
    const auto local = this->localBadgeMap_.find(userName.toLower());
    if (local != this->localBadgeMap_.end())
    {
        return local->second;
    }
    const auto assigned = this->badgeMap_.find(id.string);
    if (assigned != this->badgeMap_.end())
    {
        return assigned->second;
    }
    return std::nullopt;
}

std::optional<EmotePtr> BadgeRegistry::getKnownBadge(
    const QString &badgeID) const
{
    std::shared_lock lock(this->mutex_);
    const auto it = this->knownBadges_.find(badgeID);
    if (it == this->knownBadges_.end())
    {
        return std::nullopt;
    }
    return it->second;
}

void BadgeRegistry::assignLocalBadgeToUsername(const QString &userName,
                                               const QString &badgeID)
{
    std::unique_lock lock(this->mutex_);
    const auto key = userName.toLower();
    if (badgeID.isEmpty())
    {
        this->localBadgeMap_.erase(key);
    }
    else if (const auto it = this->knownBadges_.find(badgeID);
             it != this->knownBadges_.end())
    {
        this->localBadgeMap_[key] = it->second;
    }
}

std::optional<EmotePtr> BadgeRegistry::getKickBadge(uint64_t id) const
{
    std::shared_lock lock(this->mutex_);

    auto it = this->kickBadgeMap_.find(id);
    if (it != this->kickBadgeMap_.end())
    {
        return it->second;
    }
    return std::nullopt;
}

void BadgeRegistry::assignBadgeToUser(const QString &badgeID,
                                      const UserId &userID)
{
    const std::unique_lock lock(this->mutex_);

    const auto badgeIt = this->knownBadges_.find(badgeID);
    if (badgeIt != this->knownBadges_.end())
    {
        this->badgeMap_[userID.string] = badgeIt->second;
    }
}

void BadgeRegistry::assignBadgeToUsers(
    const QString &badgeID, std::span<const seventv::eventapi::User> users)
{
    const std::unique_lock lock(this->mutex_);

    const auto badgeIt = this->knownBadges_.find(badgeID);
    if (badgeIt == this->knownBadges_.end())
    {
        return;
    }
    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           this->badgeMap_[u.id] = badgeIt->second;
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           this->kickBadgeMap_[u.id] = badgeIt->second;
                       },
                   },
                   user);
    }
}

void BadgeRegistry::clearBadgeFromUser(const QString &badgeID,
                                       const UserId &userID)
{
    const std::unique_lock lock(this->mutex_);

    clearIfEquals(this->badgeMap_, userID.string, badgeID);
}

void BadgeRegistry::clearBadgeFromUsers(
    const QString &badgeID, std::span<const seventv::eventapi::User> users)
{
    const std::unique_lock lock(this->mutex_);

    for (const auto &user : users)
    {
        std::visit(variant::Overloaded{
                       [&](const seventv::eventapi::TwitchUser &u) {
                           clearIfEquals(this->badgeMap_, u.id, badgeID);
                       },
                       [&](const seventv::eventapi::KickUser &u) {
                           clearIfEquals(this->kickBadgeMap_, u.id, badgeID);
                       },
                   },
                   user);
    }
}

QString BadgeRegistry::registerBadge(const QJsonObject &badgeJson)
{
    const auto badgeID = this->idForBadge(badgeJson);

    const std::unique_lock lock(this->mutex_);

    if (this->knownBadges_.contains(badgeID))
    {
        return badgeID;
    }

    auto emote = this->createBadge(badgeID, badgeJson);
    if (!emote)
    {
        return badgeID;
    }

    this->knownBadges_[badgeID] = std::move(emote);
    return badgeID;
}

}  // namespace chatterino
