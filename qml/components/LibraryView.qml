import QtQuick

Item {
    id: root

    Accessible.name: "Game library"
    Accessible.role: Accessible.List

    required property var libraryModel
    property alias currentIndex: grid.currentIndex
    property alias navigationTarget: grid
    readonly property int count: grid.count
    readonly property int columns: grid.columns
    readonly property bool gridFocused: grid.activeFocus
    // Where focus should land when something above hands it downwards. With no games left the
    // grid has nothing to select, so the empty state takes it instead.
    readonly property Item focusTarget: grid.count > 0 ? grid
                                      : root.filtersActive ? emptyClearButton
                                      : root.setupAvailable ? emptySetupButton : emptyRescanButton
    property bool scanning: false
    // Install paths and launch targets of the games running now, as keys.
    property var runningPaths: ({})
    property bool filtersActive: false
    // An empty library with nothing filtered out: offer to set up sources and read the guide.
    property bool setupAvailable: false
    property string emptyTitle: "No games found"
    property string emptyMessage: "Try a different search or library view."

    signal gameActivated(int index)
    signal favoriteToggled(int index)
    signal refreshRequested()
    signal clearFiltersRequested()
    signal setupRequested()
    signal guideRequested()
    signal coverRequested(string source, string appId)
    signal focusAboveRequested()
    // A letter or digit typed on the grid starts a search with it. F stays the favorite key.
    signal typeToSearch(string text)

    function alpha(color, value) {
        return Qt.rgba(color.r, color.g, color.b, value)
    }

    function focusGrid() {
        if (grid.count > 0) {
            grid.forceActiveFocus()
        } else if (!root.scanning && root.filtersActive) {
            // Keyboard focus needs somewhere to land when the last visible game leaves the grid.
            Qt.callLater(emptyClearButton.forceActiveFocus)
        } else if (!root.scanning) {
            Qt.callLater(root.setupAvailable ? emptySetupButton.forceActiveFocus
                                             : emptyRescanButton.forceActiveFocus)
        }
    }

    // Keep the highlighted card across model resets caused by background rescans.
    property var pendingCurrent: null

    Connections {
        target: root.libraryModel
        function onModelAboutToBeReset() {
            if (grid.currentIndex >= 0 && grid.currentIndex < grid.count) {
                const game = root.libraryModel.get(grid.currentIndex)
                root.pendingCurrent = { source: game.source, runner: game.runner || "",
                                        appId: game.appId }
            } else {
                root.pendingCurrent = null
            }
        }
        function onModelReset() {
            const pending = root.pendingCurrent
            root.pendingCurrent = null
            if (!pending) {
                return
            }
            const index = root.libraryModel.indexOf(pending.source, pending.runner, pending.appId)
            if (index >= 0) {
                grid.currentIndex = index
                Qt.callLater(function() { grid.positionViewAtIndex(index, GridView.Contain) })
            }
        }
    }

    GridView {
        id: grid
        objectName: "libraryGrid"
        anchors.fill: parent
        // Keep the grid width stable. Making it depend on scrollbar visibility can change the
        // column count, which changes content height and makes visibility oscillate.
        anchors.rightMargin: 20
        clip: true
        model: root.libraryModel
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationEnabled: true
        highlightFollowsCurrentItem: true
        highlightMoveDuration: Preferences.reducedMotion ? 0 : 110
        cacheBuffer: height
        // Reused delegates can retain stale caption positions after hidden
        // Recent updates. Keep normal viewport caching, without the reuse pool.
        reuseItems: false
        focus: true
        property real wheelTargetY: contentY
        // Filtering can move the first row without moving retained delegates.
        // Scroll coordinates must use the view's current origin, not zero.
        readonly property real minimumScrollY: originY
        readonly property real maximumScrollY: originY + Math.max(0, contentHeight - height)

        function stopWheelScroll() {
            wheelScrollAnimation.stop()
            wheelTargetY = contentY
        }
        // GridView re-estimates content height by a row as delegates load. Keep a wheel
        // scroll going through that, only pulling its target back inside the new bounds.
        function clampWheelScroll() {
            if (!wheelScrollAnimation.running) {
                wheelTargetY = contentY
                return
            }
            const target = Math.max(minimumScrollY, Math.min(maximumScrollY, wheelTargetY))
            if (target === wheelTargetY) {
                return
            }
            wheelScrollAnimation.stop()
            wheelTargetY = target
            wheelScrollAnimation.from = contentY
            wheelScrollAnimation.to = target
            wheelScrollAnimation.start()
        }
        onOriginYChanged: stopWheelScroll()
        onContentHeightChanged: clampWheelScroll()
        onHeightChanged: stopWheelScroll()
        onCurrentIndexChanged: stopWheelScroll()
        onMovementStarted: stopWheelScroll()

        NumberAnimation {
            id: wheelScrollAnimation
            target: grid
            property: "contentY"
            duration: 180
            easing.type: Easing.OutCubic
        }

        WheelHandler {
            target: null
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            blocking: true

            onWheel: function(event) {
                const travel = event.pixelDelta.y !== 0
                               ? event.pixelDelta.y * 1.35
                               : event.angleDelta.y / 120 * grid.cellHeight * 1.5
                if (travel === 0) {
                    return
                }
                grid.forceLayout()
                const startingY = wheelScrollAnimation.running
                                  ? grid.wheelTargetY : grid.contentY
                grid.wheelTargetY = Math.max(grid.minimumScrollY, Math.min(grid.maximumScrollY,
                                                        startingY - travel))
                wheelScrollAnimation.stop()
                if (Preferences.reducedMotion) {
                    grid.contentY = grid.wheelTargetY
                } else {
                    wheelScrollAnimation.from = grid.contentY
                    wheelScrollAnimation.to = grid.wheelTargetY
                    wheelScrollAnimation.start()
                }
                event.accepted = true
            }
        }

        function acceptInput(event) {
            if (currentIndex >= 0 && currentIndex < count) {
                root.gameActivated(currentIndex)
                event.accepted = true
            }
        }
        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
        Keys.onReturnPressed: event => acceptInput(event)
        Keys.onEnterPressed: function(event) {
            if (currentIndex >= 0 && currentIndex < count) {
                root.gameActivated(currentIndex)
                event.accepted = true
            }
        }
        Keys.onSpacePressed: function(event) {
            if (currentIndex >= 0 && currentIndex < count) {
                root.gameActivated(currentIndex)
                event.accepted = true
            }
        }

        function navigateUpInput(event) {
            if (currentIndex >= columns) {
                currentIndex -= columns
                positionViewAtIndex(currentIndex, GridView.Contain)
            } else {
                // Top row: hand focus to the filters and toolbar above the grid.
                root.focusAboveRequested()
            }
            event.accepted = true
        }
        function controllerUp() { const action = { accepted: false }; navigateUpInput(action); return action.accepted }
        Keys.onUpPressed: event => navigateUpInput(event)

        function navigateDownInput(event) {
            if (currentIndex >= 0 && currentIndex + columns < count) {
                currentIndex += columns
                positionViewAtIndex(currentIndex, GridView.Contain)
                event.accepted = true
            }
        }
        function controllerDown() { const action = { accepted: false }; navigateDownInput(action); return action.accepted }
        Keys.onDownPressed: event => navigateDownInput(event)
        // Page Up and Page Down move a screen of rows, Home and End to the ends.
        function moveTo(index) {
            if (count <= 0) return
            currentIndex = Math.max(0, Math.min(count - 1, index))
            positionViewAtIndex(currentIndex, GridView.Contain)
        }
        readonly property int pageStep: columns * Math.max(1, Math.floor(height / cellHeight))
        Keys.onPressed: function(event) {
            const modified = event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)
            if (event.key === Qt.Key_F && currentIndex >= 0 && !modified) {
                root.favoriteToggled(currentIndex)
                event.accepted = true
            } else if (event.key === Qt.Key_PageDown && !modified) {
                moveTo(Math.max(0, currentIndex) + pageStep)
                event.accepted = true
            } else if (event.key === Qt.Key_PageUp && !modified) {
                moveTo(currentIndex - pageStep)
                event.accepted = true
            } else if (event.key === Qt.Key_Home && !modified) {
                moveTo(0)
                event.accepted = true
            } else if (event.key === Qt.Key_End && !modified) {
                moveTo(count - 1)
                event.accepted = true
            } else if (!modified && event.text.length === 1
                       && (event.text.toLowerCase() !== event.text.toUpperCase()
                           || (event.text >= "0" && event.text <= "9"))) {
                root.typeToSearch(event.text)
                event.accepted = true
            }
        }

        // Larger text sizes need wider cards, so the source, playtime and rating still fit.
        readonly property int columns: Math.max(1, Math.min(Math.floor(8 * 100 / Preferences.coverSize), Math.floor(width / (210 * Preferences.coverSize / 100 * Math.max(1, UiMetrics.textScale)))))
        onColumnsChanged: Qt.callLater(function() { if (grid.currentIndex >= 0) grid.positionViewAtIndex(grid.currentIndex, GridView.Contain) })
        cellWidth: width / columns
        // Room for the caption under the cover, which grows with the text size.
        cellHeight: Math.round(cellWidth * 1.5) + 26 + UiMetrics.scaled(44)

        delegate: Item {
            id: delegateRoot
            required property int index
            required property string title
            required property string subtitle
            required property int hours
            required property string playtimeText
            required property int rating
            required property int progress
            required property bool favorite
            required property string completionStatus
            required property color accentStart
            required property color accentEnd
            required property string coverMark
            required property string coverPath
            required property string source
            required property string appId
            required property bool installed
            // Not every model names these roles, so they are read from the row as a whole.
            required property var model
            readonly property bool running: (!!model.installPath && root.runningPaths[model.installPath] === true)
                                            || (!!model.launchTarget && root.runningPaths[model.launchTarget] === true)

            width: grid.cellWidth
            height: grid.cellHeight

            function requestVisibleCover() {
                if (!visible || coverPath.length > 0) {
                    return
                }
                const requestedSource = source
                const requestedAppId = appId
                Qt.callLater(function() {
                    if (visible && coverPath.length === 0 && source === requestedSource
                            && appId === requestedAppId) {
                        root.coverRequested(source, appId)
                    }
                })
            }

            // Dropped queue entries and transient failures must recover while the card
            // stays on screen, without requiring the user to leave and return.
            Timer {
                interval: 1000
                repeat: true
                running: root.visible && delegateRoot.visible && delegateRoot.coverPath.length === 0
                         && delegateRoot.y + delegateRoot.height > grid.contentY
                         && delegateRoot.y < grid.contentY + grid.height
                onTriggered: delegateRoot.requestVisibleCover()
            }

            Component.onCompleted: requestVisibleCover()
            onAppIdChanged: requestVisibleCover()
            onVisibleChanged: requestVisibleCover()
            onCoverPathChanged: requestVisibleCover()
            GridView.onReused: requestVisibleCover()

            GameCard {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                anchors.topMargin: 7
                anchors.bottomMargin: 7
                gameSource: delegateRoot.index >= 0 ? delegateRoot.source : ""
                appId: delegateRoot.appId
                title: delegateRoot.title
                // Inside a console the heading already names the system, so the launcher's
                // long core name is repetition. Drop it and let the rating and playtime have
                // the room instead.
                subtitle: Library.consoleFilter.length > 0 && delegateRoot.source.length > 0
                          ? delegateRoot.source : delegateRoot.subtitle
                hours: delegateRoot.hours
                playtimeText: delegateRoot.playtimeText
                rating: delegateRoot.rating
                progress: delegateRoot.progress
                favorite: delegateRoot.favorite
                completionStatus: delegateRoot.completionStatus
                accentStart: delegateRoot.accentStart
                accentEnd: delegateRoot.accentEnd
                coverMark: delegateRoot.coverMark
                coverPath: delegateRoot.coverPath
                installed: delegateRoot.installed
                running: delegateRoot.running
                current: grid.currentIndex === delegateRoot.index
                inViewport: delegateRoot.y + delegateRoot.height > grid.contentY
                            && delegateRoot.y < grid.contentY + grid.height
                focus: current
                // A recycled delegate keeps its place in the scene but stands for no row, and
                // carries index -1. Leaving it in the focus chain let a keyboard or controller
                // move land on a card the person cannot see and open a game that is not there.
                activeFocusOnTab: delegateRoot.index >= 0

                onActiveFocusChanged: {
                    if (activeFocus && delegateRoot.index >= 0) {
                        grid.currentIndex = delegateRoot.index
                    }
                }
                onActivated: {
                    if (delegateRoot.index >= 0) {
                        root.gameActivated(delegateRoot.index)
                    }
                }
                onFavoriteToggled: {
                    if (delegateRoot.index >= 0) {
                        root.favoriteToggled(delegateRoot.index)
                    }
                }
            }
        }

        onCountChanged: {
            stopWheelScroll()
            if (count === 0) {
                currentIndex = -1
            } else if (currentIndex < 0) {
                currentIndex = 0
            } else if (currentIndex >= count) {
                currentIndex = count - 1
            }
        }
    }

    Rectangle {
        id: libraryScrollTrack
        objectName: "libraryScrollTrack"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        width: 16
        radius: width / 2
        visible: grid.contentHeight > grid.height + 1
        color: root.alpha(Theme.foreground, scrollMouse.containsMouse ? 0.11 : 0.06)

        function scrollTo(pointerY) {
            const trackRange = height - scrollThumb.height
            const contentRange = grid.contentHeight - grid.height
            if (trackRange <= 0 || contentRange <= 0) {
                return
            }
            const thumbY = Math.max(0, Math.min(trackRange,
                                                pointerY - scrollMouse.dragOffset))
            grid.contentY = grid.originY + thumbY / trackRange * contentRange
        }

        Rectangle {
            id: scrollThumb
            width: 10
            height: Math.max(52, Math.min(parent.height,
                                         parent.height * grid.height / grid.contentHeight))
            x: (parent.width - width) / 2
            y: {
                const trackRange = parent.height - height
                const contentRange = grid.contentHeight - grid.height
                return contentRange > 0
                       ? Math.max(0, Math.min(trackRange, trackRange * (grid.contentY - grid.originY) / contentRange))
                       : 0
            }
            radius: width / 2
            color: root.alpha(Theme.foreground,
                              scrollMouse.pressed ? 0.78
                              : scrollMouse.containsMouse ? 0.58 : 0.38)
        }

        MouseArea {
            id: scrollMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            property real dragOffset: scrollThumb.height / 2

            onPressed: function(mouse) {
                wheelScrollAnimation.stop()
                dragOffset = mouse.y >= scrollThumb.y
                             && mouse.y <= scrollThumb.y + scrollThumb.height
                             ? mouse.y - scrollThumb.y : scrollThumb.height / 2
                libraryScrollTrack.scrollTo(mouse.y)
            }
            onPositionChanged: function(mouse) {
                if (pressed) {
                    libraryScrollTrack.scrollTo(mouse.y)
                }
            }
        }
    }

    Column {
        visible: grid.count === 0
        anchors.centerIn: parent
        spacing: 12

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "◇"
            color: Theme.accent
            font.family: Theme.fontFamily
            font.pixelSize: 42
        }
        Text {
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.scanning ? "Scanning libraries" : root.emptyTitle
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.scaled(16)
            font.weight: Font.DemiBold
        }
        Text {
            objectName: "emptyMessage"
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(implicitWidth, Math.max(200, root.width - 48), 640)
            text: root.scanning ? "Looking for installed games and local artwork." : root.emptyMessage
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 8
            GlassButton {
                id: emptyClearButton
                objectName: "emptyClearButton"
                visible: !root.scanning && root.filtersActive
                text: "CLEAR FILTERS"
                compact: true
                onClicked: root.clearFiltersRequested()
            }
            GlassButton {
                id: emptySetupButton
                objectName: "emptySetupButton"
                visible: !root.scanning && !root.filtersActive && root.setupAvailable
                text: "SET UP SOURCES"
                primary: true
                compact: true
                onClicked: root.setupRequested()
            }
            GlassButton {
                id: emptyRescanButton
                objectName: "emptyRescanButton"
                visible: !root.scanning && !root.filtersActive
                text: "RESCAN"
                compact: true
                onClicked: root.refreshRequested()
            }
            GlassButton {
                objectName: "emptyGuideButton"
                visible: emptySetupButton.visible
                text: "READ THE GUIDE"
                compact: true
                onClicked: root.guideRequested()
            }
        }
    }
}
