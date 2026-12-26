#include "providers/seventv/SeventvLocalCosmetics.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "providers/seventv/SeventvBadges.hpp"
#include "providers/seventv/SeventvPaints.hpp"
#include "singletons/Settings.hpp"

#include <QColor>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include <cstdint>
#include <mutex>

namespace chatterino {
namespace {

std::mutex catalogMutex;
QJsonObject currentCatalog;
quint64 catalogRevision = 0;

const QString COSMETICS_QUERY = QStringLiteral(R"graphql(
query Cosmetics {
  badges {
    badges {
      id
      name
      description
      images { url frameCount }
    }
  }
  paints {
    paints {
      id
      name
      description
      data {
        layers {
          opacity
          ty {
            __typename
            ... on PaintLayerTypeImage {
              images { url scale frameCount }
            }
            ... on PaintLayerTypeSingleColor { color { hex } }
            ... on PaintLayerTypeLinearGradient {
              angle
              repeating
              stops { at color { hex } }
            }
            ... on PaintLayerTypeRadialGradient {
              shape
              repeating
              stops { at color { hex } }
            }
          }
        }
        shadows { color { hex } offsetX offsetY blur }
      }
    }
  }
}
)graphql");

uint32_t colorValue(const QString &hex)
{
    QColor color;
    if (hex.size() == 9 && hex.startsWith('#'))
    {
        color = QColor(hex.mid(1, 6));
        bool ok = false;
        const auto alpha = hex.mid(7, 2).toUInt(&ok, 16);
        if (ok)
        {
            color.setAlpha(static_cast<int>(alpha));
        }
    }
    else
    {
        color = QColor(hex);
    }
    if (!color.isValid())
    {
        return 0;
    }
    return (uint32_t(color.red()) << 24) | (uint32_t(color.green()) << 16) |
           (uint32_t(color.blue()) << 8) | uint32_t(color.alpha());
}

QJsonObject normalizePaint(const QJsonObject &input)
{
    const auto data = input["data"].toObject();
    const auto layers = data["layers"].toArray();
    if (layers.isEmpty())
    {
        return {};
    }
    const auto type = layers[0].toObject()["ty"].toObject();
    const auto typeName = type["__typename"].toString();
    QJsonObject result{{"id", input["id"]}, {"name", input["name"]}};

    if (typeName == "PaintLayerTypeSingleColor")
    {
        result["function"] = "linear-gradient";
        const auto color =
            int(colorValue(type["color"].toObject()["hex"].toString()));
        result["stops"] = QJsonArray{
            QJsonObject{{"at", 0}, {"color", color}},
            QJsonObject{{"at", 1}, {"color", color}},
        };
    }
    else if (typeName == "PaintLayerTypeLinearGradient" ||
             typeName == "PaintLayerTypeRadialGradient")
    {
        result["function"] = typeName == "PaintLayerTypeLinearGradient"
                                 ? "linear-gradient"
                                 : "radial-gradient";
        result["angle"] = type["angle"];
        result["repeat"] = type["repeating"];
        QJsonArray stops;
        for (const auto &value : type["stops"].toArray())
        {
            auto stop = value.toObject();
            stops.append(QJsonObject{
                {"at", stop["at"]},
                {"color",
                 int(colorValue(stop["color"].toObject()["hex"].toString()))},
            });
        }
        result["stops"] = stops;
    }
    else if (typeName == "PaintLayerTypeImage")
    {
        QString imageUrl;
        for (const auto &value : type["images"].toArray())
        {
            const auto image = value.toObject();
            if (image["scale"].toInt() == 1 &&
                image["url"].toString().contains("static"))
            {
                imageUrl = image["url"].toString();
                break;
            }
        }
        if (imageUrl.isEmpty())
        {
            for (const auto &value : type["images"].toArray())
            {
                if (value.toObject()["scale"].toInt() == 1)
                {
                    imageUrl = value.toObject()["url"].toString();
                    break;
                }
            }
        }
        result["function"] = "url";
        result["image_url"] = imageUrl;
    }
    else
    {
        return {};
    }

    QJsonArray shadows;
    for (const auto &value : data["shadows"].toArray())
    {
        const auto shadow = value.toObject();
        shadows.append(QJsonObject{
            {"x_offset", shadow["offsetX"]},
            {"y_offset", shadow["offsetY"]},
            {"radius", shadow["blur"]},
            {"color",
             int(colorValue(shadow["color"].toObject()["hex"].toString()))},
        });
    }
    result["shadows"] = shadows;
    return result;
}

QJsonObject normalizeBadge(const QJsonObject &input)
{
    const auto id = input["id"].toString();
    const auto images = input["images"].toArray();
    QJsonArray files;
    for (int scale = 1; scale <= 4; ++scale)
    {
        QString url;
        for (const auto &value : images)
        {
            const auto candidate = value.toObject()["url"].toString();
            if (candidate.endsWith(QStringLiteral("/%1x.webp").arg(scale)))
            {
                url = candidate;
                break;
            }
        }
        if (url.isEmpty())
        {
            url = QStringLiteral("https://cdn.7tv.app/badge/%1/%2x.png")
                      .arg(id)
                      .arg(scale);
        }
        files.append(QJsonObject{
            {"format", "WEBP"},
            {"name", url.section('/', -1)},
            {"width", 28 * scale},
            {"height", 28 * scale},
        });
    }
    return {
        {"id", id},
        {"name", input["name"]},
        {"tooltip", input["description"]},
        {"host",
         QJsonObject{
             {"url", QStringLiteral("https://cdn.7tv.app/badge/%1").arg(id)},
             {"files", files}}}};
}

void registerCatalog(const QJsonObject &catalog)
{
    const auto data = catalog["data"].toObject();
    const auto badges = data["badges"].toObject()["badges"].toArray();
    const auto paints = data["paints"].toObject()["paints"].toArray();
    if (badges.isEmpty() || paints.isEmpty())
    {
        return;
    }

    {
        const std::lock_guard lock(catalogMutex);
        currentCatalog = catalog;
        ++catalogRevision;
    }
    for (const auto &value : badges)
    {
        getApp()->getSeventvBadges()->registerBadge(
            normalizeBadge(value.toObject()));
    }
    for (const auto &value : paints)
    {
        const auto paint = normalizePaint(value.toObject());
        if (!paint.isEmpty())
        {
            getApp()->getSeventvPaints()->addPaint(paint);
        }
    }
}

void scheduleNextCosmeticRefresh()
{
    QTimer::singleShot(24 * 60 * 60 * 1000, [] {
        refreshSeventvCosmetics();
        scheduleNextCosmeticRefresh();
    });
}

void applySavedSelections()
{
    const auto parsed = QJsonDocument::fromJson(
        getSettings()->localSevenTVCosmetics.getValue().toUtf8());
    for (const auto &value : parsed.array())
    {
        const auto row = value.toObject();
        const auto name = row["user"].toString().toLower();
        if (name.isEmpty())
        {
            continue;
        }
        getApp()->getSeventvPaints()->assignLocalPaint(name,
                                                       row["paint"].toString());
        getApp()->getSeventvBadges()->assignLocalBadgeToUsername(
            name, row["badge"].toString());
    }
}

}  // namespace

void initializeSeventvLocalCosmetics()
{
    QFile file(QStringLiteral(":/seventv_cosmetics.json"));
    if (file.open(QIODevice::ReadOnly))
    {
        registerCatalog(QJsonDocument::fromJson(file.readAll()).object());
    }
    applySavedSelections();
}

void refreshSeventvCosmetics(std::function<void(bool)> onFinished)
{
    const auto requestBody = QJsonObject{{"query", COSMETICS_QUERY}};
    NetworkRequest("https://7tv.io/v4/gql", NetworkRequestType::Post)
        .json(requestBody)
        .timeout(30000)
        .onSuccess([onFinished](const auto &result) {
            const auto catalog = result.parseJson();
            const auto data = catalog["data"].toObject();
            const bool valid =
                !data["badges"].toObject()["badges"].toArray().isEmpty() &&
                !data["paints"].toObject()["paints"].toArray().isEmpty();
            if (valid)
            {
                registerCatalog(catalog);
                applySavedSelections();
            }
            if (onFinished)
            {
                onFinished(valid);
            }
        })
        .onError([onFinished](const auto &) {
            if (onFinished)
            {
                onFinished(false);
            }
        })
        .execute();
}

QJsonArray getSeventvLocalPaintCatalog()
{
    const std::lock_guard lock(catalogMutex);
    return currentCatalog["data"]
        .toObject()["paints"]
        .toObject()["paints"]
        .toArray();
}

QJsonArray getSeventvLocalBadgeCatalog()
{
    const std::lock_guard lock(catalogMutex);
    return currentCatalog["data"]
        .toObject()["badges"]
        .toObject()["badges"]
        .toArray();
}

quint64 getSeventvLocalCatalogRevision()
{
    const std::lock_guard lock(catalogMutex);
    return catalogRevision;
}

void startSeventvCosmeticRefresh()
{
    refreshSeventvCosmetics();
    scheduleNextCosmeticRefresh();
}

}  // namespace chatterino
