import QtQuick
import QtQuick.Window
import "GameAccessibility.js" as GameAccessibility

FocusScope {
    id: root

    required property string title
    required property string subtitle
    required property int hours
    property string playtimeText: hours + "h"
    // IGDB score out of 100. Below zero means this game has no rating, and the card
    // then shows nothing rather than a placeholder.
    required property int rating
    required property int progress
    required property bool favorite
    required property string completionStatus
    required property color accentStart
    required property color accentEnd
    required property string coverMark
    required property string coverPath
    property string gameSource: ""
    property string appId: ""
    property bool installed: true
    // The game is running now, so opening it returns to it rather than starting it again.
    property bool running: false
    property bool current: false
    // The grid sets this to whether the card intersects the visible viewport, so
    // cached offscreen delegates do not queue ProtonDB requests.
    property bool inViewport: true
    // Opt-in only: the library stays uncluttered unless both reports and card badges
    // are enabled in settings.
    readonly property bool protonBadgesShown:
        Preferences.protonDbEnabled && Preferences.protonDbBadges

    signal activated()
    signal favoriteToggled()

    function alpha(color, value) {
        return Qt.rgba(color.r, color.g, color.b, value)
    }

    activeFocusOnTab: true
    Accessible.name: title
    Accessible.description: (root.running ? "Running. " : "") + GameAccessibility.cardDescription({
        source: root.subtitle, playtime: root.playtimeText, rating: root.rating,
        favorite: root.favorite, completionStatus: root.completionStatus, installed: root.installed
    })
    Accessible.role: Accessible.ListItem
    // Screen readers open the game the same way Enter does.
    Accessible.onPressAction: root.activated()

    function acceptInput(event) {
        root.activated()
        event.accepted = true
    }
    function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
    Keys.onReturnPressed: event => acceptInput(event)
    Keys.onEnterPressed: function(event) {
        root.activated()
        event.accepted = true
    }
    Keys.onSpacePressed: function(event) {
        root.activated()
        event.accepted = true
    }
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_F) {
            root.favoriteToggled()
            event.accepted = true
        }
    }

    scale: current ? 1.018 : cardMouse.containsMouse ? 1.01 : 1.0
    Behavior on scale {
        enabled: !Preferences.reducedMotion
        NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
    }

    Rectangle {
        anchors.fill: cover
        anchors.topMargin: 6
        anchors.leftMargin: 5
        anchors.rightMargin: -5
        anchors.bottomMargin: -6
        radius: cover.radius
        color: root.alpha(Theme.darkerBackground, 0.34)
    }

    Rectangle {
        id: cover
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: Math.round(width * 1.5)
        radius: Math.max(5, Theme.cornerRadius)
        clip: true
        border.width: 1
        border.color: root.alpha(Theme.foreground, 0.15)

        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: root.accentStart }
            GradientStop { position: 1.0; color: root.accentEnd }
        }

        CoverArtwork {
            id: artwork
            anchors.fill: parent
            source: root.coverPath
        }

        Rectangle {
            visible: artwork.status !== Image.Ready
            width: cover.width * 0.9
            height: width
            radius: width / 2
            x: cover.width * 0.46
            y: -height * 0.22
            color: root.alpha(Theme.brightForeground, 0.10)
            border.color: root.alpha(Theme.brightForeground, 0.16)
        }

        Rectangle {
            visible: artwork.status !== Image.Ready
            width: cover.width * 0.7
            height: width
            radius: width / 2
            x: -width * 0.38
            y: cover.height * 0.38
            color: root.alpha(Theme.darkerBackground, 0.22)
        }

        Text {
            visible: artwork.status !== Image.Ready
            anchors.centerIn: parent
            text: root.coverMark
            color: root.alpha(Theme.brightForeground, 0.88)
            font.family: Theme.fontFamily
            font.pixelSize: Math.max(38, cover.width * 0.32)
            font.weight: Font.Light
        }

        // The caption under the card already names the game; the overlay only
        // labels cards that have no cover art to show.
        Rectangle {
            visible: artwork.status !== Image.Ready
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: parent.height * 0.42
            gradient: Gradient {
                GradientStop { position: 0.0; color: "transparent" }
                GradientStop { position: 1.0; color: root.alpha(Theme.darkerBackground, 0.84) }
            }
        }

        Column {
            visible: artwork.status !== Image.Ready
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 13
            spacing: 5

            Text {
                width: parent.width
                text: root.title.toUpperCase()
                textFormat: Text.PlainText
                color: Theme.brightForeground
                font.family: Theme.fontFamily
                font.pixelSize: Math.max(12, cover.width * 0.078)
                font.weight: Font.Bold
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }

            Rectangle {
                width: parent.width
                height: 2
                radius: 1
                color: root.alpha(Theme.brightForeground, 0.28)

                Rectangle {
                    width: parent.width * root.progress / 100
                    height: parent.height
                    radius: 1
                    color: Theme.brightForeground
                }
            }
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: cover.border.width
            visible: !root.installed
            color: root.alpha(Theme.darkerBackground, root.current ? 0.38 : 0.52)
        }

        // Sized at a fixed font so the width does not depend on the fitted label.
        TextMetrics {
            id: statusMetrics
            text: root.completionStatus.toUpperCase()
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.caption
            font.weight: Font.Bold
            font.letterSpacing: 0.5
        }

        Rectangle {
            id: statusPill
            objectName: "statusPill"
            // Space left of the favorite badge, so the two never overlap on small covers.
            readonly property real availableWidth:
                cover.width - 18 - (root.favorite ? favoriteBadge.width + 4 : 0)
            readonly property bool tight: statusMetrics.advanceWidth + 20 > availableWidth
            readonly property int padding: tight ? 14 : 20
            visible: root.completionStatus.length > 0
            height: UiMetrics.caption + 14
            width: Math.max(0, Math.min(statusMetrics.advanceWidth + padding, availableWidth))
            radius: Math.ceil(height / 2)
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.margins: 9
            // Opaque so the label contrast does not depend on the artwork underneath.
            color: root.completionStatus === "completed"
                   ? Theme.green
                   : root.completionStatus === "playing"
                     ? Theme.accent
                     : root.completionStatus === "backlog"
                       ? Theme.yellow
                       : Theme.darkerBackground
            border.color: root.alpha(Theme.brightForeground, 0.20)

            Text {
                id: statusText
                objectName: "statusPillText"
                anchors.centerIn: parent
                width: Math.max(0, parent.width - parent.padding)
                horizontalAlignment: Text.AlignHCenter
                text: root.completionStatus.toUpperCase()
                // readableOn reads theme colors the binding cannot see, so name them here.
                color: {
                    Theme.brightForeground
                    Theme.darkerBackground
                    return Theme.readableOn(statusPill.color)
                }
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.caption
                font.weight: Font.Bold
                font.letterSpacing: statusPill.tight ? 0 : 0.5
                // Shrinks toward the old 8px label on the narrowest covers instead of
                // running under the favorite badge.
                fontSizeMode: statusPill.tight ? Text.HorizontalFit : Text.FixedSize
                minimumPixelSize: 7
                elide: statusPill.tight ? Text.ElideRight : Text.ElideNone
            }
        }

        // Below the status pill when there is one, and clear of the favorite badge.
        RunningBadge {
            visible: root.running
            maxWidth: cover.width - 18 - (root.favorite ? favoriteBadge.width + 4 : 0)
            anchors.top: statusPill.visible ? statusPill.bottom : parent.top
            anchors.left: parent.left
            anchors.margins: 9
            anchors.topMargin: statusPill.visible ? 5 : 9
        }

        Rectangle {
            id: favoriteBadge
            objectName: "favoriteBadge"
            visible: root.favorite
            width: 28
            height: 28
            radius: 14
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 9
            // Opaque accent, like the Playing pill, so the heart reads on any artwork and theme.
            color: Theme.accent
            border.color: root.alpha(Theme.brightForeground, 0.20)

            // Only favorites build the heart, so other cards never create or paint a Canvas.
            Loader {
                active: root.favorite
                anchors.centerIn: parent
                sourceComponent: HeartIcon {
                    objectName: "favoriteHeart"
                    filled: true
                    size: 14
                    // readableOn reads theme colors the binding cannot see, so name them here.
                    color: {
                        Theme.brightForeground
                        Theme.darkerBackground
                        return Theme.readableOn(favoriteBadge.color)
                    }
                }
            }
        }

        Behavior on border.color {
            enabled: !Preferences.reducedMotion
            ColorAnimation { duration: 120 }
        }
    }

    // The current card keeps a quiet outline while focus is elsewhere, such as the search field.
    // It sits outside the cover like the ring, since artwork paints over the cover's own border.
    Rectangle {
        objectName: "currentMarker"
        anchors.fill: cover
        anchors.margins: -3
        radius: cover.radius + 3
        color: "transparent"
        border.width: 2
        border.color: root.alpha(Theme.foreground, 0.55)
        visible: root.current && !root.activeFocus
    }

    FocusRing {
        target: cover
        shown: root.activeFocus
        // Outside the cover, so artwork never hides it; the grid leaves room around each card.
        offset: 5
    }

    Column {
        objectName: "cardCaption"
        anchors.top: cover.bottom
        anchors.topMargin: 10
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 3

        Text {
            width: parent.width
            text: root.title
            // Titles come from launcher data, so never let one render as markup.
            textFormat: Text.PlainText
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }

        Row {
            id: metaRow
            width: parent.width
            spacing: 7
            // The source name gives up whatever room the fixed trailing fields need, so a long
            // name elides instead of pushing the playtime or the rating off the card.
            readonly property real baseTrailingWidth:
                subtitleDot.width + subtitleHours.width + spacing * 2
                + (subtitleRating.visible
                   ? subtitleRatingDot.width + subtitleRating.width + spacing * 2 : 0)
            // The badge only joins the line when the card is wide enough to fit it
            // beside the source, playtime, and rating without spilling off the edge.
            readonly property real trailingWidth:
                baseTrailingWidth
                + (protonBadge.visible
                   ? protonBadgeDot.width + protonBadge.width + spacing * 2 : 0)

            Text {
                textFormat: Text.PlainText
                width: Math.min(implicitWidth, Math.max(0, parent.width - metaRow.trailingWidth))
                elide: Text.ElideRight
                text: root.subtitle
                color: Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.supporting
            }
            Text {
                id: subtitleDot
                text: "·"
                color: root.alpha(Theme.foreground, 0.32)
                font.pixelSize: UiMetrics.supporting
            }
            Text {
                id: subtitleHours
                text: root.playtimeText
                color: Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.supporting
            }
            Text {
                id: subtitleRatingDot
                visible: subtitleRating.visible
                text: "·"
                color: root.alpha(Theme.foreground, 0.32)
                font.pixelSize: UiMetrics.supporting
            }
            Text {
                id: subtitleRating
                objectName: "cardRating"
                visible: root.rating >= 0
                text: root.rating + "%"
                // Brighter than the rest of the line, so a rating-sorted grid can be read
                // down the column at a glance.
                color: Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.supporting
                font.weight: Font.DemiBold
            }
            Text {
                id: protonBadgeDot
                visible: protonBadge.visible
                text: "·"
                color: root.alpha(Theme.foreground, 0.32)
                font.pixelSize: UiMetrics.supporting
            }
            ProtonDbBadge {
                id: protonBadge
                objectName: "cardProtonBadge"
                compact: true
                show: root.protonBadgesShown
                      && (metaRow.width - metaRow.baseTrailingWidth)
                         >= (protonBadgeDot.width + protonBadge.implicitWidth
                             + metaRow.spacing * 2)
                gameSource: root.gameSource
                appId: root.appId
                // Only queue reports for cards that are actually in the viewport.
                fetchEnabled: root.protonBadgesShown && root.inViewport
            }
        }

    }

    MouseArea {
        id: cardMouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            root.forceActiveFocus()
            root.activated()
        }
    }
}
