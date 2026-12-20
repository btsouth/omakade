import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Compact Decky-style System Quick Controls sub-view inside the in-game guide:
// Power Profile, Night Light, and Display Brightness. Up/Down select row,
// Left/Right or A adjust, B returns to the main card.
Column {
  id: view

  property var g
  readonly property var sys: g.system || ({})
  readonly property var rows: g.systemRows || []

  spacing: g.sized(Style.space(14))

  SectionHead {
    g: view.g
    width: parent.width
    text: "SYSTEM"
    value: view.sys.holdActive ? "Game Mode hold" : ""
  }

  Column {
    width: parent.width
    spacing: view.g.sized(Style.space(10))

    Repeater {
      model: view.rows
      Rectangle {
        required property string modelData
        readonly property bool selected: view.g.systemCursor === modelData
        readonly property var spec: view.g.systemSpec(modelData)
        width: parent.width
        height: view.g.sized(Style.space(52))
        radius: view.g.sized(Style.radiusSmall)
        color: selected ? Util.alpha(view.g.selectedTone, 0.14) : view.g.fill
        border.width: selected ? 2 : 1
        border.color: selected ? view.g.accentInk : view.g.edge

        MouseArea {
          anchors.fill: parent
          onClicked: {
            view.g.systemCursor = modelData
            view.g.systemAct(modelData, 1)
          }
        }

        Item {
          anchors.fill: parent
          anchors.leftMargin: view.g.sized(Style.space(16))
          anchors.rightMargin: view.g.sized(Style.space(16))

          Text {
            id: iconText
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: spec.icon || ""
            color: selected ? view.g.accentInk : view.g.text
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.icon)
          }
          Text {
            id: valText
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: spec.value || ""
            color: selected ? view.g.accentInk : view.g.dim
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.body)
          }
          Text {
            anchors.left: iconText.right
            anchors.leftMargin: view.g.sized(Style.space(12))
            anchors.right: valText.text.length > 0 ? valText.left : parent.right
            anchors.rightMargin: valText.text.length > 0 ? view.g.sized(Style.space(12)) : 0
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: spec.label || modelData
            color: view.g.text
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.title)
          }
        }
      }
    }
  }

  Row {
    anchors.horizontalCenter: parent.horizontalCenter
    spacing: view.g.sized(Style.space(12))

    Text {
      anchors.verticalCenter: parent.verticalCenter
      textFormat: Text.PlainText
      text: "Left / Right adjust"
      color: view.g.quiet
      font.family: view.g.fontFamily
      font.pixelSize: view.g.sized(Style.font.small)
    }

    Rectangle {
      anchors.verticalCenter: parent.verticalCenter
      implicitWidth: backLabel.implicitWidth + view.g.sized(Style.space(24))
      implicitHeight: view.g.sized(Style.space(32))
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
}
