#include "widgets/settingspages/TechnorinoPage.hpp"

#include "Application.hpp"
#include "common/Literals.hpp"
#include "messages/Emote.hpp"
#include "providers/seventv/SeventvLocalCosmetics.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "singletons/CrashHandler.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/NativeMessaging.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "providers/seventv/SeventvBadges.hpp"
#include "providers/seventv/SeventvPaints.hpp"
#include "util/Helpers.hpp"
#include "widgets/BaseWindow.hpp"
#include "widgets/settingspages/GeneralPageView.hpp"
#include "widgets/settingspages/SettingWidget.hpp"

#include <magic_enum/magic_enum.hpp>
#include <QDesktopServices>
#include <QCompleter>
#include <QComboBox>
#include <QColor>
#include <QFile>
#include <QFileDialog>
#include <QFontDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSizeF>
#include <QTimer>
#include <QVBoxLayout>

namespace {

using namespace chatterino;
using namespace literals;

#ifdef Q_OS_WIN
const QString META_KEY = u"Windows"_s;
#else
const QString META_KEY = u"Meta"_s;
#endif

void addKeyboardModifierSetting(GeneralPageView &layout, const QString &title,
                                EnumSetting<Qt::KeyboardModifier> &setting)
{
    layout.addDropdown<std::underlying_type<Qt::KeyboardModifier>::type>(
        title, {"None", "Shift", "Control", "Alt", META_KEY}, setting,
        [](int index) {
            switch (index)
            {
                case Qt::ShiftModifier:
                    return 1;
                case Qt::ControlModifier:
                    return 2;
                case Qt::AltModifier:
                    return 3;
                case Qt::MetaModifier:
                    return 4;
                default:
                    return 0;
            }
        },
        [](DropdownArgs args) {
            switch (args.index)
            {
                case 1:
                    return Qt::ShiftModifier;
                case 2:
                    return Qt::ControlModifier;
                case 3:
                    return Qt::AltModifier;
                case 4:
                    return Qt::MetaModifier;
                default:
                    return Qt::NoModifier;
            }
        },
        false);
}
}  // namespace

namespace chatterino {

TechnorinoPage::TechnorinoPage()
{
    auto *y = new QVBoxLayout;
    auto *x = new QHBoxLayout;
    auto *view = GeneralPageView::withNavigation(this);
    this->view_ = view;
    x->addWidget(view);
    auto *z = new QFrame;
    z->setLayout(x);
    y->addWidget(z);
    this->setLayout(y);

    this->initLayout(*view);

    this->initExtra();
}

bool TechnorinoPage::filterElements(const QString &query)
{
    if (this->view_)
    {
        return this->view_->filterElements(query) || query.isEmpty();
    }
    else
    {
        return false;
    }
}

void TechnorinoPage::initLayout(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("Chat");
    // SettingWidget::checkbox("", s.hideModerated)->setTooltip("")->addTo(layout);
    SettingWidget::checkbox(
        "Show placeholder in text input box (requires restart)",
        s.showTextInputPlaceholder)
        ->setTooltip("Show placeholder in text input box (requires restart)")
        ->addTo(layout);
    SettingWidget::checkbox("Convert #text to channel links", s.channelLinks)
        ->setTooltip("Convert #text to channel links")
        ->addTo(layout);

    layout.addTitle("Miscellaneous");
    SettingWidget::checkbox("Fake messages as webchat", s.fakeWebChat)
        ->setTooltip("Fake messages as webchat")
        ->addTo(layout);
    SettingWidget::checkbox("Use bot limits for messages",
                            s.useBotLimitsMessage)
        ->setTooltip("Use bot limits for messages")
        ->addTo(layout);
    SettingWidget::checkbox("Use bot limits for JOINs", s.useBotLimitsJoin)
        ->setTooltip("Use bot limits for JOINs")
        ->addTo(layout);
    SettingWidget::checkbox(
        "Enable. Required for abnormal nonce and webchat detection to work!",
        s.nonceFuckeryEnabled)
        ->setTooltip("Enable. Required for abnormal nonce and webchat "
                     "detection to work!")
        ->addTo(layout);
    SettingWidget::checkbox("Abnormal nonce detection",
                            s.abnormalNonceDetection)
        ->setTooltip("Abnormal nonce detection")
        ->addTo(layout);
    SettingWidget::checkbox("\"7TV User\" usercard button", s.stvUsercardButton)
        ->setTooltip("Add \"7TV User\" button to usercard directly")
        ->addTo(layout);

    layout.addTitle("Local 7TV cosmetics");
    layout.addDescription(
        "Choose a paint and badge to display for a username on this device. "
        "Other 7TV cosmetics remain visible when no local choice is set. "
        "Badge changes apply to newly received messages.");
    auto *cosmeticControls = new QWidget(this);
    auto *cosmeticLayout = new QVBoxLayout(cosmeticControls);
    cosmeticLayout->setContentsMargins(0, 0, 0, 0);
    auto *targetUser = new QLineEdit(cosmeticControls);
    targetUser->setPlaceholderText("Twitch username");
    auto makeCosmeticCombo = [cosmeticControls](const QString &placeholder) {
        auto *combo = new QComboBox(cosmeticControls);
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->setPlaceholderText(placeholder);
        combo->addItem("None", QString{});
        auto *completer = combo->completer();
        completer->setFilterMode(Qt::MatchContains);
        completer->setCaseSensitivity(Qt::CaseInsensitive);
        return combo;
    };
    auto *paintCombo = makeCosmeticCombo("Search paints");
    auto *badgeCombo = makeCosmeticCombo("Search badges");
    const auto populateCombo = [](QComboBox *combo, const QJsonArray &items) {
        const auto selectedID = combo->currentData().toString();
        combo->clear();
        combo->addItem("None", QString{});
        for (const auto &value : items)
        {
            const auto cosmetic = value.toObject();
            combo->addItem(cosmetic["name"].toString(),
                           cosmetic["id"].toString());
        }
        const auto selectedIndex = combo->findData(selectedID);
        combo->setCurrentIndex(selectedIndex >= 0 ? selectedIndex : 0);
    };
    populateCombo(paintCombo, getSeventvLocalPaintCatalog());
    populateCombo(badgeCombo, getSeventvLocalBadgeCatalog());

    auto *paintPreview = new QLabel("Paint preview", cosmeticControls);
    paintPreview->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    paintPreview->setFixedSize(220, 36);
    cosmeticLayout->addWidget(paintPreview);
    auto renderPaintPreview = [paintCombo, paintPreview] {
        const auto paint =
            getApp()->getSeventvPaints()->getKnownPaint(
                paintCombo->currentData().toString());
        if (!paint)
        {
            paintPreview->clear();
            paintPreview->setText("Select a paint to preview");
            return;
        }
        paintPreview->clear();
        paintPreview->setPixmap(paint->getPixmap(
            "PreviewUser", paintPreview->font(), QColor("#d8d8d8"),
            QSizeF(220, 36), 1, 1));
    };
    auto *paintPreviewTimer = new QTimer(this);
    paintPreviewTimer->setInterval(1000);
    QObject::connect(paintPreviewTimer, &QTimer::timeout, this,
                     [this, renderPaintPreview, paintPreviewTimer] {
                         renderPaintPreview();
                         if (++this->paintPreviewAttempts_ >= 10)
                         {
                             paintPreviewTimer->stop();
                         }
                     });
    QObject::connect(paintCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     this, [this, paintCombo, renderPaintPreview,
                            paintPreviewTimer] {
                         renderPaintPreview();
                         if (paintCombo->currentData().toString().isEmpty())
                         {
                             paintPreviewTimer->stop();
                         }
                         else
                         {
                             this->paintPreviewAttempts_ = 0;
                             paintPreviewTimer->start();
                         }
                     });

    auto *badgePreviewLayout = new QHBoxLayout;
    auto *badgeImagePreview = new QLabel(cosmeticControls);
    badgeImagePreview->setFixedSize(32, 32);
    auto *badgeNamePreview = new QLabel("Select a badge to preview",
                                        cosmeticControls);
    badgePreviewLayout->addWidget(badgeImagePreview);
    badgePreviewLayout->addWidget(badgeNamePreview);
    badgePreviewLayout->addStretch();
    cosmeticLayout->addLayout(badgePreviewLayout);
    auto *badgePreviewTimer = new QTimer(this);
    badgePreviewTimer->setInterval(200);
    QObject::connect(badgePreviewTimer, &QTimer::timeout, this,
                     [this, badgeCombo, badgeImagePreview, badgeNamePreview,
                      badgePreviewTimer] {
                         const auto badge = getApp()->getSeventvBadges()
                                                ->getKnownBadge(
                                                    badgeCombo->currentData()
                                                        .toString());
                         if (!badge)
                         {
                             badgeImagePreview->clear();
                             badgeNamePreview->setText(
                                 "Select a badge to preview");
                             badgePreviewTimer->stop();
                             return;
                         }
                         const auto pixmap =
                             (*badge)->images.getImage1()->pixmapOrLoad();
                         badgeNamePreview->setText(badgeCombo->currentText());
                         if (pixmap)
                         {
                             badgeImagePreview->setPixmap(
                                 pixmap->scaled(28, 28, Qt::KeepAspectRatio,
                                                Qt::SmoothTransformation));
                             badgePreviewTimer->stop();
                         }
                         else if (++this->badgePreviewAttempts_ >= 20)
                         {
                             badgeNamePreview->setText("Preview unavailable");
                             badgePreviewTimer->stop();
                         }
                     });
    QObject::connect(badgeCombo,
                     QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                     [this, badgeCombo, badgeImagePreview, badgeNamePreview,
                      badgePreviewTimer] {
                         badgeImagePreview->clear();
                         if (badgeCombo->currentData().toString().isEmpty())
                         {
                             badgeNamePreview->setText(
                                 "Select a badge to preview");
                             badgePreviewTimer->stop();
                             return;
                         }
                         badgeNamePreview->setText(badgeCombo->currentText());
                         this->badgePreviewAttempts_ = 0;
                         badgePreviewTimer->start();
                     });
    renderPaintPreview();
    if (!badgeCombo->currentData().toString().isEmpty())
    {
        badgePreviewTimer->start();
    }

    this->localCatalogRevision_ = getSeventvLocalCatalogRevision();
    auto *catalogWatcher = new QTimer(this);
    catalogWatcher->setInterval(30000);
    QObject::connect(catalogWatcher, &QTimer::timeout, this,
                     [this, paintCombo, badgeCombo, populateCombo] {
                         const auto revision = getSeventvLocalCatalogRevision();
                         if (revision == this->localCatalogRevision_)
                         {
                             return;
                         }
                         this->localCatalogRevision_ = revision;
                         populateCombo(paintCombo,
                                       getSeventvLocalPaintCatalog());
                         populateCombo(badgeCombo,
                                       getSeventvLocalBadgeCatalog());
                     });
    catalogWatcher->start();

    cosmeticLayout->addWidget(targetUser);
    cosmeticLayout->addWidget(paintCombo);
    cosmeticLayout->addWidget(badgeCombo);
    auto *applyButton = new QPushButton("Apply local cosmetics", cosmeticControls);
    cosmeticLayout->addWidget(applyButton);
    auto *removeButton =
        new QPushButton("Remove local cosmetics for username", cosmeticControls);
    cosmeticLayout->addWidget(removeButton);
    auto *refreshButton =
        new QPushButton("Refresh 7TV cosmetics", cosmeticControls);
    cosmeticLayout->addWidget(refreshButton);
    auto *refreshStatus = new QLabel(cosmeticControls);
    cosmeticLayout->addWidget(refreshStatus);
    layout.addWidget(cosmeticControls,
                     {"local 7TV cosmetics", "paint", "badge", "username"});
    QObject::connect(targetUser, &QLineEdit::textChanged, this,
                     [targetUser, paintCombo, badgeCombo](const QString &text) {
                         const auto wanted = text.trimmed();
                         const auto rows = QJsonDocument::fromJson(
                                               getSettings()
                                                   ->localSevenTVCosmetics.getValue()
                                                   .toUtf8())
                                               .array();
                         for (const auto &value : rows)
                         {
                             const auto row = value.toObject();
                             if (row["user"].toString().compare(
                                     wanted, Qt::CaseInsensitive) == 0)
                             {
                                 paintCombo->setCurrentIndex(
                                     paintCombo->findData(row["paint"].toString()));
                                 badgeCombo->setCurrentIndex(
                                     badgeCombo->findData(row["badge"].toString()));
                                 return;
                             }
                         }
                         paintCombo->setCurrentIndex(0);
                         badgeCombo->setCurrentIndex(0);
                     });
    QObject::connect(applyButton, &QPushButton::clicked, this,
                     [targetUser, paintCombo, badgeCombo] {
                         const auto user = targetUser->text().trimmed().toLower();
                         if (user.isEmpty())
                         {
                             return;
                         }
                         const auto findSelection = [](QComboBox *combo) {
                             if (combo->currentIndex() >= 0)
                             {
                                 return combo->currentData().toString();
                             }
                             const auto index = combo->findText(
                                 combo->currentText(), Qt::MatchFixedString);
                             return index >= 0 ? combo->itemData(index).toString()
                                               : QString{};
                         };
                         const auto paintID = findSelection(paintCombo);
                         const auto badgeID = findSelection(badgeCombo);
                         auto rows = QJsonDocument::fromJson(
                                         getSettings()
                                             ->localSevenTVCosmetics.getValue()
                                             .toUtf8())
                                         .array();
                         QJsonArray updated;
                         for (const auto &value : rows)
                         {
                             if (value.toObject()["user"].toString().compare(
                                     user, Qt::CaseInsensitive) != 0)
                             {
                                 updated.append(value);
                             }
                         }
                         updated.append(QJsonObject{{"user", user},
                                                    {"paint", paintID},
                                                    {"badge", badgeID}});
                         getSettings()->localSevenTVCosmetics =
                             QString::fromUtf8(QJsonDocument(updated).toJson(
                                 QJsonDocument::Compact));
                         getApp()->getSeventvPaints()->assignLocalPaint(user,
                                                                        paintID);
                         getApp()->getSeventvBadges()
                             ->assignLocalBadgeToUsername(user, badgeID);
                     });
    QObject::connect(removeButton, &QPushButton::clicked, this,
                     [targetUser, paintCombo, badgeCombo] {
                         const auto user = targetUser->text().trimmed().toLower();
                         if (user.isEmpty())
                         {
                             return;
                         }
                         auto rows = QJsonDocument::fromJson(
                                         getSettings()
                                             ->localSevenTVCosmetics.getValue()
                                             .toUtf8())
                                         .array();
                         QJsonArray updated;
                         for (const auto &value : rows)
                         {
                             if (value.toObject()["user"].toString().compare(
                                     user, Qt::CaseInsensitive) != 0)
                             {
                                 updated.append(value);
                             }
                         }
                         getSettings()->localSevenTVCosmetics =
                             QString::fromUtf8(QJsonDocument(updated).toJson(
                                 QJsonDocument::Compact));
                         getApp()->getSeventvPaints()->assignLocalPaint(user, {});
                         getApp()->getSeventvBadges()
                             ->assignLocalBadgeToUsername(user, {});
                         paintCombo->setCurrentIndex(0);
                         badgeCombo->setCurrentIndex(0);
                     });
    QObject::connect(refreshButton, &QPushButton::clicked, this,
                     [this, refreshButton, refreshStatus, paintCombo,
                      badgeCombo, populateCombo] {
                         refreshButton->setEnabled(false);
                         refreshStatus->setText("Refreshing from 7TV…");
                         QPointer<TechnorinoPage> page(this);
                         refreshSeventvCosmetics(
                             [page, refreshButton, refreshStatus, paintCombo,
                              badgeCombo, populateCombo](bool success) {
                                 if (!page)
                                 {
                                     return;
                                 }
                                 QMetaObject::invokeMethod(
                                     page.data(),
                                     [page, refreshButton, refreshStatus,
                                      paintCombo, badgeCombo, populateCombo,
                                      success] {
                                         if (!page)
                                         {
                                             return;
                                         }
                                         refreshButton->setEnabled(true);
                                         refreshStatus->setText(
                                             success
                                                 ? "Cosmetics refreshed from 7TV."
                                                 : "Refresh failed; keeping the current catalog.");
                                         populateCombo(
                                             paintCombo,
                                             getSeventvLocalPaintCatalog());
                                         populateCombo(
                                             badgeCombo,
                                             getSeventvLocalBadgeCatalog());
                                     },
                                     Qt::QueuedConnection);
                             });
                     });

    layout.addTitle("Client detection");
    SettingWidget::checkbox("Client detection highlights. ",
                            s.normalNonceDetection)
        ->setTooltip("Highlights messages sent from specified clients "
                     "using the specified color below.")
        ->addTo(layout);
    SettingWidget::colorButton("Webchat color", getSettings()->webchatColor)
        ->addTo(layout);
    SettingWidget::colorButton("Android color", getSettings()->androidColor)
        ->addTo(layout);
    SettingWidget::colorButton("iOS color", getSettings()->iosColor)
        ->addTo(layout);

    SettingWidget::checkbox("Watching tab live sound", s.watchingTabLiveSound)
        ->setTooltip("Watching tab live sound")
        ->addTo(layout);
    SettingWidget::checkbox("Auto detach watching tab (~10s timeout)",
                            s.autoDetachLiveTab)
        ->setTooltip("Auto detach watching tab (~10s timeout)")
        ->addTo(layout);
    SettingWidget::checkbox("Markdown parsing (Experimental)",
                            s.markdownParsing)
        ->setTooltip("Markdown parsing (Experimental)")
        ->addTo(layout);
    layout.addStretch();

    // invisible element for width
    auto *inv = new BaseWidget(this);
    //    inv->setScaleIndependantWidth(600);
    layout.addWidget(inv);
}

void TechnorinoPage::initExtra()
{
    /// update cache path
    if (this->cachePath_)
    {
        getSettings()->cachePath.connect(
            [cachePath = this->cachePath_](const auto &, auto) mutable {
                QString newPath = getApp()->getPaths().cacheDirectory();

                QString pathShortened = "Current location: <a href=\"file:///" +
                                        newPath + "\">" +
                                        shortenString(newPath, 50) + "</a>";

                cachePath->setText(pathShortened);
                cachePath->setToolTip(newPath);
            });
    }
}

}  // namespace chatterino
