pragma ComponentBehavior: Bound
import QtQml
import QmlTui

Terminal {
    id: terminal

    property string statusMessage: qsTr("Select a process or service")

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Escape) {
            if (filterInput.text.length > 0) {
                filterInput.text = "";
            } else if (filterInput.activeFocus) {
                table.focus = true;
            } else {
                Qt.quit();
            }
            event.accepted = true;
        } else if (event.key === Qt.Key_Q && !filterInput.activeFocus) {
            Qt.quit();
            event.accepted = true;
        } else if (event.key === Qt.Key_S && !filterInput.activeFocus) {
            processes.cycleSort();
            event.accepted = true;
        }
    }

    Rectangle {
        id: root
        anchors.fill: parent

        ProcessProxy {
            id: processes
            filterText: filterInput.text
            onActivatedPid: pid => {
                terminal.statusMessage = qsTr("Activated PID %1").arg(pid);
            }
        }

        Column {
            x: 1
            y: 0
            spacing: 1

            Column {
                spacing: 0

                Text {
                    width: 76
                    text: qsTr("TABLEVIEW — EXTERNAL SORTING AND FILTERING")
                    color: "cyan"
                    bold: true
                }
                Text {
                    width: 76
                    text: qsTr("Click headers or press S to sort; select a row to activate its source PID.")
                }
            }

            Row {
                spacing: 1

                Text {
                    text: qsTr("Filter:")
                }
                TextInput {
                    id: filterInput
                    objectName: "filterInput"
                    width: 30
                    height: 1
                    placeholderText: qsTr("Process name")
                }
            }

            Text {
                width: 76
                text: processes.sortLabel
                color: "yellow"
            }

            Row {
                spacing: 1

                TableView {
                    id: table
                    objectName: "table"
                    focus: true
                    height: 12
                    showOuterBorder: true
                    alternatingRows: true
                    showColumnGrid: true
                    gridStyle: TableView.Double
                    columns: [
                        {
                            title: "PID",
                            width: 8,
                            padding: 1
                        },
                        {
                            title: "PROCESS NAME",
                            width: 18,
                            padding: 1
                        },
                        {
                            title: "CPU%",
                            width: 7,
                            align: "right",
                            padding: 1
                        },
                        {
                            title: "STATUS",
                            width: 11,
                            align: "center",
                            padding: 1
                        }
                    ]
                    model: processes
                    onHeaderClicked: column => processes.headerClicked(column)
                    onRowActivated: row => processes.activate(row)
                    cellFormat: (row, column, value) => {
                        if (column === 3) {
                            return {
                                text: value,
                                color: value === "RUNNING" ? "green" : "yellow"
                            };
                        }
                        return {
                            text: value
                        };
                    }
                }

                TableView {
                    id: servicesTable
                    objectName: "servicesTable"
                    height: 12
                    showOuterBorder: true
                    alternatingRows: true
                    showColumnGrid: true
                    gridStyle: TableView.Single
                    columns: [
                        {
                            title: "PORT",
                            width: 6,
                            align: "right",
                            padding: 1
                        },
                        {
                            title: "SERVICE",
                            width: 13,
                            padding: 1
                        },
                        {
                            title: "STATE",
                            width: 5,
                            align: "center",
                            padding: 1
                        }
                    ]
                    model: [["22", "sshd", "UP"], ["80", "nginx", "UP"], ["443", "https", "UP"], ["3306", "mysqld", "UP"], ["5432", "postgres", "UP"], ["6379", "redis", "UP"], ["8080", "node", "UP"], ["9090", "prom", "UP"]]
                    cellFormat: (row, column, value) => {
                        if (column === 2) {
                            return {
                                text: value,
                                color: "green"
                            };
                        }
                        return {
                            text: value
                        };
                    }
                    onRowActivated: row => {
                        const rowData = model[row];
                        terminal.statusMessage = qsTr("Listening: %1 on port %2").arg(rowData[1]).arg(rowData[0]);
                    }
                }
            }

            Text {
                id: statusText
                width: 76
                text: terminal.statusMessage
                color: "cyan"
            }

            Text {
                width: 76
                text: qsTr("S sorts; Esc clears filter/unfocuses, then quits; Q quits outside filter.")
            }
        }
    }
}
