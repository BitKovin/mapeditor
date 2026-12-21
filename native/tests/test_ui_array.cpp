// DX.7: an `array` key is edited as a list of lines and stored joined by newlines.
#include <doctest.h>

#include <QApplication>
#include <QLineEdit>
#include <QTemporaryDir>
#include <QToolButton>

#include <fstream>

#include "doc/edit.h"
#include "doc/io.h"
#include "doc/selection.h"
#include "tools/properties.h"
#include "ui/details_panel.h"
#include "ui/main_window.h"
#include "ui/messages_panel.h"

using namespace native;

TEST_CASE("array key: splitting and joining lines") {
    CHECK(tools::fieldKind("array", false) == tools::FieldKind::Array);
    CHECK(tools::splitArray("").empty());
    CHECK(tools::splitArray("red\ngreen\r\nblue") == std::vector<std::string>{"red", "green", "blue"});
    CHECK(tools::splitArray("a\n\nb") == std::vector<std::string>{"a", "", "b"});
    CHECK(tools::joinArray({"red", "", "blue", ""}) == "red\n\nblue");
    CHECK(tools::joinArray({""}).empty());
}

TEST_CASE("array key: the Details rows add, type, move and remove lines") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string root = dir.path().toStdString();
    std::ofstream(root + "/entities.ent", std::ios::binary) << R"(<classes>
<point name="keys_test" color="1 1 1" box="-8 -8 -8 8 8 8">
A test point with an array key.
    <array key="requiredKeys" name="Keys"/>
</point>
</classes>
)";
    ui::Services sv;
    sv.keymapPresetPath = std::string(NATIVE_ASSETS_DIR) + "/keymaps/default.json";
    ui::MainWindow window(sv);
    window.setAssetsRoot(root);
    window.loadEntityDefinitions();
    const doc::LoadResult r = doc::loadDocumentText(R"({"schemaVersion": "0.2", "entities": []})");
    REQUIRE(r.version);
    doc::VersionEditor ed(r.version);
    core::Entity p;
    p.id = "d";
    p.classname = "keys_test";
    p.keyvalues["requiredKeys"] = "red\ngreen";
    REQUIRE(ed.addEntity(p));
    window.setDocument(ed.finish(), true);
    window.selection().select(doc::SelRef::entity("d"));

    const auto stored = [&] {
        const auto& kv = window.document()->entities[0]->typed.keyvalues;
        const auto it = kv.find("requiredKeys");
        return it == kv.end() ? std::string("<unset>") : it->second;
    };
    const auto list = [&] {
        window.details()->refreshNow();
        QWidget* w = window.details()->editor(QStringLiteral("Keys"));
        REQUIRE(w);
        return w;
    };
    const auto lines = [&] { return list()->findChildren<QLineEdit*>(QStringLiteral("arrayLine")); };
    const auto press = [&](const char* name) {
        auto* b = list()->findChild<QToolButton*>(QString::fromLatin1(name));
        REQUIRE(b);
        b->click();
    };

    REQUIRE(lines().size() == 2);
    CHECK(lines()[0]->text() == QStringLiteral("red"));
    press("arrayDown:0");
    CHECK(stored() == "green\nred");

    QWidget* w = list();
    w->findChild<QToolButton*>(QStringLiteral("arrayAdd"))->click();
    const auto fields = w->findChildren<QLineEdit*>(QStringLiteral("arrayLine"));
    REQUIRE(fields.size() == 3);
    CHECK(stored() == "green\nred");   // an empty new line changes nothing yet
    fields[2]->setText(QStringLiteral("blue"));
    emit fields[2]->editingFinished();
    CHECK(stored() == "green\nred\nblue");

    press("arrayRemove:1");
    CHECK(stored() == "green\nblue");
    press("arrayRemove:0");
    press("arrayRemove:0");
    CHECK(stored() == "<unset>");
}

// DX.11: what the .ent parser warns about is listed in Messages when the definitions load, one row each.
TEST_CASE("entity definitions: their warnings show in Messages") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string root = dir.path().toStdString();
    std::ofstream(root + "/entities.ent", std::ios::binary) << R"(<classes>
<point name="p" color="1 1 1">
    <asset key="model_path" name="Model">text</string>
    <wobble key="w" name="Wobble"/>
</point>
</classes>
)";
    ui::Services sv;
    ui::MainWindow window(sv);
    window.setAssetsRoot(root);
    window.loadEntityDefinitions();
    REQUIRE(window.messagesPanel());
    int rows = 0;
    for (const QString& row : window.messagesPanel()->rows())
        if (row.contains(QStringLiteral("entities.ent: class 'p'"))) ++rows;
    CHECK(rows == 2);
}
