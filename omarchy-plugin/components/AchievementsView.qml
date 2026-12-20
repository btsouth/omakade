import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Scrollable achievements sub-view inside the in-game guide.
// Up/Down scroll the list, B returns to the main card on the Achievements row.
Column {
  id: view

  property var g
  readonly property var achievements: (g.game && g.game.achievements) || ({})
  readonly property var items: achievements.items || []
  readonly property int total: Number(achievements.total || items.length || 0)
  readonly property int unlocked: Number(achievements.unlocked || 0)
  readonly property bool truncated: !!achievements.truncated

  spacing: g.sized(Style.space(14))

  SectionHead {
    g: view.g
    width: parent.width
    text: "ACHIEVEMENTS"
    value: view.unlocked + " / " + view.total
  }

  Text {
    visible: view.truncated
    width: parent.width
    textFormat: Text.PlainText
    wrapMode: Text.Wrap
    text: "Showing first " + view.items.length + " of " + view.total + " achievements"
    color: view.g.quiet
    font.family: view.g.fontFamily
    font.pixelSize: view.g.sized(Style.font.small)
  }

  ListView {
    id: list
    width: parent.width
    height: Math.min(contentHeight, view.g.sized(Style.space(420)))
    clip: true
    spacing: view.g.sized(Style.space(8))
    model: view.items
    currentIndex: Math.max(0, Math.min(view.g.achievementsIndex, Math.max(0, view.items.length - 1)))
    onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

    delegate: Rectangle {
      required property var modelData
      required property int index
      readonly property bool selected: index === list.currentIndex
      readonly property bool unlockedItem: !!modelData.unlocked
      readonly property bool hiddenLocked: !!modelData.hidden && !unlockedItem
      width: list.width
      height: rowContent.implicitHeight + view.g.sized(Style.space(16))
      radius: view.g.sized(Style.radiusSmall)
      color: selected ? Util.alpha(view.g.selectedTone, 0.14) : view.g.fill
      border.width: selected ? 2 : 1
      border.color: selected ? view.g.accentInk : view.g.edge

      Column {
        id: rowContent
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: view.g.sized(Style.space(12))
        anchors.rightMargin: view.g.sized(Style.space(12))
        spacing: view.g.sized(Style.space(4))

        Item {
          id: headerRow
          width: parent.width
          implicitHeight: Math.max(iconText.implicitHeight, titleText.implicitHeight, metaText.implicitHeight)

          Text {
            id: iconText
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: unlockedItem ? "\u{f012c}" : "\u{f033e}"
            color: unlockedItem ? view.g.accentInk : view.g.quiet
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.body)
          }
          Text {
            id: metaText
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            text: modelData.when ? modelData.when
                  : (modelData.rarity > 0 ? Number(modelData.rarity).toFixed(1) + "%" : "")
            color: view.g.quiet
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.small)
          }
          Text {
            id: titleText
            anchors.left: iconText.right
            anchors.leftMargin: view.g.sized(Style.space(8))
            anchors.right: metaText.text.length > 0 ? metaText.left : parent.right
            anchors.rightMargin: metaText.text.length > 0 ? view.g.sized(Style.space(10)) : 0
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: modelData.title || ""
            color: unlockedItem ? view.g.text : view.g.dim
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.body)
            font.weight: unlockedItem ? Font.DemiBold : Font.Normal
          }
        }

        Text {
          width: parent.width
          textFormat: Text.PlainText
          wrapMode: Text.Wrap
          text: hiddenLocked ? "Hidden achievement" : (modelData.description || "")
          visible: text.length > 0
          color: view.g.quiet
          font.family: view.g.fontFamily
          font.pixelSize: view.g.sized(Style.font.small)
        }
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
