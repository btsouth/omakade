import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "UserDates.js" as UserDates

ActionMenu {
        id: saveBackupsMenu
        property string namePrefix: ""
        property string gameTitle: ""
        property string sourceLabel: ""
        objectName: namePrefix + "saveBackupsMenu"
        function storageSizeText(value) { return value < 1024*1024 ? (value/1024).toFixed(1)+" KiB" : (value/(1024*1024)).toFixed(1)+" MiB" }
        showCloseButton: false
        title: "SAVE BACKUPS"
        fixedHeader: true
        preferredWidth: 460
        property string pendingVersion: ""
        property bool pendingShared: false
        property bool pendingDelete: false
        property string pendingLabel: ""
        property bool pendingKeep: false
        property bool pendingLudusaviRestore: false
        property bool syncConflict: false
        onOpened: {
            syncConflict = typeof SaveBackups !== "undefined" && SaveBackups.hasSyncConflictForSelected()
        }
        onClosed: {
            pendingVersion = ""
            pendingDelete = false
            pendingLabel = ""
            pendingKeep = false
            pendingLudusaviRestore = false
            syncConflict = false
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: saveBackupsMenu.gameTitle.length > 0
            text: "Saves for " + saveBackupsMenu.gameTitle
                  + (saveBackupsMenu.sourceLabel ? " · " + saveBackupsMenu.sourceLabel : "")
            color: Theme.brightForeground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body
            font.weight: Font.DemiBold
            wrapMode: Text.Wrap
        }
        Text {
            Layout.fillWidth: true
            text: "Backup destination: " + SaveBackups.backupRoot
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting
            wrapMode: Text.WrapAnywhere
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: 12
            lineHeight: 1.2
            text: "Automatic snapshots made before launch. Keep up to " + SaveBackups.retention + " versions. Lower limits require reviewed cleanup. Save states are not included."
        }
        Text {
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: 12
            font.weight: Font.DemiBold
            text: typeof SaveBackups !== "undefined" ? SaveBackups.message : ""
        }
        Text {
            Layout.fillWidth: true
            visible: typeof SaveBackups !== "undefined" && SaveBackups.versions.length > 0
            wrapMode: Text.Wrap
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: 12
            text: SaveBackups.versions.length + (SaveBackups.versions.length === 1 ? " backup" : " backups")
                  + "  ·  " + saveBackupsMenu.storageSizeText(SaveBackups.storageBytes)
        }
        Text {
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion !== "" && saveBackupsMenu.pendingShared
            wrapMode: Text.Wrap
            color: Theme.yellow
            font.family: Theme.fontFamily
            font.pixelSize: 12
            font.weight: Font.DemiBold
            text: "SHARED STORAGE · This may also change saves for other games or profiles."
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion !== ""
            wrapMode: Text.Wrap
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: 12
            lineHeight: 1.2
            text: (saveBackupsMenu.pendingDelete ? "Delete backup from " : "Restore backup from ")
                  + saveBackupsMenu.pendingLabel + " for "
                  + (saveBackupsMenu.gameTitle || "this game") + "? "
                  + (saveBackupsMenu.pendingDelete
                     ? "This cannot be undone. Your current save will not change."
                     : "Close the emulator first. Your current saves will be backed up before anything changes.")
        }
        MenuAction {
            id: cancelSaveRestore
            objectName: saveBackupsMenu.namePrefix + "cancelSaveRestore"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion !== ""
            text: saveBackupsMenu.pendingDelete ? "BACK" : "CANCEL"
            onClicked: {
                if (saveBackupsMenu.pendingDelete) {
                    saveBackupsMenu.pendingDelete = false
                    Qt.callLater(cancelSaveRestore.forceActiveFocus)
                } else {
                    saveBackupsMenu.pendingVersion = ""
                    saveBackupsMenu.doneControl.forceActiveFocus()
                }
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "deleteSaveBackup"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion !== "" && !saveBackupsMenu.pendingDelete
            text: "DELETE BACKUP…"
            onClicked: {
                saveBackupsMenu.pendingDelete = true
                Qt.callLater(cancelSaveRestore.forceActiveFocus)
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "confirmSaveRestore"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion !== ""
            text: saveBackupsMenu.pendingDelete ? "DELETE BACKUP" : "RESTORE THIS SAVE"
            destructive: saveBackupsMenu.pendingDelete
            onClicked: {
                if (saveBackupsMenu.pendingDelete)
                    SaveBackups.deleteVersion(saveBackupsMenu.pendingVersion)
                else
                    SaveBackups.restore(saveBackupsMenu.pendingVersion)
                saveBackupsMenu.pendingVersion = ""
                saveBackupsMenu.pendingDelete = false
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "createSaveBackup"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion === "" && !saveBackupsMenu.pendingKeep
                     && typeof SaveBackups !== "undefined" && SaveBackups.canSnapshot
            text: "BACK UP NOW"
            onClicked: {
                SaveBackups.snapshotSelected()
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "syncSavesNow"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion === "" && !saveBackupsMenu.pendingKeep
                     && !saveBackupsMenu.syncConflict
                     && typeof Preferences !== "undefined" && Preferences.saveSyncEnabled
                     && Preferences.saveSyncFolder !== ""
                     && typeof SaveBackups !== "undefined" && SaveBackups.canSnapshot
            text: "SYNC SAVES NOW"
            onClicked: {
                const res = SaveBackups.syncSelected(saveBackupsMenu.gameTitle, false)
                saveBackupsMenu.syncConflict = res.status === "conflict"
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "syncKeepLocal"
            Layout.fillWidth: true
            visible: saveBackupsMenu.syncConflict
            text: "CONFLICT: KEEP LOCAL (PUSH)"
            onClicked: {
                const res = SaveBackups.resolveSyncConflict(saveBackupsMenu.gameTitle, true, false)
                if (res.status !== "conflict") saveBackupsMenu.syncConflict = false
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "syncKeepRemote"
            Layout.fillWidth: true
            visible: saveBackupsMenu.syncConflict
            text: "CONFLICT: KEEP REMOTE (PULL)"
            onClicked: {
                const res = SaveBackups.resolveSyncConflict(saveBackupsMenu.gameTitle, false, false)
                if (res.status !== "conflict") saveBackupsMenu.syncConflict = false
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "ludusaviBackup"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion === "" && !saveBackupsMenu.pendingKeep
                     && !saveBackupsMenu.pendingLudusaviRestore
                     && typeof SaveBackups !== "undefined" && SaveBackups.ludusaviAvailable
                     && saveBackupsMenu.gameTitle.length > 0
            enabled: typeof SaveBackups === "undefined" || !SaveBackups.ludusaviBusy
            text: typeof SaveBackups !== "undefined" && SaveBackups.ludusaviBusy
                  ? "LUDUSAVI RUNNING…" : "BACK UP PC SAVES (LUDUSAVI)"
            onClicked: {
                SaveBackups.ludusaviBackup(saveBackupsMenu.gameTitle)
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "ludusaviRestore"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion === "" && !saveBackupsMenu.pendingKeep
                     && !saveBackupsMenu.pendingLudusaviRestore
                     && typeof SaveBackups !== "undefined" && SaveBackups.ludusaviAvailable
                     && saveBackupsMenu.gameTitle.length > 0
            enabled: typeof SaveBackups === "undefined" || !SaveBackups.ludusaviBusy
            text: "RESTORE PC SAVES (LUDUSAVI)…"
            onClicked: {
                saveBackupsMenu.pendingLudusaviRestore = true
                Qt.callLater(cancelLudusaviRestore.forceActiveFocus)
            }
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingLudusaviRestore
            wrapMode: Text.Wrap
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: 12
            lineHeight: 1.2
            text: "Restore PC saves for " + (saveBackupsMenu.gameTitle || "this game")
                  + " from Ludusavi? Close the game first. This will overwrite the current PC save files."
        }
        MenuAction {
            id: cancelLudusaviRestore
            objectName: saveBackupsMenu.namePrefix + "cancelLudusaviRestore"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingLudusaviRestore
            text: "CANCEL"
            onClicked: {
                saveBackupsMenu.pendingLudusaviRestore = false
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "confirmLudusaviRestore"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingLudusaviRestore
            text: "RESTORE PC SAVES"
            destructive: true
            onClicked: {
                SaveBackups.ludusaviRestore(saveBackupsMenu.gameTitle)
                saveBackupsMenu.pendingLudusaviRestore = false
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion === "" && !saveBackupsMenu.pendingKeep
                     && typeof SaveBackups !== "undefined" && SaveBackups.recoveryPending
            text: "RETRY SAVE RECOVERY"
            onClicked: {
                SaveBackups.retryRecovery()
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "keepCurrentSaves"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingVersion === "" && !saveBackupsMenu.pendingKeep
                     && typeof SaveBackups !== "undefined" && SaveBackups.recoveryPending
            text: "KEEP CURRENT SAVES…"
            onClicked: {
                saveBackupsMenu.pendingKeep = true
                Qt.callLater(cancelKeepCurrentSaves.forceActiveFocus)
            }
        }
        Text {
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingKeep
            wrapMode: Text.Wrap
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: 12
            lineHeight: 1.2
            text: "Keep the current saves as they are? An unfinished restore may have left a mix of "
                  + "old and new save files. Recovery will stop, and its copies will be moved to "
                  + "sets/recovery-archive in the backup destination, not deleted."
        }
        MenuAction {
            id: cancelKeepCurrentSaves
            objectName: saveBackupsMenu.namePrefix + "cancelKeepCurrentSaves"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingKeep
            text: "CANCEL"
            onClicked: {
                saveBackupsMenu.pendingKeep = false
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        MenuAction {
            objectName: saveBackupsMenu.namePrefix + "confirmKeepCurrentSaves"
            Layout.fillWidth: true
            visible: saveBackupsMenu.pendingKeep
            text: "KEEP CURRENT SAVES"
            onClicked: {
                SaveBackups.keepCurrentSaves()
                saveBackupsMenu.pendingKeep = false
                saveBackupsMenu.doneControl.forceActiveFocus()
            }
        }
        Repeater {
            model: typeof SaveBackups !== "undefined" ? SaveBackups.versions : []
            MenuAction {
                required property var modelData
                required property int index
                objectName: saveBackupsMenu.namePrefix + "saveBackupVersion_" + index
                Layout.fillWidth: true
                visible: saveBackupsMenu.pendingVersion === "" && !saveBackupsMenu.pendingKeep
                text: UserDates.format(new Date(modelData.createdAt), "datetime")
                      + "  ·  " + saveBackupsMenu.storageSizeText(modelData.bytes)
                      + (modelData.shared === true ? "  ·  SHARED" : "")
                onClicked: {
                    saveBackupsMenu.pendingShared = modelData.shared === true
                    saveBackupsMenu.pendingDelete = false
                    saveBackupsMenu.pendingVersion = modelData.id
                    saveBackupsMenu.pendingLabel = UserDates.format(new Date(modelData.createdAt), "datetime")
                    Qt.callLater(cancelSaveRestore.forceActiveFocus)
                }
            }
        }
    }
