import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Read-only Personal Notes sub-view inside the in-game guide.
// Up/Down scroll long notes with controller or keyboard; Back returns to the main card.
// Notes are strictly local and never sent to Ask AI or Discord.
Column {
  id: view

  property var g
  readonly property string noteText: (g.game && g.game.note) ? String(g.game.note) : ""

  spacing: g.sized(Style.space(14))

  SectionHead {
    g: view.g
    width: parent.width
    text: "NOTES"
    value: "Read-only"
  }

  Rectangle {
    width: parent.width
    height: Math.min(view.g.sized(Style.space(320)), Math.max(view.g.sized(Style.space(120)), noteBody.implicitHeight + view.g.sized(Style.space(28))))
    radius: view.g.sized(Style.radiusSmall)
    color: view.g.fill
    border.width: 1
    border.color: view.g.edge
    clip: true

    Flickable {
      id: noteFlick
      anchors.fill: parent
      anchors.margins: view.g.sized(Style.space(14))
      contentWidth: width
      contentHeight: noteBody.implicitHeight
      boundsBehavior: Flickable.StopAtBounds
      clip: true

      property int scrollStep: view.g.sized(Style.space(64))
      onContentHeightChanged: contentY = 0

      Connections {
        target: view.g
        function onNotesScrollRequested(delta) {
          var maxY = Math.max(0, noteFlick.contentHeight - noteFlick.height)
          noteFlick.contentY = Math.max(0, Math.min(maxY, noteFlick.contentY + delta * noteFlick.scrollStep))
        }
      }

      Text {
        id: noteBody
        width: noteFlick.width
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        text: view.noteText
        color: view.g.text
        font.family: view.g.fontFamily
        font.pixelSize: view.g.sized(Style.font.body)
        lineHeight: 1.35
      }
    }
  }

  Rectangle {
    anchors.horizontalCenter: parent.horizontalCenter
    implicitWidth: backLabel.implicitWidth + view.g.sized(Style.space(28))
    implicitHeight: view.g.sized(Style.space(34))
    radius: view.g.sized(Style.radiusSmall)
    color: backMouse.containsMouse ? Util.alpha(view.g.selectedTone, 0.14) : view.g.fill
    border.width: 1
    border.color: backMouse.containsMouse ? view.g.accentInk : view.g.edge

    Text {
      id: backLabel
      anchors.centerIn: parent
      textFormat: Text.PlainText
      text: view.g.buttons[1] + " Back"
      color: backMouse.containsMouse ? view.g.accentInk : view.g.dim
      font.family: view.g.fontFamily
      font.pixelSize: view.g.sized(Style.font.small)
    }

    MouseArea {
      id: backMouse
      anchors.fill: parent
      hoverEnabled: true
      cursorShape: Qt.PointingHandCursor
      onClicked: view.g.back()
    }
  }
}
