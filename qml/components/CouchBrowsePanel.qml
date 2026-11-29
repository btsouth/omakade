import QtQuick
import QtQuick.Layouts

FocusScope {
    id: root

    required property var libraryModel
    property var sourceOptions: []
    property int categoryIndex: 0
    property var optionModel: []
    readonly property var categories: [
        { label: "SOURCE", kind: "source" },
        { label: "LIBRARY VIEW", kind: "mode" },
        { label: "SORT ORDER", kind: "sort" },
        { label: "AVAILABILITY", kind: "availability" },
        { label: "CONSOLES", kind: "consoles" },
        { label: "STATUS", kind: "status" },
        { label: "COLLECTION", kind: "collection" },
        { label: "TAG", kind: "tag" },
        { label: "GENRE", kind: "genre" },
        { label: "RELEASE DECADE", kind: "decade" },
        { label: "PLATFORM", kind: "platform" }
    ]
    readonly property real uiScale: Math.max(1, Math.min(2,
                                                         Math.min(width / 1920,
                                                                  height / 1080)))

    signal organizeRequested()
    signal savedFiltersRequested()
    signal randomRequested()
    signal closed()
    signal filtersChanged()

    Accessible.name: "Browse and filter library"
    Accessible.role: Accessible.Pane

    function alpha(color, amount) {
        return Qt.rgba(color.r, color.g, color.b, amount)
    }

    function optionsFor(kind) {
        if (kind === "mode") {
            return [
                { label: "ALL GAMES", value: 0 },
                { label: "FAVORITES", value: 1 },
                { label: "RECENTLY PLAYED", value: 2 },
                { label: "HIDDEN", value: 3 }
            ]
        }
        if (kind === "sort") {
            return [
                { label: "TITLE", value: 0 },
                { label: "RECENTLY PLAYED", value: 1 },
                { label: "PLAYTIME", value: 2 },
                { label: "IGDB RATING", value: 3 },
                { label: "POPULARITY (IGDB VISITS)", value: 4 },
                { label: "INSTALLED", value: 5 }
            ]
        }
        if (kind === "availability") {
            return [
                { label: "INSTALLED", value: 0 },
                { label: "ALL GAMES", value: 1 },
                { label: "READY TO INSTALL", value: 2 }
            ]
        }
        if (kind === "source") {
            return sourceOptions
        }
        if (kind === "consoles") {
            // All systems follow this view unless explicitly overridden in Settings.
            return [
                { label: "CONSOLE CARDS", value: false },
                { label: "CONSOLE GAMES SHOWN", value: true }
            ]
        }
        if (kind === "status") {
            return [
                { label: "ANY STATUS", value: "" },
                { label: "BACKLOG", value: "backlog" },
                { label: "PLAYING", value: "playing" },
                { label: "COMPLETED", value: "completed" },
                { label: "ABANDONED", value: "abandoned" }
            ]
        }
        const names = kind === "collection" ? libraryModel.collectionNames
                    : kind === "genre" ? libraryModel.genreNames
                    : kind === "decade" ? libraryModel.decadeNames
                    : kind === "platform" ? libraryModel.platformNames
                    : libraryModel.tagNames
        const values = [{ label: "ANY " + kind.toUpperCase(),
                          value: "" }]
        for (let index = 0; index < names.length; ++index) {
            values.push({ label: names[index].toUpperCase(), value: names[index] })
        }
        return values
    }

    function rebuildOptions() {
        const kind = categories[categoryIndex].kind
        optionModel = optionsFor(kind)
        optionList.currentIndex = selectedIndex(kind)
    }

    function selectedIndex(kind) {
        const selectedValue = kind === "mode" ? libraryModel.mode
                            : kind === "sort" ? libraryModel.sortMode
                            : kind === "availability" ? libraryModel.availability
                            : kind === "source" ? libraryModel.sourceFilter
                            : kind === "consoles" ? libraryModel.expandConsoles
                            : kind === "status" ? libraryModel.completionFilter
                            : kind === "collection" ? libraryModel.collectionFilter
                            : kind === "genre" ? libraryModel.genreFilter
                            : kind === "decade" ? libraryModel.decadeFilter
                            : kind === "platform" ? libraryModel.platformFilter
                            : libraryModel.tagFilter
        for (let index = 0; index < optionModel.length; ++index) {
            if (optionModel[index].value === selectedValue) {
                return index
            }
        }
        return 0
    }

    function isSelected(kind, value) {
        return kind === "mode" ? libraryModel.mode === value
             : kind === "sort" ? libraryModel.sortMode === value
             : kind === "availability" ? libraryModel.availability === value
             : kind === "source" ? (value === "" ? libraryModel.sourceFilters.length === 0
                   : value === "Emulated" ? libraryModel.emulatorSources.every(source => libraryModel.sourceFilters.indexOf(source) >= 0)
                   : libraryModel.sourceFilters.indexOf(value) >= 0)
             : kind === "consoles" ? libraryModel.expandConsoles === value
             : kind === "status" ? libraryModel.completionFilter === value
             : kind === "collection" ? libraryModel.collectionFilter === value
             : kind === "genre" ? libraryModel.genreFilter === value
             : kind === "decade" ? libraryModel.decadeFilter === value
             : kind === "platform" ? libraryModel.platformFilter === value
             : libraryModel.tagFilter === value
    }

    function applyOption(index) {
        if (index < 0 || index >= optionModel.length) {
            return
        }
        const kind = categories[categoryIndex].kind
        const value = optionModel[index].value
        if (kind === "mode") libraryModel.mode = value
        else if (kind === "sort") libraryModel.sortMode = value
        else if (kind === "availability") libraryModel.availability = value
        else if (kind === "source") libraryModel.sourceFilter = value
        else if (kind === "consoles") libraryModel.expandConsoles = value
        else if (kind === "status") libraryModel.completionFilter = value
        else if (kind === "collection") libraryModel.collectionFilter = value
        else if (kind === "genre") libraryModel.genreFilter = value
        else if (kind === "decade") libraryModel.decadeFilter = value
        else if (kind === "platform") libraryModel.platformFilter = value
        else libraryModel.tagFilter = value
        filtersChanged()
    }

    // Everything the FILTERS button lights up for, so clearing puts it out again. The
    // review filter has no category here: it is set on the desktop and follows into Game Mode.
    function clearContextFilters() {
        if (libraryModel.mode === 3) libraryModel.mode = 0
        libraryModel.availability = 0
        libraryModel.completionFilter = ""; libraryModel.collectionFilter = ""; libraryModel.tagFilter = ""
        libraryModel.genreFilter = ""; libraryModel.decadeFilter = ""; libraryModel.platformFilter = ""
        libraryModel.reviewFilter = ""
        filtersChanged(); rebuildOptions()
    }
    function toggleSourceOption(index) {
        if (categories[categoryIndex].kind !== "source" || index < 0 || index >= optionModel.length) return
        const value = optionModel[index].value
        if (value === "") libraryModel.sourceFilters = []
        else if (value === "Emulated") libraryModel.toggleSources(libraryModel.emulatorSources)
        else libraryModel.toggleSource(value)
        filtersChanged()
    }
    function clearFilters() {
        libraryModel.mode = 0
        libraryModel.sortMode = 0
        libraryModel.availability = 0
        libraryModel.sourceFilter = ""
        libraryModel.consoleFilter = ""
        libraryModel.completionFilter = ""
        libraryModel.collectionFilter = ""
        libraryModel.tagFilter = ""
        libraryModel.genreFilter = ""
        libraryModel.decadeFilter = ""
        libraryModel.platformFilter = ""
        libraryModel.reviewFilter = ""
        libraryModel.searchText = ""
        filtersChanged()
        rebuildOptions()
    }

    function focusPanel() {
        categoryList.currentIndex = categoryIndex
        categoryList.forceActiveFocus(Qt.TabFocusReason)
    }

    onCategoryIndexChanged: rebuildOptions()
    onSourceOptionsChanged: if (categories[categoryIndex].kind === "source") rebuildOptions()

    Connections {
        target: root.libraryModel
        function onMetadataOptionsChanged() { root.rebuildOptions() }
        function onOrganizationNamesChanged() { root.rebuildOptions() }
        function onSourceFilterChanged() {
            if (root.categories[root.categoryIndex].kind === "source") root.rebuildOptions()
        }
    }

    Rectangle {
        anchors.fill: parent
        color: root.alpha(Theme.darkerBackground, 0.94)
        MouseArea { anchors.fill: parent }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 72 * root.uiScale
        anchors.rightMargin: 72 * root.uiScale
        anchors.topMargin: 48 * root.uiScale
        anchors.bottomMargin: 44 * root.uiScale
        spacing: 24 * root.uiScale

        ColumnLayout {
            Layout.fillWidth: true

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3 * root.uiScale
                Text {
                    text: "BROWSE YOUR WAY"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: 30 * root.uiScale
                    font.weight: Font.Bold
                }
                Text {
                    text: "Choose what appears in the library and how it is ordered."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: 14 * root.uiScale
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: 8
                // Pad directions follow the same chain as the arrow keys.
                function controllerNavigate(key) {
                    const current = [organizeButton, savedButton, randomButton, clearButton, doneButton,
                                     clearContextButton].find(button => button.activeFocus)
                    if (!current) return false
                    const next = key === Qt.Key_Left ? current.controllerLeftTarget
                               : key === Qt.Key_Right ? current.controllerRightTarget
                               : key === Qt.Key_Down ? current.controllerDownTarget : null
                    if (!next || !next.visible || !next.enabled) return false
                    next.forceActiveFocus(Qt.TabFocusReason)
                    return true
                }
            GlassButton {
                id: organizeButton
                objectName: "couchOrganizeButton"
                text: "ORGANIZE"
                property Item controllerRightTarget: savedButton
                property Item controllerDownTarget: categoryList
                KeyNavigation.right: controllerRightTarget
                KeyNavigation.down: controllerDownTarget
                onClicked: root.organizeRequested()
            }
            GlassButton {
                id: savedButton
                objectName: "couchSavedFiltersButton"
                text: "SAVED FILTERS"
                property Item controllerLeftTarget: organizeButton
                property Item controllerRightTarget: randomButton
                property Item controllerDownTarget: categoryList
                KeyNavigation.left: controllerLeftTarget
                KeyNavigation.right: controllerRightTarget
                KeyNavigation.down: controllerDownTarget
                onClicked: root.savedFiltersRequested()
            }
            GlassButton {
                id: randomButton
                objectName: "couchRandomGameButton"
                text: "PICK A GAME"
                property Item controllerLeftTarget: savedButton
                property Item controllerRightTarget: clearButton
                property Item controllerDownTarget: categoryList
                KeyNavigation.left: controllerLeftTarget
                KeyNavigation.right: controllerRightTarget
                KeyNavigation.down: controllerDownTarget
                onClicked: root.randomRequested()
            }
            GlassButton {
                id: clearButton
                text: "RESET BROWSING"
                property Item controllerLeftTarget: randomButton
                property Item controllerRightTarget: doneButton
                property Item controllerDownTarget: categoryList
                KeyNavigation.left: controllerLeftTarget
                KeyNavigation.right: controllerRightTarget
                KeyNavigation.down: controllerDownTarget
                onClicked: root.clearFilters()
            }
            GlassButton {
                id: doneButton
                text: "DONE"
                primary: true
                property Item controllerLeftTarget: clearButton
                property Item controllerRightTarget: clearContextButton
                property Item controllerDownTarget: optionList
                KeyNavigation.left: controllerLeftTarget
                KeyNavigation.right: controllerRightTarget
                KeyNavigation.down: controllerDownTarget
                onClicked: root.closed()
            }
            GlassButton {
                id: clearContextButton
                objectName: "couchClearFiltersButton"
                text: "CLEAR FILTERS"
                property Item controllerLeftTarget: doneButton
                property Item controllerDownTarget: optionList
                KeyNavigation.left: controllerLeftTarget
                KeyNavigation.down: controllerDownTarget
                onClicked: root.clearContextFilters()
            }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Math.max(12 * root.uiScale, Theme.cornerRadius * 2)
            color: root.alpha(Theme.background, 0.82)
            border.color: root.alpha(Theme.foreground, 0.16)

            RowLayout {
                anchors.fill: parent
                anchors.margins: 22 * root.uiScale
                spacing: 22 * root.uiScale

                ListView {
                    id: categoryList
                    objectName: "couchBrowseCategories"
                    Layout.preferredWidth: 340 * root.uiScale
                    Layout.fillHeight: true
                    model: root.categories
                    spacing: 8 * root.uiScale
                    clip: true
                    currentIndex: root.categoryIndex

                    onCurrentIndexChanged: root.categoryIndex = currentIndex

                    function navigateRightInput(event) {
                        optionList.forceActiveFocus(Qt.TabFocusReason)
                        event.accepted = true
                    }
                    function controllerRight() { const action = { accepted: false }; navigateRightInput(action); return action.accepted }
                    Keys.onRightPressed: event => navigateRightInput(event)

                    function navigateUpInput(event) {
                        if (currentIndex === 0) {
                            clearButton.forceActiveFocus(Qt.TabFocusReason)
                            event.accepted = true
                        } else {
                            event.accepted = false
                        }
                    }
                    function controllerUp() { const action = { accepted: false }; navigateUpInput(action); return action.accepted }
                    Keys.onUpPressed: event => navigateUpInput(event)

                    function acceptInput(event) {
                        optionList.forceActiveFocus(Qt.TabFocusReason)
                        event.accepted = true
                    }
                    function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                    Keys.onReturnPressed: event => acceptInput(event)
                    Keys.onEnterPressed: function(event) {
                        optionList.forceActiveFocus(Qt.TabFocusReason)
                        event.accepted = true
                    }

                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        width: categoryList.width
                        height: 68 * root.uiScale
                        radius: Math.max(7 * root.uiScale, Theme.cornerRadius)
                        color: categoryList.currentIndex === index
                               ? root.alpha(Theme.accent, 0.16)
                               : root.alpha(Theme.foreground, 0.04)
                        border.width: 1
                        border.color: root.alpha(Theme.foreground, 0.12)

                        FocusRing {
                            shown: categoryList.activeFocus && categoryList.currentIndex === index
                            thickness: 3 * root.uiScale
                        }

                        Text {
                            anchors.left: parent.left
                            anchors.leftMargin: 22 * root.uiScale
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.label
                            color: categoryList.currentIndex === index
                                   ? Theme.brightForeground : Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: 16 * root.uiScale
                            font.weight: Font.DemiBold
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                categoryList.currentIndex = index
                                categoryList.forceActiveFocus(Qt.MouseFocusReason)
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.preferredWidth: Math.max(1, root.uiScale)
                    Layout.fillHeight: true
                    color: root.alpha(Theme.foreground, 0.12)
                }

                ListView {
                    id: optionList
                    objectName: "couchBrowseOptions"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    model: root.optionModel
                    spacing: 8 * root.uiScale
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    function navigateLeftInput(event) {
                        categoryList.forceActiveFocus(Qt.TabFocusReason)
                        event.accepted = true
                    }
                    function controllerLeft() { const action = { accepted: false }; navigateLeftInput(action); return action.accepted }
                    function secondaryAction() { root.toggleSourceOption(currentIndex) }

                    Keys.onLeftPressed: event => navigateLeftInput(event)

                    function navigateUpInput(event) {
                        if (currentIndex === 0) {
                            doneButton.forceActiveFocus(Qt.TabFocusReason)
                            event.accepted = true
                        } else {
                            event.accepted = false
                        }
                    }
                    function controllerUp() { const action = { accepted: false }; navigateUpInput(action); return action.accepted }
                    Keys.onUpPressed: event => navigateUpInput(event)

                    function acceptInput(event) {
                        if (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) root.toggleSourceOption(currentIndex)
                        else root.applyOption(currentIndex)
                        event.accepted = true
                    }
                    function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                    Keys.onReturnPressed: event => acceptInput(event)
                    Keys.onEnterPressed: function(event) {
                        if (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) root.toggleSourceOption(currentIndex)
                        else root.applyOption(currentIndex)
                        event.accepted = true
                    }

                    delegate: Rectangle {
                        id: optionDelegate
                        required property int index
                        required property var modelData
                        readonly property bool selected:
                            root.isSelected(root.categories[root.categoryIndex].kind,
                                            modelData.value)
                        width: optionList.width
                        height: 64 * root.uiScale
                        radius: Math.max(7 * root.uiScale, Theme.cornerRadius)
                        color: optionList.currentIndex === index
                               ? root.alpha(Theme.accent, 0.15)
                               : selected ? root.alpha(Theme.foreground, 0.075)
                                          : root.alpha(Theme.foreground, 0.035)
                        border.width: 1
                        border.color: selected ? root.alpha(Theme.accent, 0.5)
                                               : root.alpha(Theme.foreground, 0.1)

                        FocusRing {
                            shown: optionList.activeFocus && optionList.currentIndex === index
                            thickness: 3 * root.uiScale
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 22 * root.uiScale
                            anchors.rightMargin: 22 * root.uiScale

                            Text {
                                Layout.fillWidth: true
                                text: modelData.label
                                textFormat: Text.PlainText
                                color: Theme.brightForeground
                                font.family: Theme.fontFamily
                                font.pixelSize: 16 * root.uiScale
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Text {
                                visible: optionDelegate.selected
                                text: "✓"
                                color: Theme.accent
                                font.pixelSize: 22 * root.uiScale
                                font.weight: Font.Bold
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                optionList.currentIndex = index
                                root.applyOption(index)
                                optionList.forceActiveFocus(Qt.MouseFocusReason)
                            }
                        }
                    }
                }
            }
        }

        Text {
            Layout.alignment: Qt.AlignRight
            text: Controller.primaryGlyph + "  SELECT     "
                  + Controller.backGlyph + "  CLOSE"
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: 12 * root.uiScale
            font.weight: Font.DemiBold
        }
    }

    Component.onCompleted: {
        rebuildOptions()
        Qt.callLater(focusPanel)
    }
}
