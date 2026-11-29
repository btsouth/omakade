import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ActionMenu {
    id: panel
    // The overlay shows a second instance over the game, so its controls carry a prefix to
    // keep them apart from the in-window ones in the object tree.
    property string namePrefix: ""
    // True when this instance lives on the Game Mode overlay surface: the first entry returns
    // to the game rather than the library, and the stop dialog opens without the gap that
    // would otherwise hide the overlay between the two menus.
    property bool overlayMode: false
    // The overlay opened over the library, not a game, so its first entry goes back there.
    property bool fromLibrary: false
    objectName: namePrefix + "gameModeControls"
    title: "GAME MODE"
    fixedHeader: true
    showCloseButton: false
    showHeaderCloseButton: false
    preferredWidth: 520
    headerTextScale: textScale
    initialFocus: restartSteamFirst ? restartSteamButton : backButton
    readonly property var liveGames: typeof GameStop !== "undefined" && GameStop ? GameStop.runningGames : []
    readonly property bool scanning: typeof GameStop !== "undefined" && GameStop && GameStop.scanning
    property int workspaceGames: 0
    readonly property bool untrackedGame: (Launcher.gameRunning || workspaceGames > 0)
                                         && liveGames.length === 0
    readonly property real textScale: host.couchMode ? Math.max(1, Math.min(2, host.height / 900)) : 1
    // Steam signed out, such as when the account signed in on another computer, and its
    // Refresh Sign In window wants a password or QR code. A restart usually signs it back in
    // from the saved login, with nothing to type.
    readonly property bool steamRestarting: typeof SteamSignIn !== "undefined" && SteamSignIn !== null
                                            && SteamSignIn.restarting
    readonly property bool steamSignIn: steamRestarting
                                        || (typeof SteamSignIn !== "undefined" && SteamSignIn !== null
                                            && SteamSignIn.open)
    // With a game running, A still means Back to Game, as it always did: a restart would
    // close the game. Restart Steam comes first only once Omakade found no game, and a game
    // found after the controls opened takes focus back to Back.
    property bool steamSignInNoGame: false
    readonly property bool restartSteamFirst: steamSignInNoGame && steamSignIn && !steamRestarting
                                              && (!overlayMode || fromLibrary)
                                              && liveGames.length === 0 && !untrackedGame
    onRestartSteamFirstChanged: {
        if (opened && !restartSteamFirst && restartSteamButton.activeFocus)
            host.focusWithin(contentItem, true, backButton)
    }
    signal restartSteamRequested()

    function refreshGames() {
        if (typeof GameStop !== "undefined" && GameStop) GameStop.refreshLiveGames()
    }
    function openControls() {
        workspaceGames = 0
        open()
        refreshGames()
        GameMode.refresh()
        GameMode.checkWorkspace()
    }
    // Closes this panel and the stop dialog it may have opened, so the overlay surface can
    // hide without leaving either of them thinking they are still open.
    function closeAll() {
        stopAndLeave.close()
        powerOffConfirm.close()
        panel.close()
    }
    function ownsMenu(menu) {
        return menu === panel || menu === stopAndLeave || menu === powerOffConfirm
    }
    // Game Mode has no bar and often no keyboard, so the pad is the only way to put the
    // computer away. Never offered in test runs.
    readonly property bool powerAvailable: typeof SystemPower !== "undefined" && SystemPower !== null
                                           && SystemPower.available

    ActionMenu {
        id: powerOffConfirm
        objectName: panel.namePrefix + "gameModePowerOffConfirm"
        host: panel.host
        anchorItem: panel.anchorItem
        title: "POWER OFF"
        fixedHeader: true
        showCloseButton: false
        showHeaderCloseButton: false
        preferredWidth: 460
        headerTextScale: panel.textScale
        // The answer that changes nothing.
        initialFocus: powerOffCancel
        onClosed: Qt.callLater(panel.host.focusCurrentSurface)
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: panel.liveGames.length > 0
                  ? "Turn off this computer? Running games close, and anything they have not saved is lost."
                  : "Turn off this computer?"
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: 14 * panel.textScale
        }
        MenuAction {
            id: powerOffCancel
            objectName: panel.namePrefix + "gameModePowerOffCancel"
            text: "CANCEL"
            onClicked: powerOffConfirm.close()
        }
        MenuAction {
            objectName: panel.namePrefix + "gameModePowerOffYes"
            text: "POWER OFF"
            onClicked: {
                powerOffConfirm.close()
                SystemPower.powerOff()
            }
        }
    }

    GameStopPanel {
        id: stopAndLeave
        namePrefix: panel.namePrefix + "gameMode"
        host: panel.host
        anchorItem: panel.anchorItem
        leaveGameModeAfterStop: true
    }

    Timer {
        interval: 2000
        running: panel.opened
        repeat: true
        onTriggered: panel.refreshGames()
    }
    Connections {
        target: panel
        function onClosed() { Qt.callLater(panel.host.focusCurrentSurface) }
    }
    Connections {
        target: GameMode
        function onWorkspaceChecked(otherWindows, possibleGames) { panel.workspaceGames = possibleGames }
    }

    Text {
        Layout.fillWidth: true
        text: GameMode.sessionDisplayLabel
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: 16 * panel.textScale
        font.weight: Font.DemiBold
        color: Theme.foreground
    }
    Text {
        Layout.fillWidth: true
        text: "Sound: " + GameMode.sessionSoundLabel
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: 12 * panel.textScale
        color: Theme.mutedText
    }
    Text {
        textFormat: Text.PlainText
        Layout.fillWidth: true
        text: GameMode.statusText || (panel.scanning ? "Checking running games…" : panel.liveGames.length > 0
              ? panel.liveGames.map(game => game.title || game.appId).join(", ")
                + (panel.liveGames.length === 1 ? " is running." : " are running.")
              : panel.untrackedGame
                ? "Game activity is detected, but no safe stop target is available."
                : "Your display, sound and notification changes will be restored when you leave.")
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: 12 * panel.textScale
        color: Theme.foreground
    }
    Text {
        objectName: panel.namePrefix + "gameModeSteamSignInText"
        visible: panel.steamSignIn
        Layout.fillWidth: true
        text: panel.steamRestarting
              ? "Restarting Steam…"
              : "Steam signed out and is asking you to sign in again. Restarting Steam usually "
                + "signs it back in on its own. Steam games that are running close."
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: 14 * panel.textScale
        font.weight: Font.DemiBold
        color: Theme.foreground
    }
    MenuAction {
        id: restartSteamButton
        objectName: panel.namePrefix + "gameModeRestartSteamButton"
        text: "RESTART STEAM"
        visible: panel.steamSignIn
        enabled: !panel.steamRestarting
        onClicked: {
            panel.close()
            panel.restartSteamRequested()
        }
    }
    MenuAction {
        id: backButton
        objectName: panel.namePrefix + "gameModeBackButton"
        text: panel.overlayMode && !panel.fromLibrary ? "BACK TO GAME" : "BACK TO LIBRARY"
        enabled: !GameMode.busy
        onClicked: panel.close()
    }
    MenuAction {
        objectName: panel.namePrefix + "gameModeStopAndLeaveButton"
        text: "STOP GAMES AND LEAVE…"
        visible: panel.liveGames.length > 0
        enabled: !GameMode.busy && !panel.scanning
        // On the overlay the stop dialog must open in the same call: closing this panel first
        // would let the overlay hide before the confirmation appears.
        onClicked: panel.overlayMode ? stopAndLeave.beginAll() : panel.invoke(stopAndLeave.beginAll)
    }
    MenuAction {
        id: leaveButton
        objectName: panel.namePrefix + "gameModeLeaveButton"
        text: "RETURN TO DESKTOP"
        enabled: !GameMode.busy && GameMode.active
        onClicked: {
            GameMode.park()
            panel.close()
        }
    }
    MenuAction {
        objectName: panel.namePrefix + "gameModeEndButton"
        text: "END GAME MODE"
        visible: panel.liveGames.length === 0
        enabled: !GameMode.busy && !panel.scanning
        onClicked: {
            panel.close()
            if (GameMode.inPlace) Preferences.couchModeEnabled = false
            GameMode.exit()
        }
    }
    MenuAction {
        objectName: panel.namePrefix + "gameModeSleepButton"
        text: "SLEEP"
        visible: panel.powerAvailable
        enabled: !GameMode.busy
        // Sleep keeps every game as it is, so it needs no question.
        onClicked: {
            panel.closeAll()
            SystemPower.suspend()
        }
    }
    MenuAction {
        objectName: panel.namePrefix + "gameModePowerOffButton"
        text: "POWER OFF…"
        visible: panel.powerAvailable
        enabled: !GameMode.busy
        // On the overlay the question must open in the same call, as Stop Games does.
        onClicked: panel.overlayMode ? powerOffConfirm.open() : panel.invoke(function() { powerOffConfirm.open() })
    }
    Text {
        Layout.fillWidth: true
        text: "Return to Desktop keeps your library, selection and place in the session. "
              + "Super + Ctrl + G resumes it. Running games stay on their workspace with sound muted; "
              + "gameplay may continue unless the game pauses itself. Ending Game Mode restores the desktop "
              + "and releases the session; it only stops games through Stop Games and Leave."
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: 11 * panel.textScale
        color: Theme.mutedText
    }
}
