/*
    SPDX-FileCopyrightText: 2013 Marco Martin <mart@kde.org>
    SPDX-FileCopyrightText: 2014 Sebastian Kügler <sebas@kde.org>
    SPDX-FileCopyrightText: 2014 Kai Uwe Broulik <kde@privat.broulik.de>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

import QtQuick
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.wallpapers.image as Wallpaper
import org.kde.plasma.plasmoid

WallpaperItem {
    id: root

    // Wild OS: the window's real scale, made here rather than declared so
    // the wallpaper still loads, at Plasma's size, if the running shell
    // has an older org.wildos.shell in memory after an update.
    readonly property QtObject pixels: {
        try {
            return Qt.createQmlObject("import org.wildos.shell\nPixelRatio {}", root, "pixelratio");
        } catch (error) {
            return null;
        }
    }

    // used by WallpaperInterface for drag and drop
    onOpenUrlRequested: (url) => {
        if (root.pluginName === "org.kde.image") {
            const result = imageWallpaper.addUsersWallpaper(url);
            if (result.length > 0) {
                // Can be a file or a folder (KPackage)
                root.configuration.Image = result;
            }
        } else {
            imageWallpaper.addSlidePath(url);
            // Save drag and drop result
            root.configuration.SlidePaths = imageWallpaper.slidePaths;
        }
        root.configuration.writeConfig();
    }

    contextualActions: [
        PlasmaCore.Action {
            text: i18nd("plasma_wallpaper_org.kde.image", "Open Wallpaper Image")
            icon.name: "document-open"
            visible: root.pluginName === "org.kde.slideshow"
            onTriggered: imageView.mediaProxy.openModelImage();
        },
        PlasmaCore.Action {
            text: i18nd("plasma_wallpaper_org.kde.image", "Next Wallpaper Image")
            icon.name: "user-desktop"
            visible: root.pluginName === "org.kde.slideshow"
            onTriggered: imageWallpaper.nextSlide();
        }
    ]

    Connections {
		enabled: root.pluginName === "org.kde.slideshow"
        target: Qt.application
        function onAboutToQuit() {
            root.configuration.writeConfig(); // Save the last position
        }
    }

    Component.onCompleted: {
        if (root.pixels) {
            root.pixels.item = root;
        }
        // In case plasmashell crashes when the config dialog is opened
        root.configuration.PreviewImage = "null";
        root.loading = true; // delays ksplash until the wallpaper has been loaded
    }

    ImageStackView {
        id: imageView
        anchors.fill: parent

        fillMode: root.configuration.FillMode
        configColor: root.configuration.Color
        blur: root.configuration.Blur
        source: {
            if (root.pluginName === "org.kde.slideshow") {
                return imageWallpaper.image;
            }
            if (root.configuration.PreviewImage !== "null") {
                return root.configuration.PreviewImage;
            }
            return root.configuration.Image;
        }
        // Wild OS: sized with the window's real scale. Screen.devicePixelRatio
        // is the whole-number Wayland scale (3 at 225%), which made the
        // picture 1.8 times the screen's pixels, held in memory and on the
        // graphics card.
        sourceSize: {
            const ratio = root.pixels && root.pixels.ratio > 0 ? root.pixels.ratio : Screen.devicePixelRatio;
            return Qt.size(Math.ceil(root.width * ratio), Math.ceil(root.height * ratio));
        }
        // The real scale can arrive after the first picture loaded, and the
        // view only reloads when the file changes.
        onSourceSizeChanged: {
            if (currentItem && currentItem.sourceSize !== sourceSize) {
                Qt.callLater(loadImageImmediately);
            }
        }

        wallpaperInterface: root

        Wallpaper.ImageBackend {
            id: imageWallpaper

            // Not using root.configuration.Image to avoid binding loop warnings
            configMap: root.configuration
            usedInConfig: false
            //the oneliner of difference between image and slideshow wallpapers
            renderingMode: (root.pluginName === "org.kde.image") ? Wallpaper.ImageBackend.SingleImage : Wallpaper.ImageBackend.SlideShow
            targetSize: imageView.sourceSize
            slidePaths: root.configuration.SlidePaths
            slideTimer: root.configuration.SlideInterval
            slideshowMode: root.configuration.SlideshowMode
            slideshowFoldersFirst: root.configuration.SlideshowFoldersFirst
            uncheckedSlides: root.configuration.UncheckedSlides

            // Invoked from C++
            function writeImageConfig(newImage: string) {
                configMap.Image = newImage;
            }
        }
    }

    // Wild OS: a picture made from a video has the video played over it
    // (WildOS.LiveWallpaper). Asked for only then, so nobody else's
    // plasmashell loads what plays videos.
    Loader {
        id: live
        anchors.fill: parent
        active: root.pluginName === "org.kde.image" && String(root.configuration.Image).indexOf("/wildos/live-wallpapers/") !== -1
        onActiveChanged: load()
        Component.onCompleted: load()

        function load(): void {
            if (active && sourceComponent === null) {
                sourceComponent = Qt.createComponent("WildOS.LiveWallpaper", "LiveVideo");
            }
        }

        Binding {
            target: live.item
            property: "picture"
            value: String(root.configuration.Image)
        }
        Binding {
            target: live.item
            property: "fit"
            value: root.configuration.FillMode
        }
        Binding {
            target: live.item
            property: "ratio"
            value: root.pixels && root.pixels.ratio > 0 ? root.pixels.ratio : Screen.devicePixelRatio
        }
    }

    Component.onDestruction: {
        if (root.pluginName === "org.kde.slideshow") {
            root.configuration.writeConfig(); // Save the last position
        }
    }
}
