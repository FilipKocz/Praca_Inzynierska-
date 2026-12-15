#include "ShapeDialog.h"
#include "Density.h"
#include "Expression.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace {

const char* kFormulaHelp = "zmienne: x, y, z, s (s = odległość od powierzchni tej bryły)\n"
                           "funkcje: sin cos exp log sqrt abs min max pow tanh, stałe: pi e";

QDoubleSpinBox* makeSpin(double min, double max, double value) {
    auto* s = new QDoubleSpinBox;
    s->setDecimals(3);
    s->setRange(min, max);
    s->setSingleStep(0.1);
    s->setValue(value);
    return s;
}

}  // namespace

ShapeDialog::ShapeDialog(ShapeRole role, QWidget* parent) : QDialog(parent), role_(role) {
    setWindowTitle(role == ShapeRole::Normal ? "Bryła"
                   : role == ShapeRole::Zone ? "Bryła z własnym h" : "Obszar hybrydowy");
    setMinimumWidth(460);

    kind_ = new QComboBox;
    kind_->addItem("Kula", int(ShapeKind::Ball));
    kind_->addItem("Sześcian", int(ShapeKind::Box));
    kind_->addItem("Walec", int(ShapeKind::Cylinder));
    // Własne h i obszar hybrydowy liczą odległość od powierzchni wzorem - bez siatek STL.
    if (role == ShapeRole::Normal) kind_->addItem("Siatka z pliku (STL)", int(ShapeKind::Mesh));

    op_ = new QComboBox;
    op_->addItem("Dodaj do obszaru (suma)", false);
    op_->addItem("Wytnij z obszaru (różnica)", true);
    op_->setToolTip("Operacje wykonywane są w kolejności listy brył,\n"
                    "np. sześcian, potem wycięta kula, potem dodany mały sześcian.\n"
                    "Bryły z własnym h są dodawane przed zwykłymi bryłami.");
    opLabel_ = new QLabel("Operacja");

    file_ = new QLineEdit;
    file_->setReadOnly(true);
    file_->setPlaceholderText("nie wybrano pliku");
    auto* browse = new QPushButton("Wybierz...");
    fileRow_ = new QWidget;
    auto* fileLayout = new QHBoxLayout(fileRow_);
    fileLayout->setContentsMargins(0, 0, 0, 0);
    fileLayout->addWidget(file_);
    fileLayout->addWidget(browse);
    fileLabel_ = new QLabel("Plik");
    fileInfo_ = new QLabel;
    fileInfo_->setWordWrap(true);

    cx_ = makeSpin(-1e6, 1e6, 0.0);
    cy_ = makeSpin(-1e6, 1e6, 0.0);
    cz_ = makeSpin(-1e6, 1e6, 0.0);
    auto* center = new QHBoxLayout;
    center->addWidget(new QLabel("x"));
    center->addWidget(cx_);
    center->addWidget(new QLabel("y"));
    center->addWidget(cy_);
    center->addWidget(new QLabel("z"));
    center->addWidget(cz_);
    centerLabel_ = new QLabel;

    r_ = makeSpin(0.0001, 1e6, 0.5);
    r_->setDecimals(4);
    sizeLabel_ = new QLabel;

    height_ = makeSpin(0.0001, 1e6, 1.0);
    height_->setDecimals(4);
    heightLabel_ = new QLabel("Wysokość");
    axis_ = new QComboBox;
    axis_->addItem("x", 0);
    axis_->addItem("y", 1);
    axis_->addItem("z", 2);
    axisLabel_ = new QLabel("Oś walca");

    zoneMode_ = new QComboBox;
    zoneMode_->addItem("stałe", int(ZoneMode::Constant));
    zoneMode_->addItem("liniowo: środek → powierzchnia", int(ZoneMode::Linear));
    zoneMode_->addItem("własny wzór", int(ZoneMode::Formula));
    zoneMode_->setToolTip("Własna funkcja zagęszczenia wewnątrz tej bryły - zamiast h projektu.\n"
                          "Poza bryłą obowiązują ustawienia z panelu Zagęszczenie.");
    zoneLabel_ = new QLabel("h w bryle");
    hCenter_ = makeSpin(0.001, 1e6, 0.02);
    hCenter_->setDecimals(4);
    hCenter_->setSingleStep(0.005);
    hSurface_ = makeSpin(0.001, 1e6, 0.05);
    hSurface_->setDecimals(4);
    hSurface_->setSingleStep(0.005);
    hCenterLabel_ = new QLabel;
    hSurfaceLabel_ = new QLabel("h na powierzchni");
    formula_ = new QLineEdit(QString::fromStdString(ZoneDensity().formula));
    formulaLabel_ = new QLabel("h(x, y, z, s) =");
    formulaInfo_ = new QLabel(kFormulaHelp);
    formulaInfo_->setWordWrap(true);

    gridStep_ = makeSpin(0.001, 1e6, HybridShapeSpec().gridStep);
    gridStep_->setDecimals(4);
    gridStep_->setSingleStep(0.005);
    gridStep_->setToolTip("Odległość między węzłami regularnej siatki sześciennej.");
    gridStepLabel_ = new QLabel("Krok siatki");
    layer_ = makeSpin(0.0, 1e6, HybridShapeSpec().layer);
    layer_->setDecimals(4);
    layer_->setSingleStep(0.005);
    layer_->setToolTip("Grubość warstwy punktów nieregularnych przy brzegu obszaru\n"
                       "(co najmniej krok siatki). Brzeg obszaru hybrydowego nie jest brzegiem.");
    layerLabel_ = new QLabel("Warstwa przy brzegu");

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &ShapeDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* form = new QFormLayout(this);
    form->addRow("Typ", kind_);
    form->addRow(opLabel_, op_);
    form->addRow(fileLabel_, fileRow_);
    form->addRow(fileInfo_);
    form->addRow(centerLabel_, center);
    form->addRow(sizeLabel_, r_);
    form->addRow(heightLabel_, height_);
    form->addRow(axisLabel_, axis_);
    form->addRow(zoneLabel_, zoneMode_);
    form->addRow(hCenterLabel_, hCenter_);
    form->addRow(hSurfaceLabel_, hSurface_);
    form->addRow(formulaLabel_, formula_);
    form->addRow(formulaInfo_);
    form->addRow(gridStepLabel_, gridStep_);
    form->addRow(layerLabel_, layer_);
    form->addRow(buttons);

    connect(kind_, &QComboBox::currentIndexChanged, this, &ShapeDialog::updateForKind);
    connect(op_, &QComboBox::currentIndexChanged, this, &ShapeDialog::updateForKind);
    connect(zoneMode_, &QComboBox::currentIndexChanged, this, &ShapeDialog::updateForKind);
    connect(browse, &QPushButton::clicked, this, &ShapeDialog::chooseFile);
    connect(formula_, &QLineEdit::textChanged, this, &ShapeDialog::checkFormula);
    updateForKind();
}

void ShapeDialog::updateForKind() {
    const auto kind = static_cast<ShapeKind>(kind_->currentData().toInt());
    const bool mesh = (kind == ShapeKind::Mesh);
    const bool cylinder = (kind == ShapeKind::Cylinder);

    fileLabel_->setVisible(mesh);
    fileRow_->setVisible(mesh);
    fileInfo_->setVisible(mesh);
    heightLabel_->setVisible(cylinder);
    height_->setVisible(cylinder);
    axisLabel_->setVisible(cylinder);
    axis_->setVisible(cylinder);

    opLabel_->setVisible(role_ == ShapeRole::Normal);
    op_->setVisible(role_ == ShapeRole::Normal);
    gridStepLabel_->setVisible(role_ == ShapeRole::Hybrid);
    gridStep_->setVisible(role_ == ShapeRole::Hybrid);
    layerLabel_->setVisible(role_ == ShapeRole::Hybrid);
    layer_->setVisible(role_ == ShapeRole::Hybrid);

    const bool zoneAllowed = role_ == ShapeRole::Zone;
    const auto zone = static_cast<ZoneMode>(zoneMode_->currentData().toInt());
    zoneLabel_->setVisible(zoneAllowed);
    zoneMode_->setVisible(zoneAllowed);
    const bool numeric = zone == ZoneMode::Constant || zone == ZoneMode::Linear;
    hCenterLabel_->setVisible(zoneAllowed && numeric);
    hCenter_->setVisible(zoneAllowed && numeric);
    hCenterLabel_->setText(zone == ZoneMode::Linear ? "h w środku" : "h");
    hSurfaceLabel_->setVisible(zoneAllowed && zone == ZoneMode::Linear);
    hSurface_->setVisible(zoneAllowed && zone == ZoneMode::Linear);
    const bool formula = zoneAllowed && zone == ZoneMode::Formula;
    formulaLabel_->setVisible(formula);
    formula_->setVisible(formula);
    formulaInfo_->setVisible(formula);

    centerLabel_->setText(mesh ? "Przesunięcie" : "Środek");
    sizeLabel_->setText(mesh ? "Skala"
                        : kind == ShapeKind::Box ? "Połowa krawędzi" : "Promień");
    adjustSize();
}

void ShapeDialog::chooseFile() {
    const QString path = QFileDialog::getOpenFileName(
        this, "Wybierz plik geometrii", file_->text(),
        "Siatki 3D (*.stl *.STL *.off *.obj *.ply);;Wszystkie pliki (*)");
    if (path.isEmpty()) return;
    file_->setText(path);
    if (inspectFile(path)) {
        r_->setValue(1.0);
        cx_->setValue(0.0);
        cy_->setValue(0.0);
        cz_->setValue(0.0);
    }
}

bool ShapeDialog::inspectFile(const QString& path) {
    MeshInfo info;
    std::string error;
    fileOk_ = inspectMeshFile(path.toStdString(), info, error);
    if (!fileOk_) {
        fileInfo_->setText("Błąd: " + QString::fromStdString(error));
        adjustSize();
        return false;
    }
    meshVolume_ = info.volume;
    fileInfo_->setText(
        QString("Wierzchołki: %1, trójkąty: %2\nWymiary (skala 1): %3 × %4 × %5\n"
                "Zakres x: %6 … %7")
            .arg(info.vertices).arg(info.faces)
            .arg(info.max[0] - info.min[0], 0, 'g', 4)
            .arg(info.max[1] - info.min[1], 0, 'g', 4)
            .arg(info.max[2] - info.min[2], 0, 'g', 4)
            .arg(info.min[0], 0, 'g', 4).arg(info.max[0], 0, 'g', 4));
    adjustSize();
    return true;
}

bool ShapeDialog::checkFormula() {
    Expression e;
    std::string err;
    const bool ok = e.parse(formula_->text().toStdString(), err);
    formula_->setStyleSheet(ok ? "" : "QLineEdit { background: #ffd6d6; }");
    formula_->setToolTip(ok ? "" : QString::fromStdString(err));
    formulaInfo_->setText(ok ? QString(kFormulaHelp) : "Błąd: " + QString::fromStdString(err));
    return ok;
}

void ShapeDialog::accept() {
    const auto kind = static_cast<ShapeKind>(kind_->currentData().toInt());
    if (kind == ShapeKind::Mesh && !fileOk_) {
        QMessageBox::warning(this, "Siatka z pliku",
                             file_->text().isEmpty() ? "Wybierz plik siatki."
                                                     : "Wybrany plik nie nadaje się do użycia.\n" +
                                                           fileInfo_->text());
        return;
    }
    const bool zoneFormula = role_ == ShapeRole::Zone &&
                             zoneMode_->currentData().toInt() == int(ZoneMode::Formula);
    if (zoneFormula && !checkFormula()) {
        QMessageBox::warning(this, "Wzór h", "Wzór h w bryle jest błędny.\n" + formula_->toolTip());
        return;
    }
    QDialog::accept();
}

void ShapeDialog::setGeometry(const ShapeGeometry& s) {
    const int kindIndex = kind_->findData(int(s.kind));
    kind_->setCurrentIndex(kindIndex >= 0 ? kindIndex : 0);
    cx_->setValue(s.cx);
    cy_->setValue(s.cy);
    cz_->setValue(s.cz);
    r_->setValue(s.r);
    height_->setValue(s.height);
    axis_->setCurrentIndex(axis_->findData(s.axis));
    file_->setText(QString::fromStdString(s.file));
    fileOk_ = false;
    if (s.kind == ShapeKind::Mesh && !s.file.empty()) inspectFile(file_->text());
}

void ShapeDialog::setSpec(const ShapeSpec& s) {
    setGeometry(s);
    op_->setCurrentIndex(s.subtract ? 1 : 0);
}

void ShapeDialog::setSpec(const ZoneShapeSpec& s) {
    setGeometry(s);
    const int modeIndex = zoneMode_->findData(int(s.zone.mode));
    zoneMode_->setCurrentIndex(modeIndex >= 0 ? modeIndex : 0);
    hCenter_->setValue(s.zone.hCenter);
    hSurface_->setValue(s.zone.hSurface);
    formula_->setText(QString::fromStdString(s.zone.formula));
}

void ShapeDialog::setSpec(const HybridShapeSpec& s) {
    setGeometry(s);
    gridStep_->setValue(s.gridStep);
    layer_->setValue(s.layer);
}

ShapeGeometry ShapeDialog::geometry() const {
    ShapeGeometry s;
    s.kind = static_cast<ShapeKind>(kind_->currentData().toInt());
    s.cx = cx_->value();
    s.cy = cy_->value();
    s.cz = cz_->value();
    s.r = r_->value();
    if (s.kind == ShapeKind::Cylinder) {
        s.height = height_->value();
        s.axis = axis_->currentData().toInt();
    }
    if (s.kind == ShapeKind::Mesh) {
        s.file = file_->text().toStdString();
        s.meshVolume = meshVolume_;
    }
    return s;
}

ShapeSpec ShapeDialog::shapeSpec() const {
    ShapeSpec s;
    static_cast<ShapeGeometry&>(s) = geometry();
    s.subtract = op_->currentData().toBool();
    return s;
}

ZoneShapeSpec ShapeDialog::zoneSpec() const {
    ZoneShapeSpec s;
    static_cast<ShapeGeometry&>(s) = geometry();
    s.zone.mode = static_cast<ZoneMode>(zoneMode_->currentData().toInt());
    s.zone.hCenter = hCenter_->value();
    s.zone.hSurface = hSurface_->value();
    s.zone.formula = formula_->text().toStdString();
    return s;
}

HybridShapeSpec ShapeDialog::hybridSpec() const {
    HybridShapeSpec s;
    static_cast<ShapeGeometry&>(s) = geometry();
    s.gridStep = gridStep_->value();
    s.layer = layer_->value();
    return s;
}
