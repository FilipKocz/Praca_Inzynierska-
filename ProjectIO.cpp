#include "ProjectIO.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace {

const char* kFormat = "DiscretizationViewer";
// 2: trzy listy figur (shapes, zoneShapes, hybridShapes) zamiast jednej.
// 3: lista edycji lokalnych (localEdits).
const int kVersion = 3;

QString kindName(ShapeKind k) {
    switch (k) {
        case ShapeKind::Ball: return "ball";
        case ShapeKind::Box:  return "box";
        case ShapeKind::Mesh: return "mesh";
        case ShapeKind::Cylinder: return "cylinder";
    }
    return {};
}

bool kindFromName(const QString& name, ShapeKind& k) {
    if (name == "ball") k = ShapeKind::Ball;
    else if (name == "box") k = ShapeKind::Box;
    else if (name == "mesh") k = ShapeKind::Mesh;
    else if (name == "cylinder") k = ShapeKind::Cylinder;
    else return false;
    return true;
}

QJsonArray vec3(double x, double y, double z) { return QJsonArray{x, y, z}; }

const char* modeName(DensityMode m) {
    switch (m) {
        case DensityMode::Constant: return "constant";
        case DensityMode::Profile:  return "profile";
        case DensityMode::Formula:  return "formula";
    }
    return "constant";
}

// Geometria - wspólna dla wszystkich trzech list.
// Ścieżki do plików STL zapisujemy względem pliku projektu,
// żeby folder z projektem dało się przenieść na inny komputer.
QJsonObject geometryToJson(const ShapeGeometry& s, const QDir& projectDir) {
    QJsonObject o;
    o["kind"] = kindName(s.kind);
    if (s.kind == ShapeKind::Mesh) {
        o["file"] = projectDir.relativeFilePath(QString::fromStdString(s.file));
        o["offset"] = vec3(s.cx, s.cy, s.cz);
        o["scale"] = s.r;
    } else if (s.kind == ShapeKind::Cylinder) {
        o["center"] = vec3(s.cx, s.cy, s.cz);
        o["radius"] = s.r;
        o["height"] = s.height;
        o["axis"] = QString("xyz"[s.axis]);
    } else {
        o["center"] = vec3(s.cx, s.cy, s.cz);
        o[s.kind == ShapeKind::Ball ? "radius" : "halfEdge"] = s.r;
    }
    return o;
}

// label - do komunikatów, np. "Bryła 3".
bool geometryFromJson(const QJsonObject& o, const QDir& projectDir, const QString& label,
                      ShapeGeometry& s, QStringList& warnings) {
    if (!kindFromName(o["kind"].toString(), s.kind)) {
        warnings << QString("%1: nieznany typ \"%2\" - pominięta.").arg(label, o["kind"].toString());
        return false;
    }
    const QJsonArray c = o[s.kind == ShapeKind::Mesh ? "offset" : "center"].toArray();
    s.cx = c.at(0).toDouble();
    s.cy = c.at(1).toDouble();
    s.cz = c.at(2).toDouble();

    if (s.kind == ShapeKind::Mesh) {
        s.r = o["scale"].toDouble(1.0);
        const QString file = QDir::cleanPath(projectDir.absoluteFilePath(o["file"].toString()));
        s.file = file.toStdString();
        // meshVolume nie jest zapisywane - liczymy z pliku, bo plik mógł się zmienić.
        MeshInfo info;
        std::string meshError;
        if (inspectMeshFile(s.file, info, meshError))
            s.meshVolume = info.volume;
        else
            warnings << QString("%1 (%2): %3").arg(label, file, QString::fromStdString(meshError));
    } else if (s.kind == ShapeKind::Cylinder) {
        s.r = o["radius"].toDouble(0.5);
        s.height = o["height"].toDouble(1.0);
        const int axis = QString("xyz").indexOf(o["axis"].toString("z"));
        s.axis = axis >= 0 ? axis : 2;
    } else {
        s.r = o[s.kind == ShapeKind::Ball ? "radius" : "halfEdge"].toDouble(0.5);
    }
    return true;
}

QJsonObject zoneToJson(const ZoneDensity& z) {
    return QJsonObject{
        {"mode", z.mode == ZoneMode::Linear    ? "linear"
                 : z.mode == ZoneMode::Formula ? "formula" : "constant"},
        {"hCenter", z.hCenter}, {"hSurface", z.hSurface},
        {"formula", QString::fromStdString(z.formula)}};
}

ZoneDensity zoneFromJson(const QJsonObject& z) {
    ZoneDensity zd;
    const QString mode = z["mode"].toString();
    zd.mode = mode == "linear"  ? ZoneMode::Linear
            : mode == "formula" ? ZoneMode::Formula : ZoneMode::Constant;
    zd.hCenter = z["hCenter"].toDouble(zd.hCenter);
    zd.hSurface = z["hSurface"].toDouble(zd.hSurface);
    zd.formula = z["formula"].toString(QString::fromStdString(zd.formula)).toStdString();
    return zd;
}

// Prostopadłościan obejmujący figurę; false = nie da się go określić (brak pliku siatki).
bool geometryBox(const ShapeGeometry& s, double lo[3], double hi[3]) {
    const double c[3] = {s.cx, s.cy, s.cz};
    double ext[3] = {s.r, s.r, s.r};
    if (s.kind == ShapeKind::Cylinder) ext[s.axis] = 0.5 * s.height;
    if (s.kind == ShapeKind::Mesh) {
        MeshInfo info;
        std::string error;
        if (!inspectMeshFile(s.file, info, error)) return false;
        for (int i = 0; i < 3; ++i) {
            lo[i] = info.min[i] * s.r + c[i];
            hi[i] = info.max[i] * s.r + c[i];
        }
        return true;
    }
    for (int i = 0; i < 3; ++i) {
        lo[i] = c[i] - ext[i];
        hi[i] = c[i] + ext[i];
    }
    return true;
}

// Wersja 1: globalny przełącznik hybrydy działał na cały obszar. Zastępujemy go
// sześcianem hybrydowym obejmującym wszystkie dodawane figury (z zapasem).
void migrateGlobalHybrid(const QJsonObject& d, ProjectState& state, QStringList& warnings) {
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    bool any = false;
    auto extend = [&](const ShapeGeometry& g) {
        double a[3], b[3];
        if (!geometryBox(g, a, b)) return;
        any = true;
        for (int i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], a[i]); hi[i] = std::max(hi[i], b[i]); }
    };
    for (const ShapeSpec& s : state.scene.shapes) if (!s.subtract) extend(s);
    for (const ZoneShapeSpec& z : state.scene.zones) extend(z);
    if (!any) return;

    HybridShapeSpec hs;
    hs.kind = ShapeKind::Box;
    hs.gridStep = d["gridStep"].toDouble(hs.gridStep);
    hs.layer = d["layer"].toDouble(hs.layer);
    double half = 0.0;
    for (int i = 0; i < 3; ++i) half = std::max(half, 0.5 * (hi[i] - lo[i]));
    hs.cx = 0.5 * (lo[0] + hi[0]);
    hs.cy = 0.5 * (lo[1] + hi[1]);
    hs.cz = 0.5 * (lo[2] + hi[2]);
    hs.r = half * 1.05;
    state.scene.hybrids.push_back(hs);
    warnings << "Projekt używał dyskretyzacji hybrydowej dla całego obszaru - zamieniono ją "
                "na obszar hybrydowy (sześcian) obejmujący wszystkie bryły.";
}

}  // namespace

bool saveProject(const QString& path, const ProjectState& state, QString& error) {
    const QDir projectDir = QFileInfo(path).absoluteDir();

    QJsonArray shapes;
    for (const ShapeSpec& s : state.scene.shapes) {
        QJsonObject o = geometryToJson(s, projectDir);
        o["operation"] = s.subtract ? "subtract" : "add";
        shapes.append(o);
    }
    QJsonArray zones;
    for (const ZoneShapeSpec& z : state.scene.zones) {
        QJsonObject o = geometryToJson(z, projectDir);
        o["zoneDensity"] = zoneToJson(z.zone);
        zones.append(o);
    }
    QJsonArray hybrids;
    for (const HybridShapeSpec& h : state.scene.hybrids) {
        QJsonObject o = geometryToJson(h, projectDir);
        o["gridStep"] = h.gridStep;
        o["layer"] = h.layer;
        hybrids.append(o);
    }

    QJsonObject root;
    root["format"] = kFormat;
    root["version"] = kVersion;
    const DensitySpec& d = state.density;
    root["density"] = QJsonObject{
        {"mode", modeName(d.mode)}, {"h", d.h},
        {"hMin", d.hMin}, {"hMax", d.hMax}, {"s1", d.s1}, {"s2", d.s2},
        {"formula", QString::fromStdString(d.formula)}};
    root["pointSize"] = state.pointSize;
    root["shapes"] = shapes;
    root["zoneShapes"] = zones;
    root["hybridShapes"] = hybrids;

    QJsonArray edits;
    for (const EditOp& e : state.scene.edits) {
        QJsonObject o;
        o["operation"] = e.kind == EditKind::Remove ? "remove" : "refill";
        o["center"] = vec3(e.cx, e.cy, e.cz);
        o["radius"] = e.r;
        if (e.kind == EditKind::Refill) o["h"] = e.h;
        edits.append(o);
    }
    root["localEdits"] = edits;

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        error = "Nie można zapisać pliku: " + f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

bool loadProject(const QString& path, ProjectState& state, QStringList& warnings,
                 QString& error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        error = "Nie można otworzyć pliku: " + f.errorString();
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &parseError);
    if (doc.isNull() || !doc.isObject()) {
        error = "Niepoprawny JSON: " + parseError.errorString();
        return false;
    }
    const QJsonObject root = doc.object();
    if (root["format"].toString() != kFormat) {
        error = "To nie jest plik projektu DiscretizationViewer.";
        return false;
    }
    const int version = root["version"].toInt(1);
    if (version > kVersion)
        warnings << "Plik zapisany nowszą wersją programu - część danych może zostać pominięta.";

    const QDir projectDir = QFileInfo(path).absoluteDir();
    ProjectState loaded;
    QJsonObject density;
    if (root.contains("density")) {
        density = root["density"].toObject();
        DensitySpec& ds = loaded.density;
        const QString mode = density["mode"].toString();
        ds.mode = mode == "profile" ? DensityMode::Profile
                : mode == "formula" ? DensityMode::Formula : DensityMode::Constant;
        ds.h = density["h"].toDouble(ds.h);
        ds.hMin = density["hMin"].toDouble(ds.hMin);
        ds.hMax = density["hMax"].toDouble(ds.hMax);
        ds.s1 = density["s1"].toDouble(ds.s1);
        ds.s2 = density["s2"].toDouble(ds.s2);
        ds.formula = density["formula"].toString(QString::fromStdString(ds.formula)).toStdString();
    } else {
        loaded.density.h = root["dx"].toDouble(0.05);   // projekty sprzed funkcji zagęszczenia
    }
    loaded.pointSize = root["pointSize"].toInt(4);

    // Lista "shapes". W wersji 1 bryły z zoneDensity też były na tej liście -
    // przenosimy je na listę figur z własnym h.
    const QJsonArray shapes = root["shapes"].toArray();
    bool cutBefore = false, zoneAfterCut = false;
    for (int i = 0; i < shapes.size(); ++i) {
        const QJsonObject o = shapes[i].toObject();
        const bool subtract = (o["operation"].toString() == "subtract");
        if (!subtract && o.contains("zoneDensity")) {
            ZoneShapeSpec z;
            if (!geometryFromJson(o, projectDir, QString("Bryła %1").arg(i + 1), z, warnings))
                continue;
            z.zone = zoneFromJson(o["zoneDensity"].toObject());
            loaded.scene.zones.push_back(z);
            zoneAfterCut |= cutBefore;
            continue;
        }
        ShapeSpec s;
        if (!geometryFromJson(o, projectDir, QString("Bryła %1").arg(i + 1), s, warnings))
            continue;
        s.subtract = subtract;
        cutBefore |= subtract;
        loaded.scene.shapes.push_back(s);
    }
    if (version < 2 && !loaded.scene.zones.empty())
        warnings << "Bryły z własnym h przeniesiono na listę \"Własne h\".";
    if (zoneAfterCut)
        warnings << "Uwaga: figury z własnym h są teraz dodawane przed zwykłymi bryłami, więc "
                    "wcześniejsze wycięcia mogą je teraz przecinać.";

    const QJsonArray zones = root["zoneShapes"].toArray();
    for (int i = 0; i < zones.size(); ++i) {
        const QJsonObject o = zones[i].toObject();
        ZoneShapeSpec z;
        if (!geometryFromJson(o, projectDir, QString("Figura z własnym h %1").arg(i + 1), z,
                              warnings))
            continue;
        z.zone = zoneFromJson(o["zoneDensity"].toObject());
        loaded.scene.zones.push_back(z);
    }

    const QJsonArray hybrids = root["hybridShapes"].toArray();
    for (int i = 0; i < hybrids.size(); ++i) {
        const QJsonObject o = hybrids[i].toObject();
        HybridShapeSpec h;
        if (!geometryFromJson(o, projectDir, QString("Obszar hybrydowy %1").arg(i + 1), h,
                              warnings))
            continue;
        h.gridStep = o["gridStep"].toDouble(h.gridStep);
        h.layer = o["layer"].toDouble(h.layer);
        loaded.scene.hybrids.push_back(h);
    }

    if (version < 2 && density["hybrid"].toBool(false))
        migrateGlobalHybrid(density, loaded, warnings);

    // Edycje lokalne (wersja 3); starsze projekty ich nie mają.
    const QJsonArray edits = root["localEdits"].toArray();
    for (int i = 0; i < edits.size(); ++i) {
        const QJsonObject o = edits[i].toObject();
        const QString op = o["operation"].toString();
        const QJsonArray c = o["center"].toArray();
        if ((op != "remove" && op != "refill") || c.size() != 3) {
            warnings << QString("Edycja lokalna %1: niepoprawny zapis - pominięto.").arg(i + 1);
            continue;
        }
        EditOp e;
        e.kind = op == "remove" ? EditKind::Remove : EditKind::Refill;
        e.cx = c[0].toDouble();
        e.cy = c[1].toDouble();
        e.cz = c[2].toDouble();
        e.r = o["radius"].toDouble(e.r);
        e.h = o["h"].toDouble(e.h);
        loaded.scene.edits.push_back(e);
    }

    state = loaded;
    return true;
}
