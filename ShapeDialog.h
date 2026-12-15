#pragma once
#include <QDialog>
#include "Discretizer.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QWidget;

// Rodzaj edytowanej figury - decyduje, które pola widać.
enum class ShapeRole {
    Normal,   // zwykła bryła: dodaj / wytnij, h z panelu Zagęszczenie
    Zone,     // bryła z własnym h (zawsze dodawana)
    Hybrid    // obszar dyskretyzacji hybrydowej (nie należy do obszaru)
};

class ShapeDialog : public QDialog {
    Q_OBJECT
public:
    explicit ShapeDialog(ShapeRole role, QWidget* parent = nullptr);

    void setSpec(const ShapeSpec& s);
    void setSpec(const ZoneShapeSpec& s);
    void setSpec(const HybridShapeSpec& s);
    ShapeSpec shapeSpec() const;
    ZoneShapeSpec zoneSpec() const;
    HybridShapeSpec hybridSpec() const;

    void accept() override;   // blokuje OK przy błędnym pliku siatki albo wzorze

private:
    void setGeometry(const ShapeGeometry& g);
    ShapeGeometry geometry() const;
    void updateForKind();
    void chooseFile();
    bool checkFormula();
    bool inspectFile(const QString& path);

    ShapeRole role_;

    QComboBox* kind_ = nullptr;
    QComboBox* op_ = nullptr;
    QLabel* opLabel_ = nullptr;
    QDoubleSpinBox* cx_ = nullptr;
    QDoubleSpinBox* cy_ = nullptr;
    QDoubleSpinBox* cz_ = nullptr;
    QDoubleSpinBox* r_ = nullptr;
    QLabel* centerLabel_ = nullptr;
    QLabel* sizeLabel_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QComboBox* axis_ = nullptr;
    QLabel* heightLabel_ = nullptr;
    QLabel* axisLabel_ = nullptr;

    // Tylko ShapeRole::Zone
    QComboBox* zoneMode_ = nullptr;
    QDoubleSpinBox* hCenter_ = nullptr;
    QDoubleSpinBox* hSurface_ = nullptr;
    QLabel* zoneLabel_ = nullptr;
    QLabel* hCenterLabel_ = nullptr;
    QLabel* hSurfaceLabel_ = nullptr;
    QLineEdit* formula_ = nullptr;
    QLabel* formulaLabel_ = nullptr;
    QLabel* formulaInfo_ = nullptr;

    // Tylko ShapeRole::Hybrid
    QDoubleSpinBox* gridStep_ = nullptr;
    QDoubleSpinBox* layer_ = nullptr;
    QLabel* gridStepLabel_ = nullptr;
    QLabel* layerLabel_ = nullptr;

    QWidget* fileRow_ = nullptr;
    QLabel* fileLabel_ = nullptr;
    QLineEdit* file_ = nullptr;
    QLabel* fileInfo_ = nullptr;

    bool fileOk_ = false;
    double meshVolume_ = 0.0;
};
