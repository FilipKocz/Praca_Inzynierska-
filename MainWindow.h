#pragma once
#include <QMainWindow>
#include <QFutureWatcher>
#include <QTimer>
#include <QElapsedTimer>
#include <vector>
#include <map>
#include <utility>
#include "Discretizer.h"
#include "ProjectIO.h"
#include "ShapeDialog.h"

class PointCloudView;
class QListWidget;
class QTabWidget;
class QDoubleSpinBox;
class QSlider;
class QLabel;
class QCloseEvent;
class DensityPanel;
class MetricsPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    void buildMenu();
    void onNewProject();
    void onOpenProject();
    bool onSaveProject();
    bool onSaveProjectAs();
    bool writeProject(const QString& path);
    void exportPoints(bool vtk);
    bool maybeSave();          // false = użytkownik anulował
    void setModified(bool modified);
    void updateTitle();
    ProjectState currentState() const;
    void applyState(const ProjectState& state);

    // Każda operacja działa na liście z bieżącej zakładki (role).
    QWidget* buildShapeTab(ShapeRole role);
    void addShape(ShapeRole role, ShapeKind kind);
    void editShape(ShapeRole role);
    void removeShape(ShapeRole role);
    void moveShape(ShapeRole role, int delta);   // -1 w górę, +1 w dół
    int listSize(ShapeRole role) const;
    void shapesChanged();
    void startJob();
    void onJobFinished();
    void setHoveredShape(ShapeRole role, int row);   // row = -1: kursor poza figurami
    void updateShapeHighlight();

    PointCloudView* view_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QListWidget* lists_[3] = {nullptr, nullptr, nullptr};   // indeks = int(ShapeRole)
    DensityPanel* density_ = nullptr;
    MetricsPanel* metrics_ = nullptr;
    QSlider* pointSize_ = nullptr;
    QLabel* status_ = nullptr;

    Scene scene_;   // trzy osobne listy: zwykłe bryły, bryły z własnym h, obszary hybrydowe

    QTimer debounce_;
    QFutureWatcher<PointCloud> watcher_;
    bool pending_ = false;   // zmiana w trakcie liczenia -> policz jeszcze raz
    bool fitRequested_ = false;
    bool jobFit_ = false;   // fitRequested_ z chwili startu zadania
    QElapsedTimer clock_;

    PointCloud lastCloud_;          // ostatni wynik, do eksportu
    bool cloudUpToDate_ = true;     // czy lastCloud_ odpowiada obecnym ustawieniom
    QString projectPath_;
    bool loading_ = false;          // przy wczytywaniu projektu nie oznaczamy zmian

    // Figura wskazana myszą na liście - jej punkty są podświetlane w widoku.
    ShapeRole hoverRole_ = ShapeRole::Normal;
    int hoverRow_ = -1;
    std::map<std::pair<int, int>, std::vector<int>> hoverCache_;   // (rola, wiersz) -> punkty
};
