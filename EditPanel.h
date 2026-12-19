#pragma once
#include <QWidget>
#include <vector>
#include "Discretizer.h"

class QDoubleSpinBox;
class QLabel;
class QListWidget;

// Zakładka "Edycja": półautomatyczna edycja lokalna dyskretyzacji.
// Użytkownik wybiera kulę edycji (Ctrl + klik w widoku albo "Znajdź najgorszy punkt"),
// a potem operację: usunięcie punktów wnętrza w kuli albo ponowne wypełnienie kuli
// z nowym odstępem h. Same operacje wykonuje discretize() (applyEdits).
class EditPanel : public QWidget {
    Q_OBJECT
public:
    explicit EditPanel(QWidget* parent = nullptr);

    void setCenter(double x, double y, double z);
    void setRadius(double r);
    void setH(double h);
    void setEdits(const std::vector<EditOp>& edits);
    void setInfo(const QString& text);

    double radius() const;

signals:
    void selectionChanged(double x, double y, double z, double r);   // kula do podświetlenia
    void applyRequested(const EditOp& op);
    void removeEditRequested(int row);
    void undoRequested();
    void findWorstRequested(bool next);   // next = pomiń już znalezione miejsca

private:
    EditOp currentOp(EditKind kind) const;
    void emitSelection();

    QDoubleSpinBox* cx_ = nullptr;
    QDoubleSpinBox* cy_ = nullptr;
    QDoubleSpinBox* cz_ = nullptr;
    QDoubleSpinBox* r_ = nullptr;
    QDoubleSpinBox* h_ = nullptr;
    QLabel* info_ = nullptr;
    QListWidget* list_ = nullptr;
    std::vector<EditOp> edits_;
    bool updating_ = false;   // przy ustawianiu pól z kodu nie wysyłamy selectionChanged wiele razy
};

QString describeEdit(const EditOp& op);
