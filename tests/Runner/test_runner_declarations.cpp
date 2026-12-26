// The TypeScript declarations (qmltui-runner.d.ts) drive editor completion for
// scenario authors; this test fails when a facade method exists that the
// declarations do not mention, so the two cannot drift apart silently.
#include <QFile>
#include <QRegularExpression>
#include <QtTest/QtTest>

class TestRunnerDeclarations : public QObject {
    Q_OBJECT

private slots:
    void everyFacadeMethodIsDeclared();
};

static QString readAll(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(file.readAll());
}

static QString extractInterfaceBody(const QString& dts, const QString& interfaceName) {
    const QRegularExpression header(QStringLiteral("interface\\s+%1\\b[^{]*\\{")
                                        .arg(QRegularExpression::escape(interfaceName)));
    const QRegularExpressionMatch match = header.match(dts);
    if (!match.hasMatch()) return {};
    int depth = 1;
    qsizetype pos = match.capturedEnd();
    const qsizetype start = pos;
    while (pos < dts.size() && depth > 0) {
        const QChar ch = dts.at(pos);
        if (ch == QLatin1Char('{'))
            ++depth;
        else if (ch == QLatin1Char('}'))
            --depth;
        ++pos;
    }
    if (depth != 0) return {};
    // Strip block and line comments so matches cannot come from JSDoc prose.
    QString body = dts.mid(start, pos - start - 1);
    body.remove(QRegularExpression(QStringLiteral("/\\*.*?\\*/"),
                                   QRegularExpression::DotMatchesEverythingOption));
    body.remove(QRegularExpression(QStringLiteral("//[^\\n]*")));
    return body;
}

void TestRunnerDeclarations::everyFacadeMethodIsDeclared() {
    const QString sourceDir = QStringLiteral(QMLTUI_SOURCE_DIR);
    const QString runnerSource =
        readAll(sourceDir + QStringLiteral("/src/QmlTui/Runner/Runner.cpp"));
    QVERIFY(!runnerSource.isEmpty());
    const QString declarations =
        readAll(sourceDir + QStringLiteral("/src/QmlTui/Runner/qmltui-runner.d.ts"));
    QVERIFY(!declarations.isEmpty());

    const QString runnerInterface = extractInterfaceBody(declarations, QStringLiteral("Runner"));
    QVERIFY2(!runnerInterface.isEmpty(), "interface Runner not found in qmltui-runner.d.ts");
    const QString regionInterface = extractInterfaceBody(declarations, QStringLiteral("Region"));
    QVERIFY2(!regionInterface.isEmpty(), "interface Region not found in qmltui-runner.d.ts");

    // The facade's methodNames array is the authoritative list of what a
    // scenario can call on the terminal argument.
    const QRegularExpression listPattern(QStringLiteral("const methodNames = \\[(.*?)\\];"),
                                         QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch listMatch = listPattern.match(runnerSource);
    QVERIFY2(listMatch.hasMatch(), "methodNames array not found in Runner.cpp");

    QStringList names;
    const QRegularExpression namePattern(QStringLiteral("\"(\\w+)\""));
    QRegularExpressionMatchIterator nameMatches = namePattern.globalMatch(listMatch.captured(1));
    while (nameMatches.hasNext())
        names.append(nameMatches.next().captured(1));
    QVERIFY(names.size() > 30);
    // The two facade-built locator constructors are part of the API too.
    names << QStringLiteral("region") << QStringLiteral("item");

    QStringList missing;
    for (const QString& name : std::as_const(names)) {
        const QRegularExpression declared(
            QStringLiteral("(?m)^\\s*%1\\s*\\(").arg(QRegularExpression::escape(name)));
        if (!runnerInterface.contains(declared)) missing.append(name);
    }
    QVERIFY2(missing.isEmpty(),
             qPrintable(QStringLiteral("Facade methods missing from interface Runner: %1")
                            .arg(missing.join(QStringLiteral(", ")))));

    // Every method built on Region in Runner.cpp must also be declared on interface Region.
    const QStringList regionMethods = {
        QStringLiteral("text"),        QStringLiteral("findText"),
        QStringLiteral("expectText"),  QStringLiteral("expectNoText"),
        QStringLiteral("waitForText"), QStringLiteral("expectSnapshot"),
        QStringLiteral("clickText"),   QStringLiteral("click"),
    };
    QStringList missingRegion;
    for (const QString& name : regionMethods) {
        const QRegularExpression declared(
            QStringLiteral("(?m)^\\s*%1\\s*\\(").arg(QRegularExpression::escape(name)));
        if (!regionInterface.contains(declared)) missingRegion.append(name);
    }
    QVERIFY2(missingRegion.isEmpty(),
             qPrintable(QStringLiteral("Region methods missing from interface Region: %1")
                            .arg(missingRegion.join(QStringLiteral(", ")))));
}

QTEST_GUILESS_MAIN(TestRunnerDeclarations)

#include "test_runner_declarations.moc"
