#include "artcolour.h"
#include "enginewords.h"
#include "input/ControllerInput.h"
#include "gameshelves.h"
#include "library/GameRoles.h"
#include "library/SteamArtwork.h"
#include "library/UnifiedGameModel.h"
#include "sources/steam/SteamLicences.h"
#include "logoart.h"
#include "steamwatch.h"
#include "storetext.h"

#include <QDirIterator>
#include <QPainter>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <SDL3/SDL.h>

class GamesTests final : public QObject {
    Q_OBJECT

private:
    static QStandardItem *game(const QString &title, const QString &id, bool installed, qint64 played, bool favourite)
    {
        auto *item = new QStandardItem(title);
        item->setData(title, GameRoles::Title);
        item->setData(id, GameRoles::AppId);
        item->setData(QStringLiteral("Steam"), GameRoles::Source);
        item->setData(QString(), GameRoles::Runner);
        item->setData(installed, GameRoles::Installed);
        item->setData(played, GameRoles::LastPlayed);
        item->setData(favourite, GameRoles::Favorite);
        return item;
    }

    static QByteArray number(quint32 value)
    {
        QByteArray bytes(4, 0);
        qToLittleEndian(value, bytes.data());
        return bytes;
    }

    static QByteArray text(const char *value)
    {
        return QByteArray(value) + '\0';
    }

    // An appinfo file as the Steam client writes it, with one game and one tool.
    static QByteArray appInfo()
    {
        const QList<QByteArray> words{"appinfo", "common", "name", "type", "library_assets_full",
                                      "library_hero", "image", "image2x", "english"};
        const auto word = [](char type, quint32 at) { return QByteArray(1, type) + number(at); };
        const QByteArray end(1, 8);
        const QByteArray game = QByteArray(20, 'x') + word(0, 0) + word(0, 1) + word(1, 2) + text("Night Harbour")
            + word(1, 3) + text("Game") + word(0, 4) + word(0, 5) + word(0, 6) + word(1, 8) + text("a/hero.jpg") + end
            + word(0, 7) + word(1, 8) + text("a/hero_2x.jpg") + end + end + end + end + end + end;
        const QByteArray tool = QByteArray(20, 'x') + word(0, 0) + word(0, 1) + word(1, 2) + text("Runtime")
            + word(1, 3) + text("Tool") + end + end + end;
        const auto entry = [](quint32 app, qsizetype offset, qsizetype size) {
            return (number(app) + number(quint32(offset)) + number(quint32(size))).leftJustified(80, '\0');
        };
        const QByteArray entries = entry(700, 0, game.size()) + entry(701, game.size(), tool.size());
        const QByteArray list = words.join('\0') + '\0';
        const QByteArray header = number(0x0756442a) + number(1) + number(0) + number(256) + number(2)
            + number(quint32(entries.size())) + number(quint32(words.size())) + number(quint32(list.size()))
            + number(quint32(game.size() + tool.size()));
        return header.leftJustified(44, '\0') + entries + list + game + tool;
    }

    static QStringList titles(const QVariantList &rows, const QString &key)
    {
        for (const QVariant &row : rows) {
            if (row.toMap().value(QStringLiteral("key")).toString() != key) {
                continue;
            }
            QStringList found;
            const QVariantList games = row.toMap().value(QStringLiteral("games")).toList();
            for (const QVariant &entry : games) {
                found.append(entry.toMap().value(QStringLiteral("title")).toString());
            }
            return found;
        }
        return {};
    }

private Q_SLOTS:
    void theStrongestColourWins()
    {
        QImage picture(320, 180, QImage::Format_RGB32);
        picture.fill(QColor(0x20, 0x20, 0x24));
        QPainter painter(&picture);
        painter.fillRect(0, 0, 200, 90, QColor(0xd0, 0x30, 0x28));
        painter.fillRect(280, 0, 20, 20, QColor(0x20, 0x60, 0xe0));
        painter.end();
        const QColor picked = ArtColour::pick(picture);
        QVERIFY2(picked.hslHue() < 20 || picked.hslHue() > 340, qPrintable(picked.name()));
        // Light enough to read as small text on a dark picture.
        QVERIFY(picked.lightnessF() >= 0.6F);
    }

    void aPictureWithNoColourUsesTheStandIn()
    {
        QImage grey(64, 64, QImage::Format_RGB32);
        grey.fill(QColor(0x80, 0x80, 0x80));
        QCOMPARE(ArtColour::pick(grey), ArtColour::standIn());
        QCOMPARE(ArtColour::pick(QImage()), ArtColour::standIn());
    }

    void theStoresReplyIsReadAsPlainText()
    {
        const QByteArray reply = R"({"10":{"success":true,"data":{"short_description":"Dive &amp; <b>dig</b>.",)"
                                 R"("genres":[{"description":"Action"},{"description":"Indie"}]}}})";
        const QVariantMap text = StoreText::parse(reply, QStringLiteral("10"));
        QCOMPARE(text.value(QStringLiteral("text")).toString(), QStringLiteral("Dive & dig."));
        QCOMPARE(text.value(QStringLiteral("genres")).toStringList(), (QStringList{QStringLiteral("Action"), QStringLiteral("Indie")}));
        QVERIFY(StoreText::parse("not json", QStringLiteral("10")).value(QStringLiteral("text")).toString().isEmpty());
        QVERIFY(StoreText::parse(reply, QStringLiteral("11")).value(QStringLiteral("text")).toString().isEmpty());
    }

    void theTaglineIsTheFirstSentence()
    {
        QCOMPARE(GameShelves::firstSentence(QStringLiteral("Mr. Fox finds a lantern in the snow. Then he runs.")),
                 QStringLiteral("Mr. Fox finds a lantern in the snow."));
        QCOMPARE(GameShelves::firstSentence(QStringLiteral("Short one")), QStringLiteral("Short one"));
        QCOMPARE(GameShelves::firstSentence(QStringLiteral("A storm is coming. ") + QStringLiteral("word ").repeated(80)),
                 QStringLiteral("A storm is coming."));
        QCOMPARE(GameShelves::firstSentence(QStringLiteral("long ").repeated(20) + QStringLiteral("road, ") + QStringLiteral("word ").repeated(30)),
                 QStringLiteral("long ").repeated(20) + QStringLiteral("road") + QChar(0x2026));
        const QString cut = GameShelves::firstSentence(QStringLiteral("word ").repeated(80));
        QVERIFY(cut.size() <= 151);
        QVERIFY(cut.endsWith(QChar(0x2026)));
    }

    void protonIsNamedFromItsPrefix()
    {
        QTemporaryDir library;
        const QDir apps(library.filePath(QStringLiteral("steamapps")));
        QVERIFY(apps.mkpath(QStringLiteral("common/Game")));
        QVERIFY(apps.mkpath(QStringLiteral("compatdata/10")));
        const QString install = apps.filePath(QStringLiteral("common/Game"));
        QCOMPARE(GameShelves::protonVersion(install, QStringLiteral("10")), QString());
        const auto write = [&apps](const QByteArray &text) {
            QFile file(apps.filePath(QStringLiteral("compatdata/10/version")));
            return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
        };
        QVERIFY(write("10.0-203\n"));
        QCOMPARE(GameShelves::protonVersion(install, QStringLiteral("10")), QStringLiteral("Proton 10.0"));
        QVERIFY(write("GE-Proton10-4\n"));
        QCOMPARE(GameShelves::protonVersion(install, QStringLiteral("10")), QStringLiteral("GE-Proton10-4"));
    }

    void theLicenceFileNamesTheAccountsPackages()
    {
        // Two licences, for packages 5 and 300, and the checksum.
        const QByteArray plain = QByteArray::fromHex("0801" "12020805" "120308ac02" "00000000");
        const QByteArray kept = SteamLicences::scramble(plain, 1234567);
        QCOMPARE(SteamLicences::packages(kept, 1234567), (QSet<quint32>{5, 300}));
        QVERIFY(SteamLicences::packages(kept.first(6), 1234567).isEmpty());
    }

    void packagesNameTheirApps()
    {
        const auto package = [](quint32 id, quint32 app) {
            return number(id) + QByteArray(20, 'x') + number(1) + QByteArray(8, 0) + '\0' + text("5") + '\0'
                + text("appids") + '\2' + text("0") + number(app) + QByteArray(3, 8);
        };
        const QByteArray file = number(0x06565528) + number(1) + package(5, 700) + package(6, 900) + number(0xffffffff);
        QCOMPARE(SteamLicences::apps(file, {5}), QSet<quint32>{700});
        QVERIFY(SteamLicences::apps(file.first(40), {5}).isEmpty());
        QVERIFY(SteamLicences::apps("not steam's", {5}).isEmpty());
    }

    void appsAreDescribed()
    {
        const auto found = SteamLicences::describe(appInfo(), {700, 701, 702});
        QCOMPARE(found.size(), 2);
        QCOMPARE(found.value(700).title, QStringLiteral("Night Harbour"));
        QCOMPARE(found.value(700).type, QStringLiteral("game"));
        QCOMPARE(found.value(700).art.hero, QStringLiteral("a/hero_2x.jpg"));
        QCOMPARE(found.value(701).type, QStringLiteral("tool"));
    }

    void aDamagedAppFileIsSurvived()
    {
        const QByteArray whole = appInfo();
        for (qsizetype size = 0; size < whole.size(); ++size) {
            (void)SteamLicences::describe(whole.first(size), {700, 701});
        }
        for (qsizetype at = 0; at < whole.size(); ++at) {
            QByteArray wrong = whole;
            wrong[at] = char(0xff);
            (void)SteamLicences::describe(wrong, {700, 701});
        }
    }

    void cardsComeFromTheStoresReply()
    {
        const QByteArray reply = R"({"response":{"store_items":[
            {"appid":700,"assets":{"asset_url_format":"steam/apps/700/${FILENAME}?t=1","main_capsule":"b/c.jpg","main_capsule_2x":"b/c_2x.jpg"}},
            {"appid":701,"assets":{"asset_url_format":"steam/apps/701/${FILENAME}","main_capsule":"../c.jpg"}},
            {"appid":703,"screenshots":{"all_ages_screenshots":[{"filename":"steam/apps/703/a.jpg?t=2"}],"mature_content_screenshots":[{"filename":"b.jpg"}]}},
            {"appid":704,"content_descriptorids":[2,5],"screenshots":{"mature_content_screenshots":[{"filename":"c.jpg"}]}},
            {"appid":705,"content_descriptorids":[1,5],"screenshots":{"mature_content_screenshots":[{"filename":"d.jpg"}]}},
            {"appid":706,"screenshots":{"mature_content_screenshots":[{"filename":"e.jpg"}]}},
            {"id":702,"success":15}]}})";
        const auto cards = SteamArtwork::parseCards(reply);
        QCOMPARE(cards.size(), 3);
        QCOMPARE(cards.value(QStringLiteral("704")).shots, QStringList{QStringLiteral("c.jpg")});
        QCOMPARE(cards.value(QStringLiteral("703")).shots, QStringList{QStringLiteral("steam/apps/703/a.jpg?t=2")});
        QCOMPARE(cards.value(QStringLiteral("700")).banner.toString(),
                 QStringLiteral("https://shared.steamstatic.com/store_item_assets/steam/apps/700/b/c_2x.jpg?t=1"));
    }

    void aSceneIsUnlikeTheArtwork()
    {
        const auto scene = [](const QColor &sky, const QColor &ground) {
            QImage picture(600, 338, QImage::Format_RGB32);
            picture.fill(sky);
            QPainter painter(&picture);
            painter.fillRect(0, 200, 600, 138, ground);
            painter.end();
            return picture;
        };
        const QImage artwork = scene(QColor(200, 60, 40), QColor(40, 30, 30));
        const QImage meadow = scene(QColor(120, 170, 220), QColor(60, 120, 50));
        const QImage night = scene(QColor(6, 6, 12), QColor(3, 3, 5));
        QVERIFY(SteamArtwork::shotScore(artwork, artwork, 1) < 0);
        QVERIFY(SteamArtwork::shotScore(meadow, artwork, 1) > SteamArtwork::shotScore(night, artwork, 1));
        QVERIFY(SteamArtwork::shotScore(meadow, artwork, 1) > SteamArtwork::shotScore(meadow, artwork, 0));
        QImage film = meadow;
        QPainter painter(&film);
        painter.fillRect(0, 0, 600, 45, Qt::black);
        painter.fillRect(0, 293, 600, 45, Qt::black);
        painter.end();
        QVERIFY(SteamArtwork::shotScore(film, artwork, 1) < 0);
    }

    void aBlackLogoGetsALightCopy()
    {
        QImage logo(200, 100, QImage::Format_ARGB32);
        logo.fill(Qt::transparent);
        QPainter painter(&logo);
        painter.fillRect(0, 0, 200, 60, QColor(0x08, 0x05, 0x02));
        painter.fillRect(0, 60, 200, 30, QColor(0xc8, 0xa0, 0x40));
        painter.end();
        QVERIFY(LogoArt::isDark(logo));
        const QImage light = LogoArt::lightCopy(logo);
        QVERIFY(!LogoArt::isDark(light));
        QVERIFY(light.pixelColor(10, 10).lightness() > 240);
        QCOMPARE(light.pixelColor(10, 70), logo.pixelColor(10, 70));
        QCOMPARE(light.pixelColor(10, 95).alpha(), 0);
    }

    void rowsFollowTheLibrary()
    {
        QStandardItemModel steam;
        steam.appendRow(game(QStringLiteral("Older"), QStringLiteral("1"), true, 100, false));
        steam.appendRow(game(QStringLiteral("Newer"), QStringLiteral("2"), true, 200, false));
        steam.appendRow(game(QStringLiteral("Gone"), QStringLiteral("3"), false, 300, true));
        steam.appendRow(game(QStringLiteral("Unplayed"), QStringLiteral("4"), true, 0, false));
        UnifiedGameModel games;
        games.addSourceModel(&steam);
        StoreText store{QString()};
        GameShelves shelves(&games, QString(), &store);
        QTRY_COMPARE(shelves.gameCount(), 4);
        // A game that is no longer installed cannot be jumped back into.
        QCOMPARE(titles(shelves.rows(), QStringLiteral("recent")), (QStringList{QStringLiteral("Newer"), QStringLiteral("Older")}));
        QCOMPARE(titles(shelves.rows(), QStringLiteral("favourites")), QStringList{QStringLiteral("Gone")});
        QCOMPARE(titles(shelves.rows(), QStringLiteral("source:Steam")).size(), 4);

        QSignalSpy changed(&shelves, &GameShelves::rowsChanged);
        steam.item(1)->setData(50, GameRoles::LastPlayed);
        QTRY_VERIFY(!changed.isEmpty());
        QCOMPARE(titles(shelves.rows(), QStringLiteral("recent")).constFirst(), QStringLiteral("Older"));
    }

    void steamsProcessesSayWhatRuns()
    {
        QTemporaryDir processes;
        const auto process = [&processes](const QString &id, const QByteArrayList &arguments) {
            QVERIFY(QDir(processes.path()).mkpath(id));
            QFile file(processes.filePath(id + QStringLiteral("/cmdline")));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(arguments.join('\0') + '\0');
        };
        process(QStringLiteral("10"), {"/s/reaper", "SteamLaunch", "AppId=700", "--", "/g/run", "Install=1"});
        process(QStringLiteral("11"), {"/s/steam-launch-wrapper", "--", "/s/reaper", "SteamLaunch", "AppId=701", "Install=1", "--", "setup"});
        process(QStringLiteral("12"), {"grep", "SteamLaunch", "AppId=702"});
        process(QStringLiteral("13"), {"/s/reaper", "SteamLaunch", "AppId=x", "--", "run"});
        process(QStringLiteral("14"), {"/s/reaper"});
        const SteamWatch::Games games = SteamWatch::read(processes.path());
        QCOMPARE(games.running, QSet<QString>{QStringLiteral("700")});
        QCOMPARE(games.preparing, QSet<QString>{QStringLiteral("701")});
    }

    void aHiddenGameLeavesTheRowsButCanBeBroughtBack()
    {
        QStandardItemModel steam;
        steam.appendRow(game(QStringLiteral("Shown"), QStringLiteral("1"), true, 100, false));
        steam.appendRow(game(QStringLiteral("Tucked away"), QStringLiteral("2"), true, 200, true));
        steam.item(1)->setData(true, GameRoles::Hidden);
        UnifiedGameModel games;
        games.addSourceModel(&steam);
        StoreText store{QString()};
        GameShelves shelves(&games, QString(), &store);
        QTRY_COMPARE(shelves.gameCount(), 1);
        QCOMPARE(shelves.hiddenCount(), 1);
        QCOMPARE(titles(shelves.rows(), QStringLiteral("source:Steam")), QStringList{QStringLiteral("Shown")});
        const QVariantMap hidden = shelves.game(GameShelves::keyFor(QStringLiteral("Steam"), QString(), QStringLiteral("2")));
        QCOMPARE(hidden.value(QStringLiteral("title")).toString(), QStringLiteral("Tucked away"));
        QVERIFY(hidden.value(QStringLiteral("hidden")).toBool());
        steam.item(1)->setData(false, GameRoles::Hidden);
        QTRY_COMPARE(shelves.hiddenCount(), 0);
        QCOMPARE(shelves.gameCount(), 2);
    }

    // Through SDL itself, with a controller that exists only in this process.
    void everyControllerButtonAsksForSomething()
    {
        ControllerInput input;
        QSignalSpy connected(&input, &ControllerInput::controllerChanged);
        QSignalSpy menu(&input, &ControllerInput::startRequested);
        QSignalSpy fullScreen(&input, &ControllerInput::selectRequested);
        QSignalSpy play(&input, &ControllerInput::acceptRequested);
        input.start();
        SDL_VirtualJoystickDesc pad;
        SDL_INIT_INTERFACE(&pad);
        pad.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        pad.naxes = SDL_GAMEPAD_AXIS_COUNT;
        pad.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        QTRY_VERIFY(SDL_WasInit(SDL_INIT_GAMEPAD));
        const SDL_JoystickID id = SDL_AttachVirtualJoystick(&pad);
        QVERIFY2(id != 0, SDL_GetError());
        QTRY_VERIFY(input.connected());
        QCOMPARE(input.startGlyph(), QStringLiteral("Start"));
        SDL_Joystick *stick = SDL_OpenJoystick(id);
        QVERIFY(stick);
        for (const int button : {SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_SOUTH}) {
            QVERIFY(SDL_SetJoystickVirtualButton(stick, button, true));
            QTest::qWait(60);
            QVERIFY(SDL_SetJoystickVirtualButton(stick, button, false));
            QTest::qWait(60);
        }
        QCOMPARE(menu.count(), 1);
        QCOMPARE(fullScreen.count(), 1);
        QCOMPARE(play.count(), 1);
        SDL_CloseJoystick(stick);
        SDL_DetachVirtualJoystick(id);
        QTRY_VERIFY(!input.connected());
    }

    void theEngineStillSaysWhatIsTranslated()
    {
        QByteArray source;
        QDirIterator files(QStringLiteral(GAMES_SOURCE_DIR "/engine/src"), {QStringLiteral("*.cpp")}, QDir::Files,
                           QDirIterator::Subdirectories);
        while (files.hasNext()) {
            QFile file(files.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            source += file.readAll();
        }
        source.replace(QByteArray("\r"), QByteArray());
        const QString joined = QString::fromUtf8(source).replace(QRegularExpression(QStringLiteral("\"\\s*\"")), QString());
        for (const char *words : engineWords) {
            QVERIFY2(joined.contains(QLatin1Char('"') + QString::fromUtf8(words) + QLatin1Char('"')), words);
        }
    }

    // Titles and descriptions come from shops and files, so none may be read as markup.
    void allTextIsPlain()
    {
        QDirIterator files(QStringLiteral(GAMES_SOURCE_DIR "/app/qml"), {QStringLiteral("*.qml")});
        const QRegularExpression raw(QStringLiteral("^\\s*Text \\{"), QRegularExpression::MultilineOption);
        int looked = 0;
        while (files.hasNext()) {
            QFile file(files.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QString source = QString::fromUtf8(file.readAll());
            QVERIFY2(!source.contains(raw) || source.contains(QLatin1String("textFormat: Text.PlainText")),
                     qPrintable(file.fileName()));
            ++looked;
        }
        QVERIFY(looked > 15);
    }
};

QTEST_MAIN(GamesTests)
#include "games_test.moc"
