import QtQuick

// Marks a game that is running now. Opaque, like the status pill, so it reads on any artwork.
Rectangle {
    id: badge
    objectName: "runningBadge"
    property real uiScale: 1
    // The room the badge may take; the label elides below it.
    property real maxWidth: 200
    height: UiMetrics.caption * uiScale + 14 * uiScale
    width: Math.min(label.implicitWidth + 20 * uiScale, maxWidth)
    radius: Math.ceil(height / 2)
    color: Theme.green
    border.color: Qt.rgba(Theme.brightForeground.r, Theme.brightForeground.g, Theme.brightForeground.b, 0.20)
    Accessible.ignored: true

    Text {
        id: label
        anchors.centerIn: parent
        width: Math.min(implicitWidth, parent.width - 12 * badge.uiScale)
        text: "● RUNNING"
        textFormat: Text.PlainText
        // readableOn reads theme colors the binding cannot see, so name them here.
        color: {
            Theme.brightForeground
            Theme.darkerBackground
            return Theme.readableOn(badge.color)
        }
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.caption * badge.uiScale
        font.weight: Font.Bold
        font.letterSpacing: 0.5
        elide: Text.ElideRight
    }
}
