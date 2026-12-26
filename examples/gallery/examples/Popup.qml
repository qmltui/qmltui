pragma ComponentBehavior: Bound
import QmlTui
import QmlTui.Controls

// Popup: Free-form modal overlay surface with backdrop dimming and focus trapping.
Item {
    id: popupDemo

    property int opened: 0
    property string lastOutcome: "No export yet"

    anchors.fill: parent

    Column {
        anchors.centerIn: parent
        spacing: 1

        Text {
            text: "Popups render in the overlay layer; modal: true dims the background."
            color: "#8b949e"
        }

        Button {
            text: "Open sheet"
            focus: true
            onClicked: sheet.open()
        }

        Text {
            text: "Opened " + popupDemo.opened + " time" + (popupDemo.opened === 1 ? "" : "s")
            color: "#2cde85"
        }

        Text {
            text: popupDemo.lastOutcome
            color: "#58a6ff"
        }
    }

    Popup {
        id: sheet
        anchors.centerIn: parent
        width: 42
        height: 11
        modal: true
        onOpened: popupDemo.opened++
        onAccepted: {
            const img = includeImages.checked ? "images" : "no images";
            const comp = compressOutput.checked ? "compressed" : "uncompressed";
            popupDemo.lastOutcome = "Exported (" + img + ", " + comp + ")";
        }
        onRejected: popupDemo.lastOutcome = "Export cancelled"

        Rectangle {
            anchors.fill: parent
            color: "#161b22"
            border {
                style: Border.Double
                color: "#2cde85"
            }
        }

        Text {
            x: 2
            y: 1
            text: "Export options"
            bold: true
            color: "#00ff66"
        }

        CheckBox {
            id: includeImages
            x: 2
            y: 3
            text: "Include images"
            checked: true
        }

        CheckBox {
            id: compressOutput
            x: 2
            y: 4
            text: "Compress output"
        }

        Row {
            x: 2
            y: 6
            spacing: 2

            Button {
                text: "Export"
                onClicked: sheet.accept()
            }

            Button {
                text: "Cancel"
                onClicked: sheet.reject()
            }
        }
    }
}
