import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Dedicated Ask subview inside the in-game guide.
// Supports quick follow-up questions (text-only), taking a fresh screenshot,
// web lookup (Claude Code), saving the latest answer to local Notes, and clearing.
Column {
  id: view

  property var g
  readonly property var ask: g.ask || ({})
  readonly property var turns: (ask.turns && ask.turns.length) ? ask.turns : []
  readonly property bool hasFailure: !g.asking && ask.state === "failed" && !!ask.text
  readonly property string lastAssistantText: {
    for (var i = turns.length - 1; i >= 0; i--) {
      if (turns[i] && turns[i].role === "assistant" && turns[i].text)
        return String(turns[i].text)
    }
    if (ask.state === "answer" && ask.text) return String(ask.text)
    return ""
  }
  readonly property var actions: {
    var list = ["newshot"]
    if (g.showLookup) list.push("lookup")
    if (!g.asking && lastAssistantText.length > 0) list.push("savenote")
    if (turns.length > 0 || hasFailure || g.asking) list.push("clear")
    return list
  }
  readonly property var allStops: ["input"].concat(actions)
  readonly property string sessionKey: {
    var tok = g.backend ? String(g.backend.token || "") : ""
    var gm = g.game || ({})
    return tok + "|" + String(gm.pid || "") + "|" + String(gm.source || "") + "|" + String(gm.title || "")
  }
  onSessionKeyChanged: {
    followUpInput.text = ""
    followUpInput.focus = false
    if (view.g) view.g.askTyping = false
  }

  function actionLabel(key) {
    switch (key) {
    case "newshot": return "New shot"
    case "lookup": return "Look it up"
    case "savenote": return "Save to Notes"
    case "clear": return "Clear"
    }
    return key
  }

  function triggerAction(key) {
    if (key === "input") {
      followUpInput.forceActiveFocus()
    } else if (key === "newshot") {
      if (view.g.asking || view.g.capturing) return
      var q = followUpInput.text.trim()
      followUpInput.text = ""
      followUpInput.focus = false
      view.g.focusKeys()
      view.g.act("ask", {mode: "next", question: q})
    } else if (key === "lookup") {
      if (view.g.showLookup) view.g.act("ask", "lookup")
    } else if (key === "savenote") {
      if (!view.g.asking && view.lastAssistantText.length > 0)
        view.g.act("ask-save-note", {text: view.lastAssistantText})
    } else if (key === "clear") {
      followUpInput.text = ""
      view.g.act("ask-clear")
    }
  }

  function submitFollowUp() {
    var q = followUpInput.text.trim()
    if (!q || view.g.asking) return
    followUpInput.text = ""
    view.g.act("ask", {mode: "followup", question: q})
  }

  onVisibleChanged: {
    if (!visible) {
      followUpInput.focus = false
      view.g.askTyping = false
    } else {
      if (view.allStops.indexOf(view.g.askCursor) < 0 && view.allStops.length > 0)
        view.g.askCursor = view.allStops[0]
      Qt.callLater(function() {
        var maxY = Math.max(0, threadFlick.contentHeight - threadFlick.height)
        threadFlick.contentY = maxY
      })
    }
  }

  onAllStopsChanged: {
    if (view.allStops.indexOf(view.g.askCursor) < 0)
      view.g.askCursor = view.allStops.length > 0 ? view.allStops[0] : ""
  }

  Connections {
    target: view.g
    function onAskActionTriggered(key) {
      if (view.visible) view.triggerAction(key)
    }
    function onAskFocusInputRequested(initialText) {
      if (!view.visible) return
      view.g.askCursor = "input"
      followUpInput.forceActiveFocus()
      if (initialText && initialText.length > 0 && followUpInput.text.length < followUpInput.maximumLength) {
        followUpInput.text = (followUpInput.text + initialText).slice(0, followUpInput.maximumLength)
        followUpInput.cursorPosition = followUpInput.text.length
      }
    }
    function onAskExitTypingRequested() {
      followUpInput.focus = false
      view.g.askTyping = false
      view.g.focusKeys()
    }
  }

  spacing: g.sized(Style.space(12))

  SectionHead {
    g: view.g
    width: parent.width
    text: "ASK"
    value: [view.ask.agent, view.g.askAge].filter(function(v) { return !!v }).join(" \u00b7 ")
  }

  // Scrollable conversation thread.
  Rectangle {
    width: parent.width
    height: Math.min(view.g.sized(Style.space(260)),
                     Math.max(view.g.sized(Style.space(104)),
                              threadCol.implicitHeight + view.g.sized(Style.space(24))))
    radius: view.g.sized(Style.radiusSmall)
    color: view.g.fill
    border.width: 1
    border.color: view.g.edge
    clip: true

    Flickable {
      id: threadFlick
      anchors.fill: parent
      anchors.margins: view.g.sized(Style.space(12))
      contentWidth: width
      contentHeight: threadCol.implicitHeight
      boundsBehavior: Flickable.StopAtBounds
      clip: true

      property int scrollStep: view.g.sized(Style.space(64))

      onContentHeightChanged: {
        var maxY = Math.max(0, contentHeight - height)
        contentY = maxY
      }

      Connections {
        target: view.g
        function onAskScrollRequested(delta) {
          var maxY = Math.max(0, threadFlick.contentHeight - threadFlick.height)
          threadFlick.contentY = Math.max(0, Math.min(maxY, threadFlick.contentY + delta * threadFlick.scrollStep))
        }
      }

      Column {
        id: threadCol
        width: threadFlick.width
        spacing: view.g.sized(Style.space(10))

        Text {
          visible: view.turns.length === 0 && !view.g.asking && !view.hasFailure && !(view.ask.state === "answer" && view.ask.text)
          width: parent.width
          textFormat: Text.PlainText
          wrapMode: Text.Wrap
          text: "Ask about what is on screen, or type a follow-up question below."
          color: view.g.quiet
          font.family: view.g.fontFamily
          font.pixelSize: view.g.sized(Style.font.body)
          lineHeight: 1.3
        }

        // Fallback when a fixture supplies only ask.text without turns.
        Text {
          visible: view.turns.length === 0 && !view.g.asking && view.ask.state === "answer" && !!view.ask.text
          width: parent.width
          textFormat: Text.PlainText
          wrapMode: Text.Wrap
          text: view.ask.text || ""
          color: view.g.text
          font.family: view.g.fontFamily
          font.pixelSize: view.g.sized(Style.font.body)
          lineHeight: 1.3
        }

        Repeater {
          model: view.turns
          Column {
            required property var modelData
            readonly property bool isUser: modelData && modelData.role === "user"
            width: threadCol.width
            spacing: view.g.sized(Style.space(2))

            Text {
              visible: isUser
              width: parent.width
              textFormat: Text.PlainText
              wrapMode: Text.Wrap
              text: "YOU"
              color: view.g.quiet
              font.family: view.g.fontFamily
              font.pixelSize: view.g.sized(Style.font.small)
              font.weight: Font.DemiBold
            }

            Text {
              width: parent.width
              textFormat: Text.PlainText
              wrapMode: Text.Wrap
              text: modelData && modelData.text ? String(modelData.text) : ""
              color: isUser ? view.g.dim : view.g.text
              font.family: view.g.fontFamily
              font.pixelSize: view.g.sized(Style.font.body)
              lineHeight: 1.3
            }
          }
        }

        Column {
          visible: view.g.asking && !!view.ask.pendingQuestion
          width: parent.width
          spacing: view.g.sized(Style.space(2))

          Text {
            width: parent.width
            textFormat: Text.PlainText
            text: "YOU"
            color: view.g.quiet
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.small)
            font.weight: Font.DemiBold
          }
          Text {
            width: parent.width
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: view.ask.pendingQuestion ? String(view.ask.pendingQuestion) : ""
            color: view.g.dim
            font.family: view.g.fontFamily
            font.pixelSize: view.g.sized(Style.font.body)
            lineHeight: 1.3
          }
        }

        Text {
          visible: view.g.asking
          width: parent.width
          textFormat: Text.PlainText
          text: "Thinking\u2026"
          color: view.g.accentInk
          font.family: view.g.fontFamily
          font.pixelSize: view.g.sized(Style.font.body)
        }

        Text {
          visible: view.hasFailure
          width: parent.width
          textFormat: Text.PlainText
          wrapMode: Text.Wrap
          text: view.ask.text || ""
          color: view.g.urgentInk
          font.family: view.g.fontFamily
          font.pixelSize: view.g.sized(Style.font.body)
          lineHeight: 1.3
        }
      }
    }
  }

  // Follow-up input (text-only; no extra screenshot unless the player chooses New shot).
  Rectangle {
    id: inputBox
    readonly property bool cursorOnInput: !view.g.askTyping && view.g.askCursor === "input"
    width: parent.width
    height: view.g.sized(Style.space(42))
    radius: view.g.sized(Style.radiusSmall)
    color: (followUpInput.activeFocus || cursorOnInput) ? Util.alpha(view.g.selectedTone, 0.12) : view.g.fill
    border.width: (followUpInput.activeFocus || cursorOnInput) ? 2 : 1
    border.color: (followUpInput.activeFocus || cursorOnInput) ? view.g.accentInk : view.g.edge

    MouseArea {
      anchors.fill: parent
      cursorShape: Qt.IBeamCursor
      onClicked: {
        view.g.askCursor = "input"
        followUpInput.forceActiveFocus()
      }
    }

    Text {
      visible: followUpInput.text.length === 0
      anchors.left: parent.left
      anchors.leftMargin: view.g.sized(Style.space(12))
      anchors.right: sendBtn.left
      anchors.rightMargin: view.g.sized(Style.space(8))
      anchors.verticalCenter: parent.verticalCenter
      textFormat: Text.PlainText
      elide: Text.ElideRight
      text: "Ask a follow-up\u2026"
      color: view.g.quiet
      font.family: view.g.fontFamily
      font.pixelSize: view.g.sized(Style.font.body)
    }

    TextInput {
      id: followUpInput
      anchors.left: parent.left
      anchors.leftMargin: view.g.sized(Style.space(12))
      anchors.right: sendBtn.left
      anchors.rightMargin: view.g.sized(Style.space(8))
      anchors.verticalCenter: parent.verticalCenter
      maximumLength: 400
      clip: true
      selectByMouse: true
      color: view.g.text
      selectionColor: Util.alpha(view.g.selectedTone, 0.35)
      selectedTextColor: view.g.text
      font.family: view.g.fontFamily
      font.pixelSize: view.g.sized(Style.font.body)
      onActiveFocusChanged: view.g.askTyping = activeFocus
      Keys.onReturnPressed: function(event) {
        view.submitFollowUp()
        event.accepted = true
      }
      Keys.onEnterPressed: function(event) {
        view.submitFollowUp()
        event.accepted = true
      }
      Keys.onEscapePressed: function(event) {
        followUpInput.focus = false
        view.g.focusKeys()
        event.accepted = true
      }
    }

    Rectangle {
      id: sendBtn
      readonly property bool canSend: followUpInput.text.trim().length > 0 && !view.g.asking
      anchors.right: parent.right
      anchors.rightMargin: view.g.sized(Style.space(6))
      anchors.verticalCenter: parent.verticalCenter
      implicitWidth: sendLabel.implicitWidth + view.g.sized(Style.space(16))
      height: view.g.sized(Style.space(30))
      radius: view.g.sized(Style.radiusSmall)
      color: canSend && sendMouse.containsMouse ? Util.alpha(view.g.selectedTone, 0.22)
           : canSend ? Util.alpha(view.g.selectedTone, 0.14) : "transparent"
      border.width: canSend ? 1 : 0
      border.color: canSend ? view.g.accentInk : "transparent"

      Text {
        id: sendLabel
        anchors.centerIn: parent
        textFormat: Text.PlainText
        text: "Send"
        color: sendBtn.canSend ? view.g.accentInk : view.g.quiet
        font.family: view.g.fontFamily
        font.pixelSize: view.g.sized(Style.font.small)
        font.weight: Font.Medium
      }

      MouseArea {
        id: sendMouse
        anchors.fill: parent
        hoverEnabled: true
        enabled: sendBtn.canSend
        cursorShape: Qt.PointingHandCursor
        onClicked: view.submitFollowUp()
      }
    }
  }

  // Action strip: New shot, Look it up, Save to Notes, Clear.
  Flow {
    width: parent.width
    spacing: view.g.sized(Style.space(8))

    Repeater {
      model: view.actions
      Rectangle {
        required property string modelData
        readonly property bool selected: !view.g.askTyping && view.g.askCursor === modelData
        readonly property bool hovered: chipMouse.containsMouse
        readonly property bool active: selected || hovered
        implicitWidth: chipLabel.implicitWidth + view.g.sized(Style.space(20))
        height: view.g.sized(Style.space(34))
        radius: view.g.sized(Style.radiusSmall)
        color: active ? Util.alpha(view.g.selectedTone, 0.14) : view.g.fill
        border.width: selected ? 2 : 1
        border.color: active ? view.g.accentInk : view.g.edge

        Text {
          id: chipLabel
          anchors.centerIn: parent
          textFormat: Text.PlainText
          text: view.actionLabel(modelData)
          color: active ? view.g.accentInk : view.g.text
          font.family: view.g.fontFamily
          font.pixelSize: view.g.sized(Style.font.small)
          font.weight: Font.Medium
        }

        MouseArea {
          id: chipMouse
          anchors.fill: parent
          hoverEnabled: true
          cursorShape: Qt.PointingHandCursor
          onClicked: {
            view.g.askCursor = modelData
            view.triggerAction(modelData)
          }
        }
      }
    }
  }

  // Footer with hint + Back button.
  Row {
    anchors.horizontalCenter: parent.horizontalCenter
    spacing: view.g.sized(Style.space(12))

    Text {
      anchors.verticalCenter: parent.verticalCenter
      textFormat: Text.PlainText
      text: view.g.askTyping ? ("Enter send \u00b7 " + view.g.buttons[1] + " done")
                             : (view.g.family === "keyboard" ? "Type to ask \u00b7 Up/Down scroll" : "Up/Down scroll \u00b7 Left/Right select")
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
        onClicked: {
          followUpInput.focus = false
          view.g.focusKeys()
          view.g.back()
        }
      }
    }
  }
}
