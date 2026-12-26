pragma ComponentBehavior: Bound
import QtQml
import QmlTui

Terminal {
    id: root

    property bool alternatePalette: false
    property bool isQmlMode: false

    readonly property string jsonSample: `{
  // Server configuration with comments
  "service": "terminal-daemon",
  "port": 8080,
  "timeout": 30.5,
  "enabled": true,
  /* Multiline comment block:
     inspect highlight layers */
  "fallback": null
}`

    readonly property string qmlSample: `pragma ComponentBehavior: Bound
import QtQml
import QmlTui

Terminal {
  // Interactive terminal interface in pure QML

  Rectangle {
    anchors.fill: parent
    border {
      style: Border.Single
      color: "gray"
    }

    Text {
      anchors.centerIn: parent
      text: "Hello from QmlTui QML!"
      color: "cyan"
      bold: true
    }
  }
}`

    property string jsonText: jsonSample
    property string qmlText: qmlSample

    function toggleDocumentMode() {
        if (root.isQmlMode) {
            root.qmlText = editor.text;
            root.isQmlMode = false;
            editor.text = root.jsonText;
            jsonHighlighter.rehighlight();
        } else {
            root.jsonText = editor.text;
            root.isQmlMode = true;
            editor.text = root.qmlText;
            qmlHighlighter.rehighlight();
        }
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Escape) {
            if (searchInput.activeFocus) {
                if (searchInput.text !== "")
                    searchInput.text = "";
                else
                    editor.focus = true;
            } else if (searchInput.text !== "") {
                searchInput.text = "";
            } else {
                Qt.quit();
            }
            event.accepted = true;
        } else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_F) {
            searchInput.focus = true;
            event.accepted = true;
        } else if (event.key === Qt.Key_F2 || ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_T)) {
            root.alternatePalette = !root.alternatePalette;
            event.accepted = true;
        } else if (event.key === Qt.Key_F3) {
            root.toggleDocumentMode();
            event.accepted = true;
        }
    }

    Rectangle {
        anchors.fill: parent
        border {
            style: Border.Single
            color: "gray"
        }

        Column {
            anchors.fill: parent

            Row {
                width: parent.width
                height: 1

                Text {
                    text: " Search: "
                    color: "yellow"
                    bold: true
                }
                TextInput {
                    id: searchInput
                    width: 24
                    placeholderText: "search (e.g. timeout)..."
                }
                Text {
                    text: " | "
                    color: "gray"
                }
                Text {
                    text: root.isQmlMode ? "[Mode: QML] (F3)" : "[Mode: JSON] (F3)"
                    color: "yellow"
                    underline: true
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.toggleDocumentMode()
                    }
                }
                Text {
                    text: " | "
                    color: "gray"
                }
                Text {
                    text: "[Toggle Palette] (F2)"
                    color: "cyan"
                    underline: true
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.alternatePalette = !root.alternatePalette
                    }
                }
            }

            Rectangle {
                width: parent.width
                height: 1
                color: "gray"
            }

            TextArea {
                id: editor
                width: parent.width
                height: parent.height - 3
                focus: true
                tabChangesFocus: false
                tabStopDistance: 2
                text: root.jsonSample
            }

            Rectangle {
                width: parent.width
                height: 1
                color: "default"
                Text {
                    text: " " + (root.isQmlMode ? "QML" : "JSON") + " | Rev:" + editor.textRevision + " | Ctrl+F Search · F2 Palette · F3 Mode · Esc Quit"
                    color: "gray"
                }
            }
        }
    }

    JsonHighlighter {
        id: jsonHighlighter
        target: root.isQmlMode ? null : editor
        stringColor: root.alternatePalette ? "magenta" : "green"
        numberColor: "cyan"
        keywordColor: "blue"
        commentColor: "#888888"
        searchBgColor: "yellow"
        searchTerm: searchInput.text
    }

    QmlHighlighter {
        id: qmlHighlighter
        target: root.isQmlMode ? editor : null
        keywordColor: "blue"
        typeColor: "cyan"
        stringColor: root.alternatePalette ? "magenta" : "green"
        numberColor: "cyan"
        commentColor: "#888888"
        searchBgColor: "yellow"
        searchTerm: searchInput.text
    }
}
