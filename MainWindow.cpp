#include "MainWindow.h"
#include "PointCloudView.h"
#include "ShapeDialog.h"
#include "DensityPanel.h"
#include "MetricsPanel.h"
#include "EditPanel.h"
#include "LocalQuality.h"
#include <QListWidget>
#include <QDoubleSpinBox>
#include <QSlider>
#include <QLabel>
#include <QPushButton>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QDockWidget>
#include <QTabWidget>
#include <QtConcurrent>
#include <QStringList>
#include <QException>
#include <QFileInfo>
#include <QFileDialog>
#include <QMessageBox>
#include <QMenuBar>
#include <QStatusBar>
#include <QCloseEvent>
#include <QDir>
#include <QApplication>
#include <QEvent>
#include <functional>
#include "PointExport.h"
#include <exception>
#include <algorithm>
#include <cmath>

namespace {

constexpr double kMaxPoints = 3e6;

const char* kNoShapes = "Brak brył. Dodaj kulę, sześcian, walec albo wczytaj plik STL.";

QString kindName(ShapeKind kind) {
    return kind == ShapeKind::Ball ? "Kula"
         : kind == ShapeKind::Box ? "Sześcian"
         : kind == ShapeKind::Cylinder ? "Walec" : "Siatka";
}

// Nazwa z numerem w obrębie jednej listy, np. "Kula 2".
template <typename T>
QString shapeName(const std::vector<T>& list, size_t index) {
    const ShapeKind kind = list[index].kind;
    int number = 0;
    for (size_t i = 0; i <= index; ++i)
        if (list[i].kind == kind) ++number;
    return QString("%1 %2").arg(kindName(kind)).arg(number);
}

// Wymiary figury, bez nazwy i operacji.
QString geometryText(const ShapeGeometry& s) {
    const QString center = QString("(%1, %2, %3)").arg(s.cx).arg(s.cy).arg(s.cz);
    if (s.kind == ShapeKind::Mesh)
        return QString("%1   przes.=%2   skala=%3")
            .arg(QFileInfo(QString::fromStdString(s.file)).fileName(), center).arg(s.r);
    if (s.kind == ShapeKind::Cylinder)
        return QString("S=%1   r=%2   L=%3   oś %4")
            .arg(center).arg(s.r).arg(s.height).arg(QChar("xyz"[s.axis]));
    return QString("S=%1   %2=%3").arg(center, s.kind == ShapeKind::Ball ? "r" : "a/2").arg(s.r);
}

QString zoneText(const ZoneDensity& z) {
    switch (z.mode) {
        case ZoneMode::Constant: return QString("h=%1").arg(z.hCenter);
        case ZoneMode::Linear:   return QString("h: %1→%2").arg(z.hCenter).arg(z.hSurface);
        case ZoneMode::Formula:  return QString("h=%1").arg(QString::fromStdString(z.formula));
        case ZoneMode::None:     break;
    }
    return "h jak w projekcie";
}

QString describe(const std::vector<ShapeSpec>& list, size_t i) {
    const QString op = list[i].subtract ? QString::fromUtf8("−  ") : QString("+  ");
    return op + shapeName(list, i) + "   " + geometryText(list[i]);
}

QString describe(const std::vector<ZoneShapeSpec>& list, size_t i) {
    return "+  " + shapeName(list, i) + "   " + geometryText(list[i]) + "   " +
           zoneText(list[i].zone);
}

QString describe(const std::vector<HybridShapeSpec>& list, size_t i) {
    return shapeName(list, i) + "   " + geometryText(list[i]) +
           QString("   krok=%1   warstwa=%2").arg(list[i].gridStep).arg(list[i].layer);
}

// Bryła schowana w całości w innej nic nie zmienia - ostrzegamy o tym.
bool isInside(const ShapeGeometry& in, const ShapeGeometry& out) {
    if (in.kind == ShapeKind::Mesh || out.kind == ShapeKind::Mesh) return false;
    if (in.kind == ShapeKind::Cylinder || out.kind == ShapeKind::Cylinder) return false;
    const double eps = 1e-9;
    const double c[3] = {in.cx, in.cy, in.cz};
    const double o[3] = {out.cx, out.cy, out.cz};

    if (out.kind == ShapeKind::Box) {
        for (int i = 0; i < 3; ++i)
            if (std::abs(c[i] - o[i]) + in.r > out.r + eps) return false;
        return true;
    }

    double far2 = 0.0;
    if (in.kind == ShapeKind::Ball) {
        const double d = std::sqrt((c[0]-o[0])*(c[0]-o[0]) + (c[1]-o[1])*(c[1]-o[1]) +
                                   (c[2]-o[2])*(c[2]-o[2]));
        return d + in.r <= out.r + eps;
    }
    for (int i = 0; i < 3; ++i) {          // najdalszy narożnik sześcianu
        const double f = std::abs(c[i] - o[i]) + in.r;
        far2 += f * f;
    }
    return std::sqrt(far2) <= out.r + eps;
}

QString containmentWarnings(const Scene& scene) {
    QStringList lines;
    const std::vector<ShapeSpec>& shapes = scene.shapes;

    // Bryły z własnym h są dodawane przed zwykłymi, więc wtedy wycięcie na początku ma sens.
    if (scene.zones.empty())
        for (size_t i = 0; i < shapes.size() && shapes[i].subtract; ++i)
            lines << QString("Uwaga: %1 jest wycinana, zanim cokolwiek dodano - "
                             "przesuń ją niżej na liście.").arg(shapeName(shapes, i));

    // Tylko zwykłe bryły - bryła z własnym h w środku innej to celowe zagęszczenie.
    for (size_t i = 0; i < shapes.size(); ++i)
        for (size_t j = 0; j < shapes.size(); ++j)
            if (i != j && !shapes[i].subtract && !shapes[j].subtract &&
                isInside(shapes[i], shapes[j]) &&
                !(j > i && isInside(shapes[j], shapes[i]))) {   // identyczne bryły: zgłoś raz
                lines << QString("Uwaga: %1 leży w całości wewnątrz: %2.")
                             .arg(shapeName(shapes, i), shapeName(shapes, j));
                break;
            }

    if (!scene.hybrids.empty() && shapes.empty() && scene.zones.empty())
        lines << "Obszary hybrydowe nie tworzą obszaru - dodaj bryłę.";
    return lines.join("\n");
}

// Odczyt wyniku dialogu do właściwego typu figury.
void readSpec(const ShapeDialog& dlg, ShapeSpec& s) { s = dlg.shapeSpec(); }
void readSpec(const ShapeDialog& dlg, ZoneShapeSpec& s) { s = dlg.zoneSpec(); }
void readSpec(const ShapeDialog& dlg, HybridShapeSpec& s) { s = dlg.hybridSpec(); }

// Okno edycji figury; false = anulowano.
template <typename T>
bool runDialog(QWidget* parent, ShapeRole role, T& spec) {
    ShapeDialog dlg(role, parent);
    dlg.setSpec(spec);
    if (dlg.exec() != QDialog::Accepted) return false;
    readSpec(dlg, spec);
    return true;
}

template <typename T>
void refillList(QListWidget* list, const std::vector<T>& shapes) {
    const int row = list->currentRow();
    list->clear();
    for (size_t i = 0; i < shapes.size(); ++i) list->addItem(describe(shapes, i));
    list->setCurrentRow(std::min(row, int(shapes.size()) - 1));
}

// Propozycja położenia nowej figury: obok ostatniej figury tej samej listy (bez siatek,
// dla nich r to skala), a gdy jej brak - obok ostatniej zwykłej bryły.
template <typename T>
bool proposeNear(const std::vector<T>& list, ShapeGeometry& g) {
    for (auto it = list.rbegin(); it != list.rend(); ++it) {
        if (it->kind == ShapeKind::Mesh) continue;
        g.cx = it->cx + it->r;
        g.cy = it->cy;
        g.cz = it->cz;
        g.r = it->r;
        g.height = it->kind == ShapeKind::Cylinder ? it->height : 2.0 * it->r;
        g.axis = it->kind == ShapeKind::Cylinder ? it->axis : 2;
        return true;
    }
    return false;
}

template <typename T>
bool addTo(QWidget* parent, ShapeRole role, std::vector<T>& list, const ShapeGeometry& g) {
    T spec;
    static_cast<ShapeGeometry&>(spec) = g;
    if (!runDialog(parent, role, spec)) return false;
    list.push_back(spec);
    return true;
}

template <typename T>
bool editIn(QWidget* parent, ShapeRole role, std::vector<T>& list, int row) {
    if (row < 0 || row >= int(list.size())) return false;
    return runDialog(parent, role, list[row]);
}

template <typename T>
bool removeFrom(std::vector<T>& list, int row) {
    if (row < 0 || row >= int(list.size())) return false;
    list.erase(list.begin() + row);
    return true;
}

template <typename T>
bool moveIn(std::vector<T>& list, int row, int target) {
    if (row < 0 || target < 0 || target >= int(list.size())) return false;
    std::swap(list[row], list[target]);
    return true;
}

// Wywołuje funkcję, gdy kursor opuści obserwowany widget.
class LeaveFilter : public QObject {
public:
    LeaveFilter(QObject* parent, std::function<void()> onLeave)
        : QObject(parent), onLeave_(std::move(onLeave)) {}
protected:
    bool eventFilter(QObject* obj, QEvent* e) override {
        if (e->type() == QEvent::Leave) onLeave_();
        return QObject::eventFilter(obj, e);
    }
private:
    std::function<void()> onLeave_;
};

}  // namespace

MainWindow::MainWindow() {
    view_ = new PointCloudView(this);
    setCentralWidget(view_);

    auto* panel = new QWidget;
    auto* layout = new QVBoxLayout(panel);

    // Trzy osobne listy figur.
    tabs_ = new QTabWidget;
    tabs_->addTab(buildShapeTab(ShapeRole::Normal), "Bryły");
    tabs_->addTab(buildShapeTab(ShapeRole::Zone), "Własne h");
    tabs_->addTab(buildShapeTab(ShapeRole::Hybrid), "Hybrydowe");
    tabs_->setTabToolTip(0, "Bryły tworzące obszar (suma / różnica), h z panelu Zagęszczenie.");
    tabs_->setTabToolTip(1, "Bryły tworzące obszar, wewnątrz których obowiązuje ich własne h\n"
                            "zamiast h projektu. Dodawane przed zwykłymi bryłami.");
    tabs_->setTabToolTip(2, "Niewidoczne obszary pomocnicze - nie należą do obszaru.\n"
                            "Wewnątrz nich regularna siatka (dyskretyzacja hybrydowa).");
    // Czwarta zakładka: edycja lokalna gotowej dyskretyzacji.
    edit_ = new EditPanel;
    editTab_ = tabs_->addTab(edit_, "Edycja");
    tabs_->setTabToolTip(editTab_, "Lokalna edycja gotowej dyskretyzacji w wybranej kuli:\n"
                                   "usunięcie punktów albo ponowne wypełnienie z innym h.");
    layout->addWidget(tabs_);

    density_ = new DensityPanel;
    layout->addWidget(density_);

    auto* form = new QFormLayout;

    pointSize_ = new QSlider(Qt::Horizontal);
    pointSize_->setRange(1, 20);
    pointSize_->setValue(4);
    form->addRow("Rozmiar punktu", pointSize_);
    layout->addLayout(form);

    auto* resetBtn = new QPushButton("Resetuj kamerę");
    layout->addWidget(resetBtn);

    status_ = new QLabel;
    status_->setWordWrap(true);
    layout->addWidget(status_);

    auto* dock = new QDockWidget("Parametry", this);
    dock->setWidget(panel);
    addDockWidget(Qt::LeftDockWidgetArea, dock);

    metrics_ = new MetricsPanel;
    auto* metricsDock = new QDockWidget("Miary dyskretyzacji", this);
    metricsDock->setWidget(metrics_);
    addDockWidget(Qt::RightDockWidgetArea, metricsDock);

    view_->setNeighborCount(metrics_->neighborCount());
    connect(metrics_, &MetricsPanel::neighborCountChanged, view_, &PointCloudView::setNeighborCount);
    connect(view_, &PointCloudView::pointHovered, this,
            [this](int i, const QVector<int>& nbrs, const QVector<double>& dists) {
        if (i < 0 || i >= lastCloud_.size()) return;
        const PointCloud& pc = lastCloud_;
        QString text = QString("Punkt #%1 (%2)\n(%3, %4, %5)")
                           .arg(i).arg(pc.type[i] < 0 ? "brzeg" : pc.type[i] == kGridType ? "siatka" : "wnętrze")
                           .arg(pc.xyz[3*i], 0, 'g', 5).arg(pc.xyz[3*i+1], 0, 'g', 5)
                           .arg(pc.xyz[3*i+2], 0, 'g', 5);
        if (!pc.nnDist.empty()) text += QString("\nd_min = %1").arg(pc.nnDist[i], 0, 'g', 5);
        if (!dists.isEmpty())
            text += QString("\n%1 sąsiadów: najbliższy %2, najdalszy %3")
                        .arg(nbrs.size())
                        .arg(dists.front(), 0, 'g', 5).arg(dists.back(), 0, 'g', 5);
        metrics_->setNeighbors(i, dists, text);
    });

    // Edycja lokalna
    connect(view_, &PointCloudView::pointClicked, this, [this](int i) {
        if (i < 0 || i >= lastCloud_.size()) return;
        const PointCloud& pc = lastCloud_;
        tabs_->setCurrentIndex(editTab_);
        edit_->setCenter(pc.xyz[3*i], pc.xyz[3*i+1], pc.xyz[3*i+2]);
        edit_->setInfo(QString("Środek: punkt #%1 (%2).").arg(i)
                           .arg(pc.type[i] < 0 ? "brzeg" : pc.type[i] == kGridType ? "siatka" : "wnętrze"));
    });
    connect(edit_, &EditPanel::selectionChanged, this, [this](double x, double y, double z, double r) {
        selX_ = x; selY_ = y; selZ_ = z; selR_ = r;
        updateSelection();
    });
    connect(edit_, &EditPanel::applyRequested, this, [this](const EditOp& op) {
        scene_.edits.push_back(op);
        editsChanged();
    });
    connect(edit_, &EditPanel::removeEditRequested, this, [this](int row) {
        if (row < 0 || row >= int(scene_.edits.size())) return;
        scene_.edits.erase(scene_.edits.begin() + row);
        editsChanged();
    });
    connect(edit_, &EditPanel::undoRequested, this, [this] {
        if (scene_.edits.empty()) return;
        scene_.edits.pop_back();
        editsChanged();
    });
    connect(edit_, &EditPanel::findWorstRequested, this, &MainWindow::findWorstPoint);
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { updateSelection(); });

    debounce_.setSingleShot(true);
    debounce_.setInterval(200);
    connect(&debounce_, &QTimer::timeout, this, &MainWindow::startJob);

    connect(density_, &DensityPanel::changed, this, [this] {
        cloudUpToDate_ = false;
        setModified(true);
        debounce_.start();
    });
    connect(pointSize_, &QSlider::valueChanged, this, [this](int v) {
        view_->setPointSize(float(v));
        setModified(true);
    });
    connect(resetBtn, &QPushButton::clicked, view_, &PointCloudView::resetCamera);
    connect(&watcher_, &QFutureWatcher<PointCloud>::finished, this, &MainWindow::onJobFinished);

    buildMenu();
    resize(1500, 850);
    updateTitle();
    status_->setText(kNoShapes);
}

QWidget* MainWindow::buildShapeTab(ShapeRole role) {
    auto* tab = new QWidget;
    auto* layout = new QVBoxLayout(tab);
    auto* list = new QListWidget;
    lists_[int(role)] = list;
    layout->addWidget(list);

    auto* addBallBtn = new QPushButton("Dodaj kulę...");
    auto* addBoxBtn = new QPushButton("Dodaj sześcian...");
    auto* addCylinderBtn = new QPushButton("Dodaj walec...");
    auto* addRow = new QHBoxLayout;
    addRow->addWidget(addBallBtn);
    addRow->addWidget(addBoxBtn);
    addRow->addWidget(addCylinderBtn);
    layout->addLayout(addRow);
    connect(addBallBtn, &QPushButton::clicked, this, [this, role] { addShape(role, ShapeKind::Ball); });
    connect(addBoxBtn, &QPushButton::clicked, this, [this, role] { addShape(role, ShapeKind::Box); });
    connect(addCylinderBtn, &QPushButton::clicked, this,
            [this, role] { addShape(role, ShapeKind::Cylinder); });
    if (role == ShapeRole::Normal) {   // własne h i obszar hybrydowy - bez siatek STL
        auto* addMeshBtn = new QPushButton("Wczytaj STL...");
        layout->addWidget(addMeshBtn);
        connect(addMeshBtn, &QPushButton::clicked, this, [this] { addShape(ShapeRole::Normal, ShapeKind::Mesh); });
    }

    auto* editBtn = new QPushButton("Edytuj...");
    auto* removeBtn = new QPushButton("Usuń");
    auto* editRow = new QHBoxLayout;
    editRow->addWidget(editBtn);
    editRow->addWidget(removeBtn);
    layout->addLayout(editRow);

    // Kolejność: przy wycinaniu zmienia wynik, przy nakładaniu się własnego h / obszarów
    // hybrydowych wygrywa figura niższa na liście.
    auto* upBtn = new QPushButton("W górę");
    auto* downBtn = new QPushButton("W dół");
    auto* orderRow = new QHBoxLayout;
    orderRow->addWidget(upBtn);
    orderRow->addWidget(downBtn);
    layout->addLayout(orderRow);

    connect(editBtn, &QPushButton::clicked, this, [this, role] { editShape(role); });
    connect(removeBtn, &QPushButton::clicked, this, [this, role] { removeShape(role); });
    connect(upBtn, &QPushButton::clicked, this, [this, role] { moveShape(role, -1); });
    connect(downBtn, &QPushButton::clicked, this, [this, role] { moveShape(role, +1); });
    connect(list, &QListWidget::itemDoubleClicked, this, [this, role] { editShape(role); });

    // Najechanie na figurę na liście podświetla jej punkty w widoku.
    list->setMouseTracking(true);
    connect(list, &QListWidget::itemEntered, this, [this, role, list](QListWidgetItem* item) {
        setHoveredShape(role, list->row(item));
    });
    connect(list, &QListWidget::viewportEntered, this, [this, role] { setHoveredShape(role, -1); });
    list->viewport()->installEventFilter(
        new LeaveFilter(list, [this, role] { setHoveredShape(role, -1); }));
    return tab;
}

int MainWindow::listSize(ShapeRole role) const {
    switch (role) {
    case ShapeRole::Normal: return int(scene_.shapes.size());
    case ShapeRole::Zone:   return int(scene_.zones.size());
    case ShapeRole::Hybrid: return int(scene_.hybrids.size());
    }
    return 0;
}

void MainWindow::addShape(ShapeRole role, ShapeKind kind) {
    // Przesunięcie, żeby nowa figura nie pokryła się dokładnie z poprzednią.
    ShapeGeometry proposal;
    proposal.kind = kind;
    if (kind == ShapeKind::Mesh) {
        proposal.r = 1.0;
    } else {
        bool found = role == ShapeRole::Zone   ? proposeNear(scene_.zones, proposal)
                   : role == ShapeRole::Hybrid ? proposeNear(scene_.hybrids, proposal) : false;
        // Obszar hybrydowy i bryła z własnym h zwykle leżą w istniejącej bryle - bez przesunięcia.
        if (!found && proposeNear(scene_.shapes, proposal) && role != ShapeRole::Normal)
            proposal.cx -= proposal.r;
    }

    bool ok = false;
    switch (role) {
    case ShapeRole::Normal: ok = addTo(this, role, scene_.shapes, proposal); break;
    case ShapeRole::Zone:   ok = addTo(this, role, scene_.zones, proposal); break;
    case ShapeRole::Hybrid: ok = addTo(this, role, scene_.hybrids, proposal); break;
    }
    if (!ok) return;
    shapesChanged();
    lists_[int(role)]->setCurrentRow(listSize(role) - 1);
}

void MainWindow::editShape(ShapeRole role) {
    const int row = lists_[int(role)]->currentRow();
    bool ok = false;
    switch (role) {
    case ShapeRole::Normal: ok = editIn(this, role, scene_.shapes, row); break;
    case ShapeRole::Zone:   ok = editIn(this, role, scene_.zones, row); break;
    case ShapeRole::Hybrid: ok = editIn(this, role, scene_.hybrids, row); break;
    }
    if (!ok) return;
    shapesChanged();
    lists_[int(role)]->setCurrentRow(row);
}

void MainWindow::removeShape(ShapeRole role) {
    const int row = lists_[int(role)]->currentRow();
    bool ok = false;
    switch (role) {
    case ShapeRole::Normal: ok = removeFrom(scene_.shapes, row); break;
    case ShapeRole::Zone:   ok = removeFrom(scene_.zones, row); break;
    case ShapeRole::Hybrid: ok = removeFrom(scene_.hybrids, row); break;
    }
    if (!ok) return;
    shapesChanged();
    lists_[int(role)]->setCurrentRow(std::min(row, listSize(role) - 1));
}

void MainWindow::moveShape(ShapeRole role, int delta) {
    const int row = lists_[int(role)]->currentRow();
    const int target = row + delta;
    bool ok = false;
    switch (role) {
    case ShapeRole::Normal: ok = moveIn(scene_.shapes, row, target); break;
    case ShapeRole::Zone:   ok = moveIn(scene_.zones, row, target); break;
    case ShapeRole::Hybrid: ok = moveIn(scene_.hybrids, row, target); break;
    }
    if (!ok) return;
    shapesChanged();
    lists_[int(role)]->setCurrentRow(target);
}

void MainWindow::shapesChanged() {
    double depth = 0.0;
    auto extend = [&](const ShapeGeometry& s) {
        const double r = s.kind == ShapeKind::Mesh ? 0.5 * std::cbrt(s.meshVolume) * s.r
                       : s.kind == ShapeKind::Cylinder ? std::min(s.r, 0.5 * s.height) : s.r;
        depth = std::max(depth, r);
    };
    for (const ShapeSpec& s : scene_.shapes) if (!s.subtract) extend(s);
    for (const ZoneShapeSpec& z : scene_.zones) extend(z);
    density_->setPlotRange(depth);

    cloudUpToDate_ = false;
    setModified(true);
    refillList(lists_[int(ShapeRole::Normal)], scene_.shapes);
    refillList(lists_[int(ShapeRole::Zone)], scene_.zones);
    refillList(lists_[int(ShapeRole::Hybrid)], scene_.hybrids);
    tabs_->setTabText(0, QString("Bryły (%1)").arg(scene_.shapes.size()));
    tabs_->setTabText(1, QString("Własne h (%1)").arg(scene_.zones.size()));
    tabs_->setTabText(2, QString("Hybrydowe (%1)").arg(scene_.hybrids.size()));
    fitRequested_ = true;
    debounce_.start();

    hoverCache_.clear();      // numery wierszy mogły się zmienić
    updateShapeHighlight();
}

void MainWindow::setHoveredShape(ShapeRole role, int row) {
    if (row < 0 && role != hoverRole_) return;   // opuszczenie innej listy niż wskazana
    if (role == hoverRole_ && row == hoverRow_) return;
    hoverRole_ = role;
    hoverRow_ = row;
    updateShapeHighlight();
}

void MainWindow::updateShapeHighlight() {
    const int row = hoverRow_;
    const ShapeGeometry* g = nullptr;
    if (row >= 0 && row < listSize(hoverRole_)) {
        switch (hoverRole_) {
        case ShapeRole::Normal: g = &scene_.shapes[row]; break;
        case ShapeRole::Zone:   g = &scene_.zones[row]; break;
        case ShapeRole::Hybrid: g = &scene_.hybrids[row]; break;
        }
    }
    if (!g || lastCloud_.size() == 0) {
        view_->setShapeHighlight({});
        return;
    }
    const std::pair<int, int> key(int(hoverRole_), row);
    auto it = hoverCache_.find(key);
    if (it == hoverCache_.end())   // przy siatkach STL liczenie trwa dłużej - wynik zapamiętujemy
        it = hoverCache_.emplace(key, pointsInShape(*g, lastCloud_)).first;
    view_->setShapeHighlight(it->second);
}

// Edycja nie zmienia geometrii, więc bez dopasowania kamery.
void MainWindow::editsChanged() {
    cloudUpToDate_ = false;
    setModified(true);
    edit_->setEdits(scene_.edits);
    tabs_->setTabText(editTab_, QString("Edycja (%1)").arg(scene_.edits.size()));
    debounce_.start();
}

void MainWindow::updateSelection() {
    const bool visible = tabs_->currentIndex() == editTab_;
    view_->setSelection(QVector3D(float(selX_), float(selY_), float(selZ_)), float(selR_), visible);
}

// Półautomatyczna część edycji: program wskazuje punkt wnętrza z najgorszym sąsiedztwem
// (najmniejsze d_min / d_max dla k sąsiadów, jak w panelu miar) i proponuje kulę edycji.
void MainWindow::findWorstPoint(bool next) {
    if (lastCloud_.size() == 0) {
        edit_->setInfo("Brak punktów.");
        return;
    }
    if (!next) worstFound_.clear();
    const int k = metrics_->neighborCount();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    // Pomijamy otoczenie już znalezionych punktów (2 x promień kuli), żeby "Następny"
    // wskazywał inne miejsce, a nie sąsiada poprzedniego.
    const WorstPoint w = ::findWorstPoint(lastCloud_, k, worstFound_, 2.0 * edit_->radius());
    QApplication::restoreOverrideCursor();
    if (w.index < 0) {
        edit_->setInfo("Nie znaleziono punktu wnętrza.");
        return;
    }
    worstFound_.push_back(w.index);
    const PointCloud& pc = lastCloud_;
    const double r = 2.0 * w.dMax;   // kula obejmuje całe sąsiedztwo punktu z zapasem
    edit_->setRadius(r);
    edit_->setH(w.dMean);
    edit_->setCenter(pc.xyz[3*w.index], pc.xyz[3*w.index+1], pc.xyz[3*w.index+2]);
    tabs_->setCurrentIndex(editTab_);
    QString text = QString("Najgorszy punkt #%1: d_min/d_max = %2 (d_min = %3, d_max = %4, k = %5).\n"
                           "Proponowane: r = 2·d_max = %6, h = średnia odl. do sąsiadów = %7.")
                       .arg(w.index).arg(w.ratio, 0, 'f', 3).arg(w.dMin, 0, 'g', 4)
                       .arg(w.dMax, 0, 'g', 4).arg(k).arg(r, 0, 'g', 4).arg(w.dMean, 0, 'g', 4);
    if (!cloudUpToDate_) text += "\nUwaga: punkty są właśnie przeliczane - wynik może być nieaktualny.";
    edit_->setInfo(text);
}

void MainWindow::startJob() {
    if (watcher_.isRunning()) {
        pending_ = true;
        return;
    }

    // Obszary hybrydowe same nie tworzą obszaru.
    if (scene_.shapes.empty() && scene_.zones.empty()) {
        lastCloud_ = PointCloud{};
        hoverCache_.clear();
        cloudUpToDate_ = true;
        view_->setPointCloud(PointCloud{}, false);
        metrics_->setCloud(PointCloud{});
        const QString warnings = containmentWarnings(scene_);
        status_->setText(warnings.isEmpty() ? QString(kNoShapes) : warnings);
        return;
    }

    const DensitySpec density = density_->spec();
    if (density.mode == DensityMode::Formula && !density_->formulaValid()) {
        status_->setText("Popraw wzór funkcji zagęszczenia.");
        return;
    }
    const double estimate = estimatePointCount(scene_, density);
    if (estimate > kMaxPoints) {
        status_->setText(QString("Za dużo punktów (ok. %1 mln). Zwiększ h albo zmniejsz bryły.")
                             .arg(estimate / 1e6, 0, 'f', 1));
        return;
    }

    jobFit_ = fitRequested_;
    fitRequested_ = false;
    status_->setText("Generowanie...");
    clock_.start();
    const Scene scene = scene_;   // kopia dla wątku roboczego
    watcher_.setFuture(QtConcurrent::run([scene, density] {
        return discretize(scene, density, kMaxPoints);
    }));
}

void MainWindow::onJobFinished() {
    // Wyjątek z wątku roboczego Qt rzuca dopiero przy result().
    PointCloud pc;
    QString error;
    try {
        pc = watcher_.result();
    } catch (const QUnhandledException& e) {
        error = "nieznany błąd";
        try {
            if (e.exception()) std::rethrow_exception(e.exception());
        } catch (const std::exception& inner) {
            error = QString::fromStdString(inner.what());
        } catch (...) {
        }
    } catch (const std::exception& e) {
        error = QString::fromStdString(e.what());
    }
    if (!error.isEmpty()) {
        status_->setText("Błąd generacji: " + error);
        if (pending_) {
            pending_ = false;
            startJob();
        }
        return;
    }

    view_->setPointCloud(pc, jobFit_);
    metrics_->setCloud(pc);
    lastCloud_ = pc;
    worstFound_.clear();   // indeksy dotyczyły poprzedniej chmury
    hoverCache_.clear();
    updateShapeHighlight();   // nowa chmura - podświetlenie wskazanej figury od nowa
    cloudUpToDate_ = !pending_ && !debounce_.isActive();
    int common = 0, grid = 0;
    for (int i = 0; i < pc.size(); ++i) {
        if (pc.type[i] > 0 && !pc.overlap.empty() && pc.overlap[i] >= 2) ++common;
        grid += (pc.type[i] == kGridType);
    }
    int balls = 0, boxes = 0, cylinders = 0, meshes = 0, cuts = 0;
    for (const ShapeSpec& s : scene_.shapes) {
        balls += (s.kind == ShapeKind::Ball);
        boxes += (s.kind == ShapeKind::Box);
        cylinders += (s.kind == ShapeKind::Cylinder);
        meshes += (s.kind == ShapeKind::Mesh);
        cuts += s.subtract;
    }
    QString text = QString("Kule: %1, sześciany: %2, walce: %3, siatki: %4 (w tym wycinanych: %5)\n"
                           "Punkty: %6 (w części wspólnej: %7)\nCzas: %8 ms")
                       .arg(balls).arg(boxes).arg(cylinders).arg(meshes).arg(cuts)
                       .arg(pc.size()).arg(common).arg(clock_.elapsed());
    if (!scene_.zones.empty())
        text += QString("\nBryły z własnym h: %1").arg(scene_.zones.size());
    if (!scene_.hybrids.empty())
        text += QString("\nObszary hybrydowe: %1, w siatce: %2 punktów")
                    .arg(scene_.hybrids.size()).arg(grid);
    if (!scene_.edits.empty())
        text += QString("\nEdycje lokalne: %1").arg(scene_.edits.size());
    const QString warnings = containmentWarnings(scene_);
    if (!warnings.isEmpty()) text += "\n\n" + warnings;
    status_->setText(text);
    if (pending_) {
        pending_ = false;
        startJob();
    }
}

void MainWindow::buildMenu() {
    QMenu* file = menuBar()->addMenu("&Plik");
    auto add = [&](const QString& text, const QKeySequence& key, auto slot) {
        QAction* a = file->addAction(text);
        a->setShortcut(key);
        connect(a, &QAction::triggered, this, slot);
    };
    add("&Nowy projekt", QKeySequence::New, [this] { onNewProject(); });
    add("&Otwórz projekt...", QKeySequence::Open, [this] { onOpenProject(); });
    add("&Zapisz projekt", QKeySequence::Save, [this] { onSaveProject(); });
    add("Zapisz projekt &jako...", QKeySequence::SaveAs, [this] { onSaveProjectAs(); });
    file->addSeparator();
    add("&Eksportuj punkty (CSV)...", QKeySequence("Ctrl+E"), [this] { exportPoints(false); });
    add("Eksportuj punkty (&VTK)...", QKeySequence(), [this] { exportPoints(true); });
    file->addSeparator();
    add("Za&kończ", QKeySequence::Quit, [this] { close(); });

    QMenu* editMenu = menuBar()->addMenu("&Edycja");
    QAction* undo = editMenu->addAction("Cofnij ostatnią edycję lokalną");
    undo->setShortcut(QKeySequence::Undo);
    connect(undo, &QAction::triggered, this, [this] {
        if (scene_.edits.empty()) return;
        scene_.edits.pop_back();
        editsChanged();
    });
}

ProjectState MainWindow::currentState() const {
    ProjectState s;
    s.scene = scene_;
    s.density = density_->spec();
    s.pointSize = pointSize_->value();
    return s;
}

void MainWindow::applyState(const ProjectState& state) {
    loading_ = true;
    scene_ = state.scene;
    density_->setSpec(state.density);
    pointSize_->setValue(state.pointSize);
    shapesChanged();
    editsChanged();
    loading_ = false;
    setModified(false);
}

void MainWindow::setModified(bool modified) {
    if (loading_) return;
    setWindowModified(modified);
}

void MainWindow::updateTitle() {
    // [*] - Qt sam wstawia tu gwiazdkę, gdy isWindowModified().
    const QString name = projectPath_.isEmpty() ? "nowy projekt" : QFileInfo(projectPath_).fileName();
    setWindowTitle(QString("%1[*] - Discretization Viewer").arg(name));
}

bool MainWindow::maybeSave() {
    if (!isWindowModified()) return true;
    const auto answer = QMessageBox::question(
        this, "Niezapisane zmiany", "Projekt ma niezapisane zmiany. Zapisać je?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save) return onSaveProject();
    return answer == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (maybeSave()) e->accept();
    else e->ignore();
}

void MainWindow::onNewProject() {
    if (!maybeSave()) return;
    projectPath_.clear();
    applyState(ProjectState{});
    updateTitle();
}

void MainWindow::onOpenProject() {
    if (!maybeSave()) return;
    const QString path = QFileDialog::getOpenFileName(
        this, "Otwórz projekt", QFileInfo(projectPath_).absolutePath(),
        "Projekt (*.json);;Wszystkie pliki (*)");
    if (path.isEmpty()) return;

    ProjectState state;
    QStringList warnings;
    QString error;
    if (!loadProject(path, state, warnings, error)) {
        QMessageBox::critical(this, "Otwórz projekt", error);
        return;
    }
    projectPath_ = path;
    applyState(state);
    updateTitle();
    if (!warnings.isEmpty())
        QMessageBox::warning(this, "Otwórz projekt", warnings.join("\n"));
}

bool MainWindow::onSaveProject() {
    if (projectPath_.isEmpty()) return onSaveProjectAs();
    return writeProject(projectPath_);
}

bool MainWindow::onSaveProjectAs() {
    QString path = QFileDialog::getSaveFileName(
        this, "Zapisz projekt",
        projectPath_.isEmpty() ? QDir::homePath() + "/projekt.json" : projectPath_,
        "Projekt (*.json)");
    if (path.isEmpty()) return false;
    if (QFileInfo(path).suffix().isEmpty()) path += ".json";
    return writeProject(path);
}

bool MainWindow::writeProject(const QString& path) {
    QString error;
    if (!saveProject(path, currentState(), error)) {
        QMessageBox::critical(this, "Zapisz projekt", error);
        return false;
    }
    projectPath_ = path;
    setModified(false);
    updateTitle();
    statusBar()->showMessage("Zapisano: " + path, 4000);
    return true;
}

void MainWindow::exportPoints(bool vtk) {
    // Eksportujemy dokładnie to, co widać, więc wynik musi być aktualny.
    if (watcher_.isRunning() || pending_ || debounce_.isActive() || !cloudUpToDate_) {
        QMessageBox::information(this, "Eksport",
                                 "Dyskretyzacja nie jest aktualna (trwa generowanie albo "
                                 "przekroczono limit punktów). Poczekaj na wynik i spróbuj ponownie.");
        return;
    }
    if (lastCloud_.size() == 0) {
        QMessageBox::information(this, "Eksport", "Brak punktów do eksportu.");
        return;
    }

    const QString ext = vtk ? "vtk" : "csv";
    const QString base = projectPath_.isEmpty()
        ? QDir::homePath() + "/dyskretyzacja"
        : QFileInfo(projectPath_).absolutePath() + "/" + QFileInfo(projectPath_).completeBaseName();
    QString path = QFileDialog::getSaveFileName(
        this, "Eksportuj punkty", base + "." + ext,
        vtk ? "VTK (*.vtk)" : "CSV (*.csv)");
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().isEmpty()) path += "." + ext;

    std::string error;
    const bool ok = vtk ? exportVtk(lastCloud_, path.toStdString(), error)
                        : exportCsv(lastCloud_, path.toStdString(), error);
    if (!ok) {
        QMessageBox::critical(this, "Eksport", QString::fromStdString(error));
        return;
    }
    statusBar()->showMessage(QString("Wyeksportowano %1 punktów: %2").arg(lastCloud_.size()).arg(path),
                             6000);
}
